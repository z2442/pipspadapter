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
