# PSP/Pico hardware qualification

Builds and native tests are verified. On October 6 the user reported successful
PSP USB connection/address assignment on last night's build. No agent-operated
physical tests have been performed; the updated forwarding build still needs
its Internet/coexistence qualification. Record PSP model, firmware/CFW, Pico firmware
checksum, controller model, router security/channel and UART logs for each run.

1. **Enumeration:** install the combined PRX alone, flash the UF2, use the
   powered host topology in RemoteJoy's Pico README. Read UART0 GPIO0, 115200
   baud, 3.3 V. Confirm three unique interfaces (`ff/01/ff`, `fd/00/00`,
   `ff/50/01`) and `RemoteJoy handshake complete`. Record actual endpoints.
2. **Offline configuration:** start Pico Gateway with no saved station, no PSP
   network profile and no DHCP lease. Firmware/status/scan must work. Repeat
   on a firmware where USBNet hooks fail to initialize: configuration should
   still enumerate, while USBNet status remains unavailable.
3. **Wi-Fi:** scan, select open and WPA2 personal networks, enter credentials
   with OSK, observe joining/DHCP/connected and IP/gateway/DNS. Test wrong
   password, missing AP, and router DHCP failure. There should be no credentials
   in UART logs or status responses. Reboot and verify successful credentials
   reconnect. Disconnect retains the record; forget removes it.
4. **PSP address:** create/select `Hi-Speed USB`, security none, automatic IP/DNS.
   PSP should receive `10.77.0.2/24`, gateway/DNS `10.77.0.1`. Verify ARP and
   DHCP reply counters, local gateway ping with a PSP ping tool if available,
   and the app's default Internet test (DNS, TCP, HTTP).
5. **Sustained data/integrity:** on a PC on the same router, run
   `python3 tests/serve_transfer.py --bind 0.0.0.0 --port 8080`. The fixture
   prints the expected body size/hash. In the app's Internet Test screen use
   Square to set `<PC-LAN-IP>:8080`, path `/test.bin`, then X. Compare exact
   body length/hash. Repeat at least 100 times; failures or mismatches fail
   this test. This optional PC fixture is only for qualification; normal
   configuration and operation require no PC/browser.
6. **Controller coexistence:** pair DS4/DualSense/supported controller from the
   PSP app, verify buttons/analog throughout transfers, and compare USB event
   maximum and report-processing counters at idle and load. Hold/release each
   button during traffic to check for stuck states. Repeat with optional POPS
   2P/GunCon build where applicable. Discovery should stop after pairing or
   timeout; automatic scanning should stay off when a controller is active.
7. **Controller management:** select a discovered address, pair into either
   slot, swap assignments, forget an actively held controller. Controls must
   release immediately on forgetting. Existing mapping profiles remain usable;
   advanced button mapping continues through RemoteJoy's fallback web portal.
8. **Recovery:** unplug/replug, suspend/resume PSP, restart router, force Wi-Fi
   link loss, restart Pico, interrupt a config request and close/reopen the app.
   Networking should resume after a successful station reconnect; old NAT
   sessions are invalidated when the WAN IP or USB attachment changes.
9. **Resource limits:** open more than eight TCP sessions/24 UDP mappings;
   extra flows must drop predictably without memory growth or controller stalls.
   Observe drops, USB errors, sampled heap and lwIP pool peaks under sustained
   traffic. USB endpoint STALL currently requires cable reconnect (see README).
10. **Internet applications:** exercise PSP DNS resolution, HTTP downloads and
    actual games/applications. IPv4 fragments, IPv6, unsolicited inbound
    connections and UPnP are outside this first forwarding implementation.

Capture measurements before making throughput/latency/stability claims. The
native lwIP test mocks the radio/interface and clock and cannot prove USB
composition, RF coexistence, PSP syscall loading or Sony networking behavior.

## Firmware 1.3 speed comparison

The user confirmed 1.2 forwards Internet traffic at roughly 32–64 KB/s. Install
the 1.3 UF2 and updated Pico Gateway app, then download `/test.bin` from the
same LAN fixture server. Record its reported KiB/s, body size (1,048,576), FNV
(`9ccc9dc5`), Wi-Fi RSSI, USB errors and drops before/after. Repeat with a paired
controller active and verify buttons/axes remain responsive. The 1.2 ZIP is
retained so the same hardware can be compared or restored. No 1.3 hardware
throughput result is claimed by the build.

