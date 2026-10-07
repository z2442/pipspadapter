PICO_BUILD ?= remotejoy-minus/pico2w/build-gateway
PICO_SDK_PATH ?= $(abspath .build-tools/pico-sdk)
PICO_TOOLCHAIN_PATH ?= $(abspath .build-tools/arm/root/usr)
PICOTOOL_DIR ?= $(abspath .build-tools/picotool/install/picotool)

.PHONY: all psp pico app test test-lwip test-rp2 test-audio test-clean help clean clean-dry-run fresh
all: psp pico app test test-lwip test-rp2 test-audio test-clean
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
test: | .build/tests
	$(CC) -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined -g \
	  -Iremotejoy-minus/pico2w remotejoy-minus/pico2w/gateway_wire.c \
	  remotejoy-minus/pico2w/tests/gateway_wire_test.c -o .build/tests/gateway-wire-test
	ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=halt_on_error=1 .build/tests/gateway-wire-test
	$(CC) -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined -g \
	  -Iremotejoy-minus/pico2w -Ishared remotejoy-minus/pico2w/gateway_net.c \
	  shared/gateway_protocol.c remotejoy-minus/pico2w/tests/gateway_net_test.c \
	  -o .build/tests/gateway-net-test
	ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=halt_on_error=1 .build/tests/gateway-net-test
test-lwip: | .build/tests
	$(CC) -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined -g -DMEM_ALIGNMENT=8 \
	  -Iremotejoy-minus/pico2w/tests/stubs -Iremotejoy-minus/pico2w \
	  -I$(PICO_SDK_PATH)/lib/lwip/src/include \
	  remotejoy-minus/pico2w/gateway_net.c remotejoy-minus/pico2w/gateway_network.c \
	  remotejoy-minus/pico2w/tests/gateway_lwip_test.c \
	  $(PICO_SDK_PATH)/lib/lwip/src/core/*.c $(PICO_SDK_PATH)/lib/lwip/src/core/ipv4/*.c \
	  $(PICO_SDK_PATH)/lib/lwip/src/netif/ethernet.c -o .build/tests/lwip-test
	ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=halt_on_error=1 .build/tests/lwip-test
test-rp2: | .build/tests
	$(CC) -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined -g \
	  -Iremotejoy-minus/pico2w/tests/rp2_stubs -I$(PICO_SDK_PATH)/lib/tinyusb/src \
	  -I$(PICO_SDK_PATH)/src/rp2350/hardware_structs/include \
	  -I$(PICO_SDK_PATH)/src/rp2350/hardware_regs/include \
	  remotejoy-minus/pico2w/tests/gateway_rp2_test.c -o .build/tests/rp2-test
	ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=halt_on_error=1 .build/tests/rp2-test

test-audio:
	python3 tests/run_audio_tests.py --pico-sdk "$(PICO_SDK_PATH)" --cc "$(CC)"

.build/tests:
	mkdir -p "$@"

help:
	@printf '%s\n' 'make all            Build PSP plugin, Pico firmware, companion and run tests' 'make psp/pico/app   Build one component' 'make test          Protocol and networking tests' 'make test-lwip     lwIP integration tests' 'make test-rp2      USB host recovery tests' 'make test-audio    Audio capture, USB and Bluetooth tests' 'make test-clean    Cleanup safety tests' 'make clean-dry-run Preview cleanup' 'make clean         Remove generated files; keep dependencies and releases' 'make fresh         Clean, then build and test everything'

clean:
	python3 scripts/clean.py --pico-build "$(PICO_BUILD)"

clean-dry-run:
	python3 scripts/clean.py --pico-build "$(PICO_BUILD)" --dry-run

fresh:
	$(MAKE) clean
	$(MAKE) all

test-clean:
	python3 tests/test_clean.py
