#include "gateway_wifi.h"
#include "gateway_network.h"
#include "btstack_tlv.h"
#include "lwip/dns.h"
#include "lwip/dhcp.h"
#include "pico/cyw43_arch.h"
#include "pico/stdlib.h"
#include <string.h>
#include <stdio.h>
#define WIFI_TAG 0x50475731u
#define WIFI_MAGIC 0x57475031u
struct Record
{
    uint32_t magic;
    struct GwWifiCredentials credentials;
    uint32_t crc;
};
static struct GwWifiCredentials current;
static struct GwWifiResult networks[PG_WIFI_MAX];
static struct GwWifiStatus status;
static bool connecting, persist_pending, auto_reconnect;
static uint32_t deadline, retry_at, last_rssi;
static uint32_t checksum(const uint8_t *p, size_t n)
{
    uint32_t c = 2166136261u;
    for (size_t i = 0; i < n; i++)
        c = (c ^ p[i]) * 16777619u;
    return c;
}
static bool valid(const struct GwWifiCredentials *c)
{
    const char *ssid_end = memchr(c->ssid, 0, sizeof(c->ssid)),
               *pass_end = memchr(c->password, 0, sizeof(c->password));
    if (!ssid_end || ssid_end == c->ssid || !pass_end)
        return false;
    if (c->security != 0 && c->security != 2 && c->security != 4 && c->security != 6)
        return false;
    size_t n = (size_t)(pass_end - c->password);
    if ((!c->security && n) || (c->security && (n < 8 || n > 63)))
        return false;
    return true;
}
bool gw_wifi_save(void)
{
    if (status.state != 3 || !valid(&current))
        return false;
    const btstack_tlv_t *impl;
    void *context;
    btstack_tlv_get_instance(&impl, &context);
    struct Record record;
    memset(&record, 0, sizeof(record));
    record.magic = WIFI_MAGIC;
    record.credentials = current;
    record.crc = checksum((const uint8_t *)&record, offsetof(struct Record, crc));
    bool result = impl && context &&
                  impl->store_tag(context, WIFI_TAG, (const uint8_t *)&record, sizeof(record)) == 0;
    memset(&record, 0, sizeof(record));
    status.saved = result;
    return result;
}
void gw_wifi_init(void)
{
    const btstack_tlv_t *impl;
    void *context;
    struct Record record;
    btstack_tlv_get_instance(&impl, &context);
    if (impl && context &&
        impl->get_tag(context, WIFI_TAG, (uint8_t *)&record, sizeof(record)) == sizeof(record) &&
        record.magic == WIFI_MAGIC &&
        record.crc == checksum((const uint8_t *)&record, offsetof(struct Record, crc)) &&
        valid(&record.credentials))
    {
        status.saved = true;
        current = record.credentials;
        gw_wifi_connect(&record.credentials);
        auto_reconnect = true;
        persist_pending = false;
    }
    memset(&record, 0, sizeof(record));
}
static int scan_result(void *arg, const cyw43_ev_scan_result_t *r)
{
    (void)arg;
    if (!r || !r->ssid_len || r->ssid_len > 32 || memchr(r->ssid, 0, r->ssid_len))
        return 0;
    unsigned at = status.scan_count;
    for (unsigned i = 0; i < status.scan_count; i++)
        if (strlen(networks[i].ssid) == r->ssid_len &&
            !memcmp(networks[i].ssid, r->ssid, r->ssid_len))
        {
            at = i;
            break;
        }
    if (at >= PG_WIFI_MAX)
        return 0;
    if (at == status.scan_count)
        status.scan_count++;
    struct GwWifiResult *out = &networks[at];
    memset(out, 0, sizeof(*out));
    memcpy(out->ssid, r->ssid, r->ssid_len);
    out->rssi = r->rssi;
    out->security = (r->auth_mode & 6) ? (r->auth_mode & 6) : r->auth_mode;
    return 0;
}
uint16_t gw_wifi_scan(void)
{
    if (status.scanning || connecting)
        return PG_BUSY;
    cyw43_arch_enable_sta_mode();
    memset(networks, 0, sizeof(networks));
    status.scan_count = 0;
    cyw43_wifi_scan_options_t options = {0};
    int error = cyw43_wifi_scan(&cyw43_state, &options, NULL, scan_result);
    status.scanning = !error;
    return error ? PG_FAILED : PG_OK;
}
bool gw_wifi_result(unsigned i, struct GwWifiResult *out)
{
    if (i >= status.scan_count)
        return false;
    *out = networks[i];
    return true;
}
uint16_t gw_wifi_connect(const struct GwWifiCredentials *c)
{
    if (!valid(c))
        return PG_INVALID;
    if (status.scanning)
        return PG_BUSY;
    cyw43_arch_enable_sta_mode();
    uint32_t auth = CYW43_AUTH_OPEN;
    /* A powered gateway should not buffer router traffic behind Wi-Fi sleep. */
    if (cyw43_wifi_pm(&cyw43_state, CYW43_NONE_PM))
        printf("Wi-Fi power-save disable failed\n");
    if (c->security == 2)
        auth = CYW43_AUTH_WPA_TKIP_PSK;
    if (c->security == 4 || c->security == 6)
        auth = CYW43_AUTH_WPA2_AES_PSK;
    /* A previous lease must not make a new SSID look connected/successful. */
    cyw43_wifi_leave(&cyw43_state, CYW43_ITF_STA);
    struct netif *sta = &cyw43_state.netif[CYW43_ITF_STA];
    netif_set_link_down(sta);
    dhcp_stop(sta);
    ip4_addr_t zero = {0};
    netif_set_addr(sta, &zero, &zero, &zero);
    dns_setserver(0, NULL);
    dns_setserver(1, NULL);
    gw_network_reset();
    if (dhcp_start(sta) != ERR_OK) return PG_FAILED;
    int error = cyw43_arch_wifi_connect_async(c->ssid, c->password, auth);
    if (error)
    {
        status.state = 4;
        return PG_FAILED;
    }
    bool changed = memcmp(&current, c, sizeof(current)) != 0;
    persist_pending = changed || !status.saved;
    if (changed)
        status.saved = false;
    current = *c;
    memcpy(status.ssid, c->ssid, 33);
    status.state = 1;
    connecting = auto_reconnect = true;
    deadline = to_ms_since_boot(get_absolute_time()) + 30000;
    return PG_OK;
}
void gw_wifi_disconnect(void)
{
    cyw43_wifi_leave(&cyw43_state, CYW43_ITF_STA);
    struct netif *sta = &cyw43_state.netif[CYW43_ITF_STA];
    netif_set_link_down(sta);
    dhcp_stop(sta);
    ip4_addr_t zero = {0};
    netif_set_addr(sta, &zero, &zero, &zero);
    status.state = 0;
    status.ip = status.gateway = status.dns = 0;
    connecting = persist_pending = auto_reconnect = false;
}
void gw_wifi_forget(void)
{
    gw_wifi_disconnect();
    const btstack_tlv_t *impl;
    void *context;
    btstack_tlv_get_instance(&impl, &context);
    if (impl && context)
        impl->delete_tag(context, WIFI_TAG);
    memset(&current, 0, sizeof(current));
    memset(status.ssid, 0, 33);
    status.saved = false;
}
struct GwWifiStatus gw_wifi_status(void) { return status; }
void gw_wifi_task(void)
{
    uint32_t now = to_ms_since_boot(get_absolute_time());
    status.scanning = cyw43_wifi_scan_active(&cyw43_state);
    int link = cyw43_tcpip_link_status(&cyw43_state, CYW43_ITF_STA);
    struct netif *sta = &cyw43_state.netif[CYW43_ITF_STA];
    if (link == CYW43_LINK_UP)
    {
        status.state = 3;
        status.ip = lwip_ntohl(ip4_addr_get_u32(netif_ip4_addr(sta)));
        status.gateway = lwip_ntohl(ip4_addr_get_u32(netif_ip4_gw(sta)));
        const ip_addr_t *dns = dns_getserver(0);
        status.dns = IP_IS_V4(dns) ? lwip_ntohl(ip4_addr_get_u32(ip_2_ip4(dns))) : 0;
        if (!status.dns)
            status.dns = 0x01010101;
        if (now - last_rssi >= 2000)
        {
            int32_t rssi = 0;
            cyw43_wifi_get_rssi(&cyw43_state, &rssi);
            status.rssi = rssi;
            last_rssi = now;
        }
        connecting = false;
        if (persist_pending)
        {
            status.saved = gw_wifi_save();
            persist_pending = false;
        }
    }
    else
    {
        status.ip = status.gateway = status.dns = 0;
        if (connecting)
        {
            status.state = link == CYW43_LINK_NOIP ? 2 : 1;
            if (link < 0 || (int32_t)(now - deadline) >= 0)
            {
                cyw43_wifi_leave(&cyw43_state, CYW43_ITF_STA);
                connecting = false;
                status.state = 4;
                retry_at = now + 10000;
            }
        }
        else if (auto_reconnect && (int32_t)(now - retry_at) >= 0 && !status.scanning)
        {
            gw_wifi_connect(&current);
            retry_at = now + 10000;
        }
    }
}
