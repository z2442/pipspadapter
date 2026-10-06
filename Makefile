PICO_BUILD ?= remotejoy-minus/pico2w/build-gateway
PICO_SDK_PATH ?= $(abspath .build-tools/pico-sdk)
PICO_TOOLCHAIN_PATH ?= $(abspath .build-tools/arm/root/usr)
PICOTOOL_DIR ?= $(abspath .build-tools/picotool/install/picotool)

.PHONY: all psp pico app test test-lwip test-rp2 test-audio
all: psp pico app test test-lwip test-rp2 test-audio
psp:
	$(MAKE) -C remotejoy-minus clean
	$(MAKE) -C remotejoy-minus RJM_GATEWAY=1
pico:
	cmake -S remotejoy-minus/pico2w -B $(PICO_BUILD) \
	  -DPICO_SDK_PATH=$(PICO_SDK_PATH) -DPICO_TOOLCHAIN_PATH=$(PICO_TOOLCHAIN_PATH) \
	  -Dpicotool_DIR=$(PICOTOOL_DIR) -DPICO_NO_PICOTOOL=0 -DRJM_GATEWAY_UART=ON
	cmake --build $(PICO_BUILD) --parallel 4
app:
	$(MAKE) -C psp/gateway_config_app
test:
	$(CC) -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined -g \
	  -Iremotejoy-minus/pico2w remotejoy-minus/pico2w/gateway_wire.c \
	  remotejoy-minus/pico2w/tests/gateway_wire_test.c -o /tmp/pipsp-gateway-wire-test
	ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=halt_on_error=1 /tmp/pipsp-gateway-wire-test
	$(CC) -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined -g \
	  -Iremotejoy-minus/pico2w -Ishared remotejoy-minus/pico2w/gateway_net.c \
	  shared/gateway_protocol.c remotejoy-minus/pico2w/tests/gateway_net_test.c \
	  -o /tmp/pipsp-gateway-net-test
	ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=halt_on_error=1 /tmp/pipsp-gateway-net-test
test-lwip:
	$(CC) -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined -g -DMEM_ALIGNMENT=8 \
	  -Iremotejoy-minus/pico2w/tests/stubs -Iremotejoy-minus/pico2w \
	  -I$(PICO_SDK_PATH)/lib/lwip/src/include \
	  remotejoy-minus/pico2w/gateway_net.c remotejoy-minus/pico2w/gateway_network.c \
	  remotejoy-minus/pico2w/tests/gateway_lwip_test.c \
	  $(PICO_SDK_PATH)/lib/lwip/src/core/*.c $(PICO_SDK_PATH)/lib/lwip/src/core/ipv4/*.c \
	  $(PICO_SDK_PATH)/lib/lwip/src/netif/ethernet.c -o /tmp/pipsp-lwip-test
	ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=halt_on_error=1 /tmp/pipsp-lwip-test
test-rp2:
	$(CC) -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined -g \
	  -Iremotejoy-minus/pico2w/tests/rp2_stubs -I$(PICO_SDK_PATH)/lib/tinyusb/src \
	  -I$(PICO_SDK_PATH)/src/rp2350/hardware_structs/include \
	  -I$(PICO_SDK_PATH)/src/rp2350/hardware_regs/include \
	  remotejoy-minus/pico2w/tests/gateway_rp2_test.c -o /tmp/pipsp-rp2-test
	ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=halt_on_error=1 /tmp/pipsp-rp2-test

test-audio:
	python3 tests/run_audio_tests.py --pico-sdk "$(PICO_SDK_PATH)" --cc "$(CC)"
