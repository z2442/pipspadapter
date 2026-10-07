#include "psp_host.h"

#include <string.h>
#include <stdio.h>
#include "gateway_wire.h"
#include "usbnet_host.h"
#include "gateway_control.h"
#include "gateway_audio.h"
#include "btstack_run_loop.h"
#include "pico/stdlib.h"
#include "pico/cyw43_arch.h"
#include "tusb.h"
#include "remotejoy_minus_protocol.h"
#include "controller_platform.h"

#define CONFIG_TOTAL_MAX 256
#define EVENT_QUEUE_SIZE 32
#define HOSTFS_CMD_SIZE 12
#define HOSTFS_TIMEOUT_MS 2000
#define REPORT_MS 10
#define ANALOG_DEADBAND 2
/* One PSP-side game pixel is roughly 256 aim units; skip sub-pixel jitter. */
#define AIM_DEADBAND 32

struct Endpoints {
    uint8_t bulk_in, bulk_cmd, bulk_async;
};
struct Event { int32_t type; uint32_t value, queued_us; };
static uint32_t max_latency_us;
static uint32_t usb_errors;
uint32_t rjm_psp_host_latency_us(void) { return max_latency_us; }
uint32_t rjm_psp_host_errors(void) { return usb_errors; }
struct PlayerState { uint32_t buttons; uint8_t x, y; bool connected; };
enum TransferKind { TRANSFER_NONE, TRANSFER_EVENT, TRANSFER_ANALOG, TRANSFER_AIM };
struct AimState { bool active; bool offscreen; uint16_t x, y; };

static uint8_t g_device_desc[18];
static uint8_t g_config_desc[CONFIG_TOTAL_MAX];
static uint8_t g_xfer_buf[64] TU_ATTR_ALIGNED(4);
static uint8_t g_cmd_buf[PG_AUDIO_PACKET] TU_ATTR_ALIGNED(4);
static tusb_desc_endpoint_t g_in_desc, g_cmd_desc, g_async_desc;
static struct Endpoints g_eps;
static struct Event g_queue[EVENT_QUEUE_SIZE];
static struct Event g_inflight_event;
static struct PlayerState g_state[2];
static struct PlayerState g_last[2];
static uint8_t g_pending_axis[2][2];
static bool g_axis_pending[2][2];
static struct AimState g_aim;          /* latest requested aim */
static struct AimState g_aim_last;     /* last aim accepted for sending */
static bool g_aim_pending;
static btstack_timer_source_t g_usb_timer;
static uint8_t g_daddr, g_head, g_tail;
static enum TransferKind g_transfer_kind;
static uint8_t g_inflight_player, g_inflight_axis;
static bool g_handshake_started, g_handshake_complete, g_xfer_busy;
static bool g_input_enabled = true;
static bool g_sending_magic, g_waiting_hello;
static uint32_t g_handshake_ms, g_poll_ms;
static const char *g_status = "未接続";

static bool queue_event(int32_t type, uint32_t value);
static bool queue_button_changes(int player, uint32_t current, uint32_t previous);
static void process_queue(void);
static void context_read(tuh_xfer_t *xfer);
static void hostfs_task(void);
enum HostFsPhase { FS_IDLE, FS_READ_PENDING, FS_READING, FS_REPLY_PENDING, FS_REPLYING };
static enum HostFsPhase g_hostfs_phase;
static uint32_t g_hostfs_retry, g_hostfs_deadline;

static uint16_t le16(const uint8_t *p) { return (uint16_t)p[0] | ((uint16_t)p[1] << 8); }
static uint32_t le32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void reset_host(void)
{
    gw_usbnet_reset();
    gw_config_reset();
    gw_audio_usb_reset();
    memset(&g_eps, 0, sizeof(g_eps));
    memset(&g_in_desc, 0, sizeof(g_in_desc));
    memset(&g_cmd_desc, 0, sizeof(g_cmd_desc));
    memset(&g_async_desc, 0, sizeof(g_async_desc));
    g_handshake_started = g_handshake_complete = g_xfer_busy = false;
    g_sending_magic = g_waiting_hello = false;
    g_hostfs_phase = FS_IDLE;
    g_head = g_tail = 0;
    g_transfer_kind = TRANSFER_NONE;
    memset(g_axis_pending, 0, sizeof(g_axis_pending));
    memset(&g_aim_last, 0, sizeof(g_aim_last));
    g_aim_pending = false;
    g_status = "未接続";
    for (int i = 0; i < 2; ++i) {
        g_last[i].buttons = 0; g_last[i].x = g_last[i].y = 128; g_last[i].connected = false;
    }
}

