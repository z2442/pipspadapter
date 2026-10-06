#include "gateway_network.h"
#include "lwip/dns.h"
#include "lwip/etharp.h"
#include "netif/ethernet.h"
#include "lwip/init.h"
#include "lwip/ip4.h"
#include "lwip/stats.h"
#include "pico/cyw43_arch.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
struct MockCyw43 cyw43_state;
uint32_t sys_arch_protect(void) { return 0; }
void sys_arch_unprotect(uint32_t n) { (void)n; }
uint32_t sys_now(void) { return 1000; }
static uint8_t sent[1500];
static uint16_t sent_size;
static unsigned sends;
static unsigned arp_requests;
static err_t output(struct netif *n, struct pbuf *p)
{
    (void)n;
    uint8_t frame[1514];
    assert(p->tot_len <= sizeof(frame));
    assert(pbuf_copy_partial(p, frame, p->tot_len, 0) == p->tot_len);
    if (frame[12] == 8 && frame[13] == 6)
    {
        arp_requests++;
        return ERR_OK;
    }
    assert(frame[12] == 8 && frame[13] == 0);
    sent_size = p->tot_len - 14;
    memcpy(sent, frame + 14, sent_size);
    sends++;
    return ERR_OK;
}
static err_t init_interface(struct netif *n)
{
    n->output = etharp_output;
    n->linkoutput = output;
    n->flags = NETIF_FLAG_ETHARP | NETIF_FLAG_ETHERNET | NETIF_FLAG_BROADCAST;
    n->hwaddr_len = 6;
    const uint8_t mac[6] = {2, 0x50, 0x43, 1, 2, 3};
    memcpy(n->hwaddr, mac, 6);
    n->mtu = 1500;
    n->name[0] = 's';
    n->name[1] = 't';
    return ERR_OK;
}
static void w16(uint8_t *p, unsigned n)
{
    p[0] = n >> 8;
    p[1] = n;
}
int main(void)
{
    lwip_init();
    ip4_addr_t ip, mask, gw;
    IP4_ADDR(&ip, 192, 168, 1, 100);
    IP4_ADDR(&mask, 255, 255, 255, 0);
    IP4_ADDR(&gw, 192, 168, 1, 1);
    struct netif *sta = &cyw43_state.netif[0];
    netif_add(sta, &ip, &mask, &gw, NULL, init_interface, ethernet_input);
    netif_set_default(sta);
    netif_set_up(sta);
    netif_set_link_up(sta);
    ip_addr_t dns;
    IP_ADDR4(&dns, 8, 8, 8, 8);
    dns_setserver(0, &dns);
    gw_network_init();
    gw_network_task();
    arp_requests = 0;
    uint8_t frame[60] = {0};
    const uint8_t mac[6] = {2, 1, 2, 3, 4, 5};
    memcpy(frame + 6, mac, 6);
    w16(frame + 12, 0x800);
    uint8_t *p = frame + 14;
    p[0] = 0x45;
    p[8] = 64;
    p[9] = 17;
    w16(p + 2, 32);
    gn_w32(p + 12, GN_CLIENT);
    gn_w32(p + 16, GN_GATEWAY);
    w16(p + 20, 1234);
    w16(p + 22, 53);
    w16(p + 24, 12);
    memcpy(p + 28, "test", 4);
    w16(p + 10, gn_checksum(p, 20));
    gw_network_input(frame, 46);
    gw_network_task();
    assert(sends == 0 && arp_requests == 1);
    /* Resolve the router through real Ethernet ARP input. This releases the
       queued IP packet and exercises link-layer header allocation. */
    uint8_t router_reply[42] = {0};
    const uint8_t router_mac[6] = {2, 9, 8, 7, 6, 5};
    memcpy(router_reply, sta->hwaddr, 6);
    memcpy(router_reply + 6, router_mac, 6);
    w16(router_reply + 12, 0x806);
    w16(router_reply + 14, 1); w16(router_reply + 16, 0x800);
    router_reply[18] = 6; router_reply[19] = 4; w16(router_reply + 20, 2);
    memcpy(router_reply + 22, router_mac, 6);
    gn_w32(router_reply + 28, 0xc0a80101);
    memcpy(router_reply + 32, sta->hwaddr, 6);
    gn_w32(router_reply + 38, 0xc0a80164);
    struct pbuf *arp_buffer = pbuf_alloc(PBUF_RAW, sizeof(router_reply), PBUF_POOL);
    assert(arp_buffer && pbuf_take(arp_buffer, router_reply, sizeof(router_reply)) == ERR_OK);
    assert(ethernet_input(arp_buffer, sta) == ERR_OK);
    assert(sends == 1 && sent_size == 32);
    assert(gn_be32(sent + 12) == 0xc0a80164 && gn_be32(sent + 16) == 0x08080808);
    unsigned mapped = ((unsigned)sent[20] << 8) | sent[21];
    assert(mapped >= 40000);
    /* Exercise the real lwIP ip4_input -> raw callback -> bounded USB output ring. */
    gn_w32(p + 12, 0x08080808);
    gn_w32(p + 16, 0xc0a80164);
    p[8] = 64;
    w16(p + 20, 53);
    w16(p + 22, mapped);
    p[10] = p[11] = 0;
    w16(p + 10, gn_checksum(p, 20));
    struct pbuf *buffer = pbuf_alloc(PBUF_RAW, 32, PBUF_POOL);
    assert(buffer);
    pbuf_take(buffer, p, 32);
    assert(ip4_input(buffer, sta) == ERR_OK);
    uint8_t reply[1514];
    uint16_t length = 0;
    assert(gw_network_pop(reply, &length));
    assert(length == 46 && !memcmp(reply, mac, 6));
    assert(gn_be32(reply + 26) == GN_GATEWAY && gn_be32(reply + 30) == GN_CLIENT &&
           reply[36] == 4 && reply[37] == 210);
    struct GwNetworkStats stats = gw_network_stats();
    assert(stats.wifi_tx == 1 && stats.wifi_rx == 1 && stats.udp == 1);
    /* An urgent ARP must displace queued data and be serviced first. */
    gn_w32(p + 12, GN_CLIENT); gn_w32(p + 16, 0x01020304);
    w16(p + 20, 1234); w16(p + 22, 9999); p[10] = p[11] = 0;
    w16(p + 10, gn_checksum(p, 20));
    for (unsigned i = 0; i < GW_NETWORK_QUEUE_DEPTH; ++i) gw_network_input(frame, 46);
    uint8_t arp[60] = {0}; memcpy(arp + 6, mac, 6);
    w16(arp + 12, 0x806); w16(arp + 14, 1); w16(arp + 16, 0x800);
    arp[18] = 6; arp[19] = 4; w16(arp + 20, 1); memcpy(arp + 22, mac, 6);
    gn_w32(arp + 28, GN_CLIENT); gn_w32(arp + 38, GN_GATEWAY);
    unsigned before = sends;
    gw_network_input(arp, sizeof(arp)); gw_network_task();
    assert(sends == before + GW_NETWORK_QUEUE_DEPTH - 1 && gw_network_pop(reply, &length) && length == 60 && reply[13] == 6);
    gw_network_reset();
    /* Selection from the middle of a non-full ring preserves all queued data. */
    for (unsigned i = 0; i < 3; ++i) gw_network_input(frame, 46);
    before = sends;
    gw_network_input(arp, sizeof(arp)); gw_network_task();
    assert(gw_network_pop(reply, &length) && length == 60);
    for (unsigned i = 0; i < 3; ++i) gw_network_task();
    assert(sends == before + 3);
    gw_network_reset();
    /* RX overflow is bounded and counted. Detach flushes queues and mappings. */
    for (unsigned i = 0; i < 20; i++)
        gw_network_input(frame, 46);
    assert(gw_network_stats().drops >= 20 - GW_NETWORK_QUEUE_DEPTH);
    gw_network_reset();
    assert(gw_network_stats().udp == 0 && !gw_network_pop(reply, &length));
    for (unsigned i = 0; i < 2000; i++)
    {
        gn_w32(p + 12, GN_CLIENT);
        gn_w32(p + 16, GN_GATEWAY);
        w16(p + 20, 1234);
        w16(p + 22, 53);
        p[10] = p[11] = 0;
        w16(p + 10, gn_checksum(p, 20));
        gw_network_input(frame, 46);
        gw_network_task();
        gw_network_reset();
    }
    /* A full MTU datagram must fit together with link-layer headroom. */
    uint8_t full_frame[1514] = {0};
    memcpy(full_frame + 6, mac, 6); w16(full_frame + 12, 0x800);
    uint8_t *full_ip = full_frame + 14;
    full_ip[0] = 0x45; full_ip[8] = 64; full_ip[9] = 17;
    w16(full_ip + 2, 1500);
    gn_w32(full_ip + 12, GN_CLIENT); gn_w32(full_ip + 16, GN_GATEWAY);
    w16(full_ip + 20, 1234); w16(full_ip + 22, 53); w16(full_ip + 24, 1480);
    memset(full_ip + 28, 0xa5, 1472);
    w16(full_ip + 10, gn_checksum(full_ip, 20));
    before = sends;
    gw_network_input(full_frame, sizeof(full_frame)); gw_network_task();
    assert(sends == before + 1 && sent_size == 1500);
    assert(!memcmp(sent + 28, full_ip + 28, 1472));
    assert(gn_checksum(sent, 20) == 0);
    assert(lwip_stats.memp[MEMP_PBUF_POOL]->used == 0);
    puts("real lwIP Ethernet/ARP forwarding, callback ownership and queue stress tests passed");
}
