#include <assert.h>
#include <stdint.h>
#include <stdio.h>
typedef int SceUID;
typedef unsigned SceSize;
#define PSP_AUDIO_NEXT_CHANNEL -1
#define PSP_AUDIO_FORMAT_STEREO 0
static volatile int running = 1;
static int reserve_error, output_error;
static unsigned outputs, releases;
static int sceAudioChReserve(int channel, int frames, int format)
{
    assert(channel == -1 && frames == 1024 && format == 0);
    return reserve_error ? reserve_error : 2;
}
static int sceAudioOutputBlocking(int channel, int volume, void *buffer)
{
    assert(channel == 2 && volume > 0);
    const int16_t *samples = buffer;
    unsigned nonzero = 0;
    for (unsigned i = 0; i < 1024; ++i) {
        assert(samples[2*i] == samples[2*i+1]);
        assert(samples[2*i] >= -4800 && samples[2*i] <= 4800);
        nonzero += samples[2*i] != 0;
    }
    assert(nonzero > 900);
    ++outputs;
    return output_error;
}
static int sceAudioChRelease(int channel) { assert(channel == 2); ++releases; return 0; }
#include "test_tone.inc"
int main(void)
{
    (void)tone_thread;
    reserve_error = -100;
    test_tone(0, NULL);
    assert(tone_finished && tone_error == -100 && tone_stage == 1 && !outputs && !releases);
    reserve_error = 0; output_error = -200; tone_error = 0;
    test_tone(0, NULL);
    assert(tone_error == -200 && tone_stage == 2 && outputs == 1 && releases == 1 && !tone_blocks);
    output_error = tone_error = 0; outputs = releases = 0;
    test_tone(0, NULL);
    assert(!tone_error && tone_finished && !tone_active && tone_blocks == 129 && outputs == 129 && releases == 1);
    puts("Companion tone samples, channel failures and output failures passed");
}
