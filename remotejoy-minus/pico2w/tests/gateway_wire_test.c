#include "gateway_wire.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static unsigned delivered;
static uint8_t expected[GW_FRAME_MAX];
static unsigned expected_length;
static void frame(const uint8_t *p, uint16_t n, void *context)
{
    (void)context;
    assert(n == expected_length);
    assert(!memcmp(p, expected, n));
    ++delivered;
}

int main(void)
{
    /* Deliberately remapped interfaces and endpoints: never assume 0/1 or 81/84. */
    uint8_t descriptor[] = {
        9,2,62,0,2,1,0,0xc0,0,
        9,4,3,0,3,0xff,1,0xff,1,
        7,5,0x82,2,64,0,0, 7,5,4,2,64,0,0, 7,5,5,2,64,0,0,
        9,4,7,0,2,0xfd,0,0,0,
        7,5,0x86,2,64,0,0, 7,5,7,2,64,0,0
    };
    struct GwUsbLayout layout;
    assert(sizeof(descriptor) == 62);
    assert(gw_parse_config(descriptor, sizeof(descriptor), &layout));
    assert(layout.remotejoy.found && layout.remotejoy.number == 3);
    assert(layout.usbnet.found && layout.usbnet.number == 7);
    assert(layout.usbnet.endpoints[0][2] == 0x86);
    uint8_t composite[85];
    memcpy(composite, descriptor, sizeof(descriptor));
    composite[2] = sizeof(composite); composite[4] = 3;
    const uint8_t config[] = {9,4,9,0,2,0xff,0x50,1,0,
                             7,5,0x81,2,64,0,0, 7,5,3,2,64,0,0};
    memcpy(composite + sizeof(descriptor), config, sizeof(config));
    assert(gw_parse_config(composite, sizeof(composite), &layout));
    assert(layout.remotejoy.found && layout.usbnet.found && layout.config.found);
    assert(layout.config.number == 9 && layout.config.count == 2);
    composite[80] = 4; /* configuration OUT collides with RemoteJoy OUT */
    assert(!gw_parse_config(composite, sizeof(composite), &layout));
    for (size_t n = 0; n < sizeof(descriptor); ++n)
        assert(!gw_parse_config(descriptor, n, &layout));
    uint8_t saved = descriptor[50];
    descriptor[50] = 0x82; /* duplicate IN endpoint across functions */
    assert(!gw_parse_config(descriptor, sizeof(descriptor), &layout));
    descriptor[50] = saved;
    descriptor[50] = 0x88; /* would index beyond TinyUSB's endpoint table */
    assert(!gw_parse_config(descriptor, sizeof(descriptor), &layout));
    descriptor[50] = saved;
    descriptor[42] = 1; /* alternate USBNet setting is ignored */
    assert(gw_parse_config(descriptor, sizeof(descriptor), &layout) && !layout.usbnet.found);
    descriptor[42] = 0;
    for (size_t at = 9; at < sizeof(descriptor);) {
        unsigned length = descriptor[at];
        descriptor[at] = 0;
        assert(!gw_parse_config(descriptor, sizeof(descriptor), &layout));
        descriptor[at] = length;
        at += length;
    }

    uint8_t wire[GW_FRAME_MAX + 4];
    for (unsigned i = 0; i < GW_FRAME_MAX; ++i) expected[i] = (uint8_t)i;
    /* Every split position, including between the two LE length bytes. */
    for (unsigned size = 14; size <= GW_FRAME_MAX; size += 100) {
        expected_length = size;
        wire[0] = size; wire[1] = size >> 8;
        memcpy(wire + 2, expected, size); wire[size + 2] = wire[size + 3] = 0;
        for (unsigned split = 0; split <= size + 4; ++split) {
            struct GwFrameStream s = {0}; delivered = 0;
            gw_stream_feed(&s, wire, split, false, frame, NULL);
            gw_stream_feed(&s, wire + split, size + 4 - split, true, frame, NULL);
            assert(delivered == 1 && s.frames == 1 && s.bytes == size && !s.malformed);
        }
    }
    expected_length = GW_FRAME_MAX;
    wire[0] = GW_FRAME_MAX & 255; wire[1] = GW_FRAME_MAX >> 8;
    memcpy(wire + 2, expected, GW_FRAME_MAX);
    struct GwFrameStream s = {0}; delivered = 0;
    for (unsigned at = 0; at < GW_FRAME_MAX + 2;) {
        unsigned n = GW_FRAME_MAX + 2 - at;
        if (n > 512) n = 512;
        gw_stream_feed(&s, wire + at, n, n < 512, frame, NULL); at += n;
    }
    assert(delivered == 1 && !s.malformed);
    /* Oversize, truncated header/body, and recovery at the next short packet. */
    const uint8_t invalid[] = {255,255,1,2,3};
    gw_stream_feed(&s, invalid, sizeof(invalid), true, frame, NULL);
    assert(s.malformed == 1);
    gw_stream_feed(&s, wire, 1, true, frame, NULL);
    gw_stream_feed(&s, wire, 100, true, frame, NULL);
    assert(s.malformed == 3);
    gw_stream_feed(&s, wire, GW_FRAME_MAX + 2, true, frame, NULL);
    assert(delivered == 2);
    /* A large desktop-style batch across many bounded reads. */
    uint8_t batch[16384]; expected_length = 60;
    for (unsigned i = 0; i < 200; ++i) {
        batch[i * 62] = 60; batch[i * 62 + 1] = 0;
        memcpy(batch + i * 62 + 2, expected, 60);
    }
    memset(&s, 0, sizeof(s)); delivered = 0;
    for (unsigned at = 0; at < 12400;) {
        unsigned n = 12400 - at; if (n > 512) n = 512;
        gw_stream_feed(&s, batch + at, n, n < 512, frame, NULL); at += n;
    }
    assert(delivered == 200 && !s.malformed);
    puts("gateway descriptor and stream tests passed");
}