void rjm_psp_host_set_state(int player, const struct RjmMappedState *state, bool connected)
{
    if (player < 0 || player > 1) return;
    if (!g_input_enabled) { state = NULL; connected = false; }
    g_state[player].buttons = connected && state ? state->buttons : 0;
    g_state[player].x = connected && state ? state->x : 128;
    g_state[player].y = connected && state ? state->y : 128;
    g_state[player].connected = connected;
    if (g_handshake_complete) {
        struct PlayerState *last = &g_last[player];
        uint32_t changed = g_state[player].buttons ^ last->buttons;
        if (player && g_state[player].connected != last->connected) {
            if (queue_event(RJM_TYPE_P2_STATUS, g_state[player].connected ? 1 : 0))
                last->connected = g_state[player].connected;
        } else if (!player) last->connected = g_state[player].connected;
        if (!changed || queue_button_changes(player, g_state[player].buttons, last->buttons))
            last->buttons = g_state[player].buttons;
        process_queue();
    }
}

void rjm_psp_host_set_enabled(bool enabled)
{
    g_input_enabled = enabled;
    if (!enabled) {
        for (int i = 0; i < 2; ++i) {
            g_state[i].buttons = 0;
            g_state[i].x = g_state[i].y = 128;
            g_state[i].connected = false;
        }
        g_aim.active = false;
    }
}

static int abs_int(int value);

static int32_t aim_event_type(const struct AimState *aim)
{
    if (!aim->active) return RJM_TYPE_AIM_RELEASE;
    return aim->offscreen ? RJM_TYPE_AIM_OFFSCREEN : RJM_TYPE_AIM;
}

static uint32_t aim_event_value(const struct AimState *aim)
{
    return (aim->active && !aim->offscreen) ? (((uint32_t)aim->x << 16) | aim->y) : 0;
}

/* Queue the aim when it moved enough (or its active state changed). */
static bool check_aim(void)
{
    struct AimState aim = g_aim;
    if (aim.active != g_aim_last.active ||
        (aim.active && aim.offscreen != g_aim_last.offscreen) ||
        (aim.active && !aim.offscreen &&
                       (abs_int((int)aim.x - g_aim_last.x) >= AIM_DEADBAND ||
                        abs_int((int)aim.y - g_aim_last.y) >= AIM_DEADBAND))) {
        g_aim_last = aim;
        g_aim_pending = true;
        return true;
    }
    return false;
}

void rjm_psp_host_set_aim(bool active, uint16_t x, uint16_t y, bool offscreen)
{
    if (!g_input_enabled) active = false;
    g_aim.active = active;
    g_aim.offscreen = active && offscreen;
    g_aim.x = active ? x : 0;
    g_aim.y = active ? y : 0;
    /* Send right away instead of waiting for the 10 ms poll: the aim only
     * changes when a controller report arrives, so this removes up to one
     * poll period of latency without adding traffic. */
    if (g_handshake_complete && check_aim()) process_queue();
}

static bool queue_event(int32_t type, uint32_t value)
{
    if ((type == RJM_TYPE_BUTTON_DOWN || type == RJM_TYPE_BUTTON_UP ||
         type == RJM_TYPE_P2_BUTTON_DOWN || type == RJM_TYPE_P2_BUTTON_UP) && value == 0) return true;
    uint8_t next = (uint8_t)((g_tail + 1) % EVENT_QUEUE_SIZE);
    if (next == g_head) return false;
    g_queue[g_tail] = (struct Event){type, value, time_us_32()};
    g_tail = next;
    return true;
}

static uint8_t queue_free_count(void)
{
    if (g_tail >= g_head) return (uint8_t)(EVENT_QUEUE_SIZE - 1 - (g_tail - g_head));
    return (uint8_t)(g_head - g_tail - 1);
}

