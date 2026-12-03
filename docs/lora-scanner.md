# LoRa scanner

THE AIR > LORA SCANNER shows who else is on the air: Meshtastic, MeshCore and LoRaWAN nodes, and LoRa
packets nobody here can read. It is not part of the SICH network and never sends anything.

Code: `src/scan.h/.cpp` (the channel list, the plan, what was found), `src/foreign.h/.cpp` (reading the other
networks' packets), the radio side in `src/lora_mesh.cpp` (`scanTask`), the screen in `src/ui_scan.inc`, the
API in `src/web_api.inc` (`scan*`). Tests: `tools/foreign_test` (packets made by `tools/foreign_ref/foreign_ref.py`
from the networks' own libraries), `tools/foreign_test/scan_test.cpp` (the plan step by step) and
`tools/foreign_test/scan_sim.cpp` (the plan over time).

## The radio

- **SCAN until STOP.** The scanner runs on the device from SCAN until STOP, on its screen or in the phone
  app; BAND picks 868 + 433, 433 or 868 (only with both modules fitted). Opening or leaving the screen,
  the screen asleep, the phone asleep or out of reach change nothing. After a restart it is off. The
  header's radio field reads "LoRa SCAN" while the scanner holds 868.
- **868 module.** While the scanner runs on 868, the module leaves the mesh: SICH messages are neither
  received nor sent until the scanner stops. The screen says so in its header ("mesh paused"). An SOS (ours
  running, or its screen open) takes 868 back for the mesh while it lasts.
- **433 module.** Receive only, never used for the mesh: scanning 433 does not touch the mesh.

A packet can only be received from its preamble on: a receive that starts in the middle of a packet gets
nothing. Nearly every node of a network sits on its default channel and sends once in minutes. So the module
**watches** the main channels: Meshtastic LongFast EU_868 (869.525) and UA_868 (868.375) and MeshCore
(869.618, SF8) on 868; Meshtastic LongFast EU_433 and UA_433 on 433. It checks each of them (channel activity
check, CAD: 4 symbols up to SF8, 2 above) again before a preamble that began just after the last check would
be over (the preamble minus 6 symbols the receiver needs, minus the check itself: about 60 ms for LongFast,
85 ms for MeshCore with its 32-symbol preamble), the one due first first. On 868 the three of them take
nearly all the time and barely fit: with about 4 ms around each check, about 7% of the time a preamble on
one of them could start unseen; with a slower radio more (from about 6 ms they no longer fit). When
a check finds LoRa the module receives there for 8 symbols; a preamble found by then gets its packet to the
end, else it skips that channel for 250 ms (it was the middle of a packet). The time a check takes is
measured (on the main channels) and the plan uses it.

- **The other channels** get a check between, when it fits before a watched channel is due, else at most
  every 300 ms and 1/16 of the time; a full round of them takes about 30 s. A yes there gets a receive and then
  one listening slice of 1.5 s (at most one every 20 s).
- **Learned channels.** A channel where a packet of its network was read is watched too for 15 minutes, if
  its preamble is long enough and the checks still fit: on 868 never (the three main ones leave no room),
  on 433 LongSlow or LongMod with a fast radio (up to about 4 ms around a check). Else it gets a listening
  slice of 2 s every 30 s, the learned ones in turn.
- **A loud node** (a packet over -50 dBm, next to the device) makes checks on other channels say yes. With
  one around, a yes elsewhere first sends the module to check the loud node's channel (and the next loud
  one's), and it receives where the yes was only if they are quiet; a yes just after one on the loud node's
  channel, or while that channel is in the middle of a packet, is taken for its echo. A yes on a loud node's
  own channel is received at once; if no preamble comes, the other loud node's channel is received next.
  Two loud nodes not heard yet confuse it: if every check echoes, the second one may stay unheard.
- A channel chosen on the CHANNELS page is listened to alone, 2 s at a time.

`tools/foreign_test/scan_sim.cpp` drives the real plan against simulated nodes for 30 minutes, 10 runs per
scene. The radio model: a check finds a packet that covers half of it 90% of the time (99% for a loud one);
a loud packet makes 30% of the checks elsewhere say yes, 30% of those bring a "preamble" with no header; 0.5%
of all checks say yes on nothing; the receiver needs 6 symbols of the preamble itself (not its sync). It
runs the radio as expected, 3 ms slower per step, and noisier (60% echoes, 2% noise; printed only). What it
shows with the radio as expected:

| scene | received |
|---|---|
| one LongFast node next to the device, every 3 min | about 90% |
| a neighbourhood: LongFast EU every 60 s and every 15 min, UA and MeshCore every 5 min | LongFast EU 85%, UA 75%, MeshCore 85% |
| the same with a LongFast node next to the device | the near one 90%, UA and MeshCore 75% |
| two nodes next to the device (LongFast EU and MeshCore) and LongFast UA | 80% and 60%, UA 60% |
| LongFast EU busy (a packet every 5 s), UA and MeshCore | 85%, 75%, 75% |
| 433: LongFast EU_433 and UA_433 every 3 min | 85-90% |
| MediumFast, LoRaWAN | almost never: choose their channel on the CHANNELS page |

How many preamble symbols the receiver really needs, and how often a check misses, only the device can
show: the simulation assumes the worse side.

## The channels

| network | 868 MHz | 433 MHz |
|---|---|---|
| Meshtastic (sync 0x2B, preamble 16) | EU_868 and UA_868 (2.7), EU_866 and EU_N_868 (2.8) | EU_433 and UA_433 (2.7 and 2.8) |
| MeshCore (sync 0x12) | 869.618 MHz, BW 62.5 kHz, SF7-SF12 | - |
| LoRaWAN (sync 0x34) | 868.1 / 868.3 / 868.5 MHz, BW 125 kHz, SF7-SF12 | 433.175 / 433.375 / 433.575 MHz, SF7-SF12 |

The Meshtastic slot is the firmware's own formula (`RadioInterface.cpp`). 2.7.26: `channels = floor((end - start) / bw)`,
`freq = start + bw/2 + (djb2(preset name) % channels) * bw`. 2.8.2: `width = spacing + 2 padding + bw`,
`channels = round((end - start + spacing) / width)`, `freq = start + bw/2 + padding + slot * width`, the slot from the
same hash or the region's fixed slot (EU_N_868: slot 1); UA_868 is gone, EU_866 (LiteFast / LiteSlow) and EU_N_868
(NarrowFast / NarrowSlow) are new, and so is MediumTurbo. Rounding moves some UA_433 slots (7 slots of 250 kHz, not 6),
so the list has both. `scan_test.cpp` recomputes every slot in the list with both versions.

## What is read from a packet

- **Meshtastic.** The 16-byte header: sender, destination, packet id, hops (hop_start - hop_limit), channel hash.
  On a channel whose hash is the preset's default (the public key `d4f1bb3a...`), the payload is decrypted
  (AES-128-CTR, nonce = packet id | sender) and the protobuf is read: the kind of packet, the node's name
  (only when the User id matches the sender), its position. A private channel: the header only.
- **MeshCore.** The header and path; an ADVERT is shown only when its Ed25519 signature checks: the node's
  public key (its first 4 bytes are the id), name, type (chat, repeater, room, sensor) and position.
- **LoRaWAN.** MHDR, DevAddr and frame counter of data frames; the DevEUI of a join request.
- Anything else, or a damaged packet: "LoRa, not read", with its channel and signal.

**The text of another network's message is never read out, shown or sent anywhere**: not on the screen, not
in the API, not to the phone. Only who, where, how loud and what kind.

Up to 64 nodes are kept (the least recent goes first) and the last 24 packets. Nothing is written to flash.

## The screen

- NODES: network, name or id, kind, signal, last heard, count; a row opens its details (id, kind, RSSI / SNR,
  hops, packets, channel, position and the distance and bearing from here).
- HEARD: the last packets, newest first.
- CHANNELS: every channel, how many checks found LoRa and how many packets came; a row = listen only there.

THE AIR > RADAR draws our nodes and the scanner's nodes that sent a position (diamonds); press: all / ours /
others; turn: the range. Another network's node more than 300 km away does not set the automatic range.

## API (web panel and phone app)

| op | method | body | does |
|---|---|---|---|
| `scan` | GET | `view=nodes` / `heard` / `chans` | the state and one list; turns nothing on |
| `scan.on` | POST | `{"bands": 1 \| 2 \| 3, "view": ...}` | run on these bands until `scan.off` |
| `scan.off` | POST | `{}` | stop now (the mesh comes back) |
| `scan.focus` | POST | `{"band": 0 \| 1, "t": n \| -1}` | listen only on channel `t` (-1 = walk all) |
| `scan.clear` | POST | `{}` | forget nodes, packets and activity |

Bands: 1 = 868, 2 = 433, 3 = both. The device and the app share one state: either can change it.
The answer: `has868`, `has433`, `bands` (what it runs on, 0 = off), `on868`, `on433`, `focus868`, `focus433`, `sweeps868`, `sweeps433`,
`nodeN`, `heardN`, and one of `nodes` (`p`, `id`, `name`, `short`, `kind`, `pos` [lat, lon], `rssi`, `snr`,
`hops`, `n`, `age` s, `ch`, Meshtastic `hash`: the channel hash of its last packet), `heard` (`p`, `id`, `name`, `what`, `ch`, `rssi`, `snr`, `len`, `age`) or
`chans` (`b`, `t`, `label`, `f`, `bw`, `sf`, `cad`, `pkts`, `rssi`, `age`, `focus`).
