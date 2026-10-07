# Build and verification — 2026-10-07

## System audio capture and automatic routing — 1.5.10

Audio previously intercepted only user syscalls and started after the USB worker's
three-second delay. Applications using kernel driver calls, or reserving channels
before that delay, could play through speakers while the companion tone worked.

Capture now starts synchronously in module_start and hooks audio driver entries
as well as user syscalls. A MIPS trampoline preserves displaced instructions,
conditional branches/branch-likely, jumps, returns and delay slots. Unsupported
control transfers fall back to syscall capture without rewriting the driver.
USB suspend clears routing but preserves hooks/channel metadata. A reply racing
suspend cannot restore mute. Full stop restores driver instructions and syscalls.
Saved headphones reconnect at boot and select Bluetooth output after the stream
and capture handshake, independently of the companion. Explicit speaker/mirror
choices survive USB/app transitions during the same headphone connection.

Verified: PSP combined PRX and Pico UF2 cross-builds; ASan/UBSan audio suite,
including differential MIPS execution, patched-entry interception/restoration,
unsafe-prologue fallback, user/kernel capture, actual USB suspend/resume bodies,
pause/reply race, saved-headphone startup, stale-capture deferral, manual routing,
disconnect/reconnect, cancel/forget and real SDK SBC encoding. Network, lwIP and
RP2350 USB regression suites pass. Package: `Pico-Gateway-1.5.10-system-audio.zip`,
with PRX/UF2 1.5.10 and the existing companion 1.5.6.

No hardware playback claim is made. Test XMB, native games, homebrew, POPS and
suspend/app changes on the user's PSP/CFW. The plugin must load in each mode.
Already-reserved channels, unsupported kernel entry prologues and private
mixer/DMA paths remain limits; native mocks cannot qualify real Sony firmware.
Build/test logs and checksums accompany the package.

## Capture semaphore permissions — PRX 1.5.7

The user reports tap 0, peak 0, drops 129, hooks ffff and intermittent
Audio mixer busy during the companion tone. PCM/BT counters increase with
zero non-silent blocks. The hook retained the user's K1 protection mask while
polling its private kernel semaphore. A permission rejection was reported as
mixer contention and discarded each block.

Capture now validates the caller's PCM range before clearing K1 for the private
mixer operation, and restores K1 on both lock failure and success, before the
original Sony output call. Native mocks reject private semaphore access with
user K1, verify capture and restoration, and verify invalid pointers are rejected
before permissions change. Removing the fix reproduces failure on the first
capture block. The complete native audio suite and PSP PRX cross-build pass.
Hardware playback still needs confirmation. This PRX-only update retains the
1.5.6 companion and existing Pico firmware.


## Companion tone test — 1.5.6

After PRX 1.5.5 the user confirms output selection works; PCM and Bluetooth
counts rise but sound remains zero. This indicates silent PCM at the Pico.
The companion's X action previously switched local-speaker selection to
Bluetooth and discarded audio API failures. It now preserves the chosen route,
reports channel/output errors, plays a three-second tone and displays PSP tap,
peak, drops and hook mask. Tests run the production tone generator with channel
and output failures plus nonzero stereo sample checks. Audio suites and the
app cross-build pass. This app-only update keeps PRX 1.5.5 and existing firmware;
the remaining capture/playback failure requires the new hardware counters.


## Audio worker resume fix — PRX 1.5.5

Hardware diagnostics reported PRX 1.5.4, worker 0, capture 0, USB 1, capabilities
6, and error 0 on ARK-5. Controllers and networking worked. The startup sequence
in main.c calls rjmUsbSuspend followed by rjmUsbResume: suspend stops the audio
worker and removes its hooks, while the previous resume only reactivated USB.
The worker therefore remained stopped after normal startup.

Resume now restarts the audio worker and restores capture hooks before USB
activation. The regression compiles the actual production resume function with
the audio implementation, verifies stop/resume restores capture and worker
health, and verifies repeated resume does not duplicate hooks. Removing the
restart reproduces the failed worker-alive assertion. All native audio suites
and the combined PSP cross-build pass. Audible playback still needs hardware
confirmation. This PRX-only fix works with the 1.5.3/1.5.4 Pico firmware and app;
no firmware reflash is required. The loaded PRX reports 1.5.5.