static bool queue_button_changes(int player, uint32_t current, uint32_t previous)
{
    uint32_t changed = current ^ previous;
    uint32_t pressed = changed & current;
    uint32_t released = changed & previous;
    uint8_t required = (pressed != 0) + (released != 0);
    int down = player ? RJM_TYPE_P2_BUTTON_DOWN : RJM_TYPE_BUTTON_DOWN;
    int up = player ? RJM_TYPE_P2_BUTTON_UP : RJM_TYPE_BUTTON_UP;
    if (queue_free_count() < required) return false;
    if (pressed) queue_event(down, pressed);
    if (released) queue_event(up, released);
    return true;
}

static bool submit(uint8_t ep, uint8_t *buf, uint16_t len, tuh_xfer_cb_t cb)
{
    tuh_xfer_t xfer = {.daddr = g_daddr, .ep_addr = ep, .buffer = buf, .buflen = len, .complete_cb = cb};
    bool accepted = tuh_edpt_xfer(&xfer);
    if (!accepted) ++usb_errors;
    return accepted;
}

static void event_sent(tuh_xfer_t *xfer)
{
    g_xfer_busy = false;
    if (xfer->result == XFER_RESULT_SUCCESS && xfer->actual_len == 20) {
        if (g_transfer_kind == TRANSFER_EVENT) {
            uint32_t elapsed = time_us_32() - g_inflight_event.queued_us;
            if (elapsed > max_latency_us) max_latency_us = elapsed;
            g_head = (uint8_t)((g_head + 1) % EVENT_QUEUE_SIZE);
        } else if (g_transfer_kind == TRANSFER_AIM &&
                   g_inflight_event.type == aim_event_type(&g_aim_last) &&
                   g_inflight_event.value == aim_event_value(&g_aim_last)) {
            g_aim_pending = false;
        } else if (g_transfer_kind == TRANSFER_ANALOG &&
                   g_axis_pending[g_inflight_player][g_inflight_axis] &&
                   g_pending_axis[g_inflight_player][g_inflight_axis] == g_inflight_event.value) {
            g_axis_pending[g_inflight_player][g_inflight_axis] = false;
        }
    }
    if (xfer->result != XFER_RESULT_SUCCESS || xfer->actual_len != 20) ++usb_errors;
    g_transfer_kind = TRANSFER_NONE;
    process_queue();
}

static void process_queue(void)
{
    if (!g_handshake_complete || g_xfer_busy) return;
    if (g_head != g_tail) {
        g_inflight_event = g_queue[g_head];
        g_transfer_kind = TRANSFER_EVENT;
    } else {
        g_transfer_kind = TRANSFER_NONE;
        for (int p = 0; p < 2 && g_transfer_kind == TRANSFER_NONE; ++p) {
            for (int axis = 0; axis < 2; ++axis) {
                if (!g_axis_pending[p][axis]) continue;
                g_inflight_player = (uint8_t)p;
                g_inflight_axis = (uint8_t)axis;
                g_inflight_event.type = p ? (axis ? RJM_TYPE_P2_ANALOG_Y : RJM_TYPE_P2_ANALOG_X)
                                                : (axis ? RJM_TYPE_ANALOG_Y : RJM_TYPE_ANALOG_X);
                g_inflight_event.value = g_pending_axis[p][axis];
                g_transfer_kind = TRANSFER_ANALOG;
                break;
            }
        }
        if (g_transfer_kind == TRANSFER_NONE && g_aim_pending) {
            g_inflight_event.type = aim_event_type(&g_aim_last);
            g_inflight_event.value = aim_event_value(&g_aim_last);
            g_transfer_kind = TRANSFER_AIM;
        }
        if (g_transfer_kind == TRANSFER_NONE) return;
    }
    size_t length = rjm_build_async_joy_event(g_xfer_buf, g_inflight_event.type, g_inflight_event.value);
    if (submit(g_eps.bulk_async, g_xfer_buf, (uint16_t)length, event_sent)) {
        g_xfer_busy = true;
    } else {
        g_transfer_kind = TRANSFER_NONE;
    }
}

