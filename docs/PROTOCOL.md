# Pico Gateway USB configuration protocol, version 1

Configuration is a dedicated PSP USB function (`ff/50/01`), independent of
USBNet, Sony's network modules, DHCP and Wi-Fi. RemoteJoy owns global activation;
USBNet initialization failure leaves RemoteJoy and configuration available.
Register order normally gives RemoteJoy interface 0 (`81/02/03`), USBNet 1
(`84/05`), configuration 2 (`86/07`). The host discovers actual descriptors and
rejects endpoint collisions or endpoint numbers outside its table. These
PSP-assigned numbers still need hardware verification.

Every request and response occupies exactly **256 bytes**, including zero padding.
The host always reads/writes a complete 256-byte transfer. No network framing or
short-packet sentinel is used on configuration endpoints. One PSP syscall
serializes one exchange; the Pico responds before arming the next request.

| Offset | Bytes | Meaning |
|---|---:|---|
| 0 | 4 | ASCII `PGW1` |
| 4 | 1 | Version, 1 |
| 5 | 1 | Command |
| 6 | 1 | 0 request, 1 response |
| 7 | 1 | Reserved, zero |
| 8 | 2 | Request ID, little endian |
| 10 | 2 | Payload length, little endian, at most 240 |
| 12 | 2 | Result, little endian; zero on requests |
| 14 | 2 | Reserved, zero |
| 16 | variable | Payload; remaining bytes must be zero |

Responses echo command/request ID. No shared packed C structure crosses MIPS/ARM.
Result codes: 0 OK, 1 invalid, 2 busy, 3 not found, 4 failed, 5 unsupported,
6 offline. An OK Wi-Fi connect response means the asynchronous attempt was
started; poll status until connected or failed. Credentials are never returned.

## Commands

| Command | Request payload | Response payload |
|---|---|---|
| `01` version | Empty | Firmware text, length-delimited |
| `02` status | Empty | 152-byte status below |
| `03` statistics | Empty | 17 little-endian u32 counters below |
| `04` local plugin status | Empty | 40 bytes; handled by combined PSP PRX without USB |
| `10` Wi-Fi scan | Empty | Empty; poll status for completion/count |
| `11` Wi-Fi result | u8 index | SSID[33] including NUL, i16 RSSI LE, u8 security |
| `12` Wi-Fi connect | u8 SSID length, u8 password length, u8 security, SSID bytes, password bytes | Empty |
| `13` Wi-Fi disconnect | Empty | Empty; saved record retained |
| `14` Wi-Fi forget | Empty | Empty; station disconnect and record removal |
| `20` Bluetooth scan | Empty | Empty; explicit 20-second scan, at most 16 results |
| `21` Bluetooth result | u8 index | Address[6], i8 RSSI, name[40] including NUL |
| `22` Bluetooth pair | u8 slot (0/1), optional address[6] | Empty; 60-second attempt |
| `23` Bluetooth forget | u8 slot | Empty |
| `24` Bluetooth assignment | u8 source slot, u8 target slot | Empty; swap slot assignments |
| `25` Cancel Bluetooth pairing/scan | Empty | Empty |
| `30` Save | Empty | Empty; persist active successful Wi-Fi credentials |
| `31` Reboot | Empty | Empty; reboot after response transfer finishes |

SSID length is 1–32 bytes, password 0–63 bytes, no embedded NUL. Security codes
are 0 open, 2 WPA personal, 4 WPA2 personal, 6 WPA/WPA2 personal. Open networks
require an empty password; secured networks require 8–63 bytes. WEP/enterprise
are unsupported. Scan code 1 reports WEP; WPA privacy flags are normalized.
Successful station credentials persist automatically in a separate versioned,
checksummed BTstack flash TLV record. The existing AP password/bond/profile
records are preserved. A reconnect to unchanged credentials does not rewrite
flash. Bluetooth pairing is asynchronous; success is indicated by slot status.
Player 2 remains subject to RemoteJoy's existing POPS policy.

