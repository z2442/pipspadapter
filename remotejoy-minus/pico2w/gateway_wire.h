#ifndef GATEWAY_WIRE_H
#define GATEWAY_WIRE_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#define GW_FRAME_MAX 1514
#define GW_HOST_ENDPOINT_LIMIT 8
struct GwInterface {
    bool found;
    uint8_t number, count;
    uint8_t endpoints[3][7];
};
struct GwUsbLayout { struct GwInterface remotejoy, usbnet, config; };
bool gw_parse_config(const uint8_t *data, size_t length, struct GwUsbLayout *layout);
typedef void (*gw_frame_cb)(const uint8_t *frame, uint16_t length, void *context);
struct GwFrameStream {
    uint8_t frame[GW_FRAME_MAX], header[2], header_used;
    uint16_t expected, used;
    bool ended;
    uint32_t frames, bytes, malformed;
};
void gw_stream_feed(struct GwFrameStream *s, const uint8_t *data, size_t length,
                    bool batch_end, gw_frame_cb callback, void *context);
#endif
