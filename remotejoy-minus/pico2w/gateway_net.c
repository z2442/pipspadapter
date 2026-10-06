#include "gateway_net.h"
#include <string.h>
static const uint8_t mac[6] = {2, 0x50, 0x43, 0, 0, 1};
static uint16_t be16(const uint8_t *p) { return (uint16_t)((uint16_t)p[0] << 8) | p[1]; }
static void w16(uint8_t *p, uint16_t n)
{
    p[0] = n >> 8;
    p[1] = n;
}
uint32_t gn_be32(const uint8_t *p) { return ((uint32_t)be16(p) << 16) | be16(p + 2); }
void gn_w32(uint8_t *p, uint32_t v)
{
    w16(p, v >> 16);
    w16(p + 2, v);
}
static uint32_t sum(const uint8_t *p, size_t n)
{
    uint32_t s = 0;
    while (n >= 2)
    {
        s += be16(p);
        p += 2;
        n -= 2;
    }
    if (n)
        s += (uint16_t)p[0] << 8;
    return s;
}
static uint16_t fold(uint32_t s)
{
    while (s >> 16)
        s = (s & 65535) + (s >> 16);
    return (uint16_t)~s;
}
uint16_t gn_checksum(const uint8_t *p, size_t n) { return fold(sum(p, n)); }
static uint16_t transport_sum(const uint8_t *p, size_t h, size_t n)
{
    return fold(sum(p + 12, 8) + p[9] + (uint32_t)(n - h) + sum(p + h, n - h));
}
static bool ip_valid(const uint8_t *p, size_t n, size_t *h, size_t *total)
{
    if (n < 20 || p[0] >> 4 != 4)
        return false;
    *h = (p[0] & 15) * 4u;
    *total = be16(p + 2);
    return *h >= 20 && *h <= n && *total >= *h && *total <= n && !(be16(p + 6) & 0xbfff) &&
           gn_checksum(p, *h) == 0;
}
static void fix_checksums(uint8_t *p, size_t h, size_t n)
{
    p[10] = p[11] = 0;
    w16(p + 10, gn_checksum(p, h));
    uint8_t *l = p + h;
    if (p[9] == 1)
    {
        l[2] = l[3] = 0;
        w16(l + 2, gn_checksum(l, n - h));
    }
    else
    {
        size_t at = p[9] == 6 ? 16 : 6;
        l[at] = l[at + 1] = 0;
        uint16_t c = transport_sum(p, h, n);
        w16(l + at, c ? c : 65535);
    }
}
void gn_init(struct GnState *s)
{
    memset(s, 0, sizeof(*s));
    s->next_port = 40000;
    s->dns = 0x01010101;
}
void gn_expire(struct GnState *s, uint32_t now)
{
    for (unsigned i = 0; i < GN_FLOWS; i++)
    {
        struct GnFlow *f = &s->flow[i];
        uint32_t limit = f->protocol == 6 ? 300000 : 60000;
        if (f->protocol && ((uint32_t)(now - f->seen) > limit ||
                            (f->closing && (uint32_t)(now - f->closing) > 30000)))
            memset(f, 0, sizeof(*f));
    }
}
static size_t eth_ip(uint8_t *o, const uint8_t *dst, uint32_t src, uint32_t target, uint8_t proto,
                     size_t payload)
{
    memset(o, 0, 14 + 20 + payload);
    memcpy(o, dst, 6);
    memcpy(o + 6, mac, 6);
    o[12] = 8;
    uint8_t *p = o + 14;
    p[0] = 0x45;
    w16(p + 2, 20 + payload);
    p[8] = 64;
    p[9] = proto;
    gn_w32(p + 12, src);
    gn_w32(p + 16, target);
    return 14 + 20 + payload;
}
static size_t dhcp(struct GnState *s, const uint8_t *p, size_t n, uint8_t *o)
{
    if (n < 236 || p[0] != 1 || p[1] != 1 || p[2] != 6)
        return 0;
    unsigned type = 0;
    uint32_t requested = 0, server = 0;
    if (n >= 240 && gn_be32(p + 236) == 0x63825363)
    {
        for (size_t at = 240; at < n;)
        {
            uint8_t c = p[at++];
            if (c == 255)
                break;
            if (!c)
                continue;
            if (at >= n)
                return 0;
            unsigned len = p[at++];
            if (len > n - at)
                return 0;
            if (c == 53 && len == 1)
                type = p[at];
            if (c == 50 && len == 4)
                requested = gn_be32(p + at);
            if (c == 54 && len == 4)
                server = gn_be32(p + at);
            at += len;
        }
    }
    if (type && type != 1 && type != 3 && type != 8)
        return 0;
    if (server && server != GN_GATEWAY)
        return 0;
    if (type == 1)
        memset(s->flow, 0, sizeof(s->flow));
    unsigned reply = type == 1 ? 2 : 5;
    if (type == 3 && ((requested && requested != GN_CLIENT) ||
                      (!requested && gn_be32(p + 12) && gn_be32(p + 12) != GN_CLIENT)))
        reply = 6;
    uint8_t broadcast[6];
    memset(broadcast, 255, 6);
    size_t size = eth_ip(o, broadcast, GN_GATEWAY, 0xffffffff, 17, 8 + 300);
    uint8_t *u = o + 34;
    w16(u, 67);
    w16(u + 2, 68);
    w16(u + 4, 308);
    uint8_t *b = u + 8;
    b[0] = 2;
    b[1] = 1;
    b[2] = 6;
    memcpy(b + 4, p + 4, 4);
    memcpy(b + 10, p + 10, 2);
    if (reply != 6)
    {
        memcpy(b + 12, p + 12, 4);
        if (type != 8)
            gn_w32(b + 16, GN_CLIENT);
        gn_w32(b + 20, GN_GATEWAY);
    }
    memcpy(b + 28, p + 28, 16);
    gn_w32(b + 236, 0x63825363);
    unsigned at = 240;
    if (type)
    {
        b[at++] = 53;
        b[at++] = 1;
        b[at++] = reply;
    }
#define OPT(code, value)                                                                           \
    do                                                                                             \
    {                                                                                              \
        b[at++] = (code);                                                                          \
        b[at++] = 4;                                                                               \
        gn_w32(b + at, (value));                                                                   \
        at += 4;                                                                                   \
    } while (0)
    OPT(54, GN_GATEWAY);
    if (reply != 6)
    {
        OPT(1, 0xffffff00);
        OPT(3, GN_GATEWAY);
        OPT(6, GN_GATEWAY);
        OPT(28, 0x0a4d00ff);
        if (type && type != 8)
        {
            OPT(51, 86400);
            OPT(58, 43200);
            OPT(59, 75600);
        }
    }
#undef OPT
    b[at] = 255;
    fix_checksums(o + 14, 20, size - 14);
    s->dhcp++;
    return size;
}
size_t gn_local(struct GnState *s, const uint8_t *f, size_t n, uint8_t o[1514])
{
    if (n < 14)
        return 0;
    if (!(f[6] & 1))
    {
        memcpy(s->client_mac, f + 6, 6);
        s->have_mac = true;
    }
    if (be16(f + 12) == 0x806)
    {
        if (n < 42 || be16(f + 14) != 1 || be16(f + 16) != 0x800 || f[18] != 6 || f[19] != 4 ||
            be16(f + 20) != 1)
            return 0;
        uint32_t sender = gn_be32(f + 28), target = gn_be32(f + 38);
        if ((!sender && target != GN_GATEWAY) || sender == target)
            return 0;
        memset(o, 0, 60);
        memcpy(o, f + 22, 6);
        memcpy(o + 6, mac, 6);
        w16(o + 12, 0x806);
        memcpy(o + 14, f + 14, 8);
        w16(o + 20, 2);
        memcpy(o + 22, mac, 6);
        gn_w32(o + 28, target);
        memcpy(o + 32, f + 22, 6);
        gn_w32(o + 38, sender);
        s->arp++;
        return 60;
    }
    if (be16(f + 12) != 0x800)
        return 0;
    const uint8_t *p = f + 14;
    size_t h, t;
    if (!ip_valid(p, n - 14, &h, &t))
        return 0;
    const uint8_t *u = p + h;
    size_t len = t - h;
    if (p[9] == 17 && len >= 8 && be16(u) == 68 && be16(u + 2) == 67 && be16(u + 4) >= 8 &&
        be16(u + 4) <= len && (!be16(u + 6) || transport_sum(p, h, be16(u + 4) + h) == 0))
        return dhcp(s, u + 8, be16(u + 4) - 8, o);
    if (p[9] == 1 && gn_be32(p + 16) == GN_GATEWAY && len >= 8 && u[0] == 8 && !u[1] &&
        !gn_checksum(u, len))
    {
        size_t size = eth_ip(o, f + 6, GN_GATEWAY, gn_be32(p + 12), 1, len);
        memcpy(o + 34, u, len);
        o[34] = 0;
        fix_checksums(o + 14, 20, size - 14);
        return size;
    }
    return 0;
}
static bool transport_valid(const uint8_t *p, size_t h, size_t t)
{
    const uint8_t *u = p + h;
    size_t n = t - h;
    if (p[9] == 6)
        return n >= 20 && (u[12] >> 4) * 4u >= 20 && (u[12] >> 4) * 4u <= n &&
               !transport_sum(p, h, t);
    if (p[9] == 17)
        return n >= 8 && be16(u + 4) == n && (!be16(u + 6) || !transport_sum(p, h, t));
    if (p[9] == 1)
        return n >= 8 && !gn_checksum(u, n) && ((u[0] == 8 || u[0] == 0) && !u[1]);
    return false;
}

