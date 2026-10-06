#ifndef PSP_GATEWAY_AUDIO_H
#define PSP_GATEWAY_AUDIO_H
int gateway_audio_start(void);
void gateway_audio_stop(void);
int rjmUsbAudioSupported(void);
int rjmUsbAudioExchange(void *packet, unsigned length, unsigned *flags);
#endif
