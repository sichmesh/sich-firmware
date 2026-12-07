# SICH MESH firmware: SICH-S3 and Heltec V4

[![Discord](https://img.shields.io/badge/Discord-join-5865F2?style=flat-square&logo=discord&logoColor=white)](https://discord.gg/zpVgjRxdQJ)
[![YouTube](https://img.shields.io/badge/YouTube-Brain%20From%20Ukraine-FF0000?style=flat-square&logo=youtube&logoColor=white)](https://www.youtube.com/@BrainFromUkraine)

SICH MESH for the ESP32-S3 communicator (2" 320x240 screen, rotary encoder, CardKB) and, from the
same source tree, for the Heltec WiFi LoRa 32 V4 (868 MHz, OLED, one button, controlled from the
SICH Mesh app over Bluetooth: [docs/heltec-v4.md](docs/heltec-v4.md)). Both talk to each other and
follow the same rules.

## Hardware (pins: `include/config.h`, exactly as soldered)

To build one: interactive wiring diagram and parts list in [sich-s3](https://github.com/sichmesh/sich-s3) — [open the diagram](https://sichmesh.github.io/sich-s3/).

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
pio run                      # build the SICH-S3 (default)
pio run -t upload            # flash it (through the native "USB" Type-C port)
pio device monitor           # log, same port
pio run -e heltec-v4 -t upload   # the Heltec V4
```

## Flash layout and the browser flasher

| what | address | file |
|---|---|---|
| bootloader + partitions + firmware | 0x0 | `firmware.factory.bin` (`pio run` makes it) |
| web panel package | 0x820000 | `sich-web-flash.bin` (the .pkg with its 16-byte flash header; S3 only) |
| maker names for the DEVELOPER scanners | 0x920000 | `release/sd/sich/vendors.bin` (`python tools/gen_vendors_bin.py`) |

The web panel and the maker names live in the `spiffs` partition (0x810000, 2 MB) after the
device key, so firmware updates (VS Code or over the air) leave them alone. The browser flasher
writes all three at once. From VS Code the maker names go in once with
PlatformIO > Project Tasks > Custom > **Upload maker names** (`pio run -t vendors`); a
`sich/vendors.bin` on the SD card is also copied into that flash area by the device itself.

The web panel's source is `tools/web`. Its package is signed with the release key, which never goes into
any repository or project folder:

```
python tools/build_web.py --keys <folder with web_sign_key.pem>      # -> release/sich-web.pkg
```

A copy of `sich-web.pkg` in the root of the SD card is installed by the S3 at start; the panel's UPDATE page
takes it too.

## Releases

`tools/make_release.py` writes a release into the web flasher's repository (its files, the manifest, the signed
online update `.sfw` and the signed feed `latest.json` the devices read). Release notes: `tools/release_notes.json`.

```
python tools/make_release.py --keys <folder> --pkg release/sich-web.pkg --flasher <web-flasher folder>
python tools/make_release.py --device heltec-v4 --keys <folder> --flasher <web-flasher folder>
```

Only firmware signed with that key is accepted, over the air and from the panel (`include/web_keys.h`).

## What is in it (`FW_VERSION` in `include/config.h`)

- SICH MESH: home, menu, settings, boot self-test; knob + CardKB; Ukrainian / English. The menu, as in the app:
  OURS (chat, ORLYK, nodes, map, navigation, SOS), THE AIR (LoRa scanner, radar, EW), SETTINGS in groups
  (LoRa radio, SICH network, device, link, security, system).
- LoRa mesh, **protocol v2** (`docs/sich-packet-v2.md`): encrypted (AES-256-CCM), every group message signed
  (Ed25519), masked header, replay windows kept across restarts, daily epoch keys; chats (the open network, receive only; our network under its name; private chats; a private
  chat can be deleted, a channel's history cleared), nodes,
  radar, SOS, voice messages, traceroute; direct messages only the receiver can read. Regions and legal power limits per region (868.0-868.6 MHz by default).
- SETTINGS > SICH NETWORK: joining with an 8-digit invite code (10 minutes, PAKE, through relays), certificates
  from the founder / admins (the fingerprint compared by voice), excluding members (a new network key).
- SETTINGS > SECURITY: a PIN, bound to the chip (a key in eFuse, written with the PIN), recovery code, duress PIN.
  Without a PIN the device opens by itself and its data is not protected from whoever holds it; no device ever
  writes the chip key without a PIN (the Heltec V4 has no PIN and never writes it).
- ORLYK, the anonymous chat over the internet (`docs/orlyk-protocol.md`), over Wi-Fi or through the phone.
- Phone link over Bluetooth LE for the SICH Mesh app (`docs/phone-link.md`).
- THE AIR > LORA SCANNER (`docs/lora-scanner.md`): the Meshtastic, MeshCore and LoRaWAN nodes around, receive
  only, never the text of their messages; on 868 the mesh pauses while it runs. The radar shows them too.
- GPS + compass, the map on the device, the web panel (Wi-Fi; the chats as on the device), EW (jamming) monitor,
  signed firmware updates (online, from the browser, or through the SICH Mesh app: `docs/phone-link.md` 5.1),
  developer tools (7 presses on ABOUT).
- Heltec V4: the drum menu on the OLED (chats, nodes, SOS, radio, device), each node's card; its firmware has
  no Wi-Fi, web panel, map, scanner, EW, voice or PIN (the app shows only what the board has); it updates through
  the app or from the browser.

Not yet: the locked inbox and the SOS chain.

## Tests on the PC

`tools/run_host_tests.sh` (needs an mbedtls host build): the protocol core against the reference vectors
(`tools/sichv2_ref/sichv2.py`), identity / epochs / peers, the key store, the LoRa scanner's packet reader and
plan (`tools/foreign_test`), a 4-node radio simulation
(`ONEPCT=1` for the 1 % band), and the Heltec V4 screens (`tools/heltec_sim`).

`tools/phonefw_test`: the firmware update through the phone (`docs/phone-link.md` section 5.1) with the real
signed release files: the device side (`fwupd.cpp`, the transfer from `web_api.inc`, the link's chunks) and the
app's own update code against it, over a link that loses answers and drops out (`build.sh`, `test.py`,
`build_app_sim.sh`).

## License

GPL-3.0 ([LICENSE](LICENSE)). The SICH name and logo are trademarks of BFU Electronics LTD: see [TRADEMARK.md](TRADEMARK.md).
Libraries: RadioLib, ArduinoJson, QRCode (MIT), LovyanGFX (MIT / BSD-2), U8g2 (BSD), TinyGPSPlus (LGPL-2.1),
esp32_codec2_arduino (GPL-3.0; Codec2 itself LGPL-2.1), Monocypher (BSD-2 / CC0, in `src/monocypher`).

Security issues: [SECURITY.md](SECURITY.md).
