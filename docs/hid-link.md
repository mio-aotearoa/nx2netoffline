# Two-way USB HID control link (proof of concept)

This PoC makes a two-way link between Switch homebrew and an ESP32-S3 over USB.
The ESP32-S3 emulates a wired Nintendo Switch Pro Controller. The console's
controller (HID) stack is the only USB path that works on a Switch 2 today:

- Homebrew cannot be a USB device on Switch 2. The USB device service opens,
  but interface registration fails (kaiHEN issue #12).
- Homebrew cannot use USB host mode on Switch 2. The USB host service does not
  answer under kaiHEN.

So this is a **control channel** with text at about 20 characters per second
in each direction. It does **not** carry internet traffic. Normal homebrew uses
normal sockets, and those still need a real network link (for example an ESP32
Wi-Fi access point with a Nintendo blocklist, or the dock LAN port). This PoC
does not enable any network connection on the Switch 2.

## How it works

| Direction | Carrier | Encoding |
| --- | --- | --- |
| ESP32-S3 -> homebrew | Pro Controller input report buttons | 8 data bits (A, B, X, Y, L, R, ZL, ZR) + 1 toggle bit (Plus) |
| homebrew -> ESP32-S3 | Vibration values, sent by the console as a rumble output report | 1 byte per report: left motor level = high nibble, right motor level = low nibble |

Both sides send plain text lines, each ending in `\n`.

Uplink (ESP32 -> homebrew):
- Each character is held for 50 ms.
- The toggle bit flips for each new character, so the homebrew can tell two
  equal characters in a row apart.
- The homebrew reads the pad state every 10 ms and takes a byte each time the
  9-bit state changes.

Downlink (homebrew -> ESP32):
- Each character is held for 50 ms. The homebrew sends the vibration value
  again every 10 ms.
- The console repeats the same rumble value to the controller. The ESP32 drops
  repeated equal bytes and idle zero bytes.
- Limit: consecutive equal characters are dropped. Do not use messages like
  `hello` on the downlink. `ping`, `stat`, `pong 3` and `ok` work.

The shared encoding code is in [`common/hid_link.h`](../common/hid_link.h).
A host test for it is in [`common/test_hid_link.c`](../common/test_hid_link.c).

## Hardware

- An ESP32-S3 board with the native USB-OTG port (for example an
  ESP32-S3-DevKitC or a dual USB-C board). The USB-UART port is for power and
  logs.
- A USB data cable from the ESP32-S3 native USB port to the Switch 2.
  In docked mode, use a dock USB port. In handheld mode, use a USB-C adapter
  that the console accepts.
- On the Switch 2: turn on **System Settings -> Controllers and Sensors ->
  Pro Controller Wired Communication**.
- On the Switch 2: make sure vibration is enabled (System Settings ->
  Controllers and Sensors -> Vibration).
- Do not connect the Switch 2 to a Wi-Fi network or the internet. This PoC
  needs no network.

Note: the ESP32-S3 emulates the Switch 1 Pro Controller (VID `0x057E`,
PID `0x2009`). The Switch 2 accepts it when wired communication is on. A
Switch 2 Pro Controller emulation (`0x057E:0x2069`) needs the vendor command
channel and a different handshake; it is more work.

## Build the ESP32-S3 firmware

Needs ESP-IDF v5.3 or newer (the espp components are tested with v6.1). The
first build downloads `espp/switch_pro` and `espp/usb_device` (v1.6.1) from
the ESP component registry.

```sh
cd firmware/esp32s3
idf.py set-target esp32s3
idf.py build
idf.py -p <UART_PORT> flash monitor
```

The monitor uses UART0 (115200 baud) through the USB-UART port, not the native
USB-OTG port. The native USB-OTG port is used by the HID device.

## Build the homebrew app

Needs devkitPro and libnx for Switch 1, or libounce (ounce-devkit) for
Switch 2. Build from `homebrew/hid_link_test`:

```sh
cd homebrew/hid_link_test
make            # libnx
make SWITCH2=1  # libounce (Switch 2)
```

Copy `hid_link_test.nro` to the SD card and run it from hbmenu (or OunceShell
on Switch 2).

The app uses the pad for the link. Press HOME to exit.

## Expected result

1. Plug the ESP32-S3 into the Switch 2. The console shows a wired Pro
   Controller.
2. Start the homebrew app. It shows `vibration init : 0x0 (ok)` and sends
   `ping` every 2 seconds.
3. The firmware logs `got command: "ping"` on UART0 and replies `pong <hex
   digit>`.
4. The homebrew screen shows the received line under `last line`.
5. Send other lines from the homebrew side (change `msg` in
   `source/main.c`). The firmware answers `ok` for any command that is not
   `ping`.

## Troubleshooting

- **The console does not see a controller:** check the cable (data, not
  charge-only), use the ESP32-S3 native USB port, and turn on Pro Controller
  Wired Communication. Check the UART log for `USB Pro Controller ready`.
- **The homebrew sends but the ESP32 decodes a wrong byte:** the left and
  right vibration handles may be swapped on this console. Swap the high and low
  nibbles in `send_vibration_byte()` (or swap the handles) and test again.
- **No vibration:** check the system vibration setting and the `vibration`
  lines on the homebrew screen.
- **A message is cut short:** check for two equal characters in a row on the
  downlink. The PoC drops the second one. The uplink has a toggle bit and does
  not have this limit.
- **The homebrew screen skips a character:** keep the app loop at 10 ms and
  the hold time at 50 ms. Both are already set in the source.

## Test the shared code on a PC

```sh
gcc -std=c11 -Wall -Wextra -Werror -Icommon common/test_hid_link.c -o /tmp/test_hid_link
/tmp/test_hid_link
```

## References

- kaiHEN issue #12, homebrew as a USB device on Switch 2:
  https://github.com/ouncebrew/kaihen/issues/12
- Switch 2 build note: `usb:hs` does not answer under kaiHEN:
  https://github.com/NaGaa95/dolphin-nx/blob/master/Source/Core/DolphinSwitch/SwitchUsbHsFsStub.h
- espp `switch_pro` USB Pro Controller emulation:
  https://github.com/esp-cpp/espp/blob/main/components/switch_pro/README.md
- joycon2-dongle, Switch Pro mode works on Switch 2:
  https://github.com/MukiEX/joycon2-dongle
- Switch 2 controller HID report layout:
  https://github.com/ndeadly/switch2_controller_research/blob/master/hid_reports.md
- PicoSwitch2 wired Switch 2 Pro Controller USB spec:
  https://github.com/notsosaelin/PicoSwitch2/blob/v1.3.0/docs/switch2/usb-spec.md
- libnx vibration example:
  https://github.com/switchbrew/switch-examples/blob/master/hid/vibration/source/main.c
