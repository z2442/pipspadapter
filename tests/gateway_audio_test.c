#include "gateway_audio.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static struct PgAudioMixer m;
static uint8_t output[PG_AUDIO_RING * 4], packet[PG_AUDIO_PACKET];
static int16_t samples[1024 * 2];
static void read_lead(void) { pg_audio_read(&m, output, 1024); }
int main(void)
{
    pg_audio_mixer_reset(&m, 0);
    for (unsigned i = 0; i < 512; ++i) { samples[i * 2] = 2000; samples[i * 2 + 1] = -1000; }
    assert(pg_audio_mix(&m, 0, samples, 512, 2, 44100, 32768, 16384, 0));
    read_lead();
    for (unsigned i = 0; i < 4096; ++i) assert(output[i] == 0);
    pg_audio_read(&m, output, 512);
    for (unsigned i = 0; i < 512; ++i) {
        assert((int16_t)pg_u16(output + i * 4) == 2000);
        assert((int16_t)pg_u16(output + i * 4 + 2) == -500);
    }
    /* Mix channels in time, preserve panning, and saturate both polarities. */
    pg_audio_mixer_reset(&m, 0);
    for (unsigned i = 0; i < 512; ++i) { samples[i * 2] = 30000; samples[i * 2 + 1] = -30000; }
    for (unsigned ch = 0; ch < PG_AUDIO_CHANNELS; ++ch)
        assert(pg_audio_mix(&m, ch, samples, 512, 2, 44100, 32768, 32768, 0));
    read_lead(); pg_audio_read(&m, output, 512);
    assert((int16_t)pg_u16(output) == 32767 && (int16_t)pg_u16(output + 2) == -32768);
    /* Mono duplication and SRC resampling to the negotiated rate. */
    pg_audio_mixer_reset(&m, 0);
    for (unsigned i = 0; i < 128; ++i) samples[i] = i * 100;
    assert(pg_audio_mix(&m, 8, samples, 128, 1, 22050, 32768, 32768, 0));
    read_lead(); pg_audio_read(&m, output, 256);
    for (unsigned i = 0; i < 256; ++i)
        assert(pg_u16(output + i * 4) == (i / 2) * 100 && pg_u16(output + i * 4 + 2) == (i / 2) * 100);
    /* Preserve contiguous queued blocks despite small scheduling jitter. */
    pg_audio_mixer_reset(&m, 0);
    memset(samples, 0, sizeof(samples));
    assert(pg_audio_mix(&m, 0, samples, 512, 2, 44100, 32768, 32768, 0));
    assert(pg_audio_mix(&m, 0, samples, 512, 2, 44100, 32768, 32768, 520));
    assert(m.cursor[0] == 2048);
    /* Overflow is bounded and does not advance a failed channel cursor. */
    unsigned before = m.cursor[0];
    assert(!pg_audio_mix(&m, 0, samples, 65472, 2, 8000, 32768, 32768, 0));
    assert(m.cursor[0] == before && m.drops == 1);
    assert(!pg_audio_mix(&m, 9, samples, 512, 2, 44100, 32768, 32768, 0));
    assert(!pg_audio_mix(&m, 0, NULL, 512, 2, 44100, 32768, 32768, 0));
    assert(!pg_audio_mix(&m, 0, samples, 512, 4, 44100, 32768, 32768, 0));
    assert(!pg_audio_mix(&m, 0, samples, 512, 2, 0, 32768, 32768, 0));
    assert(!pg_audio_mix(&m, 0, samples, 512, 2, 44100, 32769, 32768, 0));
    /* Circular timeline and sample-clock wrap; old PCM is cleared. */
    pg_audio_mixer_reset(&m, UINT32_MAX - 512);
    assert(pg_audio_mix(&m, 0, samples, 512, 2, 44100, 32768, 32768, UINT32_MAX - 512));
    read_lead(); pg_audio_read(&m, output, 512);
    for (unsigned cycle = 0; cycle < 2000; ++cycle) {
        pg_audio_mixer_reset(&m, cycle * 44100);
        assert(pg_audio_mix(&m, 0, samples, 512, 2, 48000, 32768, 32768, cycle * 44100));
        read_lead(); pg_audio_read(&m, output, 1024);
        pg_audio_read(&m, output, PG_AUDIO_RING);
        for (unsigned i = 0; i < sizeof(output); ++i) assert(!output[i]);
    }
    pg_w32(packet, PG_AUDIO_MAGIC); pg_w32(packet + 4, PG_AUDIO_COMMAND);
    pg_w32(packet + 8, 0); pg_w32(packet + 12, 0x80000000);
    assert(pg_audio_packet_valid(packet, 16));
    assert(pg_audio_packet_valid(packet, 32));
    assert(!pg_audio_packet_valid(packet, 31));
    pg_w32(packet + 8, PG_AUDIO_FRAMES);
    assert(pg_audio_packet_valid(packet, sizeof(packet)));
    for (unsigned n = 0; n < sizeof(packet); ++n) assert(!pg_audio_packet_valid(packet, n));
    pg_w32(packet + 8, 253); assert(!pg_audio_packet_valid(packet, sizeof(packet)));
    pg_w32(packet + 8, 1); assert(!pg_audio_packet_valid(packet, 20));
    pg_w32(packet + 4, 0); assert(!pg_audio_packet_valid(packet, sizeof(packet)));
    assert(!pg_audio_packet_valid(NULL, 1024));
    puts("audio framing, channel mixing, resampling and overflow tests passed");
}
