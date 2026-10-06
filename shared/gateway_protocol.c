#include "gateway_protocol.h"
#include <string.h>
void pg_encode(uint8_t p[PG_PACKET], uint8_t command, uint16_t id, bool response, uint16_t status,
               const void *payload, uint16_t length)
{
    memset(p, 0, PG_PACKET);
    memcpy(p, "PGW1", 4);
    p[4] = PG_VERSION;
    p[5] = command;
    p[6] = response;
    pg_w16(p + 8, id);
    if (length > PG_PAYLOAD || (length && !payload))
    {
        length = 0;
        status = PG_INVALID;
    }
    pg_w16(p + 10, length);
    pg_w16(p + 12, status);
    if (length)
        memcpy(p + PG_HEADER, payload, length);
}
bool pg_decode(const uint8_t *p, size_t size, bool response)
{
    if (!p || size != PG_PACKET || memcmp(p, "PGW1", 4) || p[4] != PG_VERSION ||
        p[6] != (uint8_t)response || p[7] || p[14] || p[15] || pg_u16(p + 10) > PG_PAYLOAD ||
        (!response && pg_u16(p + 12)))
        return false;
    for (size_t i = PG_HEADER + pg_u16(p + 10); i < PG_PACKET; i++)
        if (p[i])
            return false;
    return true;
}
