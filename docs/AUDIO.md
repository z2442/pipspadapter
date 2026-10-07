# Bluetooth headphones — Pico Gateway 1.5.10

**System audio update:** install `artifacts/Pico-Gateway-1.5.10-system-audio.zip`.
Replace the combined PRX, flash the UF2, keep the 1.5.6 companion, and fully reboot
the PSP. Enable the plugin in VSH, GAME and POPS (ARK: `always`). Driver-entry
capture now covers direct kernel audio callers as well as user syscalls, and
starts before application channel reservations. USB suspension keeps capture
hooks and channel tracking installed. Saved headphones reconnect and select
Bluetooth output once both the stream and PSP capture are ready, without the
companion remaining open. Native checks and cross-builds pass; playback across
actual applications/CFW still needs the hardware checks below.

**PRX 1.5.5 hotfix:** normal USB startup suspended the audio worker without
restarting it. Replace the combined PRX using
`artifacts/Pico-Gateway-1.5.5-audio-fix.zip` and reboot. Existing 1.5.3/1.5.4
companion apps and Pico firmware remain compatible. This addresses the reported
worker 0 / capture 0 / USB 1 state; audible playback still needs retesting.


The PSP companion now has a double-buffered dashboard, separate controller and
headphone screens, live status, scrolling device lists, an XMB icon, and the
existing Wi-Fi / diagnostics / system tools. Headphone discovery lists up to
32 nearby **Classic Bluetooth devices**, showing name, Bluetooth address and
RSSI. A dedicated general inquiry runs for up to 30 seconds. When a device does
not supply its name in the inquiry response, the Pico requests its remote name
between inquiry rounds. Devices with missing/unusual class information are not
hidden. Pairing checks whether the selected device actually provides an A2DP
sink; phones/computers in the list may not support that role.

The user reported that Galaxy Buds Live did not appear in the first discovery
implementation. The revised scanner bypasses controller auto-connect and
GIAC/LIAC alternation, removes the audio-class-only filter, and resolves missing
names. Native tests reproduce unnamed/missing-class discovery and name lookup.
The user subsequently confirmed that the headphones pair, but reported
no audio and Unsupported output selection. **Playback with the 1.5.3 update
still needs a hardware retest**. Samsung lists A2DP among their supported profiles:
https://www.samsung.com/us/business/support/owners/product/galaxy-buds-live/

Audio capture is built into **remotejoy-minus.prx**; no separate audio PRX is
required. Version 1.5.3 corrects the misleading missing-plugin message and retries
failed or stalled HostFS reads/replies that could stop audio heartbeats.

## Install all three matching components

- `pico2w/remotejoy_minus_pico2w.uf2`: flash to Pico 2 W in BOOTSEL mode.
- `seplugins/remotejoy-minus.prx`: replace the combined PSP plugin; keep it enabled
  for VSH, GAME and POPS and reboot the PSP to load the new kernel code.
- `PSP/GAME/PicoGateway/EBOOT.PBP`: replace the companion app.

The ready-to-copy archive is `artifacts/Pico-Gateway-1.5.10-system-audio.zip`. Individual files
also use the existing `artifacts/psp/` and `artifacts/pico2w/` paths. Existing
controller, Wi-Fi and mapping records are preserved. Audio output starts on PSP
speakers until saved headphones reconnect and the PSP capture handshake completes.
A manual speaker/mirror choice lasts for the current headphone connection;
reconnecting headphones returns to automatic Bluetooth output. Canceling a
pending connection stops retries; forgetting clears the saved target.

## Pair and play

1. For **Galaxy Buds Live**, wear both earbuds and hold both touchpads for a few
   seconds until the pairing tone. Temporarily disable Bluetooth on the phone
   or other device they normally reconnect to. Opening a case alone may reconnect
   an already-paired device instead of making it discoverable to the Pico.
   Samsung instructions: https://www.samsung.com/us/support/answer/ANS10001319/
2. Open **Headphones**, then **Triangle**. The discovered-device list shows the
   live count, names, addresses and signal levels. Allow name lookup to finish.
   Up/down scrolls the list; **X** pairs the selected device. A name lookup already
   in flight can briefly return Busy; retry once the name appears.
3. A new pairing selects headphones once the stream and PSP capture are ready.
   On the headphone screen, **Left/Right** cycles between PSP speakers, Bluetooth
   headphones, and headphones + PSP speakers. **L/R shoulder buttons** adjust
   headphone volume in 5% steps. **X** selects Bluetooth output if necessary and plays a one-second triangle-wave test tone
   through the ordinary PSP audio API, exercising the PCM capture path.
