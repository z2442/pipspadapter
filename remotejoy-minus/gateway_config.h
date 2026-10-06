#ifndef PSP_GATEWAY_CONFIG_H
#define PSP_GATEWAY_CONFIG_H
#include "gateway_usbnet.h"
int gateway_config_start(const struct GatewayUsbApi *api);
void gateway_config_stop(void);
int picoGatewayExchange(const void *request, void *response, unsigned timeout_ms);
#endif
