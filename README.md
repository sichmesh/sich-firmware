# SICH-S3 firmware

SICH OS for the ESP32-S3 communicator — the same screens and logic as the
SICH-P4 firmware, laid out for the 2" 320x240 screen and the rotary encoder.

## Hardware (pins: `include/config.h`, exactly as soldered)

- ESP32-S3 N16R8 devkit (HW-678 clone of DevKitC-1)
- LoRa 868 E22-900M30S (SX1262) + LoRa 433 E22-400M30S (SX1268), shared SPI 5/6/7
- ST7789V 2" 240x320, landscape
- KY-040 encoder on an MCP23017 (I2C 0x20, INTA -> GPIO46), CardKB (0x5F)
- HGLRC M100-5883 GPS (UART 44/43) + QMC5883L compass (0x0D)
- INMP441 mic + MAX98357A amp on one I2S (11/14, data 45/12), piezo buzzer on 38
- Optional microSD on the LoRa SPI bus, CS = GPIO0. Without it the files live in
  the internal flash (`ffat` partition, about 6 MB).

## Controls

Turn the knob = select, press = open / change, hold = back.
CardKB: arrows, Enter, Esc, and typing.

## Build / flash

```
pio run                 # build
pio run -t upload       # flash (through the native "USB" Type-C port)
pio device monitor      # log, same port
```

## Flash layout and the browser flasher

| what | address | file |
|---|---|---|
| bootloader + partitions + firmware | 0x0 | `firmware.factory.bin` (`pio run` makes it) |
| web panel package | 0x820000 | `sich-web-flash.bin` (the .pkg with its 16-byte flash header) |
| maker names for the DEVELOPER scanners | 0x920000 | `release/sd/sich/vendors.bin` (`python tools/gen_vendors_bin.py`) |

The web panel and the maker names live in the `spiffs` partition (0x810000, 2 MB) after the
device key, so firmware updates (VS Code or over the air) leave them alone. The browser flasher
writes all three at once. From VS Code the maker names go in once with
PlatformIO > Project Tasks > Custom > **Upload maker names** (`pio run -t vendors`); a
`sich/vendors.bin` on the SD card is also copied into that flash area by the device itself.

## What is in it (state 2026-11-23, `FW_VERSION` in `include/config.h`)

- SICH OS: home, menu, settings, boot self-test; knob + CardKB; Ukrainian / English.
- LoRa mesh, **protocol v2** (`docs/sich-packet-v2.md`): encrypted (AES-256-CCM), every group message signed
  (Ed25519), masked header, replay windows kept across restarts, daily epoch keys; chat (common + direct), nodes,
  radar, SOS, voice messages, traceroute; direct messages only the receiver can read. Regions and legal power limits per region (868.0-868.6 MHz by default).
- SETTINGS > SICH NETWORK: joining with an 8-digit invite code (10 minutes, PAKE, through relays), certificates
  from the founder / admins (the fingerprint compared by voice), excluding members (a new network key).
- SETTINGS > SECURITY: the device key wrapped with the chip key (eFuse) and / or a PIN, recovery code, duress PIN.
- ORLYK, the anonymous chat over the internet (`docs/orlyk-protocol.md`), over Wi-Fi or through the phone.
- Phone link over Bluetooth LE for the SICH Mesh app (`docs/phone-link.md`).
- GPS + compass, the map on the device, the web panel (Wi-Fi), EW (jamming) monitor, firmware updates from the
  browser, developer tools (7 presses on ABOUT).

Not yet: the locked inbox and the SOS chain.

## Tests on the PC

`tools/run_host_tests.sh` (needs an mbedtls host build): the protocol core against the reference vectors
(`tools/sichv2_ref/sichv2.py`), identity / epochs / peers, the key store, and a 4-node radio simulation
(`ONEPCT=1` for the 1 % band).

## License

GPL-3.0 ([LICENSE](LICENSE)). The SICH name and logo are trademarks of BFU Electronics LTD: see [TRADEMARK.md](TRADEMARK.md).
Libraries: RadioLib, ArduinoJson, QRCode (MIT), LovyanGFX (MIT / BSD-2), U8g2 (BSD), TinyGPSPlus (LGPL-2.1),
esp32_codec2_arduino (GPL-3.0; Codec2 itself LGPL-2.1), Monocypher (BSD-2 / CC0, in `src/monocypher`).

Security issues: [SECURITY.md](SECURITY.md).
