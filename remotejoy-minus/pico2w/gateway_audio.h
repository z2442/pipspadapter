#ifndef GW_AUDIO_H
#define GW_AUDIO_H
#include "../../shared/gateway_audio.h"
void gw_audio_init(void);
void gw_audio_task(void);
uint16_t gw_audio_command(uint8_t command, const uint8_t *p, uint16_t n,
                         uint8_t *out, uint16_t *length);
uint32_t gw_audio_receive(const uint8_t *packet, unsigned length);
void gw_audio_usb_reset(void);
bool gw_audio_scanning(void);
bool gw_audio_radio_busy(void);
bool rjm_bt_external_device(const uint8_t *address);
bool rjm_bt_external_inquiry(void);
bool rjm_bt_external_name(const uint8_t *address);
#endif
