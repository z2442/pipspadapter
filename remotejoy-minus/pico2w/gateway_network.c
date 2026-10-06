#include "gateway_network.h"
#include "lwip/dns.h"
#include "lwip/ip4.h"
#include "lwip/raw.h"
#include "pico/cyw43_arch.h"
#include "pico/stdlib.h"
#include <string.h>
#define RING GW_NETWORK_QUEUE_DEPTH
struct Packet
{
    uint16_t size;
    uint8_t data[1514];
};
struct Queue
{
    struct Packet p[RING];
    uint8_t head, tail, count;
};
static struct Queue from_usb, to_usb;
static struct GnState nat;
static struct raw_pcb *pcbs[3];
static uint8_t incoming[1514], work[1514];
static uint32_t tx_packets, rx_packets, queue_drops;
/* Give ARP/DHCP/DNS/ICMP and TCP control packets a turn before data batches. */
static bool urgent(const uint8_t *p, uint16_t n)
{
    if (n < 14) return false;
    if (p[12] == 8 && p[13] == 6) return true;
    if (n < 34 || p[12] != 8 || p[13] != 0 || p[14] >> 4 != 4) return false;
    size_t h = (p[14] & 15) * 4u;
    if (h < 20 || h > n - 14u) return false;
    const uint8_t *u = p + 14 + h;
    size_t length = n - 14u - h;
    if (p[23] == 1) return true;
    if (p[23] == 17 && length >= 8)
    {
        unsigned src = ((unsigned)u[0] << 8) | u[1], dst = ((unsigned)u[2] << 8) | u[3];
        return src == 53 || dst == 53 || src == 67 || dst == 67 || src == 68 || dst == 68;
    }
    if (p[23] == 6 && length >= 20)
    {
        size_t tcp = (u[12] >> 4) * 4u;
        unsigned total = ((unsigned)p[16] << 8) | p[17];
        return tcp >= 20 && tcp <= length && ((u[13] & 7) || total == h + tcp);
    }
    return false;
}
static bool push(struct Queue *q, const uint8_t *p, uint16_t n)
{
    if (n > 1514)
    {
        queue_drops++;
        return false;
    }
    if (q->count == RING)
    {
        ++queue_drops;
        if (urgent(p, n))
            for (unsigned i = 0; i < RING; ++i)
            {
                struct Packet *candidate = &q->p[(q->head + i) % RING];
                if (!urgent(candidate->data, candidate->size))
                {
                    candidate->size = n; memcpy(candidate->data, p, n); return true;
                }
            }
        return false;
    }
    struct Packet *f = &q->p[q->tail];
    f->size = n;
    memcpy(f->data, p, n);
    q->tail = (q->tail + 1) % RING;
    q->count++;
    return true;
}
static bool pop(struct Queue *q, uint8_t *p, uint16_t *n)
{
    if (!q->count)
        return false;
    unsigned selected = 0;
    for (unsigned i = 0; i < q->count; ++i)
        if (urgent(q->p[(q->head + i) % RING].data, q->p[(q->head + i) % RING].size))
        { selected = i; break; }
    struct Packet *f = &q->p[(q->head + selected) % RING];
    *n = f->size;
    memcpy(p, f->data, *n);
    while (selected > 0)
    {
        q->p[(q->head + selected) % RING] = q->p[(q->head + selected - 1) % RING];
        --selected;
    }
    q->head = (q->head + 1) % RING;
    q->count--;
    return true;
}
static u8_t receive(void *arg, struct raw_pcb *pcb, struct pbuf *p, const ip_addr_t *addr)
{
    (void)arg;
    (void)pcb;
    (void)addr;
    if (ip_current_input_netif() != &cyw43_state.netif[CYW43_ITF_STA] || !nat.have_mac ||
        p->tot_len > 1500 || pbuf_copy_partial(p, incoming + 14, p->tot_len, 0) != p->tot_len)
        return 0;
    if (!gn_in(&nat, incoming + 14, p->tot_len, to_ms_since_boot(get_absolute_time())))
        return 0;
    memcpy(incoming, nat.client_mac, 6);
    const uint8_t mac[6] = {2, 0x50, 0x43, 0, 0, 1};
    memcpy(incoming + 6, mac, 6);
    incoming[12] = 8;
    incoming[13] = 0;
    push(&to_usb, incoming, p->tot_len + 14);
    rx_packets++;
    pbuf_free(p);
    return 1;
}
void gw_network_init(void)
{
    gn_init(&nat);
    /* Binding before netif_add would capture an incorrect interface index. */
    cyw43_arch_enable_sta_mode();
    cyw43_arch_lwip_begin();
    const uint8_t protocols[3] = {6, 17, 1};
    for (unsigned i = 0; i < 3; i++)
    {
        pcbs[i] = raw_new_ip_type(IPADDR_TYPE_V4, protocols[i]);
        if (pcbs[i])
        {
            raw_set_flags(pcbs[i], RAW_FLAGS_HDRINCL);
            raw_bind_netif(pcbs[i], &cyw43_state.netif[CYW43_ITF_STA]);
            raw_recv(pcbs[i], receive, NULL);
        }
    }
    cyw43_arch_lwip_end();
}
void gw_network_input(const uint8_t *p, uint16_t n)
{
    cyw43_arch_lwip_begin();
    push(&from_usb, p, n);
    cyw43_arch_lwip_end();
}
bool gw_network_pop(uint8_t *p, uint16_t *n)
{
    cyw43_arch_lwip_begin();
    bool result = pop(&to_usb, p, n);
    cyw43_arch_lwip_end();
    return result;
}
void gw_network_reset(void)
{
    cyw43_arch_lwip_begin();
    uint32_t wan = nat.wan, dns = nat.dns;
    gn_init(&nat);
    nat.wan = wan;
    nat.dns = dns;
    memset(&from_usb, 0, sizeof(from_usb));
    memset(&to_usb, 0, sizeof(to_usb));
    cyw43_arch_lwip_end();
}
void gw_network_task(void)
{
    cyw43_arch_lwip_begin();
    struct netif *sta = &cyw43_state.netif[CYW43_ITF_STA];
    uint32_t wan = netif_is_link_up(sta) ? lwip_ntohl(ip4_addr_get_u32(netif_ip4_addr(sta))) : 0;
    if (wan != nat.wan)
    {
        memset(nat.flow, 0, sizeof(nat.flow));
        nat.wan = wan;
        nat.dns = 0x01010101;
    }
    const ip_addr_t *dns = dns_getserver(0);
    if (IP_IS_V4(dns) && !ip_addr_isany(dns))
        nat.dns = lwip_ntohl(ip4_addr_get_u32(ip_2_ip4(dns)));
    gn_expire(&nat, to_ms_since_boot(get_absolute_time()));
    uint16_t n;
    /* Drain bursts without holding the radio lock or delaying controllers for
       an unbounded period. One packet per 1 ms caused avoidable queue loss. */
    uint64_t started = time_us_64();
    for (unsigned handled = 0; handled < RING && pop(&from_usb, work, &n); ++handled)
    {
        size_t reply = gn_local(&nat, work, n, incoming);
        if (reply)
            push(&to_usb, incoming, reply);
        else if (n >= 34 && work[12] == 8 && !work[13] &&
                 gn_out(&nat, work + 14, n - 14, to_ms_since_boot(get_absolute_time())))
        {
            uint8_t *ip = work + 14;
            uint16_t len = ((uint16_t)ip[2] << 8) | ip[3];
            struct raw_pcb *pcb = pcbs[ip[9] == 6 ? 0 : (ip[9] == 17 ? 1 : 2)];
            /* HDRINCL already supplies the IP header, but etharp_output still
               needs headroom to prepend Ethernet before CYW43 transmission. */
            struct pbuf *p = pcb ? pbuf_alloc(PBUF_LINK, len, PBUF_POOL) : NULL;
            if (p)
            {
                ip_addr_t target;
                IP_ADDR4(&target, ip[16], ip[17], ip[18], ip[19]);
                if (pbuf_take(p, ip, len) == ERR_OK && raw_sendto(pcb, p, &target) == ERR_OK)
                    tx_packets++;
                else
                    queue_drops++;
                pbuf_free(p);
            }
            else
                queue_drops++;
        }
        if (time_us_64() - started >= 250) break;
    }
    cyw43_arch_lwip_end();
}
struct GwNetworkStats gw_network_stats(void)
{
    cyw43_arch_lwip_begin();
    struct GwNetworkStats s = {.wifi_tx = tx_packets,
                               .wifi_rx = rx_packets,
                               .drops = queue_drops + nat.drops,
                               .arp = nat.arp,
                               .dhcp = nat.dhcp};
    for (unsigned i = 0; i < GN_FLOWS; i++)
    {
        if (nat.flow[i].protocol == 6)
            s.tcp++;
        if (nat.flow[i].protocol == 17)
            s.udp++;
        if (nat.flow[i].protocol == 1)
            s.icmp++;
    }
    cyw43_arch_lwip_end();
    return s;
}
