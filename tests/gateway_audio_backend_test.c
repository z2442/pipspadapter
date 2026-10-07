/* Run the real Pico audio state machine and SDK SBC encoder, with a mocked radio. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../remotejoy-minus/pico2w/gateway_audio.c"
uint32_t mock_audio_us;
static gap_security_level_t security;
gap_security_level_t gap_get_security_level(void) { return security; }
void gap_set_security_level(gap_security_level_t level) { security = level; }
void gap_request_security_level(hci_con_handle_t handle, gap_security_level_t level) { (void)handle; assert(level == LEVEL_2); }
void hci_dump_log(int level, const char *format, ...) { (void)level; (void)format; }
static unsigned disconnects, sends, scan_updates, writes, inquiries, name_requests;
static uint32_t inquiry_lap;
static bool flash_fail;
static btstack_packet_handler_t a2dp_callback;
static avdtp_stream_endpoint_t endpoint;
static uint8_t saved_record[56];
static int mock_get(void *ctx, uint32_t tag, uint8_t *buffer, uint32_t size)
{
    (void)ctx; (void)tag;
    if (!writes || size < sizeof(saved_record)) return 0;
    memcpy(buffer, saved_record, sizeof(saved_record)); return sizeof(saved_record);
}
static int mock_store(void *ctx, uint32_t tag, const uint8_t *buffer, uint32_t size)
{
    (void)ctx; (void)tag;
    if (flash_fail) return -1;
    assert(size == sizeof(saved_record)); memcpy(saved_record, buffer, size); ++writes; return 0;
}
static void mock_delete(void *ctx, uint32_t tag) { (void)ctx; (void)tag; writes = 0; }
static const btstack_tlv_t mock_tlv = {mock_get, mock_store, mock_delete};
void btstack_tlv_get_instance(const btstack_tlv_t **instance, void **ctx) { *instance = &mock_tlv; *ctx = &writes; }
void a2dp_source_init(void) { }
void a2dp_source_register_packet_handler(btstack_packet_handler_t cb) { a2dp_callback = cb; }
avdtp_stream_endpoint_t *a2dp_source_create_stream_endpoint(avdtp_media_type_t media, avdtp_media_codec_type_t codec,
    const uint8_t *caps, uint16_t caps_len, uint8_t *cfg, uint16_t cfg_len)
{
    (void)media; (void)codec; (void)caps; (void)caps_len; (void)cfg; (void)cfg_len;
    endpoint.sep.seid = 1; return &endpoint;
}
uint8_t avdtp_local_seid(const avdtp_stream_endpoint_t *ep) { return ep->sep.seid; }
void a2dp_source_create_sdp_record(uint8_t *buffer, uint32_t handle, uint16_t features, const char *name, const char *provider)
{ (void)buffer; (void)handle; (void)features; (void)name; (void)provider; }
uint32_t sdp_create_service_record_handle(void) { return 1; }
uint8_t sdp_register_service(const uint8_t *record) { (void)record; return 0; }
void hci_add_event_handler(btstack_packet_callback_registration_t *cb) { (void)cb; }
bool btstack_host_is_powered_on(void) { return true; }
void btstack_host_stop_scan(void) { }
int gap_inquiry_start(uint8_t duration) { assert(duration == 5); ++inquiries; return 0; }
int gap_inquiry_stop(void) { return 0; }
void gap_inquiry_set_lap(uint32_t lap) { inquiry_lap = lap; }
int gap_remote_name_request(const bd_addr_t address, uint8_t page_mode, uint16_t clock)
{ (void)address; (void)page_mode; assert(clock & 0x8000); ++name_requests; return 0; }
void btstack_host_start_timed_scan(uint32_t duration) { assert(duration == 20000); }
void btstack_host_suppress_scan(bool suppress) { (void)suppress; }
bool gw_bt_scan_requested(void) { return false; }
int rjm_portal_pairing_slot(void) { return -1; }
void rjm_portal_get_slots(struct RjmPortalSlot slots[2]) { memset(slots, 0, sizeof(*slots) * 2); }
void rjm_controller_update_scan_state(void) { ++scan_updates; }
void gap_drop_link_key_for_bd_addr(bd_addr_t addr) { (void)addr; }
int gap_pin_code_response(const bd_addr_t addr, const char *pin) { (void)addr; assert(!strcmp(pin, "0000")); return 0; }
uint8_t a2dp_source_establish_stream(bd_addr_t addr, uint16_t *id) { (void)addr; *id = 7; return 0; }
uint8_t a2dp_source_disconnect(uint16_t id) { assert(id); ++disconnects; return 0; }
uint8_t a2dp_source_start_stream(uint16_t id, uint8_t local_seid) { assert(id == 7 && local_seid == 1); return 0; }
int a2dp_max_media_payload_size(uint16_t id, uint8_t local_seid) { (void)id; (void)local_seid; return 672; }
void a2dp_source_stream_endpoint_request_can_send_now(uint16_t id, uint8_t local_seid) { assert(id == 7 && local_seid == 1); }
uint8_t a2dp_source_stream_send_media_payload_rtp(uint16_t id, uint8_t local_seid, uint8_t marker,
    uint32_t stamp, uint8_t *buffer, uint16_t length)
{
    assert(id == 7 && local_seid == 1 && !marker && stamp == sends * 512);
    assert(buffer[0] == 4 && length <= 672 && buffer[1] == 0x9c); /* Real SBC sync word. */
    ++sends; return 0;
}
static uint16_t command(uint8_t cmd, const void *p, unsigned n)
{
    uint8_t out[240]; uint16_t len;
    return gw_audio_command(cmd, p, n, out, &len);
}
static uint32_t wire_sequence;
static uint32_t receive(uint8_t *p,unsigned n)
{
    pg_w32(p + 12,(pg_u32(p + 12) & 0x80000000u) | wire_sequence++);
    return gw_audio_receive(p,n);
}
static void event(uint8_t kind)
{
    uint8_t p[20] = {HCI_EVENT_A2DP_META, 18, kind, 7, 0, 1};
    a2dp_callback(HCI_EVENT_PACKET, 0, p, sizeof(p));
}
int main(void)
{
    gw_audio_init(); assert(supported && seid == 1);
    assert(command(PG_AUDIO_SCAN, NULL, 1) == PG_INVALID);
    assert(command(PG_AUDIO_SCAN, NULL, 0) == PG_OK && scanning);
    assert(command(PG_AUDIO_SCAN, NULL, 0) == PG_BUSY);
    uint8_t missing = 0;
    assert(command(PG_AUDIO_RESULT, &missing, 1) == PG_NOT_FOUND);
    mock_audio_us = 100000; gw_audio_task();
    assert(inquiry_active && inquiries == 1 && inquiry_lap == GAP_IAC_GENERAL_INQUIRY);
    uint8_t inquiry[27] = {GAP_EVENT_INQUIRY_RESULT,25,'F','E','D','C','B','A',1,0,0,0,0,0,1,200};
    /* Unknown/missing CoD and no EIR name: do not hide the buds. */
    hci_event(HCI_EVENT_PACKET,0,inquiry,sizeof(inquiry));
    assert(count == 1 && !results[0].name[0]);
    hci_event(HCI_EVENT_PACKET,0,inquiry,sizeof(inquiry)); assert(count == 1);
    uint8_t completed[3] = {GAP_EVENT_INQUIRY_COMPLETE,1,0};
    hci_event(HCI_EVENT_PACKET,0,completed,sizeof(completed)); gw_audio_task();
    assert(name_index == 0 && name_requests == 1 && rjm_bt_external_name((uint8_t *)"ABCDEF"));
    uint8_t named[30] = {HCI_EVENT_REMOTE_NAME_REQUEST_COMPLETE,28,0,'F','E','D','C','B','A'};
    memcpy(named + 9,"Galaxy Buds Live",16);
    hci_event(HCI_EVENT_PACKET,0,named,sizeof(named));
    assert(name_index < 0 && !strcmp(results[0].name,"Galaxy Buds Live"));
    uint8_t listed[240]; uint16_t listed_size;
    assert(gw_audio_command(PG_AUDIO_RESULT,&missing,1,listed,&listed_size) == PG_OK);
    assert(listed_size == 47 && !memcmp(listed,"ABCDEF",6) && !strcmp((char *)listed + 7,"Galaxy Buds Live"));
    assert(gw_audio_command(PG_AUDIO_STATUS,NULL,0,listed,&listed_size) == PG_OK && listed[4] == 1 && listed[77] == 1);

    assert(command(PG_AUDIO_PAIR, "GHIJKL", 6) == PG_NOT_FOUND);
    assert(command(PG_AUDIO_PAIR, "ABCDEF", 6) == PG_OK && cid == 7 && state == 2 && !saved);
    assert(command(PG_AUDIO_PAIR, "ABCDEF", 6) == PG_BUSY);
    assert(rjm_bt_external_device((uint8_t *)"ABCDEF") && !rjm_bt_external_device((uint8_t *)"XXXXXX"));
    uint8_t codec[] = {HCI_EVENT_A2DP_META, 16, A2DP_SUBEVENT_SIGNALING_MEDIA_CODEC_SBC_CONFIGURATION,
        7,0,1,2,0,0,0x44,0xac,AVDTP_CHANNEL_MODE_STEREO,2,16,8,1,2,35};
    a2dp_callback(HCI_EVENT_PACKET,0,codec,sizeof(codec)); assert(encoder);
    event(A2DP_SUBEVENT_STREAM_ESTABLISHED); assert(saved && writes == 1);
    event(A2DP_SUBEVENT_STREAM_STARTED); assert(streaming && state == 4);
    uint8_t mode = 1;
    assert(command(PG_AUDIO_ROUTE_SET, &mode, 1) == PG_UNSUPPORTED); /* Older plugin stays audible. */
    uint8_t packet[PG_AUDIO_PACKET] = {0};
    pg_w32(packet, PG_AUDIO_MAGIC); pg_w32(packet + 4, PG_AUDIO_COMMAND);
    pg_w32(packet + 12, 0x80000000u);
    assert(receive(packet, 16) == PG_AUDIO_ROUTE && capture_ready && route == 1); /* Pairing selects headphones. */
    assert(command(PG_AUDIO_ROUTE_SET, &mode, 1) == PG_OK);
    assert(receive(packet, 16) == PG_AUDIO_ROUTE); /* Keep speakers until media is sent. */
    mode = 2; assert(command(PG_AUDIO_ROUTE_SET, &mode, 1) == PG_OK);
    assert(receive(packet, 16) == PG_AUDIO_ROUTE);
    pg_w32(packet + 8, PG_AUDIO_FRAMES);
    for (unsigned i = 0; i < PG_AUDIO_FRAMES; ++i) {
        pg_w16(packet + 16 + i * 4, i * 50); pg_w16(packet + 18 + i * 4, -(int)i * 50);
    }
    for (unsigned i = 0; i < 8; ++i) {
        pg_w32(packet + 12, 0x80000000u | i);
        assert(receive(packet, sizeof(packet)) == PG_AUDIO_ROUTE);
    }
    assert(used == 2016 && pcm[1][0] == 37 && pcm[1][1] == -37);
    for (unsigned i = 0; i < 4; ++i) { mock_audio_us += 2903; gw_audio_task(); }
    assert(send_pending && encoded_frames == 4);
    event(A2DP_SUBEVENT_STREAMING_CAN_SEND_MEDIA_PACKET_NOW);
    assert(sends == 1 && packets == 1 && timestamp == 512);
    /* Diagnostics travel during playback without being counted as missing PCM. */
    uint8_t diagnostic[32] = {0};
    pg_w32(diagnostic,PG_AUDIO_MAGIC); pg_w32(diagnostic + 4,PG_AUDIO_COMMAND);
    pg_w32(diagnostic + 12,0x80000000u); pg_w32(diagnostic + 16,8);
    pg_w32(diagnostic + 20,2); pg_w16(diagnostic + 24,12000); pg_w16(diagnostic + 26,0x01ef);
    uint32_t before_diagnostic = drops;
    assert(receive(diagnostic,sizeof(diagnostic)) == PG_AUDIO_ROUTE && drops == before_diagnostic);
    assert(gw_audio_command(PG_AUDIO_DIAGNOSTICS,NULL,0,listed,&listed_size) == PG_OK && listed_size == 56);
    assert(pg_u32(listed) == 8 && pg_u32(listed + 4) == 8 && pg_u32(listed + 8) == 8);
    assert(pg_u16(listed + 32) == 12000 && pg_u16(listed + 36) == 0x01ef && listed[39]);
    unsigned retained = used; uint32_t rejected = drops;
    assert(!receive(packet, 1000) && used == retained && drops == rejected + 1);
    for (unsigned i = 8; i < 100; ++i) { pg_w32(packet + 12, 0x80000000u | i); receive(packet, sizeof(packet)); }
    assert(used <= PCM_SIZE && drops > 1);
    mode = 101; assert(command(PG_AUDIO_VOLUME, &mode, 1) == PG_INVALID);
    mode = 0; assert(command(PG_AUDIO_ROUTE_SET, &mode, 1) == PG_OK && used == 0);
    assert(!receive(packet, sizeof(packet)) && used == 0);
    mode = 1; assert(command(PG_AUDIO_ROUTE_SET, &mode, 1) == PG_OK);
    event(A2DP_SUBEVENT_SIGNALING_CONNECTION_RELEASED);
    assert(!cid && !streaming && !receive(packet, 16)); /* Local playback on link loss. */
    mock_audio_us += 6000000; gw_audio_task(); assert(cid == 7 && state == 2);
    assert(command(PG_AUDIO_CANCEL, NULL, 0) == PG_OK && !route && disconnects == 1);
    event(A2DP_SUBEVENT_SIGNALING_CONNECTION_RELEASED);
    mock_audio_us += 20000000; gw_audio_task();
    assert(!cid && !reconnect_enabled && !route_after_pair); /* Cancel stops retries. */
    gw_audio_usb_reset(); assert(!usb_seen && !capture_ready && !used);
    /* Reboot with a valid saved record: no companion command is needed. */
    gw_audio_init(); assert(saved && reconnect_enabled && route_after_pair);
    gw_audio_task(); assert(cid == 7 && state == 2);
    event(A2DP_SUBEVENT_STREAM_STARTED);
    assert(streaming && !route && route_after_pair && !capture_ready);
    pg_w32(packet + 8,0);
    assert(receive(packet,16) == PG_AUDIO_ROUTE && route == 1 && !route_after_pair);
    mode = 0; assert(command(PG_AUDIO_ROUTE_SET,&mode,1) == PG_OK);
    assert(!receive(packet,16)); /* Heartbeats respect an explicit speaker choice. */
    event(A2DP_SUBEVENT_STREAM_SUSPENDED); event(A2DP_SUBEVENT_STREAM_STARTED);
    assert(!route && !receive(packet,16));
    mode = 2; assert(command(PG_AUDIO_ROUTE_SET,&mode,1) == PG_OK);
    gw_audio_usb_reset();
    assert(route == 2 && receive(packet,16) == PG_AUDIO_ROUTE); /* App/USB transition preserves mirror. */
    event(A2DP_SUBEVENT_SIGNALING_CONNECTION_RELEASED);
    assert(!route && route_after_pair && !receive(packet,16));
    mock_audio_us += 6000000; gw_audio_task(); assert(cid == 7);
    event(A2DP_SUBEVENT_STREAM_STARTED);
    assert(!route && route_after_pair); /* Expired USB capture must be renewed first. */
    assert(receive(packet,16) == PG_AUDIO_ROUTE && route == 1);
    assert(command(PG_AUDIO_FORGET, NULL, 0) == PG_OK && !target_valid && !saved && !writes);
    assert(!route_after_pair && !reconnect_enabled);
    puts("A2DP commands, routing, real SBC encoding, overflow and reconnect tests passed");
}
