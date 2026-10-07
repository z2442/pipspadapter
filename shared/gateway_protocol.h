#ifndef PICO_GATEWAY_PROTOCOL_H
#define PICO_GATEWAY_PROTOCOL_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#define PG_PACKET 256
#define PG_HEADER 16
#define PG_PAYLOAD (PG_PACKET - PG_HEADER)
#define PG_VERSION 1
#define PG_WIFI_MAX 16
#define PG_BT_MAX 16
#define PG_AUDIO_MAX 32
enum PgCommand
{
    PG_VERSION_GET = 1,
    PG_STATUS = 2,
    PG_STATS = 3,
    PG_PLUGIN_STATUS = 4,
    PG_WIFI_SCAN = 0x10,
    PG_WIFI_RESULT = 0x11,
    PG_WIFI_CONNECT = 0x12,
    PG_WIFI_DISCONNECT = 0x13,
    PG_WIFI_FORGET = 0x14,
    PG_BT_SCAN = 0x20,
    PG_BT_RESULT = 0x21,
    PG_BT_PAIR = 0x22,
    PG_BT_FORGET = 0x23,
    PG_BT_ASSIGN = 0x24,
    PG_BT_CANCEL = 0x25,
    PG_AUDIO_STATUS = 0x40,
    PG_AUDIO_SCAN = 0x41,
    PG_AUDIO_RESULT = 0x42,
    PG_AUDIO_PAIR = 0x43,
    PG_AUDIO_FORGET = 0x44,
    PG_AUDIO_ROUTE_SET = 0x45,
    PG_AUDIO_VOLUME = 0x46,
    PG_AUDIO_CANCEL = 0x47,
    PG_AUDIO_DIAGNOSTICS = 0x48,
    PG_SAVE = 0x30,
    PG_REBOOT = 0x31
};
enum PgResult
{
    PG_OK = 0,
    PG_INVALID = 1,
    PG_BUSY = 2,
    PG_NOT_FOUND = 3,
    PG_FAILED = 4,
    PG_UNSUPPORTED = 5,
    PG_OFFLINE = 6
};
static inline uint16_t pg_u16(const uint8_t *p) { return (uint16_t)p[0] | ((uint16_t)p[1] << 8); }
static inline uint32_t pg_u32(const uint8_t *p)
{
    return (uint32_t)pg_u16(p) | ((uint32_t)pg_u16(p + 2) << 16);
}
static inline void pg_w16(uint8_t *p, uint16_t n)
{
    p[0] = n;
    p[1] = n >> 8;
}
static inline void pg_w32(uint8_t *p, uint32_t n)
{
    pg_w16(p, n);
    pg_w16(p + 2, n >> 16);
}
void pg_encode(uint8_t packet[PG_PACKET], uint8_t command, uint16_t id, bool response,
               uint16_t status, const void *payload, uint16_t length);
bool pg_decode(const uint8_t *packet, size_t size, bool response);
#endif
