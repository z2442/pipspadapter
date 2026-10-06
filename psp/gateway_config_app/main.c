#include "gateway_protocol.h"
#include <arpa/inet.h>
#include <pspctrl.h>
#include <pspdebug.h>
#include <pspdisplay.h>
#include <pspgu.h>
#include <pspkernel.h>
#include <pspnet.h>
#include <pspnet_apctl.h>
#include <pspnet_inet.h>
#include <pspnet_resolver.h>
#include <psputility.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
PSP_MODULE_INFO("Pico Gateway", 0, 1, 0);
PSP_MAIN_THREAD_ATTR(THREAD_ATTR_USER | THREAD_ATTR_VFPU);
PSP_HEAP_SIZE_KB(1024);
extern int picoGatewayExchange(const void *request, void *response, unsigned timeout_ms);
static volatile int running = 1;
static uint8_t response[PG_PACKET], status[152];
static uint16_t request_id;
static char message[96];
static unsigned gu_list[262144] __attribute__((aligned(16)));
static int exit_callback(int a, int b, void *p)
{
    (void)a;
    (void)b;
    (void)p;
    running = 0;
    return 0;
}
static int callback_thread(SceSize n, void *p)
{
    (void)n;
    (void)p;
    int cb = sceKernelCreateCallback("Exit", exit_callback, NULL);
    sceKernelRegisterExitCallback(cb);
    sceKernelSleepThreadCB();
    return 0;
}
static int call(unsigned command, const void *payload, unsigned len)
{
    uint8_t request[PG_PACKET];
    pg_encode(request, command, ++request_id, false, 0, payload, len);
    int result = picoGatewayExchange(request, response, 1000);
    memset(request, 0, sizeof(request));
    if (result < 0 || !pg_decode(response, PG_PACKET, true) || response[5] != command ||
        pg_u16(response + 8) != request_id)
    {
        snprintf(message, sizeof(message),
                 "Gateway unavailable. Check combined PRX, USB and Pico power.");
        return -1;
    }
    unsigned code = pg_u16(response + 12);
    static const char *names[] = {"Done",   "Invalid request", "Busy - try again", "Not found",
                                  "Failed", "Unsupported",     "Wi-Fi offline"};
    snprintf(message, sizeof(message), "%s", code < 7 ? names[code] : "Protocol error");
    return (int)code;
}
static void address(const char *label, uint32_t n)
{
    pspDebugScreenPrintf("%-10s %u.%u.%u.%u\n", label, (unsigned)(n >> 24),
                         (unsigned)((n >> 16) & 255), (unsigned)((n >> 8) & 255),
                         (unsigned)(n & 255));
}
static void refresh(void)
{
    if (call(PG_STATUS, NULL, 0) == 0 && pg_u16(response + 10) == sizeof(status))
        memcpy(status, response + PG_HEADER, sizeof(status));
    else
        memset(status, 0, sizeof(status));
}
static bool osk(char *out, unsigned limit, const char *prompt)
{
    unsigned short text[64] = {0}, initial[1] = {0}, description[64] = {0};
    for (unsigned i = 0; i < 63 && prompt[i]; ++i)
        description[i] = (unsigned char)prompt[i];
    SceUtilityOskData data;
    memset(&data, 0, sizeof(data));
    data.language = PSP_UTILITY_OSK_LANGUAGE_ENGLISH;
    data.inputtype =
        PSP_UTILITY_OSK_INPUTTYPE_LATIN_DIGIT | PSP_UTILITY_OSK_INPUTTYPE_LATIN_SYMBOL |
        PSP_UTILITY_OSK_INPUTTYPE_LATIN_LOWERCASE | PSP_UTILITY_OSK_INPUTTYPE_LATIN_UPPERCASE;
    data.lines = 1;
    data.desc = description;
    data.intext = initial;
    data.outtextlength = 64;
    data.outtext = text;
    data.outtextlimit = limit;
    SceUtilityOskParams params;
    memset(&params, 0, sizeof(params));
    params.base.size = sizeof(params);
    sceUtilityGetSystemParamInt(PSP_SYSTEMPARAM_ID_INT_LANGUAGE, &params.base.language);
    sceUtilityGetSystemParamInt(PSP_SYSTEMPARAM_ID_INT_UNKNOWN, &params.base.buttonSwap);
    params.base.graphicsThread = 17;
    params.base.accessThread = 19;
    params.base.fontThread = 18;
    params.base.soundThread = 16;
    params.datacount = 1;
    params.data = &data;
    sceGuInit();
    sceGuStart(GU_DIRECT, gu_list);
    sceGuDrawBuffer(GU_PSM_8888, (void *)0, 512);
    sceGuDispBuffer(480, 272, (void *)0x88000, 512);
    sceGuDepthBuffer((void *)0x110000, 512);
    sceGuOffset(2048 - 240, 2048 - 136);
    sceGuViewport(2048, 2048, 480, 272);
    sceGuScissor(0, 0, 480, 272);
    sceGuEnable(GU_SCISSOR_TEST);
    sceGuFinish();
    sceGuSync(0, 0);
    sceGuDisplay(GU_TRUE);
    bool started = sceUtilityOskInitStart(&params) >= 0, shutting = false;
    while (started)
    {
        sceGuStart(GU_DIRECT, gu_list);
        sceGuClearColor(0xff181818);
        sceGuClear(GU_COLOR_BUFFER_BIT);
        sceGuFinish();
        sceGuSync(0, 0);
        int state = sceUtilityOskGetStatus();
        if (state == PSP_UTILITY_DIALOG_VISIBLE)
            sceUtilityOskUpdate(1);
        if (state == PSP_UTILITY_DIALOG_QUIT && !shutting)
        {
            sceUtilityOskShutdownStart();
            shutting = true;
        }
        if (state == PSP_UTILITY_DIALOG_NONE)
            break;
        sceDisplayWaitVblankStart();
        sceGuSwapBuffers();
    }
    sceGuTerm();
    pspDebugScreenInit();
    sceDisplaySetFrameBuf((void *)0x04000000, 512, PSP_DISPLAY_PIXEL_FORMAT_8888,
                          PSP_DISPLAY_SETBUF_NEXTFRAME);
    bool ok = started && data.result != PSP_UTILITY_OSK_RESULT_CANCELLED;
    unsigned n = 0;
    for (; ok && n < limit && text[n]; n++)
    {
        if (text[n] > 127)
        {
            ok = false;
            break;
        }
        out[n] = (char)text[n];
    }
    out[n] = 0;
    memset(text, 0, sizeof(text));
    return ok;
}
struct Network
{
    char ssid[33];
    int16_t rssi;
    uint8_t security;
};
static struct Network networks[PG_WIFI_MAX];
static unsigned count, selection, slot, bt_selection;
static void wifi_results(void)
{
    refresh();
    count = status[2];
    if (count > PG_WIFI_MAX)
        count = PG_WIFI_MAX;
    for (unsigned i = 0; i < count; i++)
    {
        uint8_t index = i;
        if (call(PG_WIFI_RESULT, &index, 1) != 0 || pg_u16(response + 10) != 36)
        {
            count = i;
            break;
        }
        memcpy(networks[i].ssid, response + PG_HEADER, 33);
        networks[i].ssid[32] = 0;
        networks[i].rssi = (int16_t)pg_u16(response + PG_HEADER + 33);
        networks[i].security = response[PG_HEADER + 35];
    }
    if (selection >= count)
        selection = 0;
}
static bool wifi_connect(void)
{
    if (selection >= count)
        return false;
    struct Network *net = &networks[selection];
    char password[64] = {0};
    if (net->security == 1)
    {
        snprintf(message, sizeof(message), "WEP is unsupported. Select an open/WPA/WPA2 network.");
        return false;
    }
    if (net->security && !osk(password, 63, "Wi-Fi password"))
    {
        memset(password, 0, sizeof(password));
        return false;
    }
    uint8_t p[101] = {0};
    unsigned ssid = strlen(net->ssid), pass = strlen(password);
    p[0] = ssid;
    p[1] = pass;
    p[2] = net->security;
    memcpy(p + 3, net->ssid, ssid);
    memcpy(p + 3 + ssid, password, pass);
    bool accepted = call(PG_WIFI_CONNECT, p, 3 + ssid + pass) == 0;
    if (accepted)
        snprintf(message, sizeof(message),
                 "Connecting... successful credentials are saved automatically.");
    memset(p, 0, sizeof(p));
    memset(password, 0, sizeof(password));
    return accepted;
}
static char diagnostic[160];
static char test_host[64] = "example.com", test_path[64] = "/";
static void network_test(void)
{
    int modules[] = {PSP_NET_MODULE_COMMON, PSP_NET_MODULE_INET};
    for (unsigned i = 0; i < 2; i++)
        sceUtilityLoadNetModule(modules[i]);
    sceNetInit(128 * 1024, 42, 4096, 42, 4096);
    sceNetInetInit();
    sceNetApctlInit(0x4000, 42);
    sceNetResolverInit();
    int profile = -1;
    netData data;
    for (int i = 1; i <= 99; i++)
        if (sceUtilityCheckNetParam(i) == 0 &&
            sceUtilityGetNetParam(i, PSP_NETPARAM_SSID, &data) == 0 &&
            !strcmp(data.asString, "Hi-Speed USB"))
        {
            profile = i;
            break;
        }
    if (profile < 0)
    {
        snprintf(diagnostic, sizeof(diagnostic),
                 "Create a Hi-Speed USB profile in PSP network settings first.");
        goto cleanup;
    }
    if (sceNetApctlConnect(profile) < 0)
    {
        snprintf(diagnostic, sizeof(diagnostic), "PSP connection start failed.");
        goto cleanup;
    }
    unsigned deadline = sceKernelGetSystemTimeLow() + 30000000;
    int state = 0;
    while (running && (int)(sceKernelGetSystemTimeLow() - deadline) < 0)
    {
        sceNetApctlGetState(&state);
        if (state == 4)
            break;
        sceKernelDelayThread(100000);
    }
    if (state != 4)
    {
        snprintf(diagnostic, sizeof(diagnostic),
                 "PSP DHCP/connection failed. Check Pico Wi-Fi status.");
        goto disconnect;
    }
    char buffer[1024];
    int resolver = -1;
    struct in_addr addr;
    char hostname[64];
    memcpy(hostname, test_host, sizeof(hostname));
    unsigned port = 80;
    char *colon = strchr(hostname, ':');
    if (colon)
    {
        *colon++ = 0;
        char *end;
        unsigned long parsed = strtoul(colon, &end, 10);
        if (!*colon || *end || !parsed || parsed > 65535)
        {
            snprintf(diagnostic, sizeof(diagnostic), "Invalid HTTP port.");
            goto resolver_cleanup;
        }
        port = (unsigned)parsed;
    }
    bool dns_used = inet_aton(hostname, &addr) == 0;
    if (sceNetResolverCreate(&resolver, buffer, sizeof(buffer)) < 0 ||
        (dns_used && sceNetResolverStartNtoA(resolver, hostname, &addr, 3, 2) < 0))
    {
        snprintf(diagnostic, sizeof(diagnostic), "DNS lookup failed.");
        goto resolver_cleanup;
    }
    int sock = sceNetInetSocket(AF_INET, SOCK_STREAM, 0);
    struct SceNetInetTimeval timeout = {5, 0};
    struct sockaddr_in remote;
    memset(&remote, 0, sizeof(remote));
    remote.sin_family = AF_INET;
    remote.sin_port = htons(port);
    remote.sin_addr = addr;
    bool connected = false;
    if (sock >= 0 && sock < FD_SETSIZE)
    {
        int nonblocking = 1;
        sceNetInetSetsockopt(sock, SOL_SOCKET, SO_NONBLOCK, &nonblocking, sizeof(nonblocking));
        int result = sceNetInetConnect(sock, (struct sockaddr *)&remote, sizeof(remote));
        if (result == 0)
            connected = true;
        else
        {
            fd_set writable;
            FD_ZERO(&writable);
            FD_SET(sock, &writable);
            if (sceNetInetSelect(sock + 1, NULL, &writable, NULL, &timeout) > 0)
            {
                int error = -1;
                socklen_t length = sizeof(error);
                connected =
                    sceNetInetGetsockopt(sock, SOL_SOCKET, SO_ERROR, &error, &length) == 0 &&
                    error == 0;
            }
        }
        nonblocking = 0;
        sceNetInetSetsockopt(sock, SOL_SOCKET, SO_NONBLOCK, &nonblocking, sizeof(nonblocking));
        timeout.tv_sec = 5;
        timeout.tv_usec = 0;
        sceNetInetSetsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
        sceNetInetSetsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));
    }
    if (!connected)
    {
        snprintf(diagnostic, sizeof(diagnostic), "DNS passed; TCP connect failed.");
        if (sock >= 0)
            sceNetInetClose(sock);
        goto resolver_cleanup;
    }
    char request[256];
    int request_length =
        snprintf(request, sizeof(request),
                 "GET %s HTTP/1.0\r\nHost: %s\r\nConnection: close\r\n\r\n", test_path, test_host);
    int sent = 0;
    while (running && sent < request_length)
    {
        int n = (int)sceNetInetSend(sock, request + sent, request_length - sent, 0);
        if (n <= 0)
            break;
        sent += n;
    }
    uint64_t transfer_start = sceKernelGetSystemTimeWide();
    unsigned bytes = 0, body_bytes = 0, prefix_count = 0, marker = 0;
    uint32_t hash = 2166136261u;
    bool headers_done = false, http = false;
    char prefix[5] = {0};
    int n;
    while (running && bytes < 1024 * 1024 + 8192 &&
           (n = (int)sceNetInetRecv(sock, buffer, sizeof(buffer), 0)) > 0)
    {
        for (int i = 0; i < n; ++i)
        {
            unsigned char c = (unsigned char)buffer[i];
            if (prefix_count < 5)
            {
                prefix[prefix_count++] = (char)c;
                if (prefix_count == 5)
                    http = !memcmp(prefix, "HTTP/", 5);
            }
            if (headers_done)
            {
                hash = (hash ^ c) * 16777619u;
                ++body_bytes;
            }
            else
            {
                const char end[] = "\r\n\r\n";
                if (c == (unsigned char)end[marker])
                    ++marker;
                else
                    marker = c == '\r' ? 1 : 0;
                if (marker == 4)
                    headers_done = true;
            }
        }
        bytes += (unsigned)n;
    }
    uint64_t elapsed_us = sceKernelGetSystemTimeWide() - transfer_start;
    unsigned rate_kib = elapsed_us ? (unsigned)((uint64_t)body_bytes * 1000000 / elapsed_us / 1024) : 0;
    snprintf(diagnostic, sizeof(diagnostic), "%s/TCP passed. HTTP %s, %u B, %u KiB/s, FNV %08x.",
             dns_used ? "DNS" : "IP", http && headers_done ? "passed" : "failed", body_bytes, rate_kib,
             (unsigned)hash);
    sceNetInetClose(sock);
