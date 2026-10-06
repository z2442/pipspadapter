#ifndef GW_WIFI_H
#define GW_WIFI_H
#include "gateway_protocol.h"
#include <stdbool.h>
#include <stdint.h>
struct GwWifiCredentials
{
    char ssid[33], password[64];
    uint8_t security;
};
struct GwWifiResult
{
    char ssid[33];
    int16_t rssi;
    uint8_t security;
};
struct GwWifiStatus
{
    uint8_t state, scan_count;
    bool scanning, saved;
    int16_t rssi;
    char ssid[33];
    uint32_t ip, gateway, dns;
};
void gw_wifi_init(void);
void gw_wifi_task(void);
uint16_t gw_wifi_scan(void);
bool gw_wifi_result(unsigned index, struct GwWifiResult *out);
uint16_t gw_wifi_connect(const struct GwWifiCredentials *credentials);
void gw_wifi_disconnect(void);
void gw_wifi_forget(void);
bool gw_wifi_save(void);
struct GwWifiStatus gw_wifi_status(void);
#endif
