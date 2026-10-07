#define _GNU_SOURCE
#include <assert.h>
#include <stdio.h>
#include <sys/mman.h>
#include "../remotejoy-minus/gateway_audio.c"
static uint64_t clock_us;
static unsigned caller_k1 = 1, k1_changes;
static bool mixer_busy;
static bool missing_optional, only_src;
static void *syscalls[16];
static unsigned patch_count, last_left, last_right, exchanges;
static bool mock_exchange, old_peer;
static unsigned lengths[3];
uint64_t sceKernelGetSystemTimeWide(void) { return clock_us; }
unsigned sceKernelGetSystemTimeLow(void) { return clock_us; }
int sceKernelGetModel(void) { return 0; }
SceUID sceKernelGetThreadId(void) { return 2; }
int sceKernelPollSema(SceUID id,int count)
{ assert(id >= 0 && count == 1); return caller_k1 || mixer_busy ? -1 : 0; }
int sceKernelWaitSema(SceUID id,int count,SceUInt *timeout) { (void)timeout; return sceKernelPollSema(id,count); }
int sceKernelSignalSema(SceUID id,int count)
{ assert(id >= 0 && count == 1 && !caller_k1); return 0; }
SceUID sceKernelCreateSema(const char *name,int attr,int initial,int max,void *option)
{ (void)name; (void)attr; (void)initial; (void)max; (void)option; return 1; }
int sceKernelDeleteSema(SceUID id) { (void)id; return 0; }
int sceKernelDelayThread(unsigned delay) { clock_us += delay; return 0; }
SceUID sceKernelCreateThread(const char *name,int (*entry)(SceSize,void *),int priority,int size,int attr,void *option)
{ (void)name; (void)entry; (void)priority; (void)size; (void)attr; (void)option; return 3; }
int sceKernelStartThread(SceUID id,unsigned size,void *arg) { (void)id; (void)size; (void)arg; return 0; }
int sceKernelWaitThreadEnd(SceUID id,SceUInt *timeout) { (void)id; (void)timeout; return 0; }
int sceKernelDeleteThread(SceUID id) { (void)id; return 0; }
void sceKernelDcacheWritebackInvalidateAll(void) { }
unsigned pspSdkGetK1(void) { return caller_k1; }
unsigned pspSdkSetK1(unsigned value)
{ unsigned previous = caller_k1; caller_k1 = value; ++k1_changes; return previous; }
int pspSdkDisableInterrupts(void) { return 0; }
void pspSdkEnableInterrupts(int value) { assert(value == 0); }
void rjmUsbAudioTransferStatus(unsigned *stage, int *error) { *stage = 5; *error = -123; }
int rjmUsbAudioUSBReady(void) { return 1; }
unsigned rjmUsbAudioCapabilities(void) { return old_peer ? 2 : 6; }
int rjmUsbAudioSupported(void) { return 1; }
int rjmUsbAudioDiagnosticsSupported(void) { return !old_peer; }
int rjmUsbAudioExchange(void *p,unsigned n,unsigned *flags)
{
    if (!mock_exchange) return 0;
    assert(pg_audio_packet_valid(p,n));
    assert(pg_u32((uint8_t *)p + 12) == (0x80000000u | exchanges));
    lengths[exchanges++] = n; *flags = PG_AUDIO_ROUTE; clock_us += 1000;
    if (exchanges == 3) alive = 0;
    return 1;
}
static int original_reserve(int ch,int frames,int format) { (void)ch; (void)frames; (void)format; return 0; }
static int original_release(int ch) { (void)ch; return 0; }
static int original_length(int ch,int frames) { (void)ch; (void)frames; return 0; }
static int original_format(int ch,int format) { (void)ch; (void)format; return 0; }
static int original_output(int ch,int vol,void *p) { (void)ch; (void)p; last_left = last_right = vol; return 0; }
static int original_panned(int ch,int left,int right,void *p)
{ (void)ch; (void)p; last_left = left; last_right = right; return 0; }
static int original_src_reserve(int frames,int rate,int count) { (void)frames; (void)rate; (void)count; return 0; }
static int original_src_release(void) { return 0; }
static int original_src_output(int vol,void *p) { (void)p; last_left = last_right = vol; return 0; }
uintptr_t sctrlHENFindFunction(const char *module,const char *library,unsigned nid)
{
    (void)module; (void)library;
    if (only_src && nid != 0x38553111 && nid != 0x5c37c0ae && nid != 0xe0727056) return 0;
    switch (nid) {
    case 0x5ec81c55: return (uintptr_t)original_reserve;
    case 0x6fc46853: return (uintptr_t)original_release;
    case 0xcb2e439e: return (uintptr_t)original_length;
    case 0x95fd0c2d: return (uintptr_t)original_format;
    case 0xb7e1d8e7: return missing_optional ? 0 : (uintptr_t)original_panned;
    case 0x8c1009b2: case 0x136caf51: return (uintptr_t)original_output;
    case 0xe2d56b2d: case 0x13f592bc: return (uintptr_t)original_panned;
    case 0x38553111: return (uintptr_t)original_src_reserve;
    case 0x5c37c0ae: return (uintptr_t)original_src_release;
    case 0xe0727056: return (uintptr_t)original_src_output;
    default: return 0;
    }
}
void sctrlHENPatchSyscall(void *original,void *replacement)
{
    ++patch_count;
    for (unsigned i = 0; i < 16; ++i) if (syscalls[i] == original) syscalls[i] = replacement;
}
#define RJM_GATEWAY 1
#define HOSTFSDRIVER_PID 0x1c9
static unsigned activations;
static int activate_usb(int pid)
{
    assert(pid == HOSTFSDRIVER_PID);
    assert(alive && worker >= 0 && ready); /* Capture must restart before USB. */
    ++activations; return 0;
}
static int (*g_sceUsbActivate)(int) = activate_usb;
static void rjmLogText(const char *text) { (void)text; }
#include "usb_resume.inc"
int main(void)
{
    missing_optional = true;
    syscalls[0] = original_reserve; syscalls[6] = original_output;
    assert(gateway_audio_start() == 0 && ready && standard_capture && src_capture);
    uint8_t local[40]; gateway_audio_status(local);
    assert(local[34] == 5 && (int32_t)pg_u32(local + 36) == -123);
    assert(local[0] == 1 && local[1] == 5 && local[2] == 7 && local[3] == 1);
    assert(local[4] && local[5] && local[6] && local[7] == 6);
    assert(pg_u16(local + 8) == hook_mask && !pg_u32(local + 12));
    /* The combined PRX reports audio present before any Pico heartbeat exists. */
    assert(!hooks[4].original); /* An absent optional API no longer disables all capture. */
    assert(syscalls[0] == reserve_hook && syscalls[6] == output_hook);
    assert(hooks[0].original == original_reserve); /* Calls use the untouched Sony function. */
    assert(reserve_hook(-1,1024,0) == 0);
    int16_t *cached = mmap((void *)0x08800000,4096,PROT_READ | PROT_WRITE,
        MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE,-1,0);
    int16_t *uncached = mmap((void *)0x48800000,4096,PROT_READ | PROT_WRITE,
        MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE,-1,0);
    assert(cached == (void *)0x08800000 && uncached == (void *)0x48800000);
    for (unsigned i = 0; i < 2048; ++i) cached[i] = uncached[i] = i & 1 ? -1000 : 2000;
    route_flags = PG_AUDIO_ROUTE;
    assert(output_hook(0,32768,cached) == 0 && capture_blocks == 1 && capture_peak == 2000);
    assert(caller_k1 == 1 && k1_changes == 2);
    assert(last_left == 32768); /* Capture works before the Pico requests local mute. */
    pg_audio_mixer_reset(&mixer,0);
    assert(output_hook(0,32768,uncached) == 0 && capture_blocks == 2 && !capture_reason);
    route_flags |= PG_AUDIO_MUTE;
    assert(output_hook(0,32768,cached) == 0 && last_left == 0);
    uint8_t pcm[4096]; pg_audio_read(&mixer,pcm,1024); pg_audio_read(&mixer,pcm,1024);
    assert((int16_t)pg_u16(pcm) == 2000 && (int16_t)pg_u16(pcm + 2) == -1000);
    clock_us = 300000;
    assert(output_hook(0,32768,cached) == 0 && last_left == 32768); /* Lost heartbeat restores speakers. */
    gateway_audio_stop(); assert(syscalls[0] == original_reserve && syscalls[6] == original_output);
    only_src = true; syscalls[11] = original_src_output;
    /* Reproduce startup's stop/resume sequence, not just direct audio start. */
    gateway_audio_status(local); assert(!local[4] && !local[5]);
    assert(rjmUsbResume() == 0 && activations == 1 && ready && !standard_capture && src_capture);
    gateway_audio_status(local); assert(local[4] && local[5]);
    unsigned installed = patch_count;
    assert(rjmUsbResume() == 0 && activations == 2 && patch_count == installed);
    assert(src_reserve_hook(512,22050,2) == 0);
    heartbeat = clock_us; route_flags = PG_AUDIO_ROUTE;
    assert(src_output_hook(32768,cached) == 0 && channels[8].rate == 22050);
    assert(capture_blocks == 4);
    mixer_busy = true;
    assert(src_output_hook(32768,cached) == 0 && caller_k1 == 1 && capture_reason == 3);
    mixer_busy = false;
    unsigned changes = k1_changes;
    assert(src_output_hook(32768,(void *)0x08000000) == 0 && capture_reason == 2);
    assert(caller_k1 == 1 && k1_changes == changes); /* Validate before elevating. */
    mock_exchange = true; route_flags = 0;
    caller_k1 = 0; /* The transport worker is a kernel thread. */
    audio_thread(0,NULL);
    assert(exchanges == 3 && lengths[0] == 32 && lengths[1] == PG_AUDIO_PACKET && lengths[2] == PG_AUDIO_PACKET);
    assert(pg_u32(packet + 8) == PG_AUDIO_FRAMES);
    old_peer = true; exchanges = 0; alive = 1; route_flags = 0;
    audio_thread(0,NULL);
    assert(lengths[0] == 16 && lengths[1] == PG_AUDIO_PACKET);
    gateway_audio_stop(); assert(syscalls[11] == original_src_output && patch_count);
    munmap(cached,4096); munmap(uncached,4096);
    puts("PSP audio syscall hooks, partial APIs, uncached PCM, SRC, USB resume and local fallback tests passed");
}