resolver_cleanup:
    if (resolver >= 0)
        sceNetResolverDelete(resolver);
disconnect:
    sceNetApctlDisconnect();
cleanup:
    sceNetResolverTerm();
    sceNetApctlTerm();
    sceNetInetTerm();
    sceNetTerm();
}
int main(void)
{
    int th = sceKernelCreateThread("ExitThread", callback_thread, 16, 0x1000, 0, NULL);
    if (th >= 0)
        sceKernelStartThread(th, 0, NULL);
    pspDebugScreenInit();
    sceCtrlSetSamplingCycle(0);
    sceCtrlSetSamplingMode(PSP_CTRL_MODE_ANALOG);
    unsigned screen = 0, menu = 0, previous = 0, last = 0;
    refresh();
    const char *items[] = {"Wi-Fi Setup",      "Connection Status",      "Network Statistics",
                           "Pair Controller",  "Controller 1",           "Controller 2",
                           "Firmware Version", "USBNet / Internet Test", "Disconnect Wi-Fi",
                           "Forget Wi-Fi",     "Save Configuration",     "Reboot Pico"};
    while (running)
    {
        unsigned now = sceKernelGetSystemTimeLow();
        if (now - last > 1000000)
        {
            if (screen == 1)
                wifi_results();
            else
                refresh();
            last = now;
        }
        pspDebugScreenClear();
        pspDebugScreenPrintf("PICO GATEWAY\n---------------------------------------------\n\n");
        if (screen == 0)
        {
            for (unsigned i = 0; i < sizeof(items) / sizeof(items[0]); i++)
                pspDebugScreenPrintf("%s %s\n", menu == i ? ">" : " ", items[i]);
        }
        else if (screen == 1)
        {
            pspDebugScreenPrintf("Wi-Fi Networks %s\n\n", status[1] ? "(scanning)" : "");
            unsigned first = selection >= 10 ? selection - 9 : 0;
            for (unsigned i = first; i < count && i < first + 10; i++)
                pspDebugScreenPrintf("%s %-25.25s %4d dBm %s\n", i == selection ? ">" : " ",
                                     networks[i].ssid, networks[i].rssi,
                                     networks[i].security == 0   ? "Open"
                                     : networks[i].security == 1 ? "WEP"
                                     : networks[i].security == 2 ? "WPA"
                                                                 : "WPA2");
            pspDebugScreenPrintf("\nX Connect   Triangle Rescan   O Back\n");
        }
        else if (screen == 2)
        {
            static const char *states[] = {"Disconnected", "Joining", "DHCP", "Connected",
                                           "Failed"};
            pspDebugScreenPrintf("Wi-Fi: %s\nSSID: %.32s\nRSSI: %d dBm\nSaved: %s\n",
                                 status[0] < 5 ? states[status[0]] : "Unknown", status + 6,
                                 (int16_t)pg_u16(status + 4), status[3] ? "yes" : "no");
            address("IP", pg_u32(status + 40));
            address("Gateway", pg_u32(status + 44));
            address("DNS", pg_u32(status + 48));
        }
        else if (screen == 3)
        {
            if (call(PG_STATS, NULL, 0) == 0 && pg_u16(response + 10) == 68)
            {
                const char *labels[] = {"USB RX frames",     "USB TX frames",    "Drops/malformed",
                                        "USB errors",        "Wi-Fi RX packets", "Wi-Fi TX packets",
                                        "TCP sessions",      "UDP mappings",     "ICMP mappings",
                                        "ARP replies",       "DHCP replies",     "USB event max us",
                                        "BT process max us", "Heap used bytes",  "Heap peak bytes",
                                        "lwIP heap peak",    "Pbuf pool peak"};
                for (unsigned i = 0; i < sizeof(labels) / sizeof(labels[0]); i++)
                    pspDebugScreenPrintf("%-23s %u\n", labels[i],
                                         (unsigned)pg_u32(response + PG_HEADER + 4 * i));
            }
        }
        else if (screen == 4)
        {
            pspDebugScreenPrintf(
                "Pair into controller %u\n\nPut the controller in Bluetooth pairing mode.\n\nX "
                "Pair selected/next controller   Square Change slot\nTriangle Scan   O "
                "Cancel/Back\n\nDiscovery: %s, %u devices\n",
                slot + 1, status[54] ? "active" : "idle", status[55]);
            for (unsigned i = bt_selection >= 6 ? bt_selection - 5 : 0;
                 i < status[55] && i < (bt_selection >= 6 ? bt_selection + 1 : 6); i++)
            {
                uint8_t index = i;
                if (call(PG_BT_RESULT, &index, 1) == 0 && pg_u16(response + 10) == 47)
                    pspDebugScreenPrintf("%s %.26s [%02x:%02x:%02x:%02x:%02x:%02x]\n",
                                         i == bt_selection ? ">" : " ", response + PG_HEADER + 7,
                                         response[16], response[17], response[18], response[19],
                                         response[20], response[21]);
            }
        }
        else if (screen == 5)
        {
            const uint8_t *s = status + 56 + slot * 48;
            pspDebugScreenPrintf("Controller %u\n\n%.39s\nAssigned: %s   Connected: %s\n\nSquare: "
                                 "Forget   Triangle: Swap assignment\n",
                                 slot + 1, s + 8, s[0] ? "yes" : "no", s[1] ? "yes" : "no");
        }
        else if (screen == 6)
        {
            if (call(PG_VERSION_GET, NULL, 0) == 0)
                pspDebugScreenPrintf("Firmware: %.*s\nProtocol: %u\n", (int)pg_u16(response + 10),
                                     response + PG_HEADER, PG_VERSION);
        }
        else if (screen == 7)
            pspDebugScreenPrintf("USBNet: %s\nRemoteJoy: %s\n\nX Test HTTP via Hi-Speed "
                                 "USB\nSquare Set HTTP host:port and path\n\n%s\n",
                                 status[52] ? "mounted" : "unavailable",
                                 status[53] ? "connected" : "unavailable", diagnostic);
        pspDebugScreenPrintf("\n%.90s\n\nO Back    HOME Exit\n", message);
        SceCtrlData pad;
        sceCtrlPeekBufferPositive(&pad, 1);
        unsigned pressed = pad.Buttons & ~previous;
        previous = pad.Buttons;
        if (pressed & PSP_CTRL_CIRCLE)
        {
            if (screen == 4)
                call(PG_BT_CANCEL, NULL, 0);
            screen = 0;
        }
        if (screen == 0)
        {
            if (pressed & PSP_CTRL_UP)
                menu = (menu + sizeof(items) / sizeof(items[0]) - 1) %
                       (sizeof(items) / sizeof(items[0]));
            if (pressed & PSP_CTRL_DOWN)
                menu = (menu + 1) % (sizeof(items) / sizeof(items[0]));
            if (pressed & PSP_CTRL_CROSS)
            {
                if (menu == 0)
                {
                    screen = 1;
                    selection = 0;
                    call(PG_WIFI_SCAN, NULL, 0);
                    wifi_results();
                }
                else if (menu == 1)
                    screen = 2;
                else if (menu == 2)
                    screen = 3;
                else if (menu == 3)
                {
                    screen = 4;
                    slot = 0;
                    call(PG_BT_SCAN, NULL, 0);
                }
                else if (menu == 4 || menu == 5)
                {
                    screen = 5;
                    slot = menu - 4;
                }
                else if (menu == 6)
                    screen = 6;
                else if (menu == 7)
                    screen = 7;
                else
                    call(menu == 8    ? PG_WIFI_DISCONNECT
                         : menu == 9  ? PG_WIFI_FORGET
                         : menu == 10 ? PG_SAVE
                                      : PG_REBOOT,
                         NULL, 0);
            }
        }
        else if (screen == 1)
        {
            if (count && pressed & PSP_CTRL_UP)
                selection = (selection + count - 1) % count;
            if (count && pressed & PSP_CTRL_DOWN)
                selection = (selection + 1) % count;
            if (pressed & PSP_CTRL_TRIANGLE)
                call(PG_WIFI_SCAN, NULL, 0);
            if ((pressed & PSP_CTRL_CROSS) && wifi_connect())
                screen = 2;
        }
        else if (screen == 4)
        {
            if (status[55] && (pressed & PSP_CTRL_UP))
                bt_selection = (bt_selection + status[55] - 1) % status[55];
            if (status[55] && (pressed & PSP_CTRL_DOWN))
                bt_selection = (bt_selection + 1) % status[55];
            if (pressed & PSP_CTRL_SQUARE)
                slot = 1 - slot;
            if (pressed & PSP_CTRL_TRIANGLE)
                call(PG_BT_SCAN, NULL, 0);
            if (pressed & PSP_CTRL_CROSS)
            {
                uint8_t selected[7] = {slot};
                uint8_t index = bt_selection;
                if (index < status[55] && call(PG_BT_RESULT, &index, 1) == 0 &&
                    pg_u16(response + 10) == 47)
                {
                    memcpy(selected + 1, response + PG_HEADER, 6);
                    call(PG_BT_PAIR, selected, 7);
                }
                else
                    call(PG_BT_PAIR, selected, 1);
            }
        }
        else if (screen == 5)
        {
            uint8_t selected = slot;
            if (pressed & PSP_CTRL_SQUARE)
                call(PG_BT_FORGET, &selected, 1);
            if (pressed & PSP_CTRL_TRIANGLE)
            {
                uint8_t p[2] = {slot, 1 - slot};
                call(PG_BT_ASSIGN, p, 2);
            }
        }
        else if (screen == 7 && (pressed & PSP_CTRL_SQUARE))
        {
            char host[64] = {0}, path[64] = {0};
            if (osk(host, 63, "HTTP host or IP (optional :port)") &&
                osk(path, 63, "HTTP path, starting with /"))
            {
                bool valid = host[0] && path[0] == '/';
                for (unsigned i = 0; host[i]; ++i)
                    if (!((host[i] >= 'a' && host[i] <= 'z') ||
                          (host[i] >= 'A' && host[i] <= 'Z') ||
                          (host[i] >= '0' && host[i] <= '9') || host[i] == '.' || host[i] == '-' ||
                          host[i] == ':'))
                        valid = false;
                for (unsigned i = 0; path[i]; ++i)
                    if ((unsigned char)path[i] <= 32)
                        valid = false;
                if (valid)
                {
                    memcpy(test_host, host, 64);
                    memcpy(test_path, path, 64);
                    snprintf(message, sizeof(message), "HTTP target saved for this session.");
                }
                else
                    snprintf(message, sizeof(message), "Invalid HTTP host/path.");
            }
        }
        else if (screen == 7 && pressed & PSP_CTRL_CROSS)
        {
            pspDebugScreenPrintf("Testing network... up to 30 seconds.\n");
            network_test();
        }
        sceDisplayWaitVblankStart();
        sceKernelDelayThread(100000);
    }
    sceKernelExitGame();
    return 0;
}