4. **Select** forgets the headphones after a confirmation. Forget the current
   headphone before pairing a replacement. **O** cancels a scan without stopping
   an established audio route. Leaving the companion keeps an enabled route
   running in the kernel plugin.
5. Pair controllers before enabling headphone output. Explicit controller scan
   reports Busy while headphone streaming/connection setup owns the radio;
   choose PSP speakers to scan/pair another controller, then resume Bluetooth
   output. Already-connected controllers remain usable while audio streams.

## Audio path and recovery

Driver-entry hooks and CFW syscall-table hooks tap PSP output APIs for eight standard channels plus SRC/Output2. They preserve
original output timing and return values, mix on a shared bounded sample timeline,
apply channel volume/panning, duplicate mono, and resample SRC to 44.1 kHz using
nearest-neighbor sampling. Standard 44.1/48 kHz changes are tracked when the
firmware exposes the frequency setter. Driver trampolines relocate ordinary entry
instructions, conditional branches (including branch-likely), jumps and returns,
preserving their delay slots. Unsupported linking/coprocessor transfers or branches
into overwritten instructions leave the driver intact and retain user syscall
capture. Capture groups
are installed independently, and startup retries if the audio driver is not yet
loaded. Standard user cached and uncached RAM aliases are accepted, along with
validated kernel RAM aliases for direct callers. Capture starts in module_start
before the USB initialization delay. Suspend clears mute/routing while preserving
reservations; full plugin stop restores both driver entries and syscalls.

The plugin exchanges a 16-byte legacy probe, negotiated 32-byte diagnostic probe,
or a 1024-byte block containing 252
stereo PCM frames using the existing RemoteJoy HostFS bulk endpoints. The host
advertises a new capability after HELLO; older hosts never receive the extension.
No new USB interfaces/endpoints are added. Controller event submission still runs
before configuration/network work. The Pico buffers PCM, applies the headphone
volume, and sends SBC through BTstack's A2DP Source profile: 44.1 kHz stereo,
16 blocks, 8 subbands, loudness allocation, bitpool up to 35. Encoding and USB
queues are bounded; congested audio drops instead of blocking controller callbacks.
RTP timestamps and fractional sample pacing follow the sample count.

Each PCM/probe exchange returns output flags. PSP speakers are muted only when
Bluetooth output is selected, capture succeeds, and the Pico recently sent media.
Mirror mode keeps them audible. A missing heartbeat restores local playback
within 250 ms; transport waits are bounded. Headphone disconnection removes the
mute flag and triggers bounded reconnect attempts while Bluetooth output remains
selected. The headphone record and link key use separate flash tags.
The app shows PCM, sound (non-silent PCM) and BT media counters. New diagnostics
include the PSP hook mask, captured/dropped blocks, sampled peak and failure
reason. The app reads capture health directly from the combined RemoteJoy PRX,
even when the audio USB heartbeat is absent. It distinguishes unavailable capture
APIs, a stopped worker and a waiting USB link. Headphone
volume adjustments are session-only; the volume at pairing is saved with the
headphone record. Global PSP hardware-volume processing is not copied into PCM;
use the companion's headphone volume setting.

## Qualification and limits

Run `make test-audio` for sanitized mixer, framing, command/state-machine,
discovery/name-resolution, real SDK SBC encoding, queue overflow and reconnect
checks. The SDK's fixed-point codec is compiled with `-fwrapv` for its intentional
signed two's-complement arithmetic; repository audio code retains full overflow
sanitization. Native checks mock time, Bluetooth radio and flash. The PSP plugin,
Pico firmware and EBOOT all cross-build; see BUILD_REPORT.md for the recorded run.

Hardware checks remain necessary: actual Buds Live discovery/authentication/SBC
negotiation and audible stereo; speaker fallback after USB/headphone loss; Wi-Fi
traffic alongside two controllers and audio; game/POPS/CFW output paths; suspend,
reboot and app transitions. Audio that bypasses the hooked PSP APIs is not captured.
Channels reserved before plugin load are not reconstructed; reboot after installing
and enable the plugin in each application mode. Direct kernel calls to exports
whose prologues cannot be relocated retain local playback but bypass capture.
The finite mixer rejects blocks that cannot fit its 8192-frame lookahead instead
of muting local playback. Bluetooth A2DP adds buffering latency. Microphone/HFP,
BLE LE Audio, AAC/aptX, headset media-button control and game-specific internal
mixer/DMA hooks are not implemented.

BTstack profile reference: https://bluekitchen-gmbh.com/btstack/profiles/
