# PSP Pico 2 W Gateway: inspection and integration

Inspected upstream revisions: RemoteJoy Minus `1e151fcc1f5924607e008a2c817f7dc681af549c`;
pspkit-usbnet `9a962afe4e9a3b17226a0c85d4754010843223a0`.
Sources are kept in their existing directories, with their license notices.

## Answers to the eight initial questions

1. **RemoteJoy enumeration.** `pico2w/psp_host.c` receives TinyUSB's mount
   callback, asynchronously reads the device descriptor and configuration zero
   into a 256-byte buffer, and searches for class/subclass/protocol `ff/01/ff`.
   It opens one bulk IN and two bulk OUT endpoints using the application endpoint
   API (no TinyUSB class driver). The first OUT is HostFS commands; the second is
   asynchronous input. It sends LE magic `0x782f0812`, receives the 12-byte
   HostFS HELLO `0x8ffc0000`, returns a HELLO response advertising context support,
   and reads the optional POPS context. JoyEvents go on the async OUT endpoint;
   button changes queue, analog/aim updates coalesce. A BTstack timer services
   TinyUSB every millisecond and input every 10 ms. Upstream does not check VID/PID,
   list interfaces, or recognize USBNet. Controller HID runs over Bluetooth,
   not the PSP USB interface.
2. **USBNet exposure.** `psp/usbnet.c` registers `UsbnetDriver` with
   `sceUsbbdRegister`, one `UsbInterface` (`0xffffffff,0,1`), and a `UsbData`
   descriptor graph for each speed. Interface class is `fd`, subclass/protocol
   zero, with local bulk endpoints IN `81`, OUT `02`. The PSP bus assigns actual
   interface/endpoint numbers when composing functions. Full-speed packets are
   64 bytes; high-speed packets 512. Device identity is Sony `054c:01c9` on
   activation. Each transfer contains `[u16 LE length][Ethernet frame]` records;
   zero length terminates it. A short packet ends a batch; two zero bytes are
   appended when the transfer would otherwise be a multiple of 64 bytes.
3. **Coexistence.** The descriptor graphs and `UsbInterface` registrations support
   multiple functions, as USBNet already uses alongside PSPLink. RemoteJoy uses
   the same graph model. This makes coexistence plausible without rewriting
   RemoteJoy descriptors. Actual remapping and enumeration on Sony's stack must
   be checked on hardware; source inspection is not proof of working composition.
4. **Current ownership.** RemoteJoy's `main_thread` loads `usb.prx`, registers its
   function, then `rjmUsbStart` starts `USBBusDriver`/`RemoteJoyMinusUSB` and
   activates PID `01c9`. Its power callback deactivates/reactivates; cleanup calls
   `rjmUsbShutdown`, cancels requests, stops and unregisters the function.
   Upstream leaves the global bus driver running. USBNet independently owns
   `bus_up`/`bus_down`: alone it starts/activates on network link-up and releases
   on link-down; beside an already active bus it deactivates, adds itself,
   reactivates, and restores the old composition on failure/unload. Loading both
   unchanged introduces competing global lifecycle operations.
5. **PRX choice.** Build an opt-in combined RemoteJoy PRX. Keep its input hooks,
   wire protocol, and lifecycle owner. Add a managed USBNet transport and the
   original `net.c` hooks. USBNet initialization registers/starts its function
   before RemoteJoy activates the device; network link events do not restart the
   bus. The existing standalone USBNet project stays available for reference.
   Do not load standalone USBNet/RemoteJoyLite/PSPLink alongside the combined PRX.
6. **Pico extension points.** Extend `psp_host.c` for validated discovery,
   diagnostics, device filtering and scheduling; add `usbnet_host.c` for independent
   nonblocking receive and `gateway_wire.c` for portable parsers. Update CMake
   for sources/UART diagnostics. Later extend `lwipopts.h`, `config_store.c`,
   `config_portal.c`, and `joypad_backend.c` for station Wi-Fi, independent config,
   persistence and radio coexistence. The existing Wi-Fi feature is an on-demand
   configuration **AP**, not Internet station connectivity. Stored Wi-Fi password
   configures that AP; there is no saved router SSID or station connection yet.
7. **Proposed layout.** Register RemoteJoy first: expected interface 0 `ff/01/ff`,
   IN `81`, command OUT `02`, async OUT `03`. Register USBNet next: expected
   interface 1 `fd/00/00`, IN `84`, OUT `05`. These are expected bus-assigned
   values, not hardcoded host assumptions. Discover every endpoint from actual
   descriptors. Configuration is deferred: propose third interface `ff/50/01`
   with bulk IN/OUT, subject to PSP endpoint capacity checks before implementation.
   Milestone 1 uses five non-control endpoints, inside TinyUSB's current limit 8.