## Audio transfer investigation — 1.5.4

The user confirms working controllers and networking but no audio heartbeat.
This diagnostic build exposes audio exchange attempts, replies, transfer step
and the actual kernel/USB error in the Headphones screen. USB completion waits
now supply an explicit result-bit output pointer. No hardware root cause or
audible playback fix is claimed. The reported working controller connection
narrows the investigation beyond initial enumeration and handshake.


**1.5.3 builds and passes native regression checks.** The user confirmed that
Galaxy Buds Live now pair, then reported no PSP audio and an Unsupported result
when selecting Bluetooth output. Physical playback with this update still needs
a user retest; no agent-operated hardware tests were performed.

## Combined PRX status and USB recovery — 1.5.3

Audio remains part of remotejoy-minus.prx. The app previously inferred a missing
plugin from an absent Pico heartbeat, which could also mean a stalled USB link.
Local command 04 now reports the combined PRX version, worker/capture health,
USB capabilities and exchange counters without requiring a Pico transaction.
The Firmware screen shows the loaded combined PRX version.

The HostFS pump now retries rejected submissions and failed callbacks, preserves
pending acknowledgements, and recovers timed-out reads/replies. Native tests
exercise these failure paths, short legacy context packets and reset callbacks.
Combined PSP plugin, companion and Pico cross-builds pass. Audio and full
network/USB regression logs accompany this package. Audible hardware playback
still requires retesting; this is not a confirmed diagnosis of the user's device.

## Headphone capture fix — firmware/plugin/app 1.5.2

The previous PSP installer required all twelve primary audio hooks to have
relocatable first instructions. A missing optional export or a branch/jump in
any prologue disabled the entire tap. The Pico then rejected headphone output
because the capture-ready bit was absent. The reported Unsupported result is
consistent with that guard; the exact failing export on the user's PSP is not
known from a kernel log.

The plugin now intercepts the CFW audio syscall table and calls the original
Sony functions directly, preserving their entry instructions. Standard,
SRC and Output2 capture groups are enabled independently; an optional missing
API no longer disables working groups. If the audio driver is not loaded yet,
the worker retries installation once per second. User cached/uncached RAM aliases
are validated before copying PCM. Native tests run the actual hook wrappers,
original-call forwarding, missing optional APIs, SRC-only availability, cached
and uncached PCM, local mute/fallback, worker framing and old-host compatibility.
Sony kernel and CFW execution remain hardware qualification items.

New pairings request headphone output when stream/capture are ready. X test tone
also selects Bluetooth output if necessary. Headphone status reports capture availability. A negotiated diagnostic probe reports PSP
captured blocks, dropped blocks, PCM peak, installed hook mask and capture reason.
The app shows USB PCM blocks, non-silent blocks and transmitted SBC packets, so
silent transport no longer looks like successful sound capture. Diagnostic probes
and PCM blocks share a sequence counter; probes do not create false drop counts.
The old 80-byte audio status and 16-byte probe remain compatible.

Verified: combined PSP PRX, Pico 2 W ELF/UF2, companion EBOOT with XMB icon;
ASan/UBSan mixer/framing/PSP-hook/A2DP/real-SBC checks; descriptor, NAT/DHCP,
lwIP ownership/queue and RP2350 cancellation/recovery regression suites. Builds
emitted no compiler/import-fixup warnings. Codec sources use -fwrapv for their
intentional signed arithmetic; application code retains full overflow sanitization.
Pico size totals: 744,964 text/flash-accounted bytes, 162,828 BSS bytes. PSP plugin:
36,824 text, 876 data and 148,440 BSS bytes. Detailed logs accompany the package.

Install **all three components and reboot the PSP**, then open Headphones and
press X. Capture should report Ready; PCM, sound and BT counters should increase
while the tone plays. If Unsupported persists, record the capture message/hook
mask and PSP model/CFW. If transport runs but sound stays zero, record the capture
reason and whether X tone or only game audio fails. Physical stereo, suspend/app
transitions, and concurrent controller/Wi-Fi/audio behavior still need testing.

## Graphical companion and named discovery — 1.5 / 1.5.1

