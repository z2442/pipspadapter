# PSP Pico 2 W Gateway

A combined RemoteJoy Minus / PSP USBNet accessory for Pico 2 W. RemoteJoy's
controller backend and protocol remain the base. The PSP plugin owns USB
activation and registers RemoteJoy, Ethernet transport and an independent
configuration function.

Implemented:

- Proxy ARP, single-client DHCP (`10.77.0.2/24`, gateway/DNS `10.77.0.1`), local
  gateway ICMP echo, and Wi-Fi IPv4 NAT for TCP, UDP/DNS and ICMP.
- Bounded NAT pools: eight TCP sessions, 24 UDP mappings, eight ICMP mappings.
  TCP MSS is limited to 1360; TCP data remains end-to-end between PSP and server.
- Fixed packet queues, nonblocking TinyUSB transfers and pool-backed lwIP packets.
  Controller transfers are submitted before configuration and network work.
- Wi-Fi station scan/join/reconnect, with successful credentials persisted in a
  separate checksummed flash record. Passwords are not logged or returned.
- Dedicated, versioned USB configuration, available without PSP networking or
  Wi-Fi. USBNet hook initialization failure leaves configuration available.
- **Pico Gateway** PSP app: Wi-Fi selection/password via OSK, connection progress,
  IP/gateway/DNS, controller scan/pair/forget/assignment, firmware, reboot, live
  traffic/error/latency/memory counters, and DNS/TCP/HTTP diagnostics.
- Existing RemoteJoy web portal remains a fallback for advanced button mapping.
- Native sanitized packet/protocol tests and actual lwIP callback/queue tests.

The user confirmed Internet access with 1.2, then reported crashes in other apps,
intermittent Pico detection and DHCP failures requiring Pico reboot after 1.3.
Firmware/plugin **1.4** adds real USB cancellation and timeout recovery, stops
active transfers during device teardown, arms PSP config replies before sending
commands, drains stale replies and protects PSP network handles during app exit.
The fast EPX bulk path from 1.3 remains enabled. Builds and native regression
checks pass; crash-free PSP operation still needs hardware verification.
See [BUILD_REPORT.md](BUILD_REPORT.md).

For 1.4, install the updated **PSP plugin, Pico UF2 and Pico Gateway EBOOT.PBP**.
Reboot the PSP after replacing the plugin to load the new kernel code. The 1.2
ZIP remains available as the previously working rollback release.

## Install and configure

1. Put `artifacts/psp/remotejoy-minus.prx` at
   `ms0:/seplugins/remotejoy-minus.prx` (or the appropriate internal storage path).
   Enable it for **VSH and GAME** using your CFW's plugin setup. ARK example:
   `always, ms0:/seplugins/remotejoy-minus.prx, on`. Use the original filename;
   RemoteJoy's reboot loader expects it. Disable separate USBNet, RemoteJoyLite
   and PSPLink plugins during combined operation.
2. Flash `artifacts/pico2w/remotejoy_minus_pico2w.uf2` onto Pico 2 W. Use the
   powered USB **host** topology in `remotejoy-minus/pico2w/README.md`.
3. Copy `artifacts/psp/PicoGateway/EBOOT.PBP` to
   `ms0:/PSP/GAME/PicoGateway/EBOOT.PBP` and launch **Pico Gateway**.
4. Open Wi-Fi Setup, select a network and enter its password in the PSP OSK.
   The app shows connection progress and assigned IP/gateway/DNS. Successful
   credentials reconnect after Pico reboot. Open/WPA/WPA2 personal are supported;
   WEP, enterprise authentication, hidden/embedded-NUL SSIDs and IPv6 are not.
5. In PSP network settings create/select **Hi-Speed USB**, security none,
   **automatic IP and DNS**. The PSP gets `10.77.0.2`; its DNS queries to the
   Pico gateway are forwarded to the router-provided resolver, with `1.1.1.1`
   fallback when no resolver is supplied.
6. Pair a controller from the app. Up/down selects a discovered device; Square
   changes the target player slot; X pairs. With no result selected, X pairs the
   next supported controller. Player 2 follows RemoteJoy's existing POPS policy.
   Controller screens can forget or swap assignments.

Use the app's Internet Test for DNS/TCP/HTTP. Square sets a custom `host:port`
(default port 80) and path for larger transfers. The result includes body length
and FNV checksum. An optional LAN fixture is `tests/serve_transfer.py`.
[HARDWARE_TESTS.md](HARDWARE_TESTS.md) describes the complete qualification run.
Normal operation and configuration need no PC, phone or browser.

## Build

Source remains in the upstream RemoteJoy layout, with the PSP app under `psp/`
and the byte-serialization protocol under `shared/`. Local build dependencies
are in `.build-tools/` so they survive session restarts. Tool versions are in the
build report; paths can be overridden:

```sh
git -C remotejoy-minus submodule update --init pico2w/external/joypad-os
bash remotejoy-minus/pico2w/scripts/apply-joypad-os-patches.sh
make PICO_SDK_PATH=/path/to/pico-sdk \
     PICO_TOOLCHAIN_PATH=/path/to/arm-toolchain \
     PICOTOOL_DIR=/path/to/picotool/cmake
```

Targets: `make psp`, `make pico`, `make app`, `make test`, `make test-lwip`.
`make all` builds all targets and runs the native suites. `test-lwip` uses the
SDK's actual lwIP sources and mocked radio/clock, with host ABI alignment.
Clean PSP objects when changing compile-time options; the root PSP target does so.
The default firmware build enables UART0 diagnostics on GPIO0/1 at 115200 baud.
Native USB is reserved for PSP host operation.

For optional POPS 2P/GunCon:

```sh
make -C remotejoy-minus clean
make -C remotejoy-minus RJM_GATEWAY=1 RJM_ENABLE_POPS_2P=1 RJM_ENABLE_POPS_AIM=1
```

The corresponding prebuilt PRX is `artifacts/pops/remotejoy-minus.prx`.
Binary licenses, ELF/map files, logs and SHA256 checksums accompany the artifacts.
See [ARCHITECTURE.md](ARCHITECTURE.md) for the repository inspection and
[PROTOCOL.md](PROTOCOL.md) for exact configuration commands/fields.

## Current limits

Forwarding accepts nonfragmented IPv4, with bounded mappings and timeouts.
IPv6, UPnP, unsolicited inbound connections and IP fragment reassembly are not
implemented. UDP mappings are peer-specific; some games' NAT traversal may need
additional behavior. Queue/session exhaustion drops packets instead of blocking
controller servicing. TCP endpoints handle retransmission.

USB endpoint STALL requires cable reconnection: this pinned TinyUSB RP2350 host
backend's clear-stall implementation panics, so automatic halt recovery is not
called. Config write timeout recovery aborts the pending transfer and resumes
request reads. Shutdown/unload of the combined plugin should be done after
closing the PSP app. Wi-Fi radio latency, USB composition on every PSP/CFW,
peak stacks and real performance remain hardware qualification items.
