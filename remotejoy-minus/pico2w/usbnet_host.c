#include "usbnet_host.h"
#include "gateway_network.h"
#include <stdio.h>
#include <string.h>
#include "pico/stdlib.h"
#include "tusb.h"
_Static_assert(CFG_TUH_ENDPOINT_MAX >= GW_HOST_ENDPOINT_LIMIT, "Host endpoint table too small");

/* A PSP batch can exceed this read size. Parser state survives full reads. */
static uint8_t rx[2048] TU_ATTR_ALIGNED(4);
static struct GwFrameStream stream;
static uint8_t device, ep_in, ep_out;
static uint8_t tx[1518] TU_ATTR_ALIGNED(4);
static bool tx_busy, tx_ready;
static uint16_t tx_length;
static uint32_t tx_frames;
static uint16_t packet_size;
static bool busy, mounted, first_frame, first_arp;
static uint32_t errors, retry_at;

static void frame_received(const uint8_t *p, uint16_t length, void *context)
{
    (void)context;
    if (!first_frame) { printf("USBNet RX %u bytes\n", length); first_frame = true; }
    if (!first_arp && length >= 42 && p[12] == 8 && p[13] == 6 &&
        p[14] == 0 && p[15] == 1 && p[16] == 8 && p[17] == 0 &&
        p[18] == 6 && p[19] == 4 && p[20] == 0 && p[21] == 1) {
        printf("ARP who-has %u.%u.%u.%u\n", p[38], p[39], p[40], p[41]);
        first_arp = true;
    }
    gw_network_input(p, length);
}

static void received(tuh_xfer_t *xfer)
{
    if (xfer->daddr != device || !mounted) return;
    busy = false;
    if (xfer->result != XFER_RESULT_SUCCESS || xfer->actual_len > sizeof(rx)) {
        ++errors;
        /* Never join a new batch onto a partially failed old one. */
        gw_stream_feed(&stream, NULL, 0, true, NULL, NULL);
        stream.ended = true; /* discard until the next known batch boundary */
        if (xfer->result == XFER_RESULT_STALLED) {
            mounted = false;
            printf("USBNet endpoint stalled; reconnect PSP\n");
        }
        retry_at = to_ms_since_boot(get_absolute_time()) + 100;
        return;
    }
    gw_stream_feed(&stream, rx, xfer->actual_len,
                   xfer->actual_len < sizeof(rx), frame_received, NULL);
}

void gw_usbnet_reset(void)
{
    mounted = false;
    if (busy) tuh_edpt_abort_xfer(device, ep_in);
    if (tx_busy) tuh_edpt_abort_xfer(device, ep_out);
    device = ep_in = ep_out = 0; busy = tx_busy = tx_ready = false;
    tx_frames = 0; gw_network_reset();
    first_frame = first_arp = false; errors = retry_at = 0;
    memset(&stream, 0, sizeof(stream));
}

bool gw_usbnet_mount(uint8_t daddr, const struct GwInterface *interface)
{
    if (!interface->found) return false;
    for (unsigned i = 0; i < interface->count; ++i) {
        tusb_desc_endpoint_t endpoint;
        memset(&endpoint, 0, sizeof(endpoint));
        memcpy(&endpoint, interface->endpoints[i], 7);
        if (!tuh_edpt_open(daddr, &endpoint)) {
            printf("USBNet endpoint %02x open failed\n", endpoint.bEndpointAddress);
            return false;
        }
        if (endpoint.bEndpointAddress & 0x80) {
            ep_in = endpoint.bEndpointAddress;
            packet_size = (uint16_t)interface->endpoints[i][4] |
                          ((uint16_t)interface->endpoints[i][5] << 8);
        } else ep_out = endpoint.bEndpointAddress;
    }
    device = daddr; mounted = ep_in && packet_size == 64;
    printf("USBNet interface %u %s\n", interface->number, mounted ? "ready" : "failed");
    return mounted;
}

static void transmitted(tuh_xfer_t *xfer)
{
    tx_busy = false;
    if (xfer->result == XFER_RESULT_SUCCESS && xfer->actual_len == tx_length) ++tx_frames;
    else ++errors;
    tx_ready = false; /* a failed batch is dropped, never replayed ambiguously */
}

void gw_usbnet_task(void)
{
    uint32_t now = to_ms_since_boot(get_absolute_time());
    if (!mounted || (int32_t)(now - retry_at) < 0) return;
    if (!busy) {
        tuh_xfer_t xfer = {.daddr = device, .ep_addr = ep_in, .buffer = rx,
                           .buflen = sizeof(rx), .complete_cb = received};
        if (tuh_edpt_xfer(&xfer)) busy = true;
        else { ++errors; retry_at = now + 100; }
    }
    if (!tx_busy) {
        uint16_t n;
        if (!tx_ready && gw_network_pop(tx + 2, &n)) {
            tx[0] = n; tx[1] = n >> 8; tx_length = n + 2;
            if (!(tx_length % 64)) { tx[tx_length++] = 0; tx[tx_length++] = 0; }
            tx_ready = true;
        }
        if (tx_ready) {
            tuh_xfer_t xfer = {.daddr=device,.ep_addr=ep_out,.buffer=tx,
                .buflen=tx_length,.complete_cb=transmitted};
            if (tuh_edpt_xfer(&xfer)) tx_busy=true;
            else {++errors; retry_at=now+10;}
        }
    }
}

struct GwUsbnetStats gw_usbnet_stats(void)
{
    return (struct GwUsbnetStats){stream.frames, stream.bytes, stream.malformed, errors, tx_frames, mounted};
}
