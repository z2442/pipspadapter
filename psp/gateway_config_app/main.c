#include "gateway_protocol.h"
#include "ui.h"
#include <pspaudio.h>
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
static bool available, audio_supported;
static uint8_t audio[80], audio_diagnostics[56], plugin_status[40];
static bool have_plugin_status;
static bool have_audio_diagnostics;
static uint32_t stats[17];
static char firmware[64] = "Unknown";
struct BtDevice { uint8_t address[6]; int8_t rssi; char name[40]; };
static struct BtDevice controllers[PG_BT_MAX], headphones[PG_AUDIO_MAX];
static unsigned controller_count, headphone_count, headphone_selection;
static bool query(unsigned cmd, const void *p, unsigned n, void *out, unsigned size)
{
    char previous[sizeof(message)];
    memcpy(previous, message, sizeof(message));
    bool ok = call(cmd, p, n) == PG_OK && pg_u16(response + 10) == size;
    if (ok && size) memcpy(out, response + PG_HEADER, size);
    memcpy(message, previous, sizeof(message));
    return ok;
}
static void refresh(void)
{
    have_plugin_status = query(PG_PLUGIN_STATUS, NULL, 0, plugin_status, sizeof(plugin_status));
    available = query(PG_STATUS, NULL, 0, status, sizeof(status));
    if (!available) { memset(status, 0, sizeof(status)); return; }
    status[38] = status[103] = status[151] = 0;
}
static void ip_text(char *out, unsigned size, uint32_t n)
{
    snprintf(out, size, "%u.%u.%u.%u", (unsigned)(n >> 24),
        (unsigned)((n >> 16) & 255), (unsigned)((n >> 8) & 255), (unsigned)(n & 255));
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
    ui_init();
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
        uint8_t result[36];
        if (!query(PG_WIFI_RESULT, &index, 1, result, sizeof(result)))
        {
            count = i;
            break;
        }
        memcpy(networks[i].ssid, result, 33);
        networks[i].ssid[32] = 0;
        networks[i].rssi = (int16_t)pg_u16(result + 33);
        networks[i].security = result[35];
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
static void bt_results(bool is_audio)
{
    unsigned *total = is_audio ? &headphone_count : &controller_count;
    struct BtDevice *devices = is_audio ? headphones : controllers;
    unsigned reported = is_audio ? audio[4] : status[55];
    unsigned limit = is_audio ? PG_AUDIO_MAX : PG_BT_MAX;
    if (reported > limit) reported = limit;
    *total = 0;
    for (unsigned i = 0; i < reported; ++i) {
        uint8_t index = i, data[47];
        if (!query(is_audio ? PG_AUDIO_RESULT : PG_BT_RESULT, &index, 1, data, sizeof(data))) break;
        memcpy(devices[i].address, data, 6);
        devices[i].rssi = (int8_t)data[6];
        memcpy(devices[i].name, data + 7, 40); devices[i].name[39] = 0;
        ++*total;
    }
    if (is_audio && headphone_selection >= *total) headphone_selection = 0;
    if (!is_audio && bt_selection >= *total) bt_selection = 0;
}
static SceUID tone_thread = -1;
static volatile int tone_active, tone_error, tone_finished;
static volatile unsigned tone_blocks, tone_stage;
static int test_tone(SceSize n, void *p)
{
    (void)n; (void)p;
    tone_stage = 1;
    int ch = sceAudioChReserve(PSP_AUDIO_NEXT_CHANNEL, 1024, PSP_AUDIO_FORMAT_STEREO);
    if (ch < 0) tone_error = ch;
    else {
        int16_t samples[2048] __attribute__((aligned(64)));
        unsigned phase = 0;
        tone_stage = 2;
        for (unsigned block = 0; block < 129 && running; ++block) {
            for (unsigned i = 0; i < 1024; ++i) {
                int value = phase < 50 ? (int)phase * 192 - 4800 : 14400 - (int)phase * 192;
                samples[i * 2] = samples[i * 2 + 1] = value;
                phase = (phase + 1) % 100;
            }
            int result = sceAudioOutputBlocking(ch, 0x6000, samples);
            if (result < 0) { tone_error = result; break; }
            ++tone_blocks;
        }
        int result = sceAudioChRelease(ch);
        if (!tone_error && result < 0) { tone_stage = 3; tone_error = result; }
    }
    tone_finished = 1;
    tone_active = 0;
    return 0;
}
static void play_tone(void)
{
    if (tone_active) return;
    if (tone_thread >= 0) { sceKernelWaitThreadEnd(tone_thread, NULL); sceKernelDeleteThread(tone_thread); }
    tone_error = tone_finished = 0; tone_blocks = tone_stage = 0;
    tone_thread = sceKernelCreateThread("HeadphoneTest", test_tone, 32, 0x3000, PSP_THREAD_ATTR_USER, NULL);
    tone_active = tone_thread >= 0;
    if (tone_thread < 0) { tone_error = tone_thread; tone_finished = 1; }
    else {
        int result = sceKernelStartThread(tone_thread, 0, NULL);
        if (result < 0) {
            tone_error = result; tone_finished = 1; tone_active = 0;
            sceKernelDeleteThread(tone_thread); tone_thread = -1;
        }
    }
    snprintf(message, sizeof(message), "%s", tone_active ? "Playing a three-second tone on the selected output." : "Could not start test tone.");
}
static void update(unsigned screen)
{
    refresh();
    if (!available) return;
    if (screen == 1) wifi_results();
    if (screen == 4) bt_results(false);
    if (screen == 0 || screen == 8 || screen == 9) {
        audio_supported = query(PG_AUDIO_STATUS, NULL, 0, audio, sizeof(audio));
        if (!audio_supported) memset(audio, 0, sizeof(audio));
        audio[53] = 0;
        have_audio_diagnostics = audio_supported && query(PG_AUDIO_DIAGNOSTICS, NULL, 0, audio_diagnostics, sizeof(audio_diagnostics));
        if (screen == 9 && audio_supported) bt_results(true);
    }
    if (screen == 3) {
        uint8_t data[68];
        if (query(PG_STATS, NULL, 0, data, sizeof(data)))
            for (unsigned i = 0; i < 17; ++i) stats[i] = pg_u32(data + i * 4);
    }
    if (screen == 6) {
        char previous[sizeof(message)]; memcpy(previous, message, sizeof(message));
        if (call(PG_VERSION_GET, NULL, 0) == PG_OK) {
            unsigned n = pg_u16(response + 10); if (n >= sizeof(firmware)) n = sizeof(firmware) - 1;
            memcpy(firmware, response + PG_HEADER, n); firmware[n] = 0;
        }
        memcpy(message, previous, sizeof(message));
    }
}
int main(void)
{
    int th = sceKernelCreateThread("ExitThread", callback_thread, 16, 0x1000, 0, NULL);
    if (th >= 0) sceKernelStartThread(th, 0, NULL);
    ui_init();
    sceCtrlSetSamplingCycle(0); sceCtrlSetSamplingMode(PSP_CTRL_MODE_ANALOG);
    unsigned screen = 0, menu = 0, system_selection = 0, stats_page = 0, previous = 0, last = 0;
    int confirm = -1;
    static const char *wifi_states[] = {"Disconnected", "Joining", "Getting IP", "Connected", "Failed"};
    static const char *audio_states[] = {"No headphones", "Saved / offline", "Pairing / connecting", "Connected", "Stream ready", "Connection failed"};
    static const char *system_items[] = {"Connection status", "Network statistics", "Firmware version",
        "Disconnect Wi-Fi", "Forget Wi-Fi", "Save Wi-Fi", "Reboot Pico"};
    static const unsigned system_screens[] = {2, 3, 6};
    update(0);
    last = sceKernelGetSystemTimeLow();
    while (running) {
        unsigned now = sceKernelGetSystemTimeLow();
        if (now - last >= 1000000) { update(screen); last = sceKernelGetSystemTimeLow(); }
        char detail[64], value[64];
        const char *hint = "O Back   HOME Exit";
        ui_begin("PICO GATEWAY", screen == 0 ? "Your PSP, connected." :
            screen == 1 ? "WI-FI / Choose a network" : screen == 2 ? "NETWORK / Connection status" :
            screen == 3 ? "NETWORK / Live statistics" : screen == 4 ? "CONTROLLERS / Pair a device" :
            screen == 5 ? "CONTROLLERS / Player slots" : screen == 6 ? "SYSTEM / Firmware" :
            screen == 7 ? "DIAGNOSTICS / Internet test" : screen == 8 ? "AUDIO / Bluetooth headphones" :
            screen == 9 ? "AUDIO / Find headphones" : screen == 10 ? "SYSTEM / Settings" :
            "CONTROLLERS / Choose a player", available);
        if (confirm >= 0) {
            ui_empty("Confirm this change", confirm == 20 ? "Forget headphones and their Bluetooth bond?" :
                confirm == 21 ? "Forget this controller and its Bluetooth bond?" : system_items[confirm]);
            hint = "X Confirm   O Cancel";
        } else if (screen == 0) {
            ui_card(0, menu == 0, "Wi-Fi", status[0] == 3 ? (char *)status + 6 : "Set up internet", 0);
            snprintf(detail, sizeof(detail), "%u / 2 connected", !!status[57] + !!status[105]);
            ui_card(1, menu == 1, "Controllers", detail, 1);
            ui_card(2, menu == 2, "Headphones", !audio_supported ? "Update firmware" :
                audio[1] && audio[0] == 4 ? "Bluetooth audio" : "Pair & route audio", 2);
            ui_card(3, menu == 3, "Connection", status[0] < 5 ? wifi_states[status[0]] : "Unknown", 3);
            ui_card(4, menu == 4, "Internet test", "Check your gateway", 4);
            ui_card(5, menu == 5, "System", "Settings & stats", 5);
            hint = "D-pad Select   X Open   HOME Exit";
        } else if (!available) {
            ui_empty("Pico is unavailable", "Check Pico power, USB cable and the combined plugin.");
        } else if (screen == 1) {
            unsigned first = selection >= 6 ? selection - 5 : 0;
            if (!count) ui_empty(status[1] ? "Looking for Wi-Fi..." : "No networks found", "Triangle scans again. Keep the Pico near your router.");
            for (unsigned i = first; i < count && i < first + 6; ++i) {
                snprintf(detail, sizeof(detail), "%d dBm  %s", networks[i].rssi,
                    !networks[i].security ? "Open" : networks[i].security == 1 ? "WEP" : "WPA/WPA2");
                ui_row(i - first, i == selection, networks[i].ssid, detail);
            }
            hint = "X Connect   Triangle Scan   O Back";
        } else if (screen == 2) {
            ui_value(0, "Wi-Fi", status[0] < 5 ? wifi_states[status[0]] : "Unknown");
            ui_value(1, "Network", (char *)status + 6);
            snprintf(value, sizeof(value), "%d dBm / %s", (int16_t)pg_u16(status + 4), status[3] ? "Saved" : "Not saved");
            ui_value(2, "Signal / credentials", value);
            ip_text(value, sizeof(value), pg_u32(status + 40)); ui_value(3, "IP address", value);
            ip_text(value, sizeof(value), pg_u32(status + 44)); ui_value(4, "Gateway", value);
            ip_text(value, sizeof(value), pg_u32(status + 48)); ui_value(5, "DNS server", value);
        } else if (screen == 3) {
            static const char *labels[] = {"USB RX frames", "USB TX frames", "Drops / malformed", "USB errors",
                "Wi-Fi RX packets", "Wi-Fi TX packets", "TCP sessions", "UDP mappings", "ICMP mappings", "ARP replies",
                "DHCP replies", "USB event max us", "BT process max us", "Heap bytes", "Heap peak bytes", "lwIP heap peak", "Pbuf pool peak"};
            for (unsigned i = stats_page * 6; i < 17 && i < stats_page * 6 + 6; ++i) {
                snprintf(value, sizeof(value), "%u", (unsigned)stats[i]); ui_value(i % 6, labels[i], value);
            }
            hint = "Left/Right Statistics page   O Back";
        } else if (screen == 4 || screen == 9) {
            bool headphones_screen = screen == 9;
            struct BtDevice *devices = headphones_screen ? headphones : controllers;
            unsigned total = headphones_screen ? headphone_count : controller_count;
            unsigned selected = headphones_screen ? headphone_selection : bt_selection;
            unsigned first = selected >= 5 ? selected - 4 : 0;
            snprintf(detail, sizeof(detail), "%s / %u devices found", headphones_screen ?
                audio[3] ? audio[76] == 2 ? "Fetching device names" : "Scanning nearby devices" : "Nearby Bluetooth devices" :
                slot ? "Pair to Player 2" : "Pair to Player 1", total);
            ui_text(28, 56, UI_MUTED, "%s", detail);
            if (!total) ui_empty(headphones_screen && audio[3] ? "Finding nearby Bluetooth devices..." : "Put your device in pairing mode", "Buds Live: wear both buds and hold both touchpads.");
            for (unsigned i = first; i < total && i < first + 5; ++i) {
                snprintf(detail, sizeof(detail), "%02X:%02X:%02X:%02X:%02X:%02X", devices[i].address[0], devices[i].address[1], devices[i].address[2], devices[i].address[3], devices[i].address[4], devices[i].address[5]);
                ui_device(i - first, selected == i, devices[i].name, devices[i].address, devices[i].rssi);
            }
            hint = headphones_screen ? "X Pair   Triangle Scan   O Cancel / Back" : "X Pair   Square Player   Triangle Scan   O Cancel";
        } else if (screen == 11) {
            for (unsigned i = 0; i < 2; ++i) {
                uint8_t *s = status + 56 + i * 48;
                snprintf(detail, sizeof(detail), "Player %u", i + 1);
                ui_card(i, slot == i, detail, s[1] ? "Connected" : s[0] ? "Saved / offline" : "No controller", 1);
            }
            ui_text(28, 158, UI_MUTED, "X View player   Triangle Pair a controller");
            hint = "Left/Right Player   X Open   Triangle Pair   O Back";
        } else if (screen == 5) {
            const uint8_t *s = status + 56 + slot * 48;
            snprintf(value, sizeof(value), "Player %u", slot + 1); ui_value(0, "Assignment", value);
            ui_value(1, "Device", s[0] ? (char *)s + 8 : "No controller");
            ui_value(2, "Connection", s[1] ? "Connected" : s[0] ? "Saved / offline" : "Not paired");
            snprintf(value, sizeof(value), "%02X:%02X:%02X:%02X:%02X:%02X", s[2], s[3], s[4], s[5], s[6], s[7]);
            ui_value(3, "Bluetooth address", s[0] ? value : "--");
            hint = "X Pair   Square Forget   Triangle Swap player   O Back";
        } else if (screen == 6) {
            ui_value(0, "Pico firmware", firmware);
            snprintf(value, sizeof(value), "%u", PG_VERSION); ui_value(1, "Config protocol", value);
            ui_value(2, "Companion app", "Pico Gateway 1.5.6");
            ui_value(3, "Update files", "PRX + UF2 + EBOOT.PBP");
            if (have_plugin_status) {
                snprintf(value, sizeof(value), "RemoteJoy %u.%u.%u", plugin_status[0], plugin_status[1], plugin_status[2]);
                ui_value(4, "Combined audio PRX", value);
            } else ui_value(4, "Combined audio PRX", "Version unavailable");
        } else if (screen == 7) {
            ui_value(0, "USB networking", status[52] ? "Mounted" : "Unavailable");
            ui_value(1, "Controller link", status[53] ? "Connected" : "Unavailable");
            ui_text(28, 119, UI_TEXT, "Target: %.51s", test_host);
            ui_text(28, 138, UI_MUTED, "%.61s", diagnostic);
            ui_text(28, 151, UI_MUTED, "%.61s", strlen(diagnostic) > 61 ? diagnostic + 61 : "");
            ui_text(28, 174, UI_MUTED, "Use a Hi-Speed USB profile with automatic IP / DNS.");
            hint = "X Run test   Square Change target   O Back";
        } else if (screen == 8) {
            if (!audio_supported) ui_empty("Headphone audio needs firmware 1.5", "Install the matching Pico UF2 and PSP plugin.");
            else {
                ui_value(0, "Headphones", audio[5] ? (char *)audio + 14 : "No headphones paired");
                ui_value(1, "Connection", audio[0] < 6 ? audio_states[audio[0]] : "Unknown");
                ui_value(2, "Audio output", !audio[1] ? "PSP speakers" : audio[1] == 1 ? "Bluetooth headphones" : "Headphones + PSP speakers");
                snprintf(value, sizeof(value), "%u%%", audio[2]); ui_value(3, "Headphone volume", value);
                const char *capture_status = !audio[6] ? "USB audio link waiting" : !audio[54] ? "Audio APIs unavailable" : "Ready (44.1 kHz stereo)";
                if (have_plugin_status) {
                    if (!plugin_status[4]) capture_status = "Combined PRX worker stopped";
                    else if (!plugin_status[5]) capture_status = "PSP audio APIs unavailable";
                    else if (!plugin_status[6]) capture_status = "RemoteJoy USB handshake waiting";
                    else if (!(plugin_status[7] & 2)) capture_status = "Pico needs audio firmware";
                    else if (!audio[6]) capture_status = "Capture ready / USB link waiting";
                }
                ui_value(4, "PSP audio capture", capture_status);
                snprintf(value, sizeof(value), "%u packets / %u drops", (unsigned)pg_u32(audio + 56), (unsigned)pg_u32(audio + 64));
                if (have_audio_diagnostics) {
                    snprintf(value, sizeof(value), "%u PCM / %u sound / %u BT",
                        (unsigned)pg_u32(audio_diagnostics), (unsigned)pg_u32(audio_diagnostics + 4),
                        (unsigned)pg_u32(audio_diagnostics + 16));
                }
                if (!audio[6] && have_plugin_status) {
                    snprintf(value, sizeof(value), "%u tries / %u replies / step %u",
                        (unsigned)pg_u32(plugin_status + 12), (unsigned)pg_u32(plugin_status + 16), plugin_status[34]);
                }
                ui_value(5, "Audio stream", value);
                if (!audio[6]) {
                    if (have_plugin_status) snprintf(message, sizeof(message),
                        "PRX %u.%u.%u worker:%u capture:%u USB:%u caps:%u error:%08X",
                        plugin_status[0],plugin_status[1],plugin_status[2],plugin_status[4],plugin_status[5],
                        plugin_status[6],plugin_status[7],(unsigned)pg_u32(plugin_status + 36));
                    else snprintf(message, sizeof(message), "Loaded PRX status query failed; open System / Firmware.");
                }
                if (have_plugin_status) ui_text(28, 203, UI_MUTED, "Tap %u / peak %u / drops %u / hooks %04X",
                    (unsigned)pg_u32(plugin_status + 20), pg_u16(plugin_status + 32),
                    (unsigned)pg_u32(plugin_status + 24), pg_u16(plugin_status + 8));
                else ui_text(28, 203, UI_MUTED, "Select: Forget   L/R: Volume   Left/Right: Output");
                if (have_audio_diagnostics && !audio[54] && audio_diagnostics[39]) {
                    snprintf(message, sizeof(message), "PSP capture unavailable (hooks %04X). Update PRX and reboot.",
                        pg_u16(audio_diagnostics + 36));
                } else if (have_audio_diagnostics && audio[1] && audio_diagnostics[38]) {
                    static const char *reasons[] = {"", "Audio channel not tracked", "PCM buffer rejected",
                        "Audio mixer busy", "Audio mixer full", "Audio syscall hooks unavailable"};
                    unsigned reason = audio_diagnostics[38];
                    snprintf(message, sizeof(message), "%s. X tests PSP capture.",
                        reason < 6 ? reasons[reason] : "PSP capture error");
                } else if (audio[7]) {
                    snprintf(message, sizeof(message), "Headphone error 0x%02X. Check pairing mode and retry.", audio[7]);
                }
            }
            hint = "X Test tone   Triangle Pair headphones   O Back";
        } else if (screen == 10) {
            unsigned first = system_selection >= 6 ? system_selection - 5 : 0;
            for (unsigned i = first; i < 7 && i < first + 6; ++i)
                ui_row(i - first, system_selection == i, system_items[i], NULL);
            hint = "Up/Down Select   X Open / Apply   O Back";
        }
        if (screen == 8 && tone_finished) {
            if (tone_error) snprintf(message, sizeof(message), "Tone failed: step %u, error %08X, %u blocks.",
                tone_stage, (unsigned)tone_error, tone_blocks);
            else {
                snprintf(message, sizeof(message), "Tone completed: %u blocks. Check PCM / sound / BT counts.", tone_blocks);
                tone_finished = 0;
            }
        }
        ui_end(hint, !available ? "Gateway unavailable. Reconnect USB to try again." : message);
        SceCtrlData pad; sceCtrlPeekBufferPositive(&pad, 1);
        unsigned pressed = pad.Buttons & ~previous; previous = pad.Buttons;
        if (!pressed) { sceKernelDelayThread(16000); continue; }
        if (confirm >= 0) {
            if (pressed & PSP_CTRL_CIRCLE) confirm = -1;
            else if (pressed & PSP_CTRL_CROSS) {
                uint8_t selected = slot;
                call(confirm == 20 ? PG_AUDIO_FORGET : confirm == 21 ? PG_BT_FORGET :
                    confirm == 4 ? PG_WIFI_FORGET : PG_REBOOT,
                    confirm == 21 ? &selected : NULL, confirm == 21 ? 1 : 0);
                confirm = -1; update(screen);
            }
            continue;
        }
        if (pressed & PSP_CTRL_CIRCLE) {
            if (screen == 4) call(PG_BT_CANCEL, NULL, 0);
            if (screen == 9) {
                call(PG_AUDIO_CANCEL, NULL, 0); screen = 8;
            } else screen = screen == 5 || screen == 4 ? 11 : 0;
            update(screen); continue;
        }
        unsigned old_screen = screen;
        if (screen == 0) {
            if (pressed & PSP_CTRL_LEFT) menu = menu % 3 ? menu - 1 : menu + 2;
            if (pressed & PSP_CTRL_RIGHT) menu = menu % 3 == 2 ? menu - 2 : menu + 1;
            if (pressed & (PSP_CTRL_UP | PSP_CTRL_DOWN)) menu = (menu + 3) % 6;
            if (pressed & PSP_CTRL_CROSS) {
                screen = (unsigned[]){1,11,8,2,7,10}[menu];
                if (screen == 1) { selection = 0; call(PG_WIFI_SCAN, NULL, 0); }
            }
        } else if (screen == 1) {
            if (count && (pressed & PSP_CTRL_UP)) selection = (selection + count - 1) % count;
            if (count && (pressed & PSP_CTRL_DOWN)) selection = (selection + 1) % count;
            if (pressed & PSP_CTRL_TRIANGLE) call(PG_WIFI_SCAN, NULL, 0);
            if ((pressed & PSP_CTRL_CROSS) && wifi_connect()) screen = 2;
        } else if (screen == 3) {
            if (pressed & PSP_CTRL_RIGHT) stats_page = (stats_page + 1) % 3;
            if (pressed & PSP_CTRL_LEFT) stats_page = (stats_page + 2) % 3;
        } else if (screen == 4 || screen == 9) {
            bool is_audio = screen == 9;
            unsigned total = is_audio ? headphone_count : controller_count;
            unsigned *selected = is_audio ? &headphone_selection : &bt_selection;
            struct BtDevice *devices = is_audio ? headphones : controllers;
            if (total && (pressed & PSP_CTRL_UP)) *selected = (*selected + total - 1) % total;
            if (total && (pressed & PSP_CTRL_DOWN)) *selected = (*selected + 1) % total;
            if (!is_audio && (pressed & PSP_CTRL_SQUARE)) slot = 1 - slot;
            if (pressed & PSP_CTRL_TRIANGLE) call(is_audio ? PG_AUDIO_SCAN : PG_BT_SCAN, NULL, 0);
            if (pressed & PSP_CTRL_CROSS) {
                if (is_audio && *selected < total) {
                    if (call(PG_AUDIO_PAIR, devices[*selected].address, 6) == PG_OK) {
                        screen = 8; snprintf(message, sizeof(message), "Pairing... headphone output starts when audio capture is ready.");
                    }
                } else if (!is_audio) {
                    uint8_t p[7] = {slot};
                    if (*selected < total) memcpy(p + 1, devices[*selected].address, 6);
                    call(PG_BT_PAIR, p, *selected < total ? 7 : 1);
                }
            }
        } else if (screen == 11) {
            if (pressed & (PSP_CTRL_LEFT | PSP_CTRL_RIGHT)) slot = 1 - slot;
            if (pressed & PSP_CTRL_CROSS) screen = 5;
            if (pressed & PSP_CTRL_TRIANGLE) { screen = 4; bt_selection = 0; call(PG_BT_SCAN, NULL, 0); }
        } else if (screen == 5) {
            if (pressed & PSP_CTRL_SQUARE) confirm = 21;
            if (pressed & PSP_CTRL_TRIANGLE) { uint8_t p[2] = {slot,1 - slot}; call(PG_BT_ASSIGN, p, 2); }
            if (pressed & PSP_CTRL_CROSS) { screen = 4; bt_selection = 0; call(PG_BT_SCAN, NULL, 0); }
        } else if (screen == 8 && audio_supported) {
            if (pressed & PSP_CTRL_TRIANGLE) {
                screen = 9; headphone_selection = 0; call(PG_AUDIO_SCAN, NULL, 0);
            }
            if (pressed & PSP_CTRL_SELECT) confirm = 20;
            if (pressed & (PSP_CTRL_LEFT | PSP_CTRL_RIGHT)) {
                uint8_t output = (audio[1] + ((pressed & PSP_CTRL_RIGHT) ? 1 : 2)) % 3;
                if (call(PG_AUDIO_ROUTE_SET, &output, 1) == PG_UNSUPPORTED)
                    snprintf(message, sizeof(message), !audio[6] ?
                        "RemoteJoy audio USB link waiting. Audio is inside remotejoy-minus.prx." :
                        "PSP audio capture unavailable. Replace PRX, then reboot.");
            }
            if (pressed & (PSP_CTRL_LTRIGGER | PSP_CTRL_RTRIGGER)) {
                int vol = audio[2] + ((pressed & PSP_CTRL_RTRIGGER) ? 5 : -5);
                uint8_t v = vol < 0 ? 0 : vol > 100 ? 100 : vol;
                call(PG_AUDIO_VOLUME, &v, 1);
            }
            if (pressed & PSP_CTRL_CROSS) {
                /* Test the selected output, including local speakers. */
                play_tone();
            }
        } else if (screen == 10) {
            if (pressed & PSP_CTRL_UP) system_selection = (system_selection + 6) % 7;
            if (pressed & PSP_CTRL_DOWN) system_selection = (system_selection + 1) % 7;
            if (pressed & PSP_CTRL_CROSS) {
                if (system_selection < 3) screen = system_screens[system_selection];
                else if (system_selection == 4 || system_selection == 6) confirm = system_selection;
                else call(system_selection == 3 ? PG_WIFI_DISCONNECT : PG_SAVE, NULL, 0);
            }
        } else if (screen == 7 && (pressed & PSP_CTRL_SQUARE)) {
            char host[64] = {0}, path[64] = {0};
            if (osk(host, 63, "HTTP host or IP (optional :port)") && osk(path, 63, "HTTP path, starting with /")) {
                bool valid = host[0] && path[0] == '/';
                for (unsigned i = 0; host[i]; ++i)
                    if (!((host[i] >= 'a' && host[i] <= 'z') || (host[i] >= 'A' && host[i] <= 'Z') ||
                        (host[i] >= '0' && host[i] <= '9') || host[i] == '.' || host[i] == '-' || host[i] == ':')) valid = false;
                for (unsigned i = 0; path[i]; ++i) if ((unsigned char)path[i] <= 32) valid = false;
                if (valid) {
                    memcpy(test_host, host, 64); memcpy(test_path, path, 64);
                    snprintf(message, sizeof(message), "HTTP target saved for this session.");
                } else snprintf(message, sizeof(message), "Invalid HTTP host/path.");
            }
        } else if (screen == 7 && (pressed & PSP_CTRL_CROSS)) {
            ui_begin("PICO GATEWAY", "DIAGNOSTICS / Internet test", available);
            ui_empty("Testing internet access...", "DNS, TCP and HTTP. This can take up to 30 seconds.");
            ui_end("HOME Exit", "Please wait..."); network_test();
        }
        if (screen != old_screen || (pressed & (PSP_CTRL_CROSS | PSP_CTRL_SQUARE | PSP_CTRL_TRIANGLE |
                PSP_CTRL_LTRIGGER | PSP_CTRL_RTRIGGER)) || screen == 8) {
            update(screen); last = sceKernelGetSystemTimeLow();
        }
    }
    if (tone_thread >= 0) { sceKernelWaitThreadEnd(tone_thread, NULL); sceKernelDeleteThread(tone_thread); }
    sceKernelExitGame(); return 0;
}
