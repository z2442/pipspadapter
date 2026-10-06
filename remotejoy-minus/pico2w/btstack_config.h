#ifndef RJM_BTSTACK_CONFIG_H
#define RJM_BTSTACK_CONFIG_H
#include "external/joypad-os/src/bt/btstack/btstack_config.h"
/* Two controllers plus one A2DP sink, without changing upstream defaults. */
#undef HCI_ACL_PAYLOAD_SIZE
#define HCI_ACL_PAYLOAD_SIZE 1024
#undef MAX_NR_HCI_CONNECTIONS
#define MAX_NR_HCI_CONNECTIONS 3
#undef MAX_NR_L2CAP_CHANNELS
#define MAX_NR_L2CAP_CHANNELS 12
#undef MAX_NR_L2CAP_SERVICES
#define MAX_NR_L2CAP_SERVICES 4
#undef NVM_NUM_LINK_KEYS
#define NVM_NUM_LINK_KEYS 3
#define MAX_NR_AVDTP_CONNECTIONS 1
#define MAX_NR_AVDTP_STREAM_ENDPOINTS 1
#endif