## Firmware/plugin 1.4 recovery qualification

Replace PRX, UF2 and EBOOT together and reboot the PSP. The user reported 1.3
crashes in other apps, detection requiring unplug/replug and IP assignment
requiring Pico reboot. Verify repeated config-app launch/exit and network-app
switches; retry an interrupted exchange; disconnect/reconnect the PSP network
profile without rebooting Pico; and switch apps while a download is active.
Native tests cover software cancellation and scheduling, not Sony kernel locks
or physical USB timing. Record PSP model/CFW, failing app and freeze/power-off
behavior for any remaining failure. Firmware 1.2 ZIP is retained for rollback.

## System audio across applications (1.5.10)

Install the 1.5.10 PRX/UF2, enable the combined plugin for VSH, GAME and POPS,
then fully reboot. Keep the working companion 1.5.6.

1. With paired headphones powered on, boot without opening Pico Gateway. Check
   automatic connection and XMB sound, then native game and homebrew playback.
2. Enter a POPS title and return to XMB. Check audio in each mode and controller
   input throughout. Record exact titles, PSP model and CFW for any failure.
3. Select speakers and mirror in the companion, close it, and change applications.
   Check the selected route survives USB reset while the headphone link remains.
   A new headphone connection should select Bluetooth automatically.
4. Suspend/resume, unplug/reconnect USB, and turn headphones off/on during game
   audio. Verify speaker fallback, reconnect and resumed sound without reopening
   the companion. Repeat with two controllers and Wi-Fi traffic.
5. If a title stays on speakers, compare the companion tone and note capture tap,
   peak, drops and hook mask. No capture may indicate an already-reserved channel,
   an unsupported driver prologue or an audio path bypassing the hooked exports.

These physical checks have not been run by the agent.

## Headphone audio / named discovery (1.5.1)

Install the matched PRX/UF2/EBOOT and reboot the PSP. Start with PSP speakers.
For Buds Live, disable the phone's Bluetooth, wear both earbuds, hold both
touchpads until the pairing tone, and scan from Headphones/Triangle.

- Confirm the found-device count increases, names appear after inquiry/name
  lookup, and each row shows address and RSSI. Compare the Buds address/name
  against another Classic Bluetooth host. Record whether any devices are found
  at all, and the scan phase/error if the buds remain absent.
- Pair the named buds; choose Bluetooth output and X test tone. Verify both ears,
  L/R volume changes, mirror mode and normal PSP speaker mode. Record error code
  for failed pairing and whether PSP audio capture reports Ready.
- Keep two controllers connected, exercise continuous inputs while streaming
  game audio and a LAN HTTP transfer, and compare audio drop/controller latency
  counters. Test ordinary channels, mono, SRC/Output2 and game/POPS app transitions.
- Unplug USB and power off headphones independently. Verify local speakers return
  and game audio keeps running. Reconnect without reboot and verify recovery.
- Check repeated scan/cancel, missing names, pairing timeout, headset replacement,
  saved reconnect after Pico reboot, PSP suspend/resume and companion HOME exit.
  Device lists should preserve unique addresses, stay bounded and remain scrollable.

Native tests cannot establish RF discovery, audibility or Sony kernel-hook safety.

### Capture retest after Unsupported output (1.5.2)

The user has confirmed Buds Live pairing. Replace all three components and reboot
PSP. Press X on Headphones: Bluetooth output should select successfully and play
the test tone. Record Ready/unavailable status and PCM / sound / BT counts. Verify
cached and uncached user audio, standard/SRC/Output2 calls, newly paired automatic
output, and speaker fallback. If Unsupported remains, record the hook mask and
PSP model/CFW. If sound stays zero with increasing PCM/BT, record capture reason
and whether X tone works. If sound increases but the buds stay silent, investigate
SBC/AVDTP output and headphone volume instead of PSP capture.

### 1.5.3 combined audio PRX retest

Install all three matching files and reboot. System / Firmware should show
RemoteJoy 1.5.3 as the combined audio PRX. No second audio plugin is needed.
Pair/reconnect headphones, press X for a tone, then play PSP audio and observe
PCM / sound / BT counters. Unplug/reconnect USB and verify audio recovers.
Record the capture status if it waits for USB or reports unavailable APIs.
