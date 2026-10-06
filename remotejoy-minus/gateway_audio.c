/* Optional PCM tap: original PSP audio calls retain their timing and results. */
#include "gateway_audio.h"
#include "../shared/gateway_audio.h"
#include <pspaudio.h>
#include <pspkernel.h>
#include <pspsdk.h>
#include <pspsysmem_kernel.h>
#include <psputilsforkernel.h>
#include <systemctrl.h>
#include <string.h>
struct Channel { unsigned frames, channels, rate, left, right; SceUID caller; };
static struct Channel channels[PG_AUDIO_CHANNELS];
static struct PgAudioMixer mixer;
static SceUID lock = -1, worker = -1;
static volatile int alive, ready, inflight;
static volatile unsigned route_flags, heartbeat;
static uint64_t epoch;
static uint8_t packet[PG_AUDIO_PACKET] __attribute__((aligned(64)));
struct Hook { unsigned nid, modern, target, trampoline[5]; void *replacement, *original; };
static struct Hook hooks[16];
static unsigned standard_rate = PG_AUDIO_RATE;
static int (*rest_length)(int);
static unsigned ticks(void)
{
    return (unsigned)((sceKernelGetSystemTimeWide() - epoch) * PG_AUDIO_RATE / 1000000);
}
static int capture(unsigned channel, int left, int right, void *buffer, int blocking)
{
    if (!ready || !route_flags || sceKernelGetSystemTimeLow() - heartbeat > 250000 ||
        channel >= PG_AUDIO_CHANNELS || !buffer || lock < 0) return 0;
    struct Channel c = channels[channel];
    if (!c.frames || c.frames > 65472 || !c.rate) return 0;
    if (!blocking && rest_length && rest_length(channel) > 0) return 0;
    if (left < 0) left = c.left;
    if (right < 0) right = c.right;
    if (left > 32768 || right > 32768) return 0;
    unsigned addr = (unsigned)buffer, bytes = c.frames * c.channels * 2;
    unsigned physical = addr & 0x1fffffffU;
    unsigned end = sceKernelGetModel() == 0 ? 0x0a000000u : 0x0c000000u;
    if ((addr & 1) || physical < 0x08000000u || physical > end - bytes ||
        (pspSdkGetK1() && (addr < 0x08800000u || addr > end - bytes))) return 0;
    if (sceKernelPollSema(lock, 1) < 0) return 0;
    int copied = pg_audio_mix(&mixer, channel, buffer, c.frames, c.channels, c.rate,
        left, right, ticks());
    sceKernelSignalSema(lock, 1);
    return copied && (route_flags & PG_AUDIO_MUTE);
}
static int reserve_hook(int ch, int frames, int format)
{
    int result = ((int (*)(int,int,int))hooks[0].original)(ch,frames,format);
    if (result >= 0 && result < 8) channels[result] = (struct Channel){frames,
        format == PSP_AUDIO_FORMAT_MONO ? 1 : 2, standard_rate, 32768, 32768, -1};
    return result;
}
static int release_hook(int ch)
{
    int result = ((int (*)(int))hooks[1].original)(ch);
    if (result >= 0 && ch >= 0 && ch < 8) channels[ch].frames = 0;
    return result;
}
static int length_hook(int ch, int frames)
{
    int result = ((int (*)(int,int))hooks[2].original)(ch,frames);
    if (result >= 0 && ch >= 0 && ch < 8) channels[ch].frames = frames;
    return result;
}
static int format_hook(int ch, int format)
{
    int result = ((int (*)(int,int))hooks[3].original)(ch,format);
    if (result >= 0 && ch >= 0 && ch < 8)
        channels[ch].channels = format == PSP_AUDIO_FORMAT_MONO ? 1 : 2;
    return result;
}
static int volume_hook(int ch, int left, int right)
{
    int result = ((int (*)(int,int,int))hooks[4].original)(ch,left,right);
    if (result >= 0 && ch >= 0 && ch < 8) {
        channels[ch].left = left; channels[ch].right = right;
    }
    return result;
}
static int output(unsigned index, int ch, int left, int right, void *buf, int panned)
{
    SceUID caller = sceKernelGetThreadId();
    int owner = ch >= 0 && ch < 8 && channels[ch].caller != caller;
    if (owner) channels[ch].caller = caller;
    ++inflight;
    int mute = owner && capture(ch,left,right,buf,index == 6 || index == 8);
    int result = panned ? ((int (*)(int,int,int,void *))hooks[index].original)
        (ch,mute ? 0 : left,mute ? 0 : right,buf) :
        ((int (*)(int,int,void *))hooks[index].original)(ch,mute ? 0 : left,buf);
    if (owner) channels[ch].caller = -1;
    --inflight;
    return result;
}
static int output_hook(int ch,int vol,void *buf) { return output(5,ch,vol,vol,buf,0); }
static int blocking_hook(int ch,int vol,void *buf) { return output(6,ch,vol,vol,buf,0); }
static int panned_hook(int ch,int left,int right,void *buf) { return output(7,ch,left,right,buf,1); }
static int panned_blocking_hook(int ch,int left,int right,void *buf) { return output(8,ch,left,right,buf,1); }
static int src_reserve_hook(int frames,int rate,int count)
{
    int result = ((int (*)(int,int,int))hooks[9].original)(frames,rate,count);
    if (result >= 0) channels[8] = (struct Channel){frames, count, rate,32768,32768,-1};
    return result;
}
static int src_release_hook(void)
{
    int result = ((int (*)(void))hooks[10].original)();
    if (result >= 0) channels[8].frames = 0;
    return result;
}
static int src_output(unsigned index,int vol,void *buf)
{
    SceUID caller = sceKernelGetThreadId();
    int owner = channels[8].caller != caller;
    if (owner) channels[8].caller = caller;
    ++inflight;
    int mute = owner && capture(8,vol,vol,buf,1);
    int result = ((int (*)(int,void *))hooks[index].original)(mute ? 0 : vol,buf);
    if (owner) channels[8].caller = -1;
    --inflight;
    return result;
}
static int src_output_hook(int vol,void *buf) { return src_output(11,vol,buf); }
static int output2_reserve_hook(int frames)
{
    int result = ((int (*)(int))hooks[12].original)(frames);
    if (result >= 0) channels[8] = (struct Channel){frames,2,PG_AUDIO_RATE,32768,32768,-1};
    return result;
}
static int output2_length_hook(int frames)
{
    int result = ((int (*)(int))hooks[13].original)(frames);
    if (result >= 0) channels[8].frames = frames;
    return result;
}
static int output2_output_hook(int vol,void *buf) { return src_output(14,vol,buf); }
static int frequency_hook(int rate)
{
    int result = ((int (*)(int))hooks[15].original)(rate);
    if (result >= 0 && (rate == 44100 || rate == 48000)) {
        standard_rate = rate;
        for (unsigned i = 0; i < 8; ++i) channels[i].rate = rate;
    }
    return result;
}
static unsigned find(unsigned nid,unsigned modern)
{
    unsigned addr = sctrlHENFindFunction("sceAudio_Driver", "sceAudio", nid);
    if (!addr) addr = sctrlHENFindFunction("sceAudio_Driver", "sceAudio_driver", nid);
    if (!addr && modern) addr = sctrlHENFindFunction("sceAudio_Driver", "sceAudio_driver", modern);
    return addr;
}
static int relocatable(unsigned word)
{
    unsigned op = word >> 26;
    /* A copied prologue must not contain a PC-relative branch or jump. */
    return !(op >= 1 && op <= 7) && !(op >= 20 && op <= 23) &&
        !(op == 0 && ((word & 63) == 8 || (word & 63) == 9));
}
static int install(void)
{
    const struct Hook definitions[] = {
        {0x5ec81c55,0x4f959094,0,{0},reserve_hook,NULL},
        {0x6fc46853,0xda16ff61,0,{0},release_hook,NULL},
        {0xcb2e439e,0x093c7a46,0,{0},length_hook,NULL},
        {0x95fd0c2d,0x63b5a460,0,{0},format_hook,NULL},
        {0xb7e1d8e7,0xfad7b114,0,{0},volume_hook,NULL},
        {0x8c1009b2,0x671e97e8,0,{0},output_hook,NULL},
        {0x136caf51,0x5cdef9a4,0,{0},blocking_hook,NULL},
        {0xe2d56b2d,0x17d856b9,0,{0},panned_hook,NULL},
        {0x13f592bc,0xb7ccf1d7,0,{0},panned_blocking_hook,NULL},
        {0x38553111,0x837701cc,0,{0},src_reserve_hook,NULL},
        {0x5c37c0ae,0xb7f5a1b2,0,{0},src_release_hook,NULL},
        {0xe0727056,0xac81de4f,0,{0},src_output_hook,NULL},
        {0x01562ba3,0,0,{0},output2_reserve_hook,NULL},
        {0x63f2889c,0,0,{0},output2_length_hook,NULL},
        {0x2d53f36e,0,0,{0},output2_output_hook,NULL},
        {0xa2beaa6c,0x4a0fe97d,0,{0},frequency_hook,NULL}
    };
    memcpy(hooks, definitions, sizeof(hooks));
    for (unsigned i = 0; i < 16; ++i) {
        struct Hook *h = &hooks[i];
        h->target = find(h->nid,h->modern);
        if (!h->target) { if (i < 12) return 0; continue; }
        for (unsigned j = 0; j < i; ++j)
            if (h->target == hooks[j].target) { h->target = 0; break; }
        if (!h->target) continue; /* Firmware aliases already run through the first hook. */
        if (!relocatable(_lw(h->target)) || !relocatable(_lw(h->target + 4))) {
            if (i < 12) return 0;
            h->target = 0; continue;
        }
        h->trampoline[0] = _lw(h->target); h->trampoline[1] = _lw(h->target + 4);
        h->trampoline[2] = 0;
        h->trampoline[3] = 0x08000000u | (((h->target + 8) & 0x0ffffffc) >> 2);
        h->trampoline[4] = 0;
    }
    int interrupt = pspSdkDisableInterrupts();
    for (unsigned i = 0; i < 16; ++i) {
        struct Hook *h = &hooks[i];
        if (!h->target) continue;
        h->original = h->trampoline;
        _sw(0x08000000u | (((unsigned)h->replacement & 0x0ffffffc) >> 2),h->target);
        _sw(0,h->target + 4);
    }
    sceKernelDcacheWritebackInvalidateAll(); sceKernelIcacheInvalidateAll();
    pspSdkEnableInterrupts(interrupt);
    rest_length = (void *)find(0xb011922f,0x9d77949e);
    return 1;
}
static int audio_thread(SceSize size, void *arg)
{
    (void)size; (void)arg;
    unsigned sequence = 0;
    while (alive) {
        if (!rjmUsbAudioSupported()) { route_flags = 0; sceKernelDelayThread(100000); continue; }
        unsigned now = ticks(), frames = 0;
        if (route_flags) {
            if ((int32_t)(now - mixer.read) < (int32_t)PG_AUDIO_FRAMES) {
                sceKernelDelayThread(1000); continue;
            }
            if (sceKernelPollSema(lock,1) < 0) { sceKernelDelayThread(1000); continue; }
            if (now - mixer.read >= PG_AUDIO_RING) pg_audio_mixer_reset(&mixer,now - PG_AUDIO_FRAMES);
            pg_audio_read(&mixer,packet + 16,PG_AUDIO_FRAMES);
            sceKernelSignalSema(lock,1); frames = PG_AUDIO_FRAMES;
        }
        pg_w32(packet,PG_AUDIO_MAGIC); pg_w32(packet + 4,PG_AUDIO_COMMAND);
        pg_w32(packet + 8,frames);
        pg_w32(packet + 12,(sequence++ & 0x7fffffffu) | (ready ? 0x80000000u : 0));
        unsigned flags = 0;
        if (!rjmUsbAudioExchange(packet,16 + frames * 4,&flags)) flags = 0;
        heartbeat = sceKernelGetSystemTimeLow();
        if (!route_flags && flags && sceKernelWaitSema(lock,1,NULL) >= 0) {
            pg_audio_mixer_reset(&mixer,ticks()); sceKernelSignalSema(lock,1);
        }
        route_flags = flags & (PG_AUDIO_ROUTE | PG_AUDIO_MUTE);
        if (!route_flags) sceKernelDelayThread(100000);
    }
    return 0;
}
int gateway_audio_start(void)
{
    if (worker >= 0) return 0;
    lock = sceKernelCreateSema("PicoAudioMix",0,1,1,NULL);
    if (lock < 0) return -1;
    epoch = sceKernelGetSystemTimeWide();
    pg_audio_mixer_reset(&mixer,0);
    ready = install();
    alive = 1;
    worker = sceKernelCreateThread("PicoAudio",audio_thread,40,0x2000,0,NULL);
    if (worker < 0 || sceKernelStartThread(worker,0,NULL) < 0) { gateway_audio_stop(); return -1; }
    return 0;
}
void gateway_audio_stop(void)
{
    route_flags = ready = alive = 0;
    if (worker >= 0) {
        sceKernelWaitThreadEnd(worker,NULL); sceKernelDeleteThread(worker); worker = -1;
    }
    int interrupt = pspSdkDisableInterrupts();
    for (unsigned i = 0; i < 16; ++i) {
        struct Hook *h = &hooks[i];
        if (!h->original) continue;
        _sw(h->trampoline[0],h->target); _sw(h->trampoline[1],h->target + 4);
    }
    sceKernelDcacheWritebackInvalidateAll(); sceKernelIcacheInvalidateAll();
    pspSdkEnableInterrupts(interrupt);
    while (inflight) sceKernelDelayThread(1000);
    if (lock >= 0) { sceKernelDeleteSema(lock); lock = -1; }
}
