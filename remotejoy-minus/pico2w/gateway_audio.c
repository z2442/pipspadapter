#include "gateway_audio.h"
#include "btstack.h"
#include "btstack_tlv.h"
#include "bt/btstack/btstack_host.h"
#include "config_portal.h"
#include "controller_platform.h"
#include "gateway_control.h"
#include "pico/cyw43_arch.h"
#include "pico/stdlib.h"
#include <string.h>
#define AUDIO_TAG 0x524a4d39u
#define PCM_SIZE 4096u
struct Headphone { uint8_t address[6]; int8_t rssi; char name[40]; uint8_t page_mode; uint16_t clock_offset; };
static struct Headphone results[PG_AUDIO_MAX], selected;
static uint8_t count, state, route, volume = 75, error;
static bool target_valid, saved, supported, usb_seen, capture_ready, scanning, streaming, send_pending;
static uint16_t cid;
static uint8_t seid, config[4], capabilities[] = {0x22, 0x15, 2, 35}; /* 44.1k stereo,16 blocks,8 bands,loudness */
static uint8_t sdp_record[150], encoded[768];
static uint16_t encoded_bytes, encoded_frames;
static uint32_t scan_end, connect_end, reconnect_at, pcm_at, next_encode, timestamp;
static uint32_t packets, underruns, drops, sequence, usb_at, sent_at;
static bool have_sequence, primed, media_sent, route_after_pair, psp_diagnostics;
static bool reconnect_enabled;
static uint32_t input_blocks, signal_blocks, psp_blocks, psp_drops, probe_at;
static uint16_t psp_peak, input_peak, psp_hooks;
static uint8_t psp_reason;
static unsigned encode_fraction;
static bool inquiry_active;
static int name_index = -1;
static unsigned name_cursor;
static uint32_t inquiry_retry;
static uint8_t scan_error;
static void stop_discovery(void)
{
    if (inquiry_active) gap_inquiry_stop();
    scanning = inquiry_active = false;
    /* A pending name response can still populate its cached device after cancellation. */
}
bool rjm_bt_external_inquiry(void) { return scanning; }
bool rjm_bt_external_name(const uint8_t *address)
{
    return name_index >= 0 && !memcmp(results[name_index].address, address, 6);
}
static int16_t pcm[PCM_SIZE][2];
static unsigned read_at, used;
static const btstack_sbc_encoder_t *encoder;
static btstack_sbc_encoder_bluedroid_t encoder_state;
static btstack_packet_callback_registration_t hci_registration;
static uint32_t now_ms(void) { return to_ms_since_boot(get_absolute_time()); }
static uint32_t hash(const uint8_t *p, unsigned n)
{
    uint32_t h = 2166136261u;
    for (unsigned i = 0; i < n; ++i) h = (h ^ p[i]) * 16777619u;
    return h;
}
static bool store(bool forget)
{
    const btstack_tlv_t *tlv;
    void *context;
    btstack_tlv_get_instance(&tlv, &context);
    if (!tlv || !context) return false;
    if (forget) { tlv->delete_tag(context, AUDIO_TAG); return true; }
    uint8_t record[56] = {1, volume};
    memcpy(record + 2, selected.address, 6);
    memcpy(record + 8, selected.name, 40);
    pg_w32(record + 52, hash(record, 52));
    return tlv->store_tag(context, AUDIO_TAG, record, sizeof(record)) == 0;
}
static void flush(void)
{
    used = read_at = 0;
    encoded_bytes = encoded_frames = 0;
    primed = send_pending = media_sent = false;
    encode_fraction = 0;
}
bool rjm_bt_external_device(const uint8_t *address)
{
    return (target_valid || cid) && !memcmp(address, selected.address, 6);
}
bool gw_audio_scanning(void) { return scanning; }
bool gw_audio_radio_busy(void) { return state == 2 || (streaming && route); }
static void connect(void)
{
    if (!target_valid || cid || state == 2 || !supported || !btstack_host_is_powered_on()) return;
    btstack_host_suppress_scan(true);
    btstack_host_stop_scan();
    state = 2;
    connect_end = now_ms() + 20000;
    error = a2dp_source_establish_stream(selected.address, &cid);
    if (error) { cid = 0; state = 5; reconnect_at = now_ms() + 10000; }
}
static void hci_event(uint8_t type, uint16_t channel, uint8_t *p, uint16_t n)
{
    (void)channel;
    if (type != HCI_EVENT_PACKET || n < 2) return;
    if (p[0] == GAP_EVENT_INQUIRY_RESULT && scanning && n >= 27) {
        /* Some earbuds omit or misclassify their CoD. Verify A2DP when pairing, not at discovery. */
        uint8_t address[6];
        gap_event_inquiry_result_get_bd_addr(p, address);
        unsigned i;
        for (i = 0; i < count; ++i) if (!memcmp(address, results[i].address, 6)) break;
        if (i == PG_AUDIO_MAX) return;
        if (i == count) { ++count; memset(&results[i], 0, sizeof(results[i])); }
        memcpy(results[i].address, address, 6);
        results[i].rssi = (int8_t)gap_event_inquiry_result_get_rssi(p);
        results[i].page_mode = gap_event_inquiry_result_get_page_scan_repetition_mode(p);
        results[i].clock_offset = gap_event_inquiry_result_get_clock_offset(p);
        if (gap_event_inquiry_result_get_name_available(p)) {
            unsigned len = gap_event_inquiry_result_get_name_len(p);
            if (len > n - 27u) return;
            if (len > 39) len = 39;
            memcpy(results[i].name, p + 27, len);
            results[i].name[len] = 0;
        }
    } else if (p[0] == GAP_EVENT_INQUIRY_COMPLETE && scanning) {
        inquiry_active = false; name_cursor = 0;
        inquiry_retry = now_ms() + 100;
    } else if (p[0] == HCI_EVENT_REMOTE_NAME_REQUEST_COMPLETE && n >= 9) {
        bd_addr_t address;
        hci_event_remote_name_request_complete_get_bd_addr(p, address);
        if (rjm_bt_external_name(address)) {
            if (!hci_event_remote_name_request_complete_get_status(p)) {
                unsigned length = 0;
                while (length < n - 9u && length < 39 && p[9 + length]) ++length;
                memcpy(results[name_index].name, p + 9, length);
                results[name_index].name[length] = 0;
            }
            name_index = -1;
        }
    } else if (p[0] == HCI_EVENT_CONNECTION_COMPLETE && n >= 13 && !p[2]) {
        bd_addr_t address;
        hci_event_connection_complete_get_bd_addr(p, address);
        if (rjm_bt_external_device(address))
            gap_request_security_level(hci_event_connection_complete_get_connection_handle(p), LEVEL_2);
    } else if (p[0] == HCI_EVENT_PIN_CODE_REQUEST && n >= 8) {
        bd_addr_t address;
        hci_event_pin_code_request_get_bd_addr(p, address);
        if (rjm_bt_external_device(address)) gap_pin_code_response(address, "0000");
    }
}
static void a2dp_event(uint8_t type, uint16_t channel, uint8_t *p, uint16_t n)
{
    (void)channel;
    if (type != HCI_EVENT_PACKET || n < 3 || p[0] != HCI_EVENT_A2DP_META) return;
    switch (hci_event_a2dp_meta_get_subevent_code(p)) {
    case A2DP_SUBEVENT_SIGNALING_CONNECTION_ESTABLISHED: {
        bd_addr_t address;
        a2dp_subevent_signaling_connection_established_get_bd_addr(p, address);
        uint16_t incoming = a2dp_subevent_signaling_connection_established_get_a2dp_cid(p);
        error = a2dp_subevent_signaling_connection_established_get_status(p);
        if (error) { cid = 0; state = 5; reconnect_at = now_ms() + 10000; break; }
        if (!rjm_bt_external_device(address)) { a2dp_source_disconnect(incoming); break; }
        cid = incoming;
        state = 2;
        break;
    }
    case A2DP_SUBEVENT_SIGNALING_MEDIA_CODEC_SBC_CONFIGURATION: {
        if (a2dp_subevent_signaling_media_codec_sbc_configuration_get_a2dp_cid(p) != cid) break;
        unsigned rate = a2dp_subevent_signaling_media_codec_sbc_configuration_get_sampling_frequency(p);
        unsigned blocks = a2dp_subevent_signaling_media_codec_sbc_configuration_get_block_length(p);
        unsigned bands = a2dp_subevent_signaling_media_codec_sbc_configuration_get_subbands(p);
        unsigned channels = a2dp_subevent_signaling_media_codec_sbc_configuration_get_num_channels(p);
        if (rate != PG_AUDIO_RATE || blocks != 16 || bands != 8 || channels != 2) {
            error = ERROR_CODE_UNSUPPORTED_FEATURE_OR_PARAMETER_VALUE;
            a2dp_source_disconnect(cid); state = 5; break;
        }
        unsigned bitpool = a2dp_subevent_signaling_media_codec_sbc_configuration_get_max_bitpool_value(p);
        if (bitpool > 35) bitpool = 35;
        encoder = btstack_sbc_encoder_bluedroid_init_instance(&encoder_state);
        encoder->configure(&encoder_state, SBC_MODE_STANDARD, blocks, bands,
            SBC_ALLOCATION_METHOD_LOUDNESS, rate, bitpool, SBC_CHANNEL_MODE_STEREO);
        flush(); timestamp = 0;
        break;
    }
    case A2DP_SUBEVENT_STREAM_ESTABLISHED:
        if (a2dp_subevent_stream_established_get_a2dp_cid(p) != cid) break;
        error = a2dp_subevent_stream_established_get_status(p);
        if (error) { state = 5; a2dp_source_disconnect(cid); break; }
        /* Save only after a usable A2DP stream exists. */
        saved = store(false);
        if (!saved) error = ERROR_CODE_MEMORY_CAPACITY_EXCEEDED;
        state = 3;
        a2dp_source_start_stream(cid, seid);
        break;
    case A2DP_SUBEVENT_STREAM_STARTED:
        if (a2dp_subevent_stream_started_get_a2dp_cid(p) != cid) break;
        streaming = true; state = 4; connect_end = 0; flush();
        if (route_after_pair && usb_seen && capture_ready) { route = 1; route_after_pair = false; }
        break;
    case A2DP_SUBEVENT_STREAMING_CAN_SEND_MEDIA_PACKET_NOW:
        if (a2dp_subevent_streaming_can_send_media_packet_now_get_a2dp_cid(p) != cid) break;
        send_pending = false;
        if (!streaming || !route || !encoded_frames) { encoded_bytes = encoded_frames = 0; break; }
        encoded[0] = encoded_frames;
        if (!a2dp_source_stream_send_media_payload_rtp(cid, seid, 0, timestamp,
                encoded, encoded_bytes + 1)) {
            timestamp += encoded_frames * 128u; ++packets; sent_at = now_ms(); media_sent = true;
        } else { ++drops; }
        encoded_bytes = encoded_frames = 0;
        break;
    case A2DP_SUBEVENT_STREAM_SUSPENDED:
        if (a2dp_subevent_stream_suspended_get_a2dp_cid(p) != cid) break;
        streaming = false; state = 3; flush(); break;
    case A2DP_SUBEVENT_STREAM_RELEASED:
        if (a2dp_subevent_stream_released_get_a2dp_cid(p) != cid) break;
        streaming = false; state = target_valid ? 1 : 0; flush(); break;
    case A2DP_SUBEVENT_SIGNALING_CONNECTION_RELEASED:
        if (a2dp_subevent_signaling_connection_released_get_a2dp_cid(p) != cid) break;
        cid = 0; streaming = false; state = target_valid ? 1 : 0;
        route = 0; route_after_pair = reconnect_enabled && target_valid;
        connect_end = 0; reconnect_at = now_ms() + 5000; flush();
        rjm_controller_update_scan_state();
        break;
    default: break;
    }
}
void gw_audio_init(void)
{
    cyw43_arch_lwip_begin();
    gap_security_level_t previous_security = gap_get_security_level();
    gap_set_security_level(LEVEL_2);
    a2dp_source_init();
    gap_set_security_level(previous_security);
    a2dp_source_register_packet_handler(a2dp_event);
    avdtp_stream_endpoint_t *ep = a2dp_source_create_stream_endpoint(AVDTP_AUDIO,
        AVDTP_CODEC_SBC, capabilities, sizeof(capabilities), config, sizeof(config));
    supported = ep != NULL;
    if (ep) {
        seid = avdtp_local_seid(ep);
        a2dp_source_create_sdp_record(sdp_record, sdp_create_service_record_handle(),
            AVDTP_SOURCE_FEATURE_MASK_PLAYER, "Pico Gateway Audio", "Pico Gateway");
        sdp_register_service(sdp_record);
    }
    hci_registration.callback = hci_event;
    hci_add_event_handler(&hci_registration);
    const btstack_tlv_t *tlv;
    void *context;
    uint8_t record[56];
    btstack_tlv_get_instance(&tlv, &context);
    if (tlv && context && tlv->get_tag(context, AUDIO_TAG, record, sizeof(record)) == sizeof(record) &&
        record[0] == 1 && record[1] <= 100 && memchr(record + 8, 0, 40) &&
        pg_u32(record + 52) == hash(record, 52)) {
        volume = record[1]; memcpy(selected.address, record + 2, 6);
        memcpy(selected.name, record + 8, 40); saved = target_valid = true; state = 1;
        reconnect_enabled = route_after_pair = true;
    }
    cyw43_arch_lwip_end();
}
void gw_audio_usb_reset(void)
{
    cyw43_arch_lwip_begin();
    usb_seen = capture_ready = have_sequence = psp_diagnostics = false;
    flush();
    cyw43_arch_lwip_end();
}
uint32_t gw_audio_receive(const uint8_t *p, unsigned length)
{
    if (!pg_audio_packet_valid(p, length)) { ++drops; return 0; }
    usb_seen = true; usb_at = now_ms();
    capture_ready = (pg_u32(p + 12) & 0x80000000u) != 0;
    uint32_t seq = pg_u32(p + 12) & 0x7fffffffu;
    if (have_sequence && seq != ((sequence + 1) & 0x7fffffffu)) ++drops;
    sequence = seq; have_sequence = true;
    unsigned frames = pg_u32(p + 8);
    if (route_after_pair && streaming && capture_ready) { route = 1; route_after_pair = false; flush(); }
    if (!frames) {
        probe_at = now_ms();
        if (length == 32) {
            psp_blocks = pg_u32(p + 16); psp_drops = pg_u32(p + 20);
            psp_peak = pg_u16(p + 24); psp_hooks = pg_u16(p + 26); psp_reason = p[28];
            psp_diagnostics = true;
        }
    }
    uint32_t flags = streaming && route && capture_ready ? PG_AUDIO_ROUTE : 0;
    if (flags && route == 1 && media_sent && now_ms() - sent_at < 300) flags |= PG_AUDIO_MUTE;
    if (!frames || !flags) return flags;
    if (used + frames > PCM_SIZE) { read_at = (read_at + frames) % PCM_SIZE; used -= frames; ++drops; }
    bool signal = false;
    ++input_blocks;
    for (unsigned i = 0; i < frames; ++i) {
        unsigned at = (read_at + used++) % PCM_SIZE;
        for (unsigned ch = 0; ch < 2; ++ch) {
            int sample = (int16_t)pg_u16(p + 16 + i * 4 + ch * 2);
            unsigned peak = sample < 0 ? -sample : sample;
            if (peak > input_peak) input_peak = peak;
            if (sample) signal = true;
            pcm[at][ch] = sample * volume / 100;
        }
    }
    if (signal) ++signal_blocks;
    pcm_at = now_ms();
    return flags;
}
uint16_t gw_audio_command(uint8_t cmd, const uint8_t *p, uint16_t n, uint8_t *out, uint16_t *len)
{
    *len = 0;
    if (!supported) return PG_UNSUPPORTED;
    switch (cmd) {
    case PG_AUDIO_STATUS:
        if (n) return PG_INVALID;
        memset(out, 0, 80);
        out[0] = state; out[1] = route; out[2] = volume; out[3] = scanning;
        out[4] = count; out[5] = target_valid; out[6] = usb_seen; out[7] = error;
        memcpy(out + 8, selected.address, 6); memcpy(out + 14, selected.name, 40);
        out[54] = capture_ready; out[55] = saved;
        out[76] = !scanning ? 0 : inquiry_active ? 1 : 2;
        for (unsigned i = 0; i < count; ++i) if (results[i].name[0]) ++out[77];
        out[78] = scan_error;
        pg_w32(out + 56, packets); pg_w32(out + 60, underruns); pg_w32(out + 64, drops);
        pg_w32(out + 68, PG_AUDIO_RATE);
        pg_w32(out + 72, pcm_at ? now_ms() - pcm_at : UINT32_MAX);
        *len = 80; return PG_OK;
    case PG_AUDIO_DIAGNOSTICS:
        if (n) return PG_INVALID;
        memset(out,0,56);
        pg_w32(out,input_blocks); pg_w32(out + 4,signal_blocks);
        pg_w32(out + 8,psp_blocks); pg_w32(out + 12,psp_drops);
        pg_w32(out + 16,packets); pg_w32(out + 20,drops); pg_w32(out + 24,underruns);
        pg_w32(out + 28,pcm_at ? now_ms() - pcm_at : UINT32_MAX);
        pg_w16(out + 32,psp_peak); pg_w16(out + 34,input_peak); pg_w16(out + 36,psp_hooks);
        out[38] = psp_reason; out[39] = psp_diagnostics;
        pg_w32(out + 40,media_sent ? now_ms() - sent_at : UINT32_MAX);
        pg_w32(out + 44,usb_seen ? now_ms() - probe_at : UINT32_MAX);
        *len = 56; return PG_OK;
    case PG_AUDIO_SCAN:
        if (n) return PG_INVALID;
        if (scanning || state == 2 || gw_bt_scan_requested() || rjm_portal_pairing_slot() >= 0)
            return PG_BUSY;
        if (name_index >= 0) return PG_BUSY;
        count = 0; name_cursor = 0; scan_error = 0;
        memset(results, 0, sizeof(results));
        btstack_host_suppress_scan(true);
        btstack_host_stop_scan();
        /* Dedicated Classic GIAC inquiry: controller discovery alternates with LIAC. */
        scanning = true; inquiry_active = false;
        scan_end = now_ms() + 30000; inquiry_retry = now_ms() + 100;
        return PG_OK;
    case PG_AUDIO_RESULT:
        if (n != 1) return PG_INVALID;
        if (p[0] >= count) return PG_NOT_FOUND;
        memcpy(out, results[p[0]].address, 6); out[6] = results[p[0]].rssi;
        memcpy(out + 7, results[p[0]].name, 40); *len = 47; return PG_OK;
    case PG_AUDIO_PAIR: {
        if (n != 6) return PG_INVALID;
        if (cid || state == 2 || name_index >= 0) return PG_BUSY;
        unsigned i;
        for (i = 0; i < count; ++i) if (!memcmp(p, results[i].address, 6)) break;
        if (i == count) return PG_NOT_FOUND;
        struct RjmPortalSlot slots[2]; rjm_portal_get_slots(slots);
        for (unsigned j = 0; j < 2; ++j)
            if (slots[j].assigned && !memcmp(p, slots[j].address, 6)) return PG_INVALID;
        selected = results[i]; target_valid = true; saved = false; route_after_pair = true; /* persisted only after stream open */
        reconnect_enabled = true;
        gap_drop_link_key_for_bd_addr(selected.address);
        stop_discovery(); error = 0; state = 1; connect(); return error ? PG_FAILED : PG_OK;
    }
    case PG_AUDIO_FORGET:
        if (n) return PG_INVALID;
        if (!store(true)) return PG_FAILED;
        route = 0; route_after_pair = reconnect_enabled = false; stop_discovery();
        if (cid) a2dp_source_disconnect(cid);
        gap_drop_link_key_for_bd_addr(selected.address);
        saved = target_valid = false; state = 0; flush(); return PG_OK;
    case PG_AUDIO_ROUTE_SET:
        if (n != 1 || p[0] > 2) return PG_INVALID;
        if (p[0] && !target_valid) return PG_NOT_FOUND;
        if (p[0] && (!usb_seen || !capture_ready)) return PG_UNSUPPORTED;
        route_after_pair = false; route = p[0]; flush();
        if (route) reconnect_enabled = true;
        else if (!cid) reconnect_enabled = false;
        if (route) {
            connect();
            if (cid && state == 3) a2dp_source_start_stream(cid, seid);
        }
        rjm_controller_update_scan_state(); return PG_OK;
    case PG_AUDIO_VOLUME:
        if (n != 1 || p[0] > 100) return PG_INVALID;
        volume = p[0]; return PG_OK; /* session volume: avoid flash writes on each keypress */
    case PG_AUDIO_CANCEL:
        if (n) return PG_INVALID;
        stop_discovery();
        if (state == 2 || (!cid && reconnect_enabled)) {
            if (cid) a2dp_source_disconnect(cid);
            connect_end = 0; reconnect_enabled = false;
            route = 0; route_after_pair = false; flush();
        }
        rjm_controller_update_scan_state(); return PG_OK;
    default: return PG_UNSUPPORTED;
    }
}
void gw_audio_task(void)
{
    cyw43_arch_lwip_begin();
    uint32_t now = now_ms();
    if (usb_seen && now - usb_at > 500) {
        usb_seen = capture_ready = have_sequence = psp_diagnostics = false; flush();
    }
    if (scanning && (int32_t)(now - scan_end) >= 0) {
        stop_discovery(); rjm_controller_update_scan_state();
    }
    if (scanning && !inquiry_active && name_index < 0) {
        while (name_cursor < count && results[name_cursor].name[0]) ++name_cursor;
        if (name_cursor < count) {
            struct Headphone *device = &results[name_cursor];
            int result = gap_remote_name_request(device->address, device->page_mode,
                device->clock_offset | 0x8000u);
            if (!result) name_index = name_cursor;
            else scan_error = (uint8_t)result;
            ++name_cursor;
        } else if ((int32_t)(now - inquiry_retry) >= 0) {
            gap_inquiry_set_lap(GAP_IAC_GENERAL_INQUIRY);
            int result = gap_inquiry_start(5);
            if (!result) { inquiry_active = true; scan_error = 0; }
            else { scan_error = (uint8_t)result; inquiry_retry = now + 500; }
        }
    }
    if (connect_end && (int32_t)(now - connect_end) >= 0) {
        connect_end = 0; if (cid) a2dp_source_disconnect(cid);
        state = 5; error = ERROR_CODE_CONNECTION_TIMEOUT; reconnect_at = now + 10000;
    }
    if (reconnect_enabled && !cid && (int32_t)(now - reconnect_at) >= 0 && !scanning) connect();
    if (!streaming || !route || !encoder || send_pending) goto done;
    if (!primed) {
        if (used < 1024) goto done;
        primed = true; next_encode = time_us_32();
    }
    uint32_t us = time_us_32();
    if ((int32_t)(us - next_encode) < 0) goto done;
    if (us - next_encode > 30000) { next_encode = us; ++drops; }
    next_encode += 128000000u / PG_AUDIO_RATE;
    encode_fraction += 128000000u % PG_AUDIO_RATE;
    if (encode_fraction >= PG_AUDIO_RATE) { ++next_encode; encode_fraction -= PG_AUDIO_RATE; }
    int16_t frame[256];
    if (used < 128) { memset(frame, 0, sizeof(frame)); ++underruns; }
    else {
        for (unsigned i = 0; i < 128; ++i) {
            frame[i * 2] = pcm[read_at][0]; frame[i * 2 + 1] = pcm[read_at][1];
            read_at = (read_at + 1) % PCM_SIZE;
        }
        used -= 128;
    }
    unsigned bytes = encoder->sbc_buffer_length(&encoder_state);
    unsigned max = a2dp_max_media_payload_size(cid, seid);
    if (max > sizeof(encoded)) max = sizeof(encoded);
    if (bytes + 1 > max) { ++drops; goto done; }
    if (encoded_bytes + bytes + 1 > max) { ++drops; encoded_bytes = encoded_frames = 0; }
    encoder->encode_signed_16(&encoder_state, frame, encoded + 1 + encoded_bytes);
    encoded_bytes += bytes; ++encoded_frames;
    if (encoded_frames >= 4 || encoded_bytes + bytes + 1 > max) {
        send_pending = true;
        a2dp_source_stream_endpoint_request_can_send_now(cid, seid);
    }
done:
    cyw43_arch_lwip_end();
}
