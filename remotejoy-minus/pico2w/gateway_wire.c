#include "gateway_wire.h"
#include <string.h>

static bool finish_interface(struct GwInterface *candidate, struct GwInterface *dest,
                             uint8_t advertised, bool remotejoy)
{
    if (!dest) return true;
    unsigned in = 0, out = 0;
    for (unsigned i = 0; i < candidate->count; ++i) {
        if (candidate->endpoints[i][2] & 0x80) ++in; else ++out;
    }
    if (dest->found || candidate->count != advertised || in != 1 ||
        out != (remotejoy ? 2u : 1u)) return false;
    *dest = *candidate;
    dest->found = true;
    return true;
}

bool gw_parse_config(const uint8_t *data, size_t length, struct GwUsbLayout *layout)
{
    struct GwUsbLayout parsed = {0};
    struct GwInterface candidate = {0}, *dest = NULL;
    uint8_t advertised = 0;
    bool remotejoy = false;
    uint32_t endpoints = 0;
    if (!data || !layout || length < 9 || data[0] != 9 || data[1] != 2 ||
        ((size_t)data[2] | ((size_t)data[3] << 8)) != length) return false;
    for (size_t at = 9; at < length;) {
        if (length - at < 2) return false;
        const uint8_t *p = data + at;
        if (p[0] < 2 || p[0] > length - at) return false;
        if (p[1] == 4) {
            if (p[0] < 9 || !finish_interface(&candidate, dest, advertised, remotejoy)) return false;
            memset(&candidate, 0, sizeof(candidate));
            candidate.number = p[2]; advertised = p[4]; dest = NULL;
            remotejoy = p[5] == 0xff && p[6] == 1 && p[7] == 0xff;
            if (p[3] == 0) {
                if (remotejoy) dest = &parsed.remotejoy;
                else if (p[5] == 0xfd && p[6] == 0 && p[7] == 0) dest = &parsed.usbnet;
                else if (p[5] == 0xff && p[6] == 0x50 && p[7] == 1) dest = &parsed.config;
            }
        } else if (p[1] == 5 && dest) {
            if (p[0] < 7 || (p[3] & 3) != 2 || candidate.count >= 3 ||
                (p[2] & 0x70) || !(p[2] & 15) || (p[2] & 15) >= GW_HOST_ENDPOINT_LIMIT ||
                p[5] != 0 || p[4] != 64) return false;
            unsigned bit = (p[2] & 15) + ((p[2] & 0x80) ? 16 : 0);
            if (endpoints & (1u << bit)) return false;
            endpoints |= 1u << bit;
            memcpy(candidate.endpoints[candidate.count++], p, 7);
        }
        at += p[0];
    }
    if (!finish_interface(&candidate, dest, advertised, remotejoy)) return false;
    *layout = parsed;
    return true;
}

void gw_stream_feed(struct GwFrameStream *s, const uint8_t *data, size_t length,
                    bool batch_end, gw_frame_cb callback, void *context)
{
    for (size_t at = 0; at < length && !s->ended;) {
        if (s->header_used < 2) {
            s->header[s->header_used++] = data[at++];
            if (s->header_used < 2) continue;
            s->expected = (uint16_t)s->header[0] | ((uint16_t)s->header[1] << 8);
            if (!s->expected) { s->ended = true; break; }
            if (s->expected < 14 || s->expected > GW_FRAME_MAX) {
                ++s->malformed; s->ended = true; break;
            }
        }
        size_t copy = s->expected - s->used;
        if (copy > length - at) copy = length - at;
        memcpy(s->frame + s->used, data + at, copy);
        s->used += (uint16_t)copy; at += copy;
        if (s->used == s->expected) {
            ++s->frames; s->bytes += s->used;
            if (callback) callback(s->frame, s->used, context);
            s->used = s->expected = s->header_used = 0;
        }
    }
    if (batch_end) {
        if (!s->ended && (s->used || s->header_used)) ++s->malformed;
        s->used = s->expected = s->header_used = 0;
        s->ended = false;
    }
}
