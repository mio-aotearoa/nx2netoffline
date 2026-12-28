# switch2offlinenet

Tools to keep a Switch 2 off Nintendo's network while homebrew can still reach
the internet.

Status: early proof of concept.

## Two-way USB HID control link (PoC)

[docs/hid-link.md](docs/hid-link.md) describes a proof of concept where an
ESP32-S3 acts as a wired Switch Pro Controller over USB:

- ESP32-S3 -> homebrew: button bits in the input report.
- homebrew -> ESP32-S3: vibration commands, which the console sends to the
  controller as a rumble output report.

The link is slow (text at about 20 characters per second) and it is a control
channel only. It does not carry internet traffic. Normal homebrew sockets
still need a real network link that the ESP32 filters: an ESP32 Wi-Fi access
point with a Nintendo blocklist, or the dock LAN port.

## Files

- `firmware/esp32s3/`: ESP-IDF firmware (espp `switch_pro` + `usb_device`).
- `homebrew/hid_link_test/`: libnx / libounce test app.
- `common/`: shared link encoding helpers and a host test.
- `docs/hid-link.md`: protocol, build steps, limits, and test notes.

## License

MIT. See [LICENSE](LICENSE).
