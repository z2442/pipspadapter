#ifndef PSP_GATEWAY_AUDIO_H
#define PSP_GATEWAY_AUDIO_H
#include <stdint.h>
int gateway_audio_start(void);
void gateway_audio_pause(void);
void gateway_audio_status(uint8_t out[40]);
int rjmUsbAudioUSBReady(void);
void rjmUsbAudioTransferStatus(unsigned *stage, int *error);
unsigned rjmUsbAudioCapabilities(void);
void gateway_audio_stop(void);
int rjmUsbAudioSupported(void);
int rjmUsbAudioDiagnosticsSupported(void);
int rjmUsbAudioExchange(void *packet, unsigned length, unsigned *flags);
#endif
