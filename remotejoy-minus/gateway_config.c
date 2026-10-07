/* Dedicated configuration function. Only RemoteJoy activates the USB bus. */
#include "gateway_config.h"
#include "gateway_audio.h"
#include "gateway_protocol.h"
#include <pspkernel.h>
#include <pspsdk.h>
#include <pspsysmem_kernel.h>
#include <pspusb.h>
#include <string.h>
#define DRIVER "PicoGatewayConfig"
static struct GatewayUsbApi api;
static SceUID event = -1, mutex = -1;
static int registered, started;
static volatile int attached;
static unsigned char request_buffer[PG_PACKET] __attribute__((aligned(64)));
static unsigned char response_buffer[PG_PACKET] __attribute__((aligned(64)));
static struct UsbdDeviceReq send_request, receive_request;
static struct DeviceDescriptor devdesc = {
    .bLength = 18,
    .bDescriptorType = 1,
    .bcdUSB = 0x200,
    .bMaxPacketSize = 64,
    .bcdDevice = 0x100,
    .bNumConfigurations = 1,
};
static struct ConfigDescriptor confdesc = {
    .bLength = 9,
    .bDescriptorType = 2,
    .wTotalLength = 9 + 9 + 2 * 7,
    .bNumInterfaces = 1,
    .bConfigurationValue = 1,
    .bmAttributes = 0xC0,
};
static struct InterfaceDescriptor interdesc = {
    .bLength = 9,
    .bDescriptorType = 4,
    .bNumEndpoints = 2,
    .bInterfaceClass = 0xFF,
    .bInterfaceSubClass = 0x50,
    .bInterfaceProtocol = 1,
};
static struct EndpointDescriptor endpdesc[2] = {
    /* the bus driver numbers them */
    {.bLength = 7, .bDescriptorType = 5, .bEndpointAddress = 0x81, .bmAttributes = 2},
    {.bLength = 7, .bDescriptorType = 5, .bEndpointAddress = 0x02, .bmAttributes = 2},
};
static unsigned char strp[] = {0x8, 0x3, 'P', 0, 'S', 0, 'P', 0};
static struct UsbEndpoint endp[3] = {{0, 0, 0}, {1, 0, 0}, {2, 0, 0}}; /* control, IN, OUT */
static struct UsbInterface intp = {0xFFFFFFFF, 0, 1};
static struct UsbData usbdata[2]; /* high speed, full speed */
static struct UsbDriver driver;

static int usb_start(int size, void *p)
{
    int i;

    memset(usbdata, 0, sizeof usbdata);
    for (i = 0; i < 2; i++)
    {
        struct UsbData *d = &usbdata[i];
        endpdesc[0].wMaxPacketSize = endpdesc[1].wMaxPacketSize = i == 0 ? 512 : 64;
        memcpy(d->devdesc, &devdesc, sizeof devdesc);
        memcpy(d->confdesc.desc, &confdesc, sizeof confdesc);
        memcpy(d->interdesc.desc, &interdesc, sizeof interdesc);
        memcpy(d->endp[0].desc, &endpdesc[0], sizeof endpdesc[0]);
        memcpy(d->endp[1].desc, &endpdesc[1], sizeof endpdesc[1]);
        d->config.pconfdesc = &d->confdesc;
        d->config.pinterfaces = d->confdesc.pinterfaces = &d->interfaces;
        d->config.pinterdesc = d->interfaces.pinterdesc[0] = &d->interdesc;
        d->config.pendp = d->interdesc.pendp = d->endp;
        d->interfaces.intcount = 1;
    }
    driver.devp_hi = usbdata[0].devdesc;
    driver.confp_hi = &usbdata[0].config;
    driver.devp = usbdata[1].devdesc;
    driver.confp = &usbdata[1].config;
    return 0;
}

static int nothing(int a, int b, int c) { return 0; }
static int control(int a, int b, struct DeviceRequest *r) { return -1; }
static int attach(int speed, void *a, void *b)
{
    attached = 1;
    return 0;
}
static int detach(int a, int b, int c)
{
    attached = 0;
    if (event >= 0)
        sceKernelSetEventFlag(event, 4);
    return 0;
}
static int sent_done(struct UsbdDeviceReq *r, int b, int c)
{
    if (event >= 0) sceKernelSetEventFlag(event, 1);
    return 0;
}
static int received_done(struct UsbdDeviceReq *r, int b, int c)
{
    if (event >= 0) sceKernelSetEventFlag(event, 2);
    return 0;
}
static struct UsbDriver driver = {DRIVER,
                                  3,
                                  endp,
                                  &intp,
                                  NULL,
                                  NULL,
                                  NULL,
                                  NULL,
                                  (struct StringDescriptor *)strp,
                                  control,
                                  nothing,
                                  attach,
                                  detach,
                                  0,
                                  usb_start,
                                  (void *)nothing,
                                  NULL};
