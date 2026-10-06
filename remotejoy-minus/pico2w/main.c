#include <pico/stdlib.h>

#include "bt/transport/bt_transport.h"
#include "joypad_backend.h"
#include "gateway_network.h"
#include "gateway_control.h"
#include "gateway_audio.h"
#include "psp_host.h"

int main(void)
{
    stdio_init_all();
    if (!rjm_joypad_backend_init()) return 1;

    gw_network_init();
    gw_control_init();
    gw_audio_init();
    while (true) {
        bt_task();
        rjm_joypad_backend_task();
        gw_control_task();
        gw_network_task();
        rjm_psp_host_task();
        gw_audio_task();
        sleep_us(100);
    }
}
