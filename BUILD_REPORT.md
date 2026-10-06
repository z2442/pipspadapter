# Build and verification — 2026-10-06

**Build verified.** The user confirmed Internet access with 1.2 and reported
32–64 KB/s downloads. After 1.3 they reported PSP app crashes, intermittent Pico
detection requiring cable reconnect and DHCP failures requiring Pico reboot.
Firmware/plugin/app 1.4 build and pass native regression checks. Crash-free PSP
operation, recovery without reconnect/reboot, speed and controller coexistence
still need hardware verification. No agent-operated physical tests were performed.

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