int gateway_config_start(const struct GatewayUsbApi *functions)
{
    if (!functions || !functions->start || !functions->stop || !functions->register_driver ||
        !functions->unregister_driver || !functions->send || !functions->receive ||
        !functions->cancel || !functions->get_state)
        return -1;
    if (started)
        return 0;
    api = *functions;
    event = sceKernelCreateEventFlag("PicoConfig", 0, 0, NULL);
    mutex = sceKernelCreateSema("PicoConfigLock", 0, 1, 1, NULL);
    if (event < 0 || mutex < 0)
        goto fail;
    if (api.register_driver(&driver) < 0)
        goto fail;
    registered = 1;
    if (api.start(DRIVER, 0, NULL) < 0)
        goto fail;
    started = 1;
    return 0;
fail:
    gateway_config_stop();
    return -1;
}
void gateway_config_stop(void)
{
    attached = 0;
    if (started)
    {
        api.cancel(&endp[1]);
        api.cancel(&endp[2]);
        api.stop(DRIVER, 0, NULL);
        started = 0;
    }
    if (registered)
    {
        api.unregister_driver(&driver);
        registered = 0;
    }
    if (event >= 0)
        sceKernelDeleteEventFlag(event);
    if (mutex >= 0)
        sceKernelDeleteSema(mutex);
    event = mutex = -1;
    memset(request_buffer, 0, sizeof(request_buffer));
    memset(response_buffer, 0, sizeof(response_buffer));
}
static int wait_done(unsigned bit, unsigned deadline)
{
    unsigned now = sceKernelGetSystemTimeLow();
    int remaining = (int)(deadline - now);
    if (remaining <= 0)
        return -1;
    SceUInt timeout = (unsigned)remaining;
    u32 bits = 0;
    int result = sceKernelWaitEventFlag(event, bit | 4, PSP_EVENT_WAITOR | PSP_EVENT_WAITCLEAR,
                                        &bits, &timeout);
    return result < 0 || (bits & 4) ? -1 : 0;
}
int picoGatewayExchange(const void *input, void *output, unsigned timeout_ms)
{
    /* The exported syscall only accepts user RAM, including on a kernel caller. */
    unsigned a = (unsigned)input, b = (unsigned)output;
    if (a < 0x08800000u || a > 0x0c000000u - PG_PACKET || b < 0x08800000u ||
        b > 0x0c000000u - PG_PACKET || timeout_ms < 100 || timeout_ms > 5000)
        return -1;
    unsigned k1 = pspSdkSetK1(0);
    int result = -1;
    unsigned user_end = sceKernelGetModel() == 0 ? 0x0a000000u : 0x0c000000u;
    if (a > user_end - PG_PACKET || b > user_end - PG_PACKET)
        goto done;
    SceUInt timeout = timeout_ms * 1000;
    if (!started || mutex < 0 || sceKernelWaitSema(mutex, 1, &timeout) < 0)
        goto done;
    memcpy(request_buffer, input, PG_PACKET);
    if (!pg_decode(request_buffer, PG_PACKET, false))
        goto unlock;
    if (request_buffer[5] == PG_PLUGIN_STATUS) {
        uint8_t local[40];
        bool valid = pg_u16(request_buffer + 10) == 0;
        if (valid) gateway_audio_status(local);
        pg_encode(response_buffer,PG_PLUGIN_STATUS,pg_u16(request_buffer + 8),true,
            valid ? PG_OK : PG_INVALID,valid ? local : NULL,valid ? sizeof(local) : 0);
        memcpy(output,response_buffer,PG_PACKET); result = 0; goto unlock;
    }
    if (!attached && !(api.get_state() & PSP_USB_CONNECTION_ESTABLISHED)) goto unlock;
    unsigned deadline = sceKernelGetSystemTimeLow() + timeout_ms * 1000;
    sceKernelClearEventFlag(event, 0);
    /* Arm the response before sending a command. The host can answer as soon
       as our IN transfer completes, including before its callback wakes us. */
    memset(&receive_request, 0, sizeof(receive_request));
    receive_request.endp = &endp[2];
    receive_request.data = response_buffer;
    receive_request.size = PG_PACKET;
    receive_request.func = received_done;
    sceKernelDcacheInvalidateRange(response_buffer, PG_PACKET);
    if (api.receive(&receive_request) < 0) goto cancel;
    memset(&send_request, 0, sizeof(send_request));
    send_request.endp = &endp[1];
    send_request.data = request_buffer;
    send_request.size = PG_PACKET;
    send_request.func = sent_done;
    sceKernelDcacheWritebackRange(request_buffer, PG_PACKET);
    if (api.send(&send_request) < 0 || wait_done(1, deadline) < 0 || send_request.retcode ||
        send_request.recvsize != PG_PACKET)
        goto cancel;
    for (unsigned stale = 0; stale < 4; ++stale)
    {
        if (wait_done(2, deadline) < 0 || receive_request.retcode ||
            receive_request.recvsize != PG_PACKET) goto cancel;
        sceKernelDcacheInvalidateRange(response_buffer, PG_PACKET);
        if (pg_decode(response_buffer, PG_PACKET, true) &&
            response_buffer[5] == request_buffer[5] &&
            pg_u16(response_buffer + 8) == pg_u16(request_buffer + 8))
        {
            memcpy(output, response_buffer, PG_PACKET);
            result = 0;
            goto unlock;
        }
        /* Drain a reply left by an earlier timed-out caller without requiring
           a cable reset or replaying a command with side effects. */
        receive_request.recvsize = receive_request.retcode = 0;
        sceKernelDcacheInvalidateRange(response_buffer, PG_PACKET);
        if (api.receive(&receive_request) < 0) goto cancel;
    }
cancel:
    api.cancel(&endp[1]);
    api.cancel(&endp[2]);
unlock:
    memset(request_buffer, 0, PG_PACKET);
    memset(response_buffer, 0, PG_PACKET);
    sceKernelSignalSema(mutex, 1);
done:
    pspSdkSetK1(k1);
    return result;
}
