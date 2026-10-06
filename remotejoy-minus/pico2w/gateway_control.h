#ifndef GW_CONTROL_H
#define GW_CONTROL_H
#include "gateway_protocol.h"
#include "gateway_wire.h"
void gw_control_init(void);
void gw_control_task(void);
bool gw_config_mount(uint8_t daddr, const struct GwInterface *interface);
void gw_config_reset(void);
void gw_config_usb_task(void);
bool gw_bt_scan_requested(void);
bool gw_bt_pair_matches(const uint8_t address[6]);
#endif
