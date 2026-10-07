# Third-party notices

## PSP Pico Gateway USBNet integration

`gateway_usbnet.c`, `gateway_net.c`, `gateway_config.c` (descriptor graph), and
`usbnet.h` derive from chriopter's
pspkit-usbnet revision `9a962afe4e9a3b17226a0c85d4754010843223a0`.
The MIT license and PSPLink BSD attribution are retained in `gateway_licenses/`.
Include those notices with combined PRX binary distributions.

Unless otherwise noted, remotejoy-minus is licensed under the BSD 3-Clause
License in `LICENSE`. Third-party components retain their own licenses.

## joypad-os

joypad-os is licensed under the Apache License 2.0. It is included as the
`pico2w/external/joypad-os` Git submodule. Its license text is available at
`pico2w/external/joypad-os/LICENSE` after submodule initialization.

The patches under `pico2w/patches` adapt joypad-os for this firmware's Classic
Bluetooth, DualShock 3, controller-forgetting, and 8BitDo reconnection behavior.
These modifications do not change joypad-os's Apache License 2.0 terms.

The Pico SDK provides BTstack for the Pico 2 W build. Review the applicable
BTstack/BlueKitchen license terms before commercial distribution or product
integration.

## Raspberry Pi pico-examples

The captive-portal DNS server under
`pico2w/third_party/pico-examples/access_point` is vendored from Raspberry Pi's
pico-examples repository under the BSD 3-Clause License. See
`pico2w/third_party/pico-examples/LICENSE.pico-examples.txt` and `UPSTREAM.md`.

## MicroPython DHCP server

The DHCP server files in the same directory originate from MicroPython and are
licensed under the MIT License. Their source headers are retained; see
`pico2w/third_party/pico-examples/LICENSE.micropython.txt`.

## Binary distribution

When redistributing UF2 or other binaries, include the repository `LICENSE`,
this notice, the joypad-os Apache License 2.0 text, and the vendored
pico-examples/MicroPython license texts in the accompanying materials.

## TinyUSB RP2 host backend

The newer RP2350 EPX bulk scheduler is backported under TinyUSB's MIT License.
See `pico2w/third_party/tinyusb-rp2/LICENSE` and `UPSTREAM.md` for the pinned
revision and local short-packet RX modification. Include that license when
redistributing the Pico firmware.

## SBC audio encoder

The Pico SDK's BTstack A2DP Source integration links the Bluedroid SBC encoder,
Copyright (C) 1999–2012 Broadcom Corporation, under Apache License 2.0. Encoder
headers retain their notices. The binary package includes that attribution and
an Apache-2.0 license text alongside BTstack/Raspberry Pi license notices.
