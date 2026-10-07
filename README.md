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
- **Pico Gateway** PSP app: graphical dashboard, named Bluetooth device lists,
  A2DP headphone pairing/output/volume/test tone, Wi-Fi selection/password via OSK, connection progress,
  IP/gateway/DNS, controller scan/pair/forget/assignment, firmware, reboot, live
  traffic/error/latency/memory counters, and DNS/TCP/HTTP diagnostics.
- Existing RemoteJoy web portal remains a fallback for advanced button mapping.
- Native sanitized packet/protocol tests and actual lwIP callback/queue tests.

**1.5.10 adds driver-level Bluetooth audio capture across PSP applications.**
Audio now hooks driver entries as the controller does, covering direct kernel
calls as well as user syscalls for standard channels and SRC/Output2. Capture
starts before application channel reservations and stays installed across USB
suspend/resume. Saved headphones reconnect and select Bluetooth output without
keeping Pico Gateway open. Speaker and mirror selections remain available.

Install `artifacts/Pico-Gateway-1.5.10-system-audio.zip`: replace the combined PRX,
flash the UF2, and reboot the PSP. Keep the working 1.5.6 companion (also bundled).
Enable the plugin for VSH, GAME and POPS. Native audio/network/USB regressions and
PSP/Pico builds pass; actual XMB/game/homebrew/POPS playback remains a hardware
check. Unrelocatable driver entries retain syscall capture; private audio paths
that bypass these exports and channels reserved before plugin load remain limits.

**PRX 1.5.7 fixes private mixer access from user audio syscalls.**
For tap 0 / drops increasing / Audio mixer busy, replace the combined PRX with
`artifacts/Pico-Gateway-1.5.7-audio-fix.zip` and reboot. Keep the 1.5.6 companion
and current Pico firmware. Native capture regression and cross-build pass;
audible playback remains a hardware retest.

**PRX 1.5.5 fixes the stopped audio worker after USB startup/resume.**
Install `artifacts/Pico-Gateway-1.5.5-audio-fix.zip` over the existing 1.5.3/1.5.4
setup and reboot the PSP. This update replaces only the combined PRX.
The regression reproduces the previous failure; hardware playback awaits retest.

**1.5.3 keeps audio in the combined RemoteJoy PRX and recovers stalled USB audio.**
The app now checks the combined plugin directly instead of reporting a missing
audio PRX when the USB heartbeat is absent. Failed reads/replies are retried.
The user confirmed Buds Live pairing, but Bluetooth output returned Unsupported.
Capture now uses CFW audio syscalls with independent API groups, accepts uncached
PCM buffers, and retries if the audio driver loads late. New pairings select
headphones when ready; X test tone enables Bluetooth output and the screen shows
PCM, non-silent sound and Bluetooth packet counts. Audible playback still needs
a hardware retest.

1.5 / 1.5.1 added the graphical PSP dashboard and Bluetooth headphone pairing/audio.
Headphone discovery shows up to 32 nearby Classic Bluetooth devices with names,
addresses and signal strength, and requests missing device names. The scanner
uses general inquiry independently of controller discovery so unnamed or unusual
class information does not hide devices such as Galaxy Buds Live. The first
scanner did not find the user's Buds Live; the revised discovery behavior is
covered by native tests, but the user has now confirmed headphone pairing.

The kernel plugin taps PSP PCM, sends it over the existing RemoteJoy USB bulk
channel and the Pico encodes SBC for an A2DP headphone. The app selects PSP,
Bluetooth, or both outputs, adjusts headphone volume, and plays a test tone.
Install the matching **PRX, Pico UF2 and EBOOT.PBP**, then reboot the PSP.
The package is `artifacts/Pico-Gateway-1.5.3.zip`.
See [AUDIO.md](docs/AUDIO.md) for controls, Buds Live pairing instructions, supported
capture paths and hardware qualification limits. Builds and native audio/network/
USB checks pass; physical audio and crash-free operation remain hardware checks.

## Install and configure

1. Put `artifacts/psp/remotejoy-minus.prx` at
   `ms0:/seplugins/remotejoy-minus.prx` (or the appropriate internal storage path).
   Enable it for **VSH, GAME and POPS** using your CFW's plugin setup. ARK example:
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
6. Open Controllers and press Triangle to scan/pair. Up/down selects a discovered device; Square
   changes the target player slot; X pairs. With no result selected, X pairs the
   next supported controller. Player 2 follows RemoteJoy's existing POPS policy.
   Controller screens can forget or swap assignments.
7. Open Headphones and press Triangle to discover nearby Bluetooth devices, then
   X to pair. Left/right selects the audio output, L/R changes headphone volume,
   and X plays a test tone. Pair controllers before enabling Bluetooth audio.
   Saved headphones reconnect automatically; the companion can be closed for
   normal playback in other applications.

Use the app's Internet Test for DNS/TCP/HTTP. Square sets a custom `host:port`
(default port 80) and path for larger transfers. The result includes body length
and FNV checksum. An optional LAN fixture is `tests/serve_transfer.py`.
[HARDWARE_TESTS.md](docs/HARDWARE_TESTS.md) describes the complete qualification run.
Normal operation and configuration need no PC, phone or browser.

## Repository layout

- `remotejoy-minus/`: combined PSP plugin and Pico firmware; upstream layout retained.
- `psp/gateway_config_app/`: companion app and its artwork.
- `shared/`: protocol and audio code shared by PSP and Pico.
- `tests/`: native regression tests and hardware test utilities.
- `scripts/`: repository maintenance commands.
- `docs/`: architecture, audio setup, protocol, build reports and hardware checks.
- `pspkit-usbnet/`: original USB networking implementation and host utilities.
- `.build/`: disposable native test outputs.
- `.build-tools/`: downloaded SDKs and toolchains, preserved by cleanup.
- `artifacts/`: packaged releases, preserved by cleanup.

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

```sh
make help           # list build and maintenance commands
make clean-dry-run  # preview generated files/directories to remove
make clean          # remove build outputs and CMake caches
make fresh          # clean, rebuild all three components, run native tests
```

Cleanup needs Python 3, but does not need the PSP SDK. It removes generated PSP
objects/binaries, native test outputs, Python caches, and recognized Pico CMake
build directories (including `PICO_BUILD`). Source, artwork, dependencies and
release archives are retained. Custom `PICO_BUILD` directories must be inside
this repository and contain a CMake cache identifying the Pico source project;
unsafe paths are rejected before anything is deleted. Use `make fresh` rather
than `make -j clean all`, which could race deletion against compilation.

Targets: `make psp`, `make pico`, `make app`, `make test`, `make test-lwip`,
`make test-rp2`, `make test-audio`.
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
See [ARCHITECTURE.md](docs/ARCHITECTURE.md) for the repository inspection and
[PROTOCOL.md](docs/PROTOCOL.md) for exact configuration commands/fields.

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