static void hello_response_sent(tuh_xfer_t *xfer)
{
    if (xfer->result != XFER_RESULT_SUCCESS) { g_status = "応答送信エラー"; return; }
    g_handshake_complete = true;
    printf("RemoteJoy handshake complete\n");
    g_status = "接続済み";
    g_head = g_tail = 0;
    for (int i = 0; i < 2; ++i) {
        g_last[i].buttons = 0; g_last[i].x = g_last[i].y = 128; g_last[i].connected = false;
    }
    memset(g_cmd_buf, 0, sizeof(g_cmd_buf));
    g_hostfs_phase = FS_READ_PENDING;
    g_hostfs_retry = 0;
    hostfs_task();
}

static void context_response_sent(tuh_xfer_t *xfer)
{
    if (!g_handshake_complete || xfer->daddr != g_daddr || g_hostfs_phase != FS_REPLYING) return;
    if (xfer->result == XFER_RESULT_SUCCESS && xfer->actual_len == HOSTFS_CMD_SIZE) {
        g_hostfs_phase = FS_READ_PENDING;
        g_hostfs_retry = 0;
    } else {
        ++usb_errors;
        g_hostfs_phase = FS_REPLY_PENDING;
        g_hostfs_retry = to_ms_since_boot(get_absolute_time()) + 10;
    }
}

static void context_read(tuh_xfer_t *xfer)
{
    if (!g_handshake_complete || xfer->daddr != g_daddr || g_hostfs_phase != FS_READING) return;
    g_hostfs_phase = FS_READ_PENDING;
    if (xfer->result != XFER_RESULT_SUCCESS || xfer->actual_len < HOSTFS_CMD_SIZE ||
        xfer->actual_len > sizeof(g_cmd_buf) || le32(g_cmd_buf) != RJM_HOSTFS_MAGIC) {
        ++usb_errors; g_hostfs_retry = to_ms_since_boot(get_absolute_time()) + 10; return;
    }
    uint32_t command = le32(g_cmd_buf + 4), value;
    if (command == RJM_HOSTFS_CMD_CONTEXT && xfer->actual_len == HOSTFS_CMD_SIZE) {
        value = le32(g_cmd_buf + 8);
        rjm_controller_set_pops_context((value & RJM_CONTEXT_POPS) != 0);
    } else if (command == PG_AUDIO_COMMAND) {
        cyw43_arch_lwip_begin();
        value = gw_audio_receive(g_cmd_buf, xfer->actual_len);
        cyw43_arch_lwip_end();
    } else { ++usb_errors; return; }
    rjm_build_hostfs_response(g_cmd_buf, command, value);
    g_hostfs_phase = FS_REPLY_PENDING;
    g_hostfs_retry = 0;
}

static void hostfs_task(void)
{
    if (!g_handshake_complete || g_hostfs_phase == FS_IDLE) return;
    uint32_t now = to_ms_since_boot(get_absolute_time());
    if ((g_hostfs_phase == FS_READING || g_hostfs_phase == FS_REPLYING) &&
        (int32_t)(now - g_hostfs_deadline) >= 0) {
        bool reply = g_hostfs_phase == FS_REPLYING;
        if (tuh_edpt_abort_xfer(g_daddr,reply ? g_eps.bulk_cmd : g_eps.bulk_in)) {
            g_hostfs_phase = reply ? FS_REPLY_PENDING : FS_READ_PENDING;
            g_hostfs_retry = now + 10;
            if (reply) ++usb_errors;
        } else {
            g_hostfs_deadline = now + 250;
        }
        return; /* Drain completion events before reusing the DMA buffer. */
    }
    if ((int32_t)(now - g_hostfs_retry) < 0) return;
    if (g_hostfs_phase == FS_READ_PENDING) {
        if (submit(g_eps.bulk_in,g_cmd_buf,sizeof(g_cmd_buf),context_read)) {
            g_hostfs_phase = FS_READING;
            g_hostfs_deadline = now + 2000;
        } else g_hostfs_retry = now + 10;
    } else if (g_hostfs_phase == FS_REPLY_PENDING) {
        if (submit(g_eps.bulk_cmd,g_cmd_buf,HOSTFS_CMD_SIZE,context_response_sent)) {
            g_hostfs_phase = FS_REPLYING;
            g_hostfs_deadline = now + 250;
        } else g_hostfs_retry = now + 10;
    }
}