/* Bound TCP segment size for common WAN MTUs. Invalid option encodings drop. */
static bool clamp_mss(uint8_t *tcp, size_t length)
{
    if (!(tcp[13] & 2))
        return true;
    size_t end = (tcp[12] >> 4) * 4u;
    if (end > length)
        return false;
    for (size_t at = 20; at < end;)
    {
        uint8_t kind = tcp[at];
        if (!kind)
            break;
        if (kind == 1)
        {
            ++at;
            continue;
        }
        if (end - at < 2 || tcp[at + 1] < 2 || tcp[at + 1] > end - at)
            return false;
        if (kind == 2)
        {
            if (tcp[at + 1] != 4)
                return false;
            if (be16(tcp + at + 2) > 1360)
                w16(tcp + at + 2, 1360);
        }
        at += tcp[at + 1];
    }
    return true;
}
static void closing_state(struct GnFlow *f, uint8_t flags, bool inbound, uint32_t now)
{
    if (flags & 1)
        f->fin |= inbound ? 2 : 1;
    if ((flags & 4) || f->fin == 3)
    {
        if (!f->closing)
            f->closing = now ? now : 1;
    }
}
static uint16_t adjusted(uint16_t checksum, uint16_t before, uint16_t after)
{
    return fold((uint16_t)~checksum + (uint32_t)(uint16_t)~before + after);
}
/* ICMP errors quote the translated outgoing packet; restore the quoted tuple. */
static bool error_in(struct GnState *s, uint8_t *p, size_t h, size_t t, uint32_t now)
{
    uint8_t *icmp = p + h;
    size_t length = t - h;
    if (length < 36 || (icmp[0] != 3 && icmp[0] != 11) || gn_checksum(icmp, length))
        return false;
    uint8_t *q = icmp + 8;
    size_t qlen = length - 8, qh = (q[0] & 15) * 4u;
    if (q[0] >> 4 != 4 || qh < 20 || qh + 8 > qlen || gn_checksum(q, qh) ||
        (be16(q + 6) & 0xbfff) || gn_be32(q + 12) != s->wan)
        return false;
    uint8_t *u = q + qh, protocol = q[9];
    if (protocol != 6 && protocol != 17 && protocol != 1)
        return false;
    uint16_t port = be16(u + (protocol == 1 ? 4 : 0));
    uint16_t peer = protocol == 1 ? 0 : be16(u + 2);
    for (unsigned i = 0; i < GN_FLOWS; ++i)
    {
        struct GnFlow *f = &s->flow[i];
        if (f->protocol != protocol || f->external != port || f->peer != peer ||
            f->remote != gn_be32(q + 16))
            continue;
        size_t check_at = protocol == 6 ? 16 : (protocol == 17 ? 6 : 2);
        if (qh + check_at + 2 <= qlen)
        {
            uint16_t old = be16(u + check_at), c = adjusted(old, port, f->internal);
            if (protocol != 1)
            {
                c = adjusted(c, s->wan >> 16, GN_CLIENT >> 16);
                c = adjusted(c, s->wan & 65535, GN_CLIENT & 65535);
                if (f->dns_alias)
                {
                    c = adjusted(c, f->remote >> 16, GN_GATEWAY >> 16);
                    c = adjusted(c, f->remote & 65535, GN_GATEWAY & 65535);
                }
            }
            if (protocol != 17 || old)
                w16(u + check_at, c ? c : 65535);
        }
        gn_w32(q + 12, GN_CLIENT);
        if (f->dns_alias)
            gn_w32(q + 16, GN_GATEWAY);
        w16(u + (protocol == 1 ? 4 : 0), f->internal);
        q[10] = q[11] = 0;
        w16(q + 10, gn_checksum(q, qh));
        gn_w32(p + 16, GN_CLIENT);
        --p[8];
        fix_checksums(p, h, t);
        f->seen = now;
        ++s->translated_in;
        return true;
    }
    return false;
}
bool gn_out(struct GnState *s, uint8_t *p, size_t n, uint32_t now)
{
    size_t h, t;
    if (!s->wan || !ip_valid(p, n, &h, &t) || !transport_valid(p, h, t) ||
        gn_be32(p + 12) != GN_CLIENT || p[8] <= 1)
        goto drop;
    uint32_t target = gn_be32(p + 16);
    uint8_t *u = p + h, proto = p[9];
    if (proto == 6 && !clamp_mss(u, t - h))
        goto drop;
    if (!target || target == 0xffffffff || (target >> 28) == 0xe || target == GN_CLIENT ||
        target == 0x0a4d00ff)
        goto drop;
    bool alias = target == GN_GATEWAY && proto == 17 && be16(u + 2) == 53;
    if (target == GN_GATEWAY && !alias)
        goto drop;
    uint16_t internal = be16(u + (proto == 1 ? 4 : 0)), peer = proto == 1 ? 0 : be16(u + 2);
    if (proto == 1 && u[0] != 8)
        goto drop;
    if (proto != 1 && (!internal || !peer))
        goto drop;
    if (alias)
        target = s->dns;
    gn_expire(s, now);
    struct GnFlow *f = NULL, *empty = NULL;
    unsigned first = proto == 6 ? 0 : (proto == 17 ? GN_TCP : GN_TCP + GN_UDP);
    unsigned end = first + (proto == 6 ? GN_TCP : (proto == 17 ? GN_UDP : GN_ICMP));
    for (unsigned i = first; i < end; i++)
    {
        struct GnFlow *a = &s->flow[i];
        if (!a->protocol && !empty)
            empty = a;
        if (a->protocol == proto && a->internal == internal && a->remote == target &&
            a->peer == peer && a->dns_alias == alias)
        {
            f = a;
            break;
        }
    }
    if (!f)
    {
        if (!empty || (proto == 6 && (!(u[13] & 2) || (u[13] & 16))))
            goto drop;
        f = empty;
        uint16_t port = 0;
        for (unsigned attempt = 0; attempt < GN_FLOWS + 1; attempt++)
        {
            uint16_t candidate = s->next_port++;
            if (s->next_port >= 45000)
                s->next_port = 40000;
            bool used = false;
            for (unsigned i = 0; i < GN_FLOWS; i++)
                if (s->flow[i].protocol && s->flow[i].external == candidate)
                    used = true;
            if (!used)
            {
                port = candidate;
                break;
            }
        }
        if (!port)
            goto drop;
        *f = (struct GnFlow){.protocol = proto,
                             .remote = target,
                             .internal = internal,
                             .external = port,
                             .peer = peer,
                             .dns_alias = alias};
    }
    f->seen = now;
    if (proto == 6)
        closing_state(f, u[13], false, now);
    gn_w32(p + 12, s->wan);
    gn_w32(p + 16, target);
    w16(u + (proto == 1 ? 4 : 0), f->external);
    --p[8];
    fix_checksums(p, h, t);
    s->translated_out++;
    return true;
drop:
    s->drops++;
    return false;
}
bool gn_in(struct GnState *s, uint8_t *p, size_t n, uint32_t now)
{
    size_t h, t;
    if (!ip_valid(p, n, &h, &t) || gn_be32(p + 16) != s->wan || p[8] <= 1)
        return false;
    gn_expire(s, now);
    if (p[9] == 1 && t - h >= 8 && (p[h] == 3 || p[h] == 11))
        return error_in(s, p, h, t, now);
    if (!transport_valid(p, h, t))
        return false;
    uint8_t *u = p + h, proto = p[9];
    if (proto == 1 && u[0] != 0)
        return false;
    uint16_t external = be16(u + (proto == 1 ? 4 : 2)), peer = proto == 1 ? 0 : be16(u);
    gn_expire(s, now);
    for (unsigned i = 0; i < GN_FLOWS; i++)
    {
        struct GnFlow *f = &s->flow[i];
        if (f->protocol != proto || f->external != external || f->remote != gn_be32(p + 12) ||
            f->peer != peer)
            continue;
        if (proto == 6 && !clamp_mss(u, t - h))
            return false;
        f->seen = now;
        if (proto == 6)
            closing_state(f, u[13], true, now);
        gn_w32(p + 16, GN_CLIENT);
        if (f->dns_alias)
            gn_w32(p + 12, GN_GATEWAY);
        w16(u + (proto == 1 ? 4 : 2), f->internal);
        --p[8];
        fix_checksums(p, h, t);
        s->translated_in++;
        return true;
    }
    return false;
}
