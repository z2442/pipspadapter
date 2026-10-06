#include "gateway_net.h"
#include "gateway_protocol.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static uint16_t r16(const uint8_t *p) { return (uint16_t)((p[0] << 8) | p[1]); }
static void w16(uint8_t *p, unsigned n)
{
    p[0] = n >> 8;
    p[1] = n;
}
/* Independent reference checksum, including odd-length transport payloads. */
static uint32_t add(const uint8_t *p, size_t n)
{
    uint32_t s = 0;
    for (size_t i = 0; i < n; i++)
        s += (uint32_t)p[i] << (i % 2 ? 0 : 8);
    return s;
}
static uint16_t finish(uint32_t s)
{
    while (s > 65535)
        s = (s & 65535) + (s >> 16);
    return (uint16_t)~s;
}
static uint16_t layer(const uint8_t *p, size_t n)
{
    return finish(add(p + 12, 8) + p[9] + (uint32_t)(n - 20) + add(p + 20, n - 20));
}
static void checksums(uint8_t *p, size_t n)
{
    p[10] = p[11] = 0;
    w16(p + 10, finish(add(p, 20)));
    uint8_t *u = p + 20;
    unsigned at = p[9] == 6 ? 16 : p[9] == 17 ? 6 : 2;
    u[at] = u[at + 1] = 0;
    uint16_t check = p[9] == 1 ? finish(add(u, n - 20)) : layer(p, n);
    w16(u + at, check ? check : 65535);
}
static size_t packet(uint8_t *p, unsigned proto, uint32_t src, uint32_t dst, unsigned sport,
                     unsigned dport, unsigned payload)
{
    size_t n = 20 + (proto == 6 ? 24 : 8) + payload;
    memset(p, 0, n);
    p[0] = 0x45;
    p[8] = 64;
    p[9] = proto;
    w16(p + 2, n);
    gn_w32(p + 12, src);
    gn_w32(p + 16, dst);
    uint8_t *u = p + 20;
    if (proto == 6)
    {
        w16(u, sport);
        w16(u + 2, dport);
        u[12] = 0x60;
        u[13] = 2;
        w16(u + 14, 8192);
        u[20] = 2;
        u[21] = 4;
        w16(u + 22, 1460);
    }
    if (proto == 17)
    {
        w16(u, sport);
        w16(u + 2, dport);
        w16(u + 4, n - 20);
    }
    if (proto == 1)
    {
        u[0] = 8;
        w16(u + 4, sport);
        w16(u + 6, 1);
    }
    for (size_t i = 20 + (proto == 6 ? 24 : 8); i < n; i++)
        p[i] = (uint8_t)i;
    checksums(p, n);
    return n;
}
static void verify(const uint8_t *p, size_t n)
{
    assert(!finish(add(p, 20)));
    assert(n == r16(p + 2));
    if (p[9] == 1)
        assert(!finish(add(p + 20, n - 20)));
    else
        assert(!layer(p, n));
}
int main(void)
{
    struct GnState s;
    gn_init(&s);
    s.wan = 0xc0a80164;
    s.dns = 0x08080808;
    uint8_t p[1514], reply[1514], frame[1514];
    for (unsigned proto_index = 0; proto_index < 3; proto_index++)
    {
        unsigned proto = proto_index == 0 ? 6 : proto_index == 1 ? 17 : 1;
        for (unsigned payload = 0; payload < 31; payload++)
        {
            size_t n = packet(p, proto, GN_CLIENT, 0x01020304, 1234, 80, payload);
            assert(gn_out(&s, p, n, 100));
            assert(gn_be32(p + 12) == s.wan && p[8] == 63);
            verify(p, n);
            unsigned mapped = r16(p + 20 + (proto == 1 ? 4 : 0));
            assert(mapped >= 40000 && mapped < 45000);
            if (proto == 6)
                assert(r16(p + 42) == 1360);
            memcpy(reply, p, n);
            gn_w32(reply + 12, 0x01020304);
            gn_w32(reply + 16, s.wan);
            reply[8] = 64;
            if (proto == 1)
                reply[20] = 0;
            else
            {
                w16(reply + 20, 80);
                w16(reply + 22, mapped);
                if (proto == 6)
                    reply[33] = 18;
            }
            checksums(reply, n);
            assert(gn_in(&s, reply, n, 110));
            assert(gn_be32(reply + 16) == GN_CLIENT);
            assert(r16(reply + 20 + (proto == 1 ? 4 : 2)) == 1234);
            verify(reply, n);
        }
    }
    /* DNS alias replies present the Pico gateway as source even though a router resolved them. */
    size_t n = packet(p, 17, GN_CLIENT, GN_GATEWAY, 2200, 53, 13);
    assert(gn_out(&s, p, n, 200));
    assert(gn_be32(p + 16) == s.dns);
    unsigned mapped = r16(p + 20);
    size_t m = packet(reply, 17, s.dns, s.wan, 53, mapped, 13);
    assert(gn_in(&s, reply, m, 210));
    assert(gn_be32(reply + 12) == GN_GATEWAY && r16(reply + 22) == 2200);
    verify(reply, m);
    /* Restore a quoted UDP tuple in an ICMP port-unreachable reply (including UDP checksum). */
    memcpy(frame, p, n);
    memset(reply, 0, 20 + 8 + n);
    reply[0] = 0x45;
    reply[8] = 64;
    reply[9] = 1;
    w16(reply + 2, 28 + n);
    gn_w32(reply + 12, 0xc0a80101);
    gn_w32(reply + 16, s.wan);
    reply[20] = 3;
    reply[21] = 3;
    memcpy(reply + 28, frame, n);
    checksums(reply, n + 28);
    assert(gn_in(&s, reply, n + 28, 220));
    verify(reply, n + 28);
    assert(gn_be32(reply + 40) == GN_CLIENT && gn_be32(reply + 44) == GN_GATEWAY &&
           r16(reply + 48) == 2200);
    verify(reply + 28, n);
    /* A mismatched peer must not reach the client; corrupt checksums and fragments drop. */
    n = packet(p, 17, GN_CLIENT, 0x01020304, 3000, 80, 3);
    assert(gn_out(&s, p, n, 300));
    mapped = r16(p + 20);
    m = packet(reply, 17, 0x05060708, s.wan, 80, mapped, 3);
    assert(!gn_in(&s, reply, m, 310));
    n = packet(p, 17, GN_CLIENT, 0x01020304, 3000, 80, 3);
    p[n - 1] ^= 1;
    assert(!gn_out(&s, p, n, 320));
    n = packet(p, 17, GN_CLIENT, 0x01020304, 3000, 80, 3);
    p[6] = 0x20;
    checksums(p, n);
    assert(!gn_out(&s, p, n, 320));
    n = packet(p, 6, GN_CLIENT, 0x01020304, 3001, 80, 0);
    p[33] = 16;
    checksums(p, n);
    assert(!gn_out(&s, p, n, 320));
    /* Bounded session pools refuse overload and recover after expiration. */
    gn_init(&s);
    s.wan = 0xc0a80164;
    for (unsigned i = 0; i < GN_TCP; i++)
    {
        n = packet(p, 6, GN_CLIENT, 0x01020304, 1000 + i, 80, 0);
        assert(gn_out(&s, p, n, 100));
    }
    n = packet(p, 6, GN_CLIENT, 0x01020304, 2000, 80, 0);
    assert(!gn_out(&s, p, n, 100));
    gn_expire(&s, 300101);
    n = packet(p, 6, GN_CLIENT, 0x01020304, 2000, 80, 0);
    assert(gn_out(&s, p, n, 300102));
    /* FIN on only one side must not prematurely expire a half-closed connection. */
    n = packet(p, 6, GN_CLIENT, 0x01020304, 2000, 80, 0);
    p[33] = 17;
    checksums(p, n);
    assert(gn_out(&s, p, n, 300103));
    gn_expire(&s, 340000);
    assert(s.flow[0].protocol == 6 && !s.flow[0].closing);
    /* Expiry remains correct across millisecond counter wrap. */
    s.flow[0].seen = 0xfffffff0;
    s.flow[0].protocol = 17;
    gn_expire(&s, 100);
    assert(s.flow[0].protocol == 17);
    gn_expire(&s, 70000);
    assert(!s.flow[0].protocol);
    /* Proxy ARP and address probes. */
    memset(frame, 0, 60);
    const uint8_t client[6] = {2, 1, 2, 3, 4, 5};
    memcpy(frame + 6, client, 6);
    w16(frame + 12, 0x806);
    w16(frame + 14, 1);
    w16(frame + 16, 0x800);
    frame[18] = 6;
    frame[19] = 4;
    w16(frame + 20, 1);
    memcpy(frame + 22, client, 6);
    gn_w32(frame + 28, GN_CLIENT);
    gn_w32(frame + 38, GN_GATEWAY);
    assert(gn_local(&s, frame, 60, reply) == 60);
    assert(r16(reply + 20) == 2 && !memcmp(reply, client, 6) && gn_be32(reply + 28) == GN_GATEWAY);
    gn_w32(frame + 28, 0);
    gn_w32(frame + 38, GN_CLIENT);
    assert(!gn_local(&s, frame, 60, reply));
    /* DHCP DISCOVER, REQUEST/ACK, wrong requested IP/NAK. */
    for (unsigned kind = 1; kind <= 3; kind++)
    {
        memset(frame, 0, sizeof(frame));
        memcpy(frame + 6, client, 6);
        w16(frame + 12, 0x800);
        n = packet(frame + 14, 17, 0, 0xffffffff, 68, 67, 300);
        uint8_t *b = frame + 42;
        memset(b, 0, 300);
        b[0] = 1;
        b[1] = 1;
        b[2] = 6;
        gn_w32(b + 4, 0x12345678);
        memcpy(b + 28, client, 6);
        gn_w32(b + 236, 0x63825363);
        b[240] = 53;
        b[241] = 1;
        b[242] = kind == 1 ? 1 : 3;
        b[243] = 50;
        b[244] = 4;
        gn_w32(b + 245, kind == 3 ? 0x0a4d0033 : GN_CLIENT);
        b[249] = 255;
        checksums(frame + 14, n);
        size_t result = gn_local(&s, frame, n + 14, reply);
        assert(result == 342);
        verify(reply + 14, result - 14);
        assert(reply[42] == 2 && gn_be32(reply + 46) == 0x12345678 &&
               reply[284] == (kind == 1   ? 2
                              : kind == 2 ? 5
                                          : 6));
    }
    /* Framing refuses arbitrary messages, version changes, trailing garbage, oversized lengths. */
    uint8_t wire[PG_PACKET];
    pg_encode(wire, PG_WIFI_CONNECT, 0x3456, false, 0, "abc", 3);
    assert(pg_decode(wire, sizeof(wire), false) && pg_u16(wire + 8) == 0x3456);
    for (unsigned length = 0; length < PG_PACKET; length++)
        assert(!pg_decode(wire, length, false));
    wire[255] = 1;
    assert(!pg_decode(wire, sizeof(wire), false));
    wire[255] = 0;
    pg_w16(wire + 10, 241);
    assert(!pg_decode(wire, sizeof(wire), false));
    pg_encode(wire, PG_STATUS, 2, true, PG_OK, NULL, 0);
    assert(pg_decode(wire, sizeof(wire), true));
    assert(!pg_decode(wire, sizeof(wire), false));
    wire[4] = 2;
    assert(!pg_decode(wire, sizeof(wire), true));
    /* Deterministic malformed-input stress under ASan/UBSan. */
    uint32_t random = 123;
    for (unsigned trial = 0; trial < 30000; trial++)
    {
        unsigned length = trial % 1515;
        for (unsigned i = 0; i < length; i++)
        {
            random = random * 1664525u + 1013904223u;
            p[i] = random >> 24;
        }
        gn_out(&s, p, length, trial);
        gn_in(&s, p, length, trial);
        gn_local(&s, p, length, reply);
    }
    puts("gateway NAT, ARP/DHCP, protocol and malformed-input tests passed");
}