static void hello_read(tuh_xfer_t *xfer)
{
    g_waiting_hello = false;
    if (xfer->result != XFER_RESULT_SUCCESS || xfer->actual_len < HOSTFS_CMD_SIZE ||
        le32(g_xfer_buf) != RJM_HOSTFS_MAGIC || le32(g_xfer_buf + 4) != RJM_HOSTFS_CMD_HELLO ||
        le32(g_xfer_buf + 8) != 0) { g_status = "HostFS応答エラー"; return; }
    size_t length = rjm_build_hostfs_response(g_xfer_buf, RJM_HOSTFS_CMD_HELLO,
                                               RJM_HOSTFS_CAP_CONTEXT | PG_AUDIO_CAPABILITY | PG_AUDIO_DIAGNOSTIC_CAPABILITY);
    submit(g_eps.bulk_cmd, g_xfer_buf, (uint16_t)length, hello_response_sent);
}

static void magic_sent(tuh_xfer_t *xfer)
{
    g_sending_magic = false;
    if (xfer->result != XFER_RESULT_SUCCESS) return;
    memset(g_xfer_buf, 0, sizeof(g_xfer_buf));
    g_waiting_hello = true;
    g_handshake_ms = to_ms_since_boot(get_absolute_time());
    if (!submit(g_eps.bulk_in, g_xfer_buf, HOSTFS_CMD_SIZE, hello_read)) g_waiting_hello = false;
}

static void send_magic(void)
{
    g_sending_magic = true;
    g_waiting_hello = false;
    g_handshake_ms = to_ms_since_boot(get_absolute_time());
    size_t length = rjm_build_hostfs_magic(g_xfer_buf);
    if (!submit(g_eps.bulk_cmd, g_xfer_buf, (uint16_t)length, magic_sent)) g_sending_magic = false;
}

static void start_handshake(uint8_t daddr)
{
    if (g_handshake_started) return;
    if (!g_eps.bulk_in || !g_eps.bulk_cmd || !g_eps.bulk_async) {
        g_status = "RemoteJoyインターフェースなし";
        return;
    }
    g_handshake_started = true; g_daddr = daddr;
    g_status = "ハンドシェイク中";
    if (!tuh_edpt_open(daddr, &g_in_desc) || !tuh_edpt_open(daddr, &g_cmd_desc) ||
        !tuh_edpt_open(daddr, &g_async_desc)) { g_handshake_started = false; return; }
    send_magic();
}

static void parse_config(uint8_t daddr, uint16_t length)
{
    struct GwUsbLayout layout;
    if (!gw_parse_config(g_config_desc, length, &layout)) {
        g_status = "Invalid USB descriptors";
        printf("PSP invalid/truncated configuration\n");
        return;
    }
    for (uint16_t at = 9; at < length; at += g_config_desc[at]) {
        const uint8_t *p = g_config_desc + at;
        if (p[1] == TUSB_DESC_INTERFACE && p[0] >= 9)
            printf("USB interface %u alt %u class %02x/%02x/%02x endpoints %u\n",
                   p[2], p[3], p[5], p[6], p[7], p[4]);
        else if (p[1] == TUSB_DESC_ENDPOINT && p[0] >= 7)
            printf("  endpoint %02x type %u MPS %u\n", p[2], p[3] & 3, le16(p + 4));
    }
    for (unsigned i = 0; i < layout.remotejoy.count; ++i) {
        const uint8_t *p = layout.remotejoy.endpoints[i];
        tusb_desc_endpoint_t *dest;
        if (p[2] & 0x80) { g_eps.bulk_in = p[2]; dest = &g_in_desc; }
        else if (!g_eps.bulk_cmd) { g_eps.bulk_cmd = p[2]; dest = &g_cmd_desc; }
        else { g_eps.bulk_async = p[2]; dest = &g_async_desc; }
        memset(dest, 0, sizeof(*dest)); memcpy(dest, p, 7);
    }
    printf("RemoteJoy %s; USBNet %s\n", layout.remotejoy.found ? "found" : "absent",
           layout.usbnet.found ? "found" : "absent");
    start_handshake(daddr);
    if (layout.usbnet.found) gw_usbnet_mount(daddr, &layout.usbnet);
    if (layout.config.found) gw_config_mount(daddr, &layout.config);
}

