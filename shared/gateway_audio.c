#include "gateway_audio.h"
#include <string.h>
void pg_audio_mixer_reset(struct PgAudioMixer *m, uint32_t now)
{
    memset(m, 0, sizeof(*m));
    m->read = now;
    for (unsigned i = 0; i < PG_AUDIO_CHANNELS; ++i) m->cursor[i] = now;
}
bool pg_audio_mix(struct PgAudioMixer *m, unsigned channel, const int16_t *pcm,
                  unsigned frames, unsigned channels, unsigned rate,
                  unsigned left, unsigned right, uint32_t now)
{
    if (!pcm || channel >= PG_AUDIO_CHANNELS || !frames || frames > 65472 ||
        (channels != 1 && channels != 2) || rate < 8000 || rate > 48000 ||
        left > 32768 || right > 32768) return false;
    unsigned output = frames * PG_AUDIO_RATE / rate;
    /* Queue a little ahead of the USB clock, mixing all channels on one timeline. */
    uint32_t start = m->cursor[channel], earliest = now + 256;
    if ((int32_t)(start - earliest) < 0) start = now + 1024;
    if ((int32_t)(start - m->read) < 0 || output > PG_AUDIO_RING ||
        start - m->read > PG_AUDIO_RING - output) {
        ++m->drops;
        return false;
    }
    for (unsigned i = 0; i < output; ++i) {
        unsigned source = i * rate / PG_AUDIO_RATE;
        unsigned at = (start + i) % PG_AUDIO_RING;
        m->samples[at][0] += (int32_t)pcm[source * channels] * (int32_t)left / 32768;
        m->samples[at][1] += (int32_t)pcm[source * channels + channels - 1] * (int32_t)right / 32768;
    }
    m->cursor[channel] = start + output;
    return true;
}
void pg_audio_read(struct PgAudioMixer *m, uint8_t *pcm, unsigned frames)
{
    for (unsigned i = 0; i < frames; ++i) {
        unsigned at = m->read++ % PG_AUDIO_RING;
        for (unsigned ch = 0; ch < 2; ++ch) {
            int32_t sample = m->samples[at][ch];
            if (sample > 32767) sample = 32767;
            if (sample < -32768) sample = -32768;
            pg_w16(pcm + i * 4 + ch * 2, (uint16_t)sample);
            m->samples[at][ch] = 0;
        }
    }
}
bool pg_audio_packet_valid(const uint8_t *p, size_t n)
{
    if (!p || n < 16 || pg_u32(p) != PG_AUDIO_MAGIC || pg_u32(p + 4) != PG_AUDIO_COMMAND)
        return false;
    unsigned frames = pg_u32(p + 8);
    return frames == 0 ? (n == 16 || n == 32) :
        frames == PG_AUDIO_FRAMES && n == PG_AUDIO_PACKET;
}
