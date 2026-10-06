#ifndef GW_NET_H
#define GW_NET_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#define GN_TCP 8
#define GN_UDP 24
#define GN_ICMP 8
#define GN_FLOWS (GN_TCP + GN_UDP + GN_ICMP)
#define GN_GATEWAY 0x0a4d0001u
#define GN_CLIENT 0x0a4d0002u
struct GnFlow
{
    uint32_t remote, seen;
    uint16_t internal, external, peer;
    uint8_t protocol, fin;
    bool dns_alias;
    uint32_t closing;
};
struct GnState
{
    struct GnFlow flow[GN_FLOWS];
    uint16_t next_port;
    uint8_t client_mac[6];
    bool have_mac;
    uint32_t wan, dns;
    uint32_t drops, translated_out, translated_in, dhcp, arp;
};
uint16_t gn_checksum(const uint8_t *p, size_t n);
uint32_t gn_be32(const uint8_t *p);
void gn_w32(uint8_t *p, uint32_t v);
void gn_init(struct GnState *s);
void gn_expire(struct GnState *s, uint32_t now);
/* Copies replies into out, returns length, zero means not a local packet. */
size_t gn_local(struct GnState *s, const uint8_t *frame, size_t n, uint8_t out[1514]);
/* IPv4 packets including their header, translated in place. */
bool gn_out(struct GnState *s, uint8_t *ip, size_t n, uint32_t now);
bool gn_in(struct GnState *s, uint8_t *ip, size_t n, uint32_t now);
#endif