The PSP app gained a framebuffer dashboard, card navigation, controller/headphone
screens, status rows, scrolling named-device lists and an XMB icon. The first
headphone scan did not find the user's Buds Live. Dedicated Classic GIAC scanning
now avoids HID auto-connect/LIAC alternation, accepts unusual/missing device classes,
requests missing remote names, and lists names, addresses and RSSI for up to 32
devices. The user has since confirmed headphone pairing works. A2DP uses SBC
stereo at 44.1 kHz with bounded PCM/encoding queues over existing RemoteJoy USB
endpoints. The protocol and installation details are in AUDIO.md and PROTOCOL.md.

Earlier network history: the user confirmed Internet access with 1.2, then
reported crashes/intermittent Pico/DHCP behavior after 1.3. The 1.4 fixes below
were build/native verified; broad physical stability remains a hardware check.

## Stability and recovery fixes — firmware/plugin 1.4

Inspection found that the backported HCD returned false for every transfer abort.
TinyUSB core nevertheless released the endpoint as if cancellation succeeded.
The gateway's config timeout/reset paths then reused a buffer still owned by
hardware. A hardware receive timeout also left pending EPX transfers unserviced.
These are concrete software defects; the exact cause of each reported PSP crash
has not been established from an exception log or the PSP model/CFW.

The backend now stops active EPX transactions, rolls back only unacknowledged
buffer PIDs, clears buffer/completion status, releases cancelled transfers without
creating a completion callback and resumes pending endpoints. Pending cancellation
never touches the current transfer. Device teardown stops EPX before releasing its
endpoint records. Receive timeout recovery resumes pending traffic after stopping
hardware and restoring ownership. Config response timeout is 750 ms, below the
PSP app's 1 s exchange deadline; a short retry delay allows queued callbacks to
drain before buffers are reused. Endpoint STALL still requires cable reconnect.

PSP config exchanges arm the reply receive before sending a command, consult USB
bus state if the attach callback was missed, and discard up to four stale replies
within the same deadline without replaying commands. Successful exchanges no
longer cancel completed requests. The app clears stale status on failed reads.

PSP network handle/mbuf operations are serialized with a semaphore against handle
destruction and reinitialization. USB flush now occurs before dequeueing a Sony
mbuf, so the worker holds no mbuf/function pointer over a blocking USB send.
Shutdown stops the worker before restoring callbacks. Hook instruction patching
briefly disables interrupts. RX length is checked against the DMA buffer and its
cache invalidated after completion. These changes compile; native tests cannot
execute Sony kernel lifecycle/locking behavior, which remains a hardware check.

The actual HCD/backend native tests now cover active/pending cancellation,
resubmission, receive timeout recovery with another endpoint waiting, active
teardown, control DATA1 stages and 2,000 cancel/reconnect cycles. Register/IRQ
timing remains mocked. NAT, DHCP/ARP, framing, protocol and lwIP tests pass under
ASan/UBSan. Default and optional POPS PSP PRX builds emit no warnings.

Install all three components and reboot the PSP to replace the resident plugin.
The 1.2 ZIP is retained as the last user-confirmed working release. Re-test app
switching, repeated Internet Test launch/exit, DHCP reconnect without Pico reboot,
and controller traffic. Record PSP model/CFW and failing app names if crashes recur.
Logs: `artifacts/logs/stability-1.4-*`.

## Throughput fix — firmware 1.3

The Pico SDK 2.2.0 TinyUSB RP2 backend assigns bulk transfers to single-buffered
asynchronous interrupt channels. That controller path handles one 64-byte packet
per 1 ms USB frame, consistent with the reported ceiling. Upstream issue:
https://github.com/hathach/tinyusb/issues/1766

Only the RP2 controller backend is backported from TinyUSB revision
`840ffe3ac152394347d27a0d4841f4c3c49ac944`; the SDK USB core stays pinned.
Bulk endpoints now use EPX and RP2350 STOP_ON_NAK scheduling, allowing multiple
packets per frame while idle endpoints yield to other pending transfers.
Host IN remains single-buffered by a documented local modification, avoiding
speculative reads across PSP short-packet batch boundaries; OUT is doubled.
`RJM_FAST_USB=OFF` selects the original SDK backend for comparison.

