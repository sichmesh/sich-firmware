# SICH on a Heltec WiFi LoRa 32 V4

The same firmware core as the SICH-S3 (protocol v2, chat, the SICH network, the keys, ORLYK through the
phone) on a Heltec WiFi LoRa 32 V4, 868 MHz. It talks to SICH-S3 devices and passes their packets on
like any other node.

Build: `pio run -e heltec-v4` (one source tree with the S3; `src/main_heltec.cpp` takes the place of
`src/main.cpp`, `include/board_heltec_v4.h` the place of the S3's pins). Firmware variant `heltec-v4`:
an S3 image is refused by it, and its image by an S3.

## Control

The **SICH Mesh** app over Bluetooth is the only control. Bluetooth is on from the first start and
stays on (no 10-minute auto-off: there is nothing else to turn it on with). Its name is the node's
(`SICH-6BF3`, as on the screen). The app reads `status.hw` and does not show what this board has not got:
the map, THE AIR (scanner, radar), EW, voice, GPS, sound, Wi-Fi and the web panel; an older app that
asks for them gets `404 not on this board` (`wifi.*`, `scan.on`, `map`, `map.profile`, `files.use`,
`nav.cal`, `compass.retry`, `voice.play`). The modules without hardware still start (GPS, sound): their
settings load and the mesh, the chat and the API read safe values from them.

The screen's language: the app's, until it is set (DEVICE > LANGUAGE in the app).

Bluetooth bonds another firmware left in the same NVS namespace (Meshtastic's, in records of another
size) are erased at start-up: NimBLE could neither read them nor save ours. A phone that was paired
with the board under Meshtastic keeps its old keys: **forget the device in the phone's Bluetooth
settings** and pair again (the app says so too).

## The screen and the button

OLED 128x64. The home screen is a **drum**, as in the app: a cylinder of rows turning about a level
axis (each row squeezed and faded by its angle, in perspective), the one in the middle in a frame between
two arrows. Its items, as the S3's menu (a name, a line about it, a value on the right): CHATS, NODES,
SOS, RADIO, DEVICE.

PRG button: **press** = turn the drum one row (animated), **hold** (1 s) = open the row in the middle.
A dark screen: a press only wakes it. Every section is a drum of its own rows, the last one BACK; a hold
does what a row offers (its line says how), a **3 s hold** what cannot be taken back (the frame's lower
edge fills while held). The hold that opened a section never answers anything in it.

| section | rows | a hold |
|---|---|---|
| chats | the open network (when on), our network's channel (its name, a padlock), the personal chats; BACK | open it |
| one chat | one message a card, the newest first (who, when, k/n in the bar); DELETE (a personal chat) / CLEAR THE HISTORY (a channel); BACK. A press turns the cards like a prism's faces | back to the chats; DELETE / CLEAR: 3 s |
| nodes | heard in the last 15 min, the newest first: name, RSSI, age, hops, SNR | its card (one page, the id and age in the bar): type, encryption, signal, hops, position, battery; a press or a hold: back |
| SOS | GENERAL, MEDICAL, UNDER FIRE (radio on); while ours is on: the cancel; an SOS heard: who, when | 3 s: send / cancel |
| radio | on/off, frequency, modulation, power at the antenna, airtime in the last hour | the first row: on / off |
| device | network (created / joined), this node, Bluetooth, language, battery, firmware | Bluetooth on / off, the other language |

A message that comes in opens its chat on the newest card and wakes the screen; an SOS heard has its own page.
While a phone pairs, its code
covers any page and the button does nothing (it never answers a question that is not on the screen). The screen goes dark after
the screen timeout set in the app (DEVICE > SCREEN; brightness = the OLED contrast). The LED blinks
for every message that comes in.

## The first start

- The device makes its own identity and network, as an S3 does. The radio is off until it is turned
  on (the app, or hold on the radio section).
- No keys question. The chip key is written only together with a PIN, and a PIN cannot be typed here, so
  this board never writes it: its data is not protected from whoever holds the device.
- Keys that do not open (made on another chip, damaged records, or a PIN, which cannot be typed here):
  the screen says so; hold 3 s, then hold 3 s again on "erase everything?" erases the keys, the chats and
  the network and restarts. When the chip key just did not answer, press = restart (that may be enough).

## The radio

SX1262 with a 1.8 V TCXO, DIO2 switches the front end (FEM) between transmit and receive. The FEM
depends on the board revision and is found at start-up (its enable pin GPIO2 read as an input with
the FEM's supply GPIO7 on: HIGH = KCT8103L, LOW = GC1109):

| revision | FEM | its other pin | gain |
|---|---|---|---|
| V4.2 | GC1109 | CPS GPIO46: HIGH while sending (full PA) | 7..11 dB |
| V4.3 | KCT8103L | CTX GPIO5: LOW while receiving (LNA), HIGH while sending | 7..13 dB |

The gain falls as the chip power rises (the FEM saturates); the power set in the app is the power at
the antenna: the chip power is the highest whose output stays at or under it, never over the region's
limit. Chip power at most 21 dBm (28 dBm out).

The KCT8103L receives through its LNA: every RSSI of this board is given at the antenna (the chip's
reading less the LNA's 23 dB, as Meshtastic does), so it compares with an S3's.

## microSD (optional)

A 6-pin microSD module (3V3, CS, MOSI, CLK, MISO, GND) on the lower header, on its own SPI bus (SPI2; the radio
keeps SPI3): the module's **CS, MOSI, CLK, MISO straight into 48, 47, 33, 34** (that order on the header), its
**3V3 and GND by two wires** to a 3V3 and a GND pin. The holes beside the four are **26 (PSRAM chip select: never
power or ground)** and **35 (the LED)**: the module's 3V3 and GND pins are cut or bent away from them.

Found at start-up (20 MHz, then 4 MHz when the module does not take that). With a card the chats and the files
are kept on it; without one, in the internal flash. DEVICE > diagnostics in the app shows `sd` with its
size or `missing`; `status.hw.sd` is true while a card is in.

## Firmware updates

- **Through the SICH Mesh app** (`docs/phone-link.md` section 5.1): the app reads this board's signed release list
  (`https://flasher.sichmesh.org/firmware/heltec-v4/latest.json`) and, on the user's OK, sends the new firmware over
  Bluetooth. The board checks the signature, the variant and the image before it writes and again at the end, then
  starts the new firmware on probation: if it restarts or hangs in its first 30 s, the previous one starts again.
  Settings, keys and files stay.
- **With a USB cable**: the browser flasher (flasher.sichmesh.org, device "Heltec V4") or `pio run -e heltec-v4 -t upload`.

## Not on this board yet

The 433 MHz module, GPS (the expansion kit's L76K is not used), sound, the map, the LoRa scanner, EW, Wi-Fi and
the web panel.

Pins and FEM values: the Meshtastic firmware, `variants/esp32s3/heltec_v4/variant.h` and
`src/mesh/LoRaFEMInterface.cpp`.