## Status payload

| Offset | Meaning |
|---|---|
| 0 | Wi-Fi state: 0 disconnected, 1 joining, 2 DHCP, 3 connected, 4 failed |
| 1 | Wi-Fi scan active |
| 2 | Wi-Fi result count, max 16 |
| 3 | Active station credentials saved |
| 4 | Signed i16 RSSI, LE |
| 6 | SSID[33], NUL terminated |
| 39 | Reserved |
| 40, 44, 48 | IPv4 address, gateway, upstream DNS, each u32 LE |
| 52 | USBNet mounted |
| 53 | RemoteJoy handshake complete |
| 54 | Bluetooth scanning |
| 55 | Bluetooth result count, max 16 |
| 56 | Controller slot 0, 48 bytes |
| 104 | Controller slot 1, 48 bytes |

A slot contains assigned u8, connected u8, address[6], name[40]. An IPv4 value
is numeric network order serialized LE: `10.77.0.1` is value `0x0a4d0001`.

Statistics order: USB RX frames, USB TX frames, drops/malformed, USB errors,
forwarded Wi-Fi RX packets, forwarded Wi-Fi TX packets, TCP sessions, UDP
mappings, ICMP mappings, ARP replies, DHCP replies, maximum queued-button USB
completion time (us), maximum Bluetooth report callback processing time (us),
libc heap used bytes, sampled libc heap peak bytes, lwIP heap peak bytes,
packet-pool peak blocks. Actual radio latency and game injection latency are
not measured by these processing/completion counters. Heap peak is sampled;
lwIP allocator/pool peaks are tracked by lwIP itself.

The PSP app imports `picoGatewayExchange` from syscall library `PicoGateway`
(NID `6aa85178`). Buffers are validated against user RAM bounds for the PSP model;
packets are copied into aligned kernel buffers, exchanged asynchronously with
bounded waits, validated, then copied back. Enable the combined PRX for GAME
before launching the app. No networking initialization is required for this
syscall. Config-only operation should be included in hardware qualification.

## Headphone audio extension (firmware 1.5 / discovery update 1.5.1)

Protocol version 1 and the original status/statistics layouts are unchanged.
New commands use the same configuration exchange and result codes:

| Command | Request | Response |
|---|---|---|
| `40` Audio status | Empty | 80 bytes below |
| `41` Discover nearby devices | Empty | Empty; dedicated 30-second Classic GIAC scan, max 32 devices |
| `42` Discovered device | u8 index | Address[6], i8 RSSI, name[40]; remote names fill in asynchronously |
| `43` Pair audio device | Address[6] from discovery | Empty; asynchronous A2DP negotiation, 20-second deadline |
| `44` Forget headphones | Empty | Empty; removes headphone record and Classic link key |
| `45` Set output | u8: 0 PSP, 1 Bluetooth, 2 both | Empty; requires a target and a compatible capture probe for Bluetooth |
| `46` Headphone volume | u8 0–100 | Empty; session-only adjustments |
| `47` Cancel audio discovery/pairing | Empty | Empty; established playback survives scan cancellation |

Discovery accepts Classic results regardless of CoD and resolves missing names;
A2DP capability is checked when pairing. BLE advertisements are not A2DP devices.
Pairing a device assigned to a controller is rejected. Audio scan and controller
scan/pairing are serialized. Pairing a replacement requires forgetting/disconnecting
the current headset. Pair returns Busy while a remote name lookup is in flight.

Audio status bytes: 0 state (0 no device, 1 offline target, 2 connecting, 3 stream
opened/suspended, 4 stream started, 5 failed); 1 requested output; 2 volume;
3 discovery active; 4 discovered count; 5 target assigned; 6 compatible USB probe
seen; 7 Bluetooth error; 8–13 address; 14–53 name including NUL; 54 capture hooks
ready; 55 headphone record persisted. LE u32 counters at 56 media packets,
60 underflows, 64 drops, 68 sample rate, 72 age of last PCM block in ms (all ones
if none). Bytes 76 discovery phase (0 idle, 1 inquiry, 2 name lookup), 77 named
result count, 78 last scan/name error, 79 reserved zero.

