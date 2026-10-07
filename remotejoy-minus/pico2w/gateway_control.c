#include "gateway_control.h"
#include "gateway_audio.h"
#include "bt/btstack/btstack_host.h"
#include "btstack.h"
#include "config_portal.h"
#include "config_store.h"
#include "controller_platform.h"
#include "gateway_network.h"
#include "gateway_wifi.h"
#include "hardware/watchdog.h"
#include "lwip/stats.h"
#include "pico/cyw43_arch.h"
#include "pico/stdlib.h"
#include "psp_host.h"
#include "tusb.h"
#include "usbnet_host.h"
#include <malloc.h>
#include <string.h>
static uint8_t request[PG_PACKET] TU_ATTR_ALIGNED(4), response[PG_PACKET] TU_ATTR_ALIGNED(4);
static uint8_t device, in_ep, out_ep;
static bool read_busy, write_busy, pending, ready, mounted;
static uint32_t retry_at, reboot_at, bt_deadline;
static uint8_t pairing_address[6];
struct BtResult
{
    uint8_t address[6];
    int8_t rssi;
    char name[40];
};
static struct BtResult bt_results[PG_BT_MAX];
static uint8_t bt_count;
static bool pairing_active;
static uint32_t heap_peak, config_deadline;
static uint32_t config_errors;
static btstack_packet_callback_registration_t hci_callback;
bool gw_bt_scan_requested(void)
{
    return bt_deadline && (int32_t)(to_ms_since_boot(get_absolute_time()) - bt_deadline) < 0;
}
bool gw_bt_pair_matches(const uint8_t address[6])
{
    const uint8_t zero[6] = {0};
    return !memcmp(pairing_address, zero, 6) || !memcmp(pairing_address, address, 6);
}
static void hci_event(uint8_t type, uint16_t channel, uint8_t *p, uint16_t n)
{
    (void)channel;
    if (type != HCI_EVENT_PACKET || n < 2)
        return;
    uint8_t address[6];
    const uint8_t *name = NULL;
    unsigned length = 0;
    int8_t rssi = 0;
    bool name_only = false;
    if (p[0] == GAP_EVENT_INQUIRY_RESULT && n >= 27)
    {
        if (((gap_event_inquiry_result_get_class_of_device(p) >> 8) & 31) == 4) return;
        gap_event_inquiry_result_get_bd_addr(p, address);
        rssi = (int8_t)gap_event_inquiry_result_get_rssi(p);
        if (gap_event_inquiry_result_get_name_available(p))
        {
            length = gap_event_inquiry_result_get_name_len(p);
            if (length > n - 27u)
                return;
            name = p + 27;
        }
    }
    else if (p[0] == GAP_EVENT_ADVERTISING_REPORT && n >= 12)
    {
        gap_event_advertising_report_get_address(p, address);
        rssi = (int8_t)gap_event_advertising_report_get_rssi(p);
        size_t end = 12u + gap_event_advertising_report_get_data_length(p);
        if (end > n)
            return;
        for (size_t at = 12; at < end;)
        {
            unsigned size = p[at];
            if (!size)
                break;
            if (size > end - at - 1)
                return;
            if (size >= 2 && (p[at + 1] == 8 || p[at + 1] == 9))
            {
                name = p + at + 2;
                length = size - 1;
            }
            at += size + 1;
        }
    }
    else if (p[0] == HCI_EVENT_REMOTE_NAME_REQUEST_COMPLETE && n >= 9 && !p[2])
    {
        hci_event_remote_name_request_complete_get_bd_addr(p, address);
        name = p + 9;
        while (length < n - 9u && name[length]) ++length;
        name_only = true;
    }
    else
        return;
    unsigned at = bt_count;
    for (unsigned i = 0; i < bt_count; ++i)
        if (!memcmp(bt_results[i].address, address, 6))
        {
            at = i;
            break;
        }
    if (at >= PG_BT_MAX || (name_only && at == bt_count))
        return;
    if (at == bt_count)
    {
        ++bt_count;
        memset(&bt_results[at], 0, sizeof(bt_results[at]));
    }
    struct BtResult *result = &bt_results[at];
    memcpy(result->address, address, 6);
    if (!name_only) result->rssi = rssi;
    if (name)
    {
        if (length > 39)
            length = 39;
        memcpy(result->name, name, length);
        result->name[length] = 0;
    }
}
static uint16_t execute(uint8_t cmd, const uint8_t *p, uint16_t n, uint8_t *out, uint16_t *size)
{
    *size = 0;
    if (cmd >= PG_AUDIO_STATUS && cmd <= PG_AUDIO_DIAGNOSTICS)
        return gw_audio_command(cmd, p, n, out, size);
    switch (cmd)
    {
    case PG_VERSION_GET:
        if (n)
            return PG_INVALID;
        memcpy(out, "Pico Gateway 1.5.10", 19);
        *size = 19;
        return PG_OK;
    case PG_STATUS:
    {
        if (n)
            return PG_INVALID;
        struct GwWifiStatus w = gw_wifi_status();
        struct RjmPortalSlot slots[2];
        rjm_portal_get_slots(slots);
        memset(out, 0, 152);
        out[0] = w.state;
        out[1] = w.scanning;
        out[2] = w.scan_count;
        out[3] = w.saved;
        pg_w16(out + 4, (uint16_t)w.rssi);
        memcpy(out + 6, w.ssid, 33);
        pg_w32(out + 40, w.ip);
        pg_w32(out + 44, w.gateway);
        pg_w32(out + 48, w.dns);
        out[52] = gw_usbnet_stats().mounted;
        out[53] = rjm_psp_host_is_connected();
        out[54] = btstack_host_is_scanning();
        out[55] = bt_count;
        for (unsigned i = 0; i < 2; i++)
        {
            uint8_t *s = out + 56 + i * 48;
            s[0] = slots[i].assigned;
            s[1] = slots[i].connected;
            memcpy(s + 2, slots[i].address, 6);
            memcpy(s + 8, slots[i].name, 40);
        }
        *size = 152;
        return PG_OK;
    }
    case PG_STATS:
    {
        if (n)
            return PG_INVALID;
        struct GwNetworkStats s = gw_network_stats();
        struct GwUsbnetStats u = gw_usbnet_stats();
        uint32_t v[] = {u.frames,
                        u.tx_frames,
                        s.drops + u.malformed,
                        u.transfer_errors + config_errors + rjm_psp_host_errors(),
                        s.wifi_rx,
                        s.wifi_tx,
                        s.tcp,
                        s.udp,
                        s.icmp,
                        s.arp,
                        s.dhcp,
                        rjm_psp_host_latency_us(),
                        rjm_controller_report_latency_us(),
                        (uint32_t)mallinfo().uordblks,
                        heap_peak,
                        lwip_stats.mem.max,
                        lwip_stats.memp[MEMP_PBUF_POOL]->max};
        for (unsigned i = 0; i < sizeof(v) / sizeof(v[0]); i++)
            pg_w32(out + i * 4, v[i]);
        *size = sizeof(v);
        return PG_OK;
    }
    case PG_WIFI_SCAN:
        if (n)
            return PG_INVALID;
        return gw_wifi_scan();
    case PG_WIFI_RESULT:
    {
        if (n != 1)
            return PG_INVALID;
        struct GwWifiResult r;
        if (!gw_wifi_result(p[0], &r))
            return PG_NOT_FOUND;
        memset(out, 0, 36);
        memcpy(out, r.ssid, 33);
        pg_w16(out + 33, (uint16_t)r.rssi);
        out[35] = r.security;
        *size = 36;
        return PG_OK;
    }
    case PG_WIFI_CONNECT:
    {
        if (n < 3 || !p[0] || p[0] > 32 || p[1] > 63 || n != 3u + p[0] + p[1] ||
            memchr(p + 3, 0, p[0] + p[1]))
            return PG_INVALID;
        struct GwWifiCredentials c = {0};
        memcpy(c.ssid, p + 3, p[0]);
        memcpy(c.password, p + 3 + p[0], p[1]);
        c.security = p[2];
        uint16_t result = gw_wifi_connect(&c);
        memset(&c, 0, sizeof(c));
        return result;
    }
    case PG_WIFI_DISCONNECT:
        if (n)
            return PG_INVALID;
        gw_wifi_disconnect();
        gw_network_reset();
        return PG_OK;
    case PG_WIFI_FORGET:
        if (n)
            return PG_INVALID;
        gw_wifi_forget();
        gw_network_reset();
        return PG_OK;
    case PG_BT_SCAN:
        if (n)
            return PG_INVALID;
        if (gw_bt_scan_requested() || gw_audio_scanning() || gw_audio_radio_busy() || rjm_portal_pairing_slot() >= 0)
            return PG_BUSY;
        bt_count = 0;
        memset(bt_results, 0, sizeof(bt_results));
        bt_deadline = to_ms_since_boot(get_absolute_time()) + 20000;
        btstack_host_suppress_scan(false);
        btstack_host_start_timed_scan(20000);
        return PG_OK;
    case PG_BT_RESULT:
        if (n != 1)
            return PG_INVALID;
        if (p[0] >= bt_count)
            return PG_NOT_FOUND;
        memcpy(out, bt_results[p[0]].address, 6);
        out[6] = (uint8_t)bt_results[p[0]].rssi;
        memcpy(out + 7, bt_results[p[0]].name, 40);
        *size = 47;
        return PG_OK;
    case PG_BT_PAIR:
        if ((n != 1 && n != 7) || p[0] > 1)
            return PG_INVALID;
        if (n == 7 && rjm_bt_external_device(p + 1)) return PG_INVALID;
        memset(pairing_address, 0, 6);
        if (n == 7)
            memcpy(pairing_address, p + 1, 6);
        bt_deadline = to_ms_since_boot(get_absolute_time()) + 60000;
        pairing_active = true;
        return rjm_portal_begin_pairing(p[0]) ? PG_OK : PG_FAILED;
    case PG_BT_FORGET:
        if (n != 1 || p[0] > 1)
            return PG_INVALID;
        return rjm_controller_request_unpair(p[0]) ? PG_OK : PG_NOT_FOUND;
    case PG_BT_ASSIGN:
        if (n != 2 || p[0] > 1 || p[1] > 1)
            return PG_INVALID;
        return rjm_controller_assign(p[0], p[1]) ? PG_OK : PG_FAILED;
    case PG_BT_CANCEL:
        if (n)
            return PG_INVALID;
        bt_deadline = 0;
        memset(pairing_address, 0, 6);
        rjm_portal_cancel_pairing();
        rjm_controller_update_scan_state();
        return PG_OK;
    case PG_SAVE:
        if (n)
            return PG_INVALID;
        if (gw_wifi_status().state != 3) return PG_OFFLINE;
        return gw_wifi_save() ? PG_OK : PG_FAILED;
    case PG_REBOOT:
        if (n)
            return PG_INVALID;
        reboot_at = to_ms_since_boot(get_absolute_time()) + 500;
        return PG_OK;
    default:
        return PG_UNSUPPORTED;
    }
}
static void read_done(tuh_xfer_t *xfer)
{
    read_busy = false;
    if (!mounted || xfer->daddr != device)
        return;
    if (xfer->result == XFER_RESULT_SUCCESS && xfer->actual_len == PG_PACKET)
        pending = true;
    else
    {
        ++config_errors;
        retry_at = to_ms_since_boot(get_absolute_time()) + 100;
    }
}
static void write_done(tuh_xfer_t *xfer)
{
    write_busy = false;
    ready = false;
    if (xfer->result != XFER_RESULT_SUCCESS || xfer->actual_len != PG_PACKET)
    {
        ++config_errors;
        retry_at = to_ms_since_boot(get_absolute_time()) + 100;
    }
    memset(response, 0, sizeof(response));
}
void gw_config_reset(void)
{
    mounted = false;
    if (read_busy)
        tuh_edpt_abort_xfer(device, in_ep);
    if (write_busy)
        tuh_edpt_abort_xfer(device, out_ep);
    read_busy = write_busy = pending = ready = false;
    device = in_ep = out_ep = 0;
    retry_at = config_deadline = 0;
    memset(request, 0, sizeof(request));
    memset(response, 0, sizeof(response));
}
bool gw_config_mount(uint8_t daddr, const struct GwInterface *interface)
{
    if (!interface->found)
        return false;
    for (unsigned i = 0; i < interface->count; i++)
    {
        tusb_desc_endpoint_t ep;
        memset(&ep, 0, sizeof(ep));
        memcpy(&ep, interface->endpoints[i], 7);
        if (!tuh_edpt_open(daddr, &ep))
            return false;
        if (ep.bEndpointAddress & 0x80)
            in_ep = ep.bEndpointAddress;
        else
            out_ep = ep.bEndpointAddress;
    }
    device = daddr;
    mounted = in_ep && out_ep;
    return mounted;
}
void gw_config_usb_task(void)
{
    uint32_t now = to_ms_since_boot(get_absolute_time());
    if (!mounted || (int32_t)(now - retry_at) < 0)
        return;
    if (write_busy && (int32_t)(now - config_deadline) >= 0)
    {
        tuh_edpt_abort_xfer(device, out_ep);
        write_busy = ready = false;
        memset(response, 0, sizeof(response));
        ++config_errors;
        retry_at = now + 10;
        return; /* drain completion events before reusing this buffer */
    }
    if (ready && !write_busy)
    {
        tuh_xfer_t x = {.daddr = device,
                        .ep_addr = out_ep,
                        .buffer = response,
                        .buflen = PG_PACKET,
                        .complete_cb = write_done};
        if (tuh_edpt_xfer(&x))
        {
            write_busy = true;
            config_deadline = now + 750;
        }
        else
            retry_at = now + 10;
    }
    else if (!ready && !write_busy && !pending && !read_busy)
    {
        tuh_xfer_t x = {.daddr = device,
                        .ep_addr = in_ep,
                        .buffer = request,
                        .buflen = PG_PACKET,
                        .complete_cb = read_done};
        if (tuh_edpt_xfer(&x))
            read_busy = true;
        else
            retry_at = now + 10;
    }
}
void gw_control_init(void)
{
    cyw43_arch_lwip_begin();
    hci_callback.callback = hci_event;
    hci_add_event_handler(&hci_callback);
    gw_wifi_init();
    cyw43_arch_lwip_end();
}
void gw_control_task(void)
{
    cyw43_arch_lwip_begin();
    gw_wifi_task();
    uint32_t heap_used = (uint32_t)mallinfo().uordblks;
    if (heap_used > heap_peak)
        heap_peak = heap_used;
    if (pairing_active && rjm_portal_pairing_slot() < 0)
    {
        pairing_active = false;
        bt_deadline = 0;
        memset(pairing_address, 0, sizeof(pairing_address));
        rjm_controller_update_scan_state();
    }
    if (bt_deadline && !gw_bt_scan_requested())
    {
        bt_deadline = 0;
        memset(pairing_address, 0, 6);
        rjm_portal_cancel_pairing();
        rjm_controller_update_scan_state();
    }
    if (pending)
    {
        uint8_t payload[PG_PAYLOAD] = {0};
        uint16_t len = 0, status = PG_INVALID;
        if (pg_decode(request, PG_PACKET, false))
            status = execute(request[5], request + PG_HEADER, pg_u16(request + 10), payload, &len);
        pg_encode(response, request[5], pg_u16(request + 8), true, status, payload, len);
        memset(request, 0, sizeof(request));
        pending = false;
        ready = true;
    }
    bool reboot = reboot_at && (int32_t)(to_ms_since_boot(get_absolute_time()) - reboot_at) >= 0 &&
                  !write_busy && !ready;
    cyw43_arch_lwip_end();
    if (reboot)
    {
        rjm_controller_prepare_reboot();
        watchdog_reboot(0, 0, 10);
    }
}