Network queues increase from four to 12 frames each. USB reads increase from
512 to 2048 bytes. Each network task drains a bounded burst, stopping after a
250 us budget (checked after each packet) or the queue depth. USB completion and
submission run each main loop with a 100 us sleep; controller sampling remains
on its 1 ms timer and queued controller writes are submitted before networking.
Wi-Fi station joins disable power saving. PSP Internet Test now reports KiB/s
for HTTP transfer time, including waiting for the first response bytes.

`make test-rp2` compiles the actual vendored driver and buffer code against RAM
registers. It verifies EPX allocation for bulk, controller service while USBNet
IN is NAKing, PID/buffer restoration, eight bulk packets without an SOF advance,
and short single-buffer RX. Register alias effects and physical USB timing are
not simulated. This proves software scheduling, not a measured download speed.
Native lwIP tests also verify burst draining, bounded overflow and full-MTU NAT.
Logs: `artifacts/logs/throughput-1.3-build-and-tests.log`.

Install the updated Pico UF2 and PSP app; the PSP plugin is unchanged. The 1.2
ZIP is retained for rollback. Re-run the 1 MiB LAN fixture and compare KiB/s,
drop/USB error counters and controller latency on the same router and server.

## Internet forwarding fix — firmware 1.2

The user reported that PSP address assignment worked but Internet access failed.
A regression test using real lwIP Ethernet output and router ARP resolution
reproduced an egress failure in firmware 1.1. The forwarding adapter allocated
complete IP packets with `PBUF_RAW`, leaving no space for lwIP to prepend the
Ethernet header. Local DHCP/ARP replies do not traverse this Wi-Fi egress path.

Firmware 1.2 allocates those packets with `PBUF_LINK`, retaining fixed-pool
allocation while reserving link-layer header space. The updated test fails with
the old allocation and passes with the fix. It covers cold router ARP resolution,
cached-router forwarding, reverse NAT, a full 1500-byte IP packet, queue pressure
and 2,000 forwarding/reset cycles under ASan/UBSan. The previous test captured IP
output before Ethernet encapsulation and therefore missed this fault.

Only the Pico UF2 changes; the PSP plugin and app from 1.1 remain compatible.
Hardware Internet access with 1.2 still requires verification. Connection Status
must show the Pico joined to a router with an address and gateway, in addition to
the PSP obtaining its separate USB lease. Build/test logs are in
`artifacts/logs/network-fix-build-and-tests.log`.

## Implemented integration

- Managed RemoteJoy + USBNet + config functions, one global activation owner.
- ARP/DHCP replies, local ICMP echo, Wi-Fi raw-API IPv4 NAT for TCP/UDP/ICMP,
  DNS forwarding/alias replies, ICMP error translation and TCP MSS adjustment.
- Fixed queues with priority for ARP/DHCP/DNS/ICMP and TCP control traffic.
- Wi-Fi station setup/reconnect/flash persistence and independent USB protocol.
- PSP OSK app, controller management and bounded network diagnostics, including
  a sustained-download byte count/hash check.
- Error, packet, mapping, processing/completion and memory high-water counters.

The Wi-Fi interface is created before binding raw sockets; a new join clears the
old DHCP lease and DNS servers so stale state cannot be saved as a successful
connection. USBNet hook failure leaves configuration available; the owner handles
XMB auto-connect suppression independently of networking initialization.

## Tools and pinned inputs

- PSP GCC 15.1.1 (20250425), PSPSDK/CFW libraries at `/home/z2442/pspdev`.
- ARM GCC 13.2.1 (20231009), locally unpacked compiler/newlib under `.build-tools/arm`.
- CMake 3.28.3, Pico SDK 2.2.0 (`a1438dff1d38bd9c65dbd693f0e5db4b9ae91779`).
- picotool 2.2.0 (`a7eb3988f0645239185fadb4e25d8279478c2dbb`), local UF2 generator.
- joypad-os `667c38dd43e4081ae63f0cfada01362bb135df2b`, all seven existing
  RemoteJoy patches retained.
- lwIP `77dcd25a72509eb83f72b033d219b1d40cd8eb95`.
- TinyUSB `86ad6e56c1700e85f1c5678607a762cfe3aa2f47`.
- RemoteJoy/USBNet source revisions are recorded in ARCHITECTURE.md.

Build dependencies were restored in the workspace after temporary files were
removed between sessions. Root Makefile defaults now point to those persistent
local dependencies. No desktop Rust gateway is compiled for the Pico.

## Verified results