The existing RemoteJoy HELLO response advertises capability bit `2` alongside
context bit `1`. After context response, the Pico keeps the HostFS IN read armed
for up to 1024 bytes. `0x8ffc0002` is the audio command under HostFS magic
`0x782f0812`. Probes are exactly 16 bytes; PCM blocks exactly 1024:

| Offset | Meaning |
|---|---|
| 0, 4 | LE u32 HostFS magic, audio command |
| 8 | LE u32 stereo frame count: 0 probe or 252 PCM |
| 12 | LE u32 sequence, bit 31 marks capture hooks ready |
| 16 | Interleaved signed 16-bit LE left/right PCM at 44,100 Hz |

The acknowledgement is the original 12-byte HostFS response with audio command.
Its u32 at offset 8 contains bit 0 capture/stream requested, bit 1 mute local
speakers. Mute requires recent successful A2DP media sends; it clears on link
loss/congestion. The kernel also gates mute on successful PCM capture and a
heartbeat no older than 250 ms. Each transport wait is bounded to 40 ms, with
10 ms semaphore acquisition. Old firmware never opts into this command and gets
no audio packets. The endpoint composition remains unchanged.

## Capture diagnostics and automatic route (1.5.2)

Command `48` (empty request) returns 56 bytes: LE u32 counters at 0 USB PCM blocks,
4 non-silent PCM blocks, 8 PSP capture blocks, 12 PSP capture drops, 16 A2DP media
packets, 20 Pico drops, 24 underruns, 28 last PCM age in ms. LE u16 values at 32
sampled PSP peak, 34 observed PCM peak, 36 installed syscall hook mask; byte 38
capture reason (0 none, 1 untracked channel, 2 rejected buffer, 3 busy mixer,
4 full mixer, 5 no capture APIs); byte 39 diagnostic probe seen. LE u32 ages at
40 last successful media send and 44 last probe; 48–55 reserved zero. Unknown ages
use all ones. Counters are cumulative for the current firmware session.

HELLO capability bit `4` enables a 32-byte probe, still with frame count zero and
original 16-byte header. Bytes 16/20 are LE u32 PSP captured/dropped blocks;
24/26 LE u16 sampled peak/hook mask; byte 28 capture reason; 29–31 reserved zero.
During playback, such a probe is sent every 200 ms without consuming queued PCM.
The receiver accepts old 16-byte probes; old hosts never receive the extension.
Every valid probe and PCM block participates in the same 31-bit sequence counter.

A fresh pair or saved device at boot requests Bluetooth output when A2DP and a
compatible capture probe are ready (1.5.10). Explicit output selection cancels
that pending automatic request for the current connection. USB reset preserves
the chosen output; headphone disconnection clears the route and rearms automatic
selection for the next connection. Canceling a pending connection stops retries;
forgetting removes the target. PSP speakers stay audible until media is sent.

## Local combined PRX health (1.5.3)

Command 04 is intercepted by picoGatewayExchange. Bytes 0–2 are version major,
minor, patch; 3 indicates built-in audio; 4 worker alive; 5 capture ready;
6 RemoteJoy USB ready; 7 negotiated capabilities; 8–9 hook mask; 10 capture
reason; 11 reserved. Little-endian u32 values at 12/16 are attempted/successful
audio exchanges, 20/24 captured/dropped blocks, and 28 age of last successful
exchange in microseconds (UINT32_MAX before success). Offset 32 is u16 sampled
peak; 34 is the current/last USB exchange step (0 idle, 1 bus lock, 2 receive submission,
3 send submission, 4 send completion, 5 reply completion, 6 reply validation,
7 success); 35 reserved; 36–39 is the signed USB/kernel error code (1.5.4). This query does not depend on the Pico audio heartbeat.
