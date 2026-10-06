/* Adapted from pspkit-usbnet, MIT; see gateway_licenses. */
#include <pspkernel.h>
#include <pspusb.h>
#include <pspusbbus.h>
#include <pspinit.h>
#include <systemctrl.h>
#include <string.h>

#include "usbnet.h"

/* Managed function: global activation belongs exclusively to RemoteJoy. */
#include "gateway_usbnet.h"
/* Preserve RemoteJoy's ability to load usb.prx before resolving USB exports. */
static struct GatewayUsbApi g_api;
#define sceUsbStart g_api.start
#define sceUsbStop g_api.stop
#define sceUsbGetState g_api.get_state
#define sceUsbbdRegister g_api.register_driver
#define sceUsbbdUnregister g_api.unregister_driver
#define sceUsbbdReqSend g_api.send
#define sceUsbbdReqRecv g_api.receive
#define sceUsbbdReqCancelAll g_api.cancel

#define DRIVER "UsbnetDriver"
#define USB_PID 0x1c9         /* as PSPLink activates the bus */
#define FRAME_MAX 1514
#define BATCH (4 * 1024)     /* one transfer, either way */

/* ---- the USB function, laid out the way PSPLink's usbhostfs does ---- */

static struct DeviceDescriptor devdesc = {
    .bLength = 18, .bDescriptorType = 1, .bcdUSB = 0x200,
    .bMaxPacketSize = 64, .bcdDevice = 0x100, .bNumConfigurations = 1,
};
static struct ConfigDescriptor confdesc = {
    .bLength = 9, .bDescriptorType = 2, .wTotalLength = 9 + 9 + 2 * 7,
    .bNumInterfaces = 1, .bConfigurationValue = 1, .bmAttributes = 0xC0,
};
static struct InterfaceDescriptor interdesc = {
    .bLength = 9, .bDescriptorType = 4, .bNumEndpoints = 2, .bInterfaceClass = 0xFD,
};
static struct EndpointDescriptor endpdesc[2] = { /* the bus driver numbers them */
    { .bLength = 7, .bDescriptorType = 5, .bEndpointAddress = 0x81, .bmAttributes = 2 },
    { .bLength = 7, .bDescriptorType = 5, .bEndpointAddress = 0x02, .bmAttributes = 2 },
};
static unsigned char strp[] = { 0x8, 0x3, 'P', 0, 'S', 0, 'P', 0 };
static struct UsbEndpoint endp[3] = { { 0, 0, 0 }, { 1, 0, 0 }, { 2, 0, 0 } }; /* control, IN, OUT */
static struct UsbInterface intp = { 0xFFFFFFFF, 0, 1 };
static struct UsbData usbdata[2]; /* high speed, full speed */
static struct UsbDriver driver;

