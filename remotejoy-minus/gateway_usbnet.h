#ifndef GATEWAY_USBNET_H
#define GATEWAY_USBNET_H
#include <pspusbbus.h>
struct GatewayUsbApi {
    int (*start)(const char *, int, void *);
    int (*stop)(const char *, int, void *);
    int (*get_state)(void);
    int (*register_driver)(struct UsbDriver *);
    int (*unregister_driver)(struct UsbDriver *);
    int (*send)(struct UsbdDeviceReq *);
    int (*receive)(struct UsbdDeviceReq *);
    int (*cancel)(struct UsbEndpoint *);
};
int gateway_usbnet_start(const struct GatewayUsbApi *api);
void gateway_usbnet_stop(void);
void gateway_usb_autoconnect(int notify_xmb);
#endif
