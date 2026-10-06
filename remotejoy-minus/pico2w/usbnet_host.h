#ifndef USBNET_HOST_H
#define USBNET_HOST_H
#include "gateway_wire.h"
struct GwUsbnetStats { uint32_t frames, bytes, malformed, transfer_errors, tx_frames; bool mounted; };
bool gw_usbnet_mount(uint8_t daddr, const struct GwInterface *interface);
void gw_usbnet_reset(void);
void gw_usbnet_task(void);
struct GwUsbnetStats gw_usbnet_stats(void);
#endif
