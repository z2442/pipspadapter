#ifndef GATEWAY_AUDIO_H
#define GATEWAY_AUDIO_H
#include "gateway_protocol.h"
#define PG_AUDIO_MAGIC 0x782f0812u
#define PG_AUDIO_COMMAND 0x8ffc0002u
#define PG_AUDIO_CAPABILITY 2u
#define PG_AUDIO_DIAGNOSTIC_CAPABILITY 4u
#define PG_AUDIO_RATE 44100u
#define PG_AUDIO_PACKET 1024u
#define PG_AUDIO_FRAMES 252u
#define PG_AUDIO_RING 8192u
#define PG_AUDIO_CHANNELS 9u
#define PG_AUDIO_ROUTE 1u
#define PG_AUDIO_MUTE 2u
struct PgAudioMixer {
    int32_t samples[PG_AUDIO_RING][2];
    uint32_t cursor[PG_AUDIO_CHANNELS], read;
    uint32_t drops;
};
void pg_audio_mixer_reset(struct PgAudioMixer *m, uint32_t now);
bool pg_audio_mix(struct PgAudioMixer *m, unsigned channel, const int16_t *pcm,
                  unsigned frames, unsigned channels, unsigned rate,
                  unsigned left, unsigned right, uint32_t now);
void pg_audio_read(struct PgAudioMixer *m, uint8_t *pcm, unsigned frames);
bool pg_audio_packet_valid(const uint8_t *packet, size_t length);
#endif
