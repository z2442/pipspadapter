#ifndef GATEWAY_NETWORK_H
#define GATEWAY_NETWORK_H
#include "gateway_net.h"
#define GW_NETWORK_QUEUE_DEPTH 12
struct GwNetworkStats
{
    uint32_t wifi_tx, wifi_rx, drops, arp, dhcp, tcp, udp, icmp;
};
void gw_network_init(void);
void gw_network_task(void);
void gw_network_input(const uint8_t *p, uint16_t n);
bool gw_network_pop(uint8_t *p, uint16_t *n);
void gw_network_reset(void);
struct GwNetworkStats gw_network_stats(void);
#endif
