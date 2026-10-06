# TinyUSB RP2 USB host bulk driver

Source: https://github.com/hathach/tinyusb
Revision: `840ffe3ac152394347d27a0d4841f4c3c49ac944`
License: MIT, see LICENSE and source headers.

Only the RP2 host/controller backend is backported. The Pico SDK 2.2.0
TinyUSB core stays pinned. The new driver uses shared EPX bulk scheduling
and RP2350 STOP_ON_NAK to avoid the old asynchronous endpoint 64 KB/s limit.

Local modification: force single-buffer host IN transfers in `rp2040_usb.c`.
PSP batches use short packets; this prevents speculative RX into the next batch
while retaining multi-packet EPX transactions and double-buffered host OUT.
Native regression tests include the actual vendored backend and buffer code.
Build with `-DRJM_FAST_USB=OFF` to select the original SDK controller backend.

Recovery modifications in `hcd_rp2040.c` (1.4): implement transfer cancellation
with EPX stop/PID restoration and no completion callback; stop active EPX at
device close; and resume pending transfers after receive timeout. The stop wait
yields through `tight_loop_contents()` for the RAM-MMIO native test harness.
These changes are local; upstream revision above identifies their baseline.