| Check | Result |
|---|---|
| Combined PSP PRX | Pass |
| Combined PRX with optional POPS 2P/GunCon | Pass |
| Legacy RemoteJoy build with SDK compatibility header | Pass |
| Pico 2 W firmware 1.4, UART diagnostics, ELF/UF2 | Pass |
| Pico Gateway PSP EBOOT.PBP | Pass; import tables fixed without warnings |
| Composite descriptor/framing tests | Pass |
| Native NAT/ARP/DHCP/config-message tests | Pass |
| Actual lwIP Ethernet/ARP and raw input/output integration | Pass |
| Queue priority/overflow and 2,000 reset/forward cycles | Pass |
| 30,000 malformed-input iterations under sanitizers | Pass |
| Native packet-pool ownership/leak assertions | Pass |
| RP2350 EPX scheduling, NAK yielding, PID and short RX | Pass |
| Transfer fixture checksum | 1,048,576 body bytes, FNV `9ccc9dc5` |

Final successful firmware, PRX and app builds emitted no compiler/import-fixup
warnings. New network/control modules and the PSP app use strict warning checks.
ASan and UBSan are enabled; UBSan errors fail tests. LeakSanitizer is disabled
because of execution-environment tracing. Native lwIP uses 8-byte host alignment;
firmware uses the ARM 4-byte ABI. The fixture script compiles with Python.

Native tests verify TCP/UDP/ICMP translation and checksums, DNS aliases, ICMP
quoted-tuple restoration, ARP probes, DHCP OFFER/ACK/NAK, invalid checksums and
fragments, pool exhaustion/timeouts, counter wrap, remapped composite descriptors,
split/large USB batches, endpoint table limits and malformed protocol packets.
The lwIP integration test executes real raw-PCB callbacks with mocked radio,
clock and synchronization; it does not simulate RF, TinyUSB hardware or Sony CFW.

## Final Pico memory from ELF/map

| Region | Bytes |
|---|---:|
| Flash image / binary file | 688,920 |
| `.data` | 5,344 |
| `.bss` | 131,392 |
| SRAM vectors + uninitialized data | 288 |
| Static SRAM total | 137,024 |
| Minimum linker heap reservation | 2,048 |
| Stack reservation | 4,096 |
| Static SRAM plus reservations | 143,168 |

Approximately **672.8 KiB flash**, **133.8 KiB static SRAM**, **139.8 KiB including
minimum reservations**, within Pico 2 W's 4 MiB flash/520 KiB SRAM. Stack was
increased to 4 KiB for the added control/network call chains. Runtime libc heap
can grow beyond the minimum reservation; real stack high-water marks and RF-load
memory peaks are not measured. Statistics expose sampled libc heap usage/peak
and lwIP allocator/packet-pool peaks. The native forwarding stress test returns
all packet-pool blocks after each reset.

NAT uses eight TCP, 24 UDP and eight ICMP mapping records; no per-session TCP
proxy buffers. USBNet reads 2048-byte chunks and reassembles in 1514 bytes;
network queues each hold 12 fixed frames. Normal forwarding uses lwIP's fixed
pbuf pool; native ARP handling may allocate bounded queued copies on cache misses.
Existing lwIP heap remains 12,000 bytes with 24 packet-pool blocks.

## Remaining qualification and limits

The user confirmed Internet forwarding with 1.2. The 1.4 release still needs ARP/gateway ping, DNS, UDP/TCP/HTTP, known-data transfer, controller
coexistence, unplug/replug/suspend and router-restart tests. Exact USB descriptor
numbers and PSP config syscall loading need confirmation for each model/CFW.
No throughput, radio latency, dropped-report or long-duration stability claim
is made without those measurements.

Forwarding is nonfragmented IPv4; IPv6, UPnP, unsolicited inbound sessions and
advanced game NAT traversal are not implemented. The pinned RP2350 TinyUSB
clear-stall function panics, so endpoint STALL recovery requires reconnecting
USB. Config transfer timeouts have bounded abort/retry handling. Advanced mapping
and DS3-specific pairing continue to follow RemoteJoy's existing workflow.

Artifacts, license notices, ELF/map files and build/test logs are in `artifacts/`.
`HARDWARE_TESTS.md` gives the procedure; `PROTOCOL.md` documents the wire format.