static void config_read(tuh_xfer_t *xfer)
{
    if (xfer->result != XFER_RESULT_SUCCESS || xfer->actual_len < 9) { g_status = "構成取得エラー"; return; }
    uint16_t length = le16(g_config_desc + 2);
    if (length > sizeof(g_config_desc) || length > xfer->actual_len) {
        g_status = "Truncated USB configuration"; return;
    }
    parse_config(xfer->daddr, length);
}

static void device_read(tuh_xfer_t *xfer)
{
    if (xfer->result == XFER_RESULT_SUCCESS && xfer->actual_len >= 18 &&
        le16(g_device_desc + 8) == 0x054c && le16(g_device_desc + 10) == 0x01c9)
        tuh_descriptor_get_configuration(xfer->daddr, 0, g_config_desc, sizeof(g_config_desc), config_read, 0);
    else g_status = "デバイス取得エラー";
}

void tuh_mount_cb(uint8_t daddr)
{
    reset_host(); g_daddr = daddr;
    g_status = "列挙中";
    tuh_descriptor_get_device(daddr, g_device_desc, sizeof(g_device_desc), device_read, 0);
}
void tuh_umount_cb(uint8_t daddr) { if (daddr == g_daddr) { reset_host(); g_daddr = 0; } }

const char *rjm_psp_host_status(void) { return g_status; }
bool rjm_psp_host_is_connected(void) { return g_handshake_complete; }

static int abs_int(int value) { return value < 0 ? -value : value; }
static void poll_state(void)
{
    uint32_t now = to_ms_since_boot(get_absolute_time());
    if (!g_handshake_complete || now - g_poll_ms < REPORT_MS) return;
    g_poll_ms = now;
    for (int p = 0; p < 2; ++p) {
        struct PlayerState state = g_state[p];
        struct PlayerState *last = &g_last[p];
        uint32_t changed = state.buttons ^ last->buttons;
        if (p && state.connected != last->connected) {
            if (queue_event(RJM_TYPE_P2_STATUS, state.connected ? 1 : 0)) last->connected = state.connected;
        } else if (!p) last->connected = state.connected;
        if (!changed || queue_button_changes(p, state.buttons, last->buttons)) last->buttons = state.buttons;
        if (abs_int((int)state.x - last->x) >= ANALOG_DEADBAND) {
            g_pending_axis[p][0] = state.x; g_axis_pending[p][0] = true; last->x = state.x;
        }
        if (abs_int((int)state.y - last->y) >= ANALOG_DEADBAND) {
            g_pending_axis[p][1] = state.y; g_axis_pending[p][1] = true; last->y = state.y;
        }
    }
    check_aim();
}

static void usb_timer(btstack_timer_source_t *timer)
{
    uint32_t now = to_ms_since_boot(get_absolute_time());
    if (g_handshake_started && !g_handshake_complete && now - g_handshake_ms >= HOSTFS_TIMEOUT_MS) {
        if (g_waiting_hello) tuh_edpt_abort_xfer(g_daddr, g_eps.bulk_in);
        else if (g_sending_magic) tuh_edpt_abort_xfer(g_daddr, g_eps.bulk_cmd);
        g_sending_magic = g_waiting_hello = false;
        send_magic();
    }
    poll_state(); process_queue();
    btstack_run_loop_set_timer(timer, 1);
    btstack_run_loop_add_timer(timer);
}

void rjm_psp_host_task(void)
{
    tuh_task();
    /* Submit controller traffic first, then configuration and networking. */
    process_queue();
    hostfs_task();
    gw_config_usb_task();
    gw_usbnet_task();
}

void rjm_psp_host_init(void)
{
    g_input_enabled = true;
    for (int i = 0; i < 2; ++i) g_state[i] = (struct PlayerState){0, 128, 128, false};
    tusb_init(); reset_host();
    btstack_run_loop_set_timer_handler(&g_usb_timer, usb_timer);
    btstack_run_loop_set_timer(&g_usb_timer, 1);
    btstack_run_loop_add_timer(&g_usb_timer);
}