static int usb_start(int size, void *p)
{
    int i;

    memset(usbdata, 0, sizeof usbdata);
    for (i = 0; i < 2; i++) {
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

/* ---- state ---- */

enum { EV_RECEIVED = 1, EV_DETACHED = 2, EV_STOP = 4, EV_LINK_UP = 8, EV_LINK_DOWN = 16 };

static SceUID event = -1, thid = -1;
/* Its own flag: the receiving thread's wait clears every bit of "event"
 * when it wakes, and would take a "sent" meant for the sender with it. */
static SceUID sent = -1;
static int on_bus;      /* our driver is started on the bus */
static int initialized, network_started, driver_started;
static int registered, armed;

static unsigned char in[BATCH] __attribute__((aligned(64)));
static unsigned char out[BATCH] __attribute__((aligned(64)));
static int fill;        /* bytes of "out" built so far */
static struct UsbdDeviceReq rx_req, tx_req;

/* ---- what the bus driver calls, in interrupt context ---- */

static int usb_request(int arg1, int arg2, struct DeviceRequest *req)
{
    return -1; /* no class or vendor requests */
}

static int usb_nothing(int arg1, int arg2, int arg3)
{
    return 0;
}

static int usb_detach(int arg1, int arg2, int arg3)
{
    sceKernelSetEventFlag(event, EV_DETACHED);
    return 0;
}

static int rx_done(struct UsbdDeviceReq *r, int arg2, int arg3)
{
    sceKernelSetEventFlag(event, EV_RECEIVED);
    return 0;
}

static int tx_done(struct UsbdDeviceReq *r, int arg2, int arg3)
{
    sceKernelSetEventFlag(sent, 1);
    return 0;
}

static struct UsbDriver driver = {
    DRIVER, 3, endp, &intp, NULL, NULL, NULL, NULL, (struct StringDescriptor *)strp,
    usb_request, usb_nothing, (void *)usb_nothing, usb_detach, 0, usb_start, (void *)usb_nothing, NULL,
};

/* ---- transfers ---- */

static void arm_receive(void)
{
    sceKernelDcacheInvalidateRange(in, sizeof in);
    memset(&rx_req, 0, sizeof rx_req);
    rx_req.endp = &endp[2];
    rx_req.data = in;
    rx_req.size = sizeof in;
    rx_req.func = rx_done;
    armed = sceUsbbdReqRecv(&rx_req) >= 0;
}

static void disarm(void)
{
    if (armed)
        sceUsbbdReqCancelAll(&endp[2]);
    armed = 0;
}

unsigned char *tx_reserve(void)
{
    return fill + 2 + FRAME_MAX <= BATCH - 4 ? out + fill + 2 : NULL;
}

void tx_commit(int len)
{
    out[fill] = len;
    out[fill + 1] = len >> 8;
    fill += 2 + len;
}

void tx_flush(void)
{
    SceUInt timeout = 1000 * 1000;
    u32 bits;
    int len = fill;

    fill = 0;
    if (!len)
        return;
    if (len % 64 == 0) /* a transfer ends in a short packet: a zero length does it */
        out[len] = out[len + 1] = 0, len += 2;
    sceKernelDcacheWritebackRange(out, (len + 63) & ~63);
    memset(&tx_req, 0, sizeof tx_req);
    tx_req.endp = &endp[1];
    tx_req.data = out;
    tx_req.size = len;
    tx_req.func = tx_done;
    sceKernelClearEventFlag(sent, 0);
    if (sceUsbbdReqSend(&tx_req) < 0 ||
        sceKernelWaitEventFlag(sent, 1, PSP_EVENT_WAITOR | PSP_EVENT_WAITCLEAR, &bits, &timeout) < 0)
        sceUsbbdReqCancelAll(&endp[1]); /* nobody listening: the stack sends again */
}

/* ---- the bus ---- */

static int connected(void)
{
    return sceUsbGetState() & PSP_USB_CONNECTION_ESTABLISHED;
}

/* Network link changes never change the composite device or global bus. */
static void bus_up(void) { }
static void bus_down(int for_good)
{
    (void)for_good;
    disarm();
}

/* In the XMB a cable going in starts the "USB Connection" by itself (the
 * setting "USB Auto Connect"), and the cable to the gateway is always in:
 * that would take the port from under a connection. Sony's bus driver
 * tells the XMB about the cable through one callback; while this module is
 * loaded it is not told. "USB Connection" chosen by hand works as ever. */
static int cable_not_told(SceUID callback, int state)
{
    return 0;
}

void gateway_usb_autoconnect(int told)
{
    SceModule *usb = sceKernelFindModuleByName("sceUSB_Driver");
    u32 notify = sctrlHENFindFunction("sceThreadManager", "ThreadManForKernel", 0xC11BA8C4);

    if (usb && notify && sceKernelInitKeyConfig() == PSP_INIT_KEYCONFIG_VSH)
        sctrlHookImportByNID(usb, "ThreadManForKernel", 0xC11BA8C4, told ? (void *)notify : cable_not_told);
}

void usbnet_link(int up)
{
    sceKernelSetEventFlag(event, up ? EV_LINK_UP : EV_LINK_DOWN);
}

static int cable_thread(SceSize size, void *argp)
{
    for (;;) {
        /* Armed, or off the bus, only an event wakes this up. On the bus
         * with the cable out it looks once a second for the PC. */
        SceUInt timeout = 1000 * 1000;
        u32 bits = 0;

        if (on_bus && !armed && connected())
            arm_receive();
        if (sceKernelWaitEventFlag(event, 0xff, PSP_EVENT_WAITOR | PSP_EVENT_WAITCLEAR, &bits,
                                   on_bus && !armed ? &timeout : NULL) < 0)
            continue;
        if (bits & EV_STOP)
            break;
        if (bits & EV_LINK_DOWN)
            bus_down(0);
        if (bits & EV_LINK_UP)
            bus_up();
        if (bits & EV_DETACHED) {
            disarm();
        } else if ((bits & EV_RECEIVED) && armed && on_bus) {
            int n = rx_req.retcode == 0 ? rx_req.recvsize : 0, at = 0;

            armed = 0;
            if (n < 0 || n > BATCH) n = 0;
            sceKernelDcacheInvalidateRange(in, sizeof in);
            while (at + 2 <= n) { /* the frames of this transfer */
                int len = in[at] | in[at + 1] << 8;
                if (len == 0 || at + 2 + len > n)
                    break;
                net_receive(in + at + 2, len);
                at += 2 + len;
            }
        }
    }
    return 0;
}

int gateway_usbnet_start(const struct GatewayUsbApi *api)
{
    if (initialized) return 0;
    if (!api || !api->start || !api->stop || !api->get_state || !api->register_driver ||
        !api->unregister_driver || !api->send || !api->receive || !api->cancel) return -1;
    g_api = *api;
    if (net_present()) return -1;
    event = sceKernelCreateEventFlag("usbnet", 0x200, 0, NULL);
    sent = sceKernelCreateEventFlag("usbnet_sent", 0, 0, NULL);
    thid = sceKernelCreateThread("usbnet", cable_thread, 16, 0x4000, 0, NULL);
    if (event < 0 || sent < 0 || thid < 0) goto fail;
    registered = sceUsbbdRegister(&driver) >= 0;
    if (!registered) goto fail;
    if (sceUsbStart(DRIVER, 0, NULL) < 0) goto fail;
    driver_started = 1;
    on_bus = 1;
    if (sceKernelStartThread(thid, 0, NULL) < 0) goto fail;
    if (net_start() < 0) goto fail;
    network_started = initialized = 1;
    return 0;
fail:
    gateway_usbnet_stop();
    return -1;
}

/* Called by the owner before stopping RemoteJoy's USB function. */
void gateway_usbnet_stop(void)
{
    SceUInt timeout = 2 * 1000 * 1000;
    if (network_started) {
        net_stop();
        network_started = 0;
    }
    if (thid >= 0) {
        if (event >= 0) sceKernelSetEventFlag(event, EV_STOP);
        sceKernelWaitThreadEnd(thid, &timeout);
        sceKernelTerminateDeleteThread(thid);
        thid = -1;
    }
    disarm();
    if (driver_started) {
        sceUsbbdReqCancelAll(&endp[1]);
        sceUsbStop(DRIVER, 0, NULL);
        driver_started = 0;
    }
    if (registered) {
        sceUsbbdUnregister(&driver);
        registered = 0;
    }
    if (event >= 0) sceKernelDeleteEventFlag(event);
    if (sent >= 0) sceKernelDeleteEventFlag(sent);
    event = sent = -1;
    on_bus = initialized = fill = 0;
}