8. **Concrete first step.** Build upstream baselines, add opt-in managed USBNet
   to RemoteJoy, start both functions before one activation, enumerate/log every
   interface and endpoint, recognize functions independently, and continuously
   receive bounded USBNet chunks after RemoteJoy servicing. Reassemble frames
   across chunk boundaries, validate lengths, count errors, report only the first
   frame/ARP by default. Build both targets, test parsers on the host, then use
   UART and PSP's Hi-Speed USB profile to check real composition, handshake,
   controller input, first DHCP/ARP and disconnect/reconnect. Stop before routing
   until that hardware gate passes.

## Networking/configuration architecture

USBNet's `net.c` interposes Sony WLAN interface up/down/send/ioctl, adds the
"Hi-Speed USB" scan result, and uses Sony mbuf enqueue/dequeue. Games keep using
Sony's network stack. It resolves firmware exports and installs MIPS hooks;
upstream documents testing on PSP-1000/6.60+ARK, not all models/CFWs.

The desktop Rust gateway is a userspace proxy, not simple Ethernet bridging:
proxy ARP, a single broadcast DHCP lease (`10.77.0.2/24`, gateway/DNS
`10.77.0.1`, 86400 seconds), ICMP echo only to the gateway, DNS relay to host
resolvers with retry/fallback, endpoint-independent UDP flows preserving source
ports where possible, and smoltcp TCP termination connected to real host sockets.
Fragments are rejected. Its 512 KiB per-connection TCP transmit buffer, 128 TCP
connections, 256 UDP flows and 16 KiB USB batches are unsuitable for the Pico.
The embedded implementation now uses an explicit bounded IPv4 NAT engine
(`gateway_net.c`) and lwIP raw-PCB adapter (`gateway_network.c`). It does not
rely on stock lwIP IP forwarding to provide NAT. TCP stays end-to-end, avoiding
TCP proxy buffers on the Pico; UDP/DNS and ICMP share bounded translation pools.

The first receive implementation can split upstream 16 KiB batches into 512-byte
host reads while retaining parser state until the terminating short packet. It
uses one fixed 1514-byte frame buffer, no allocation, and one outstanding network
transfer. It must not assume a host read completion is an entire PSP batch.

BTstack/joypad-os provides controller decoding, bonds and flash TLV storage.
RemoteJoy's seven patches preserve DS3, framing, forgetting, ACL handle and
8BitDo behavior. Existing scan control stops when all applicable registered
slots connect; future coexistence policy may need to stop reconnection scanning
when one controller is active. No scan policy changes belong in enumeration work.

## Implementation following the first increment

On October 6 the user reported successful PSP USB connection/address assignment
with last night's build and authorized continuing. ARP/DHCP, raw-API Wi-Fi NAT,
station configuration/storage, independent USB configuration, PSP OSK app,
controller management and diagnostic/stability test support are now implemented.
The initial inspection answers above describe the original source and initial
plan; current behavior and qualification limits are in README/BUILD_REPORT.

`gateway_config.c` adds the managed PSP config driver and validated user syscall.
The owner starts configuration even when Sony USBNet hooks are unavailable.
`shared/gateway_protocol.*` serializes every multibyte field explicitly.
`gateway_control.c` dispatches commands outside USB completion callbacks;
`gateway_wifi.c` handles station mode and flash persistence. Controller scanning
is suppressed while an assigned controller is active, except during an explicit
scan/pair request. Forgetting a controller releases its cached input immediately.

Real lwIP native tests exercise Ethernet output, router ARP resolution, raw
output/input, full-MTU packets, callback pbuf ownership, bounded
queue overflow and repeated reset/forward cycles. Physical Internet forwarding,
controller latency and radio coexistence on the new artifacts remain unverified.

## Throughput update (1.3)

The RP2350 USB controller backend is vendored separately from TinyUSB's SDK
core; provenance and local RX changes are in
`remotejoy-minus/pico2w/third_party/tinyusb-rp2/UPSTREAM.md`. Bulk endpoints use
shared EPX scheduling instead of asynchronous interrupt channels, which imposed
approximately 64 KB/s. Idle NAKing endpoints yield to pending controller/config
and network work. Short-packet host IN uses a single buffer; host OUT uses two.
USB task runs every main loop, after controller writes. Controller sampling
retains its 1 ms timer. Queues have 12 frames, reads are 2048 bytes, and forwarding
is bounded by queue depth and a 250 us budget checked after each packet.
Wi-Fi joins disable station power saving. Native backend tests model software
state transitions against RAM MMIO; hardware speed/coexistence are not proven.

## Recovery update (1.4)

The RP2 backend implements pending/active cancellation and synchronous EPX
stop before buffer reuse or device close. Receive timeouts resume pending work.
PSP config reply receives are armed before commands; stale replies are drained
by ID, and live bus state supplements the attach callback. Config response
timeouts expire before the app's exchange timeout. PSP network operations and
handle destruction share a semaphore; no Sony mbuf survives a blocking USB
flush. These address software defects found after the 1.3 hardware regression;
physical PSP crash/recovery qualification remains pending.
