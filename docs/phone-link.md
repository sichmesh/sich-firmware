# SICH phone link, version 1

How the **SICH Mesh** app on a phone talks to a SICH device over Bluetooth LE. One link carries
everything the app does with the device:

- the device's **API**: the same operations the web panel uses (`src/web_api.inc`: `status`,
  `chats`, `chat.send`, `chat.delete`, `nodes`, `orlyk`, `orlyk.send`, `net`, `net.invite`, `net.join`, `net.cancel`,
  `net.certify`, `net.exclude`, …), with the same JSON answers;
- **events**: the device tells the app when something changed (the same `status` the web panel gets
  over its WebSocket);
- **internet for ORLYK**: when the device has no Wi-Fi, it hands its relay exchange (320 bytes out,
  2188 back, `docs/orlyk-protocol.md`) to the phone, which posts it to the relay and returns the answer.

The keys, contacts and messages stay on the device. The phone is a screen and a way out to the
internet; for ORLYK it sees only sealed frames of a fixed size, exactly what the relay sees.

## 1. When Bluetooth is on

- Off after flashing. The user turns it on in SETTINGS > LINK > BLUETOOTH (or from the app's first-use help).
- On = the device advertises and accepts a connection. While **no phone is paired yet**, 10 minutes
  without a connection turn it off again (the radio is quiet, nothing to find). Once a phone is paired
  it stays on and keeps advertising after a disconnect (the phone's screen off, out of range), however
  long, so the phone comes back by itself; the user can turn it off at any time.
- Advertised name: `SICH-XXXX`, the same 4 hex digits as the node name on the screen (the low half of the
  node id; on a LOCKED boot, before the identity opens: the chip's last two MAC bytes), so the user picks the
  right one from a list. The Wi-Fi hotspot and the mDNS name use the same digits.
- A failed or cancelled pairing (a wrong code, the phone's old keys for this device) drops the link at once.
- At most 3 phones are remembered (the Bluetooth stack's bond table). SETTINGS > LINK > BLUETOOTH > FORGET PHONES
  removes them all.

## 2. Pairing and security

- LE Secure Connections, **passkey shown on the device**: the device shows 6 digits, the phone
  asks for them. This proves the phone is talking to *this* device (no one in the middle).
- **The app pairs first, then connects** (`createBond`, then GATT): the two never overlap. The device never
  starts pairing by itself; a phone it is bonded with is asked for encryption with the stored keys as soon as
  it connects (no code, nothing on the phone's screen).
- Bonded: the next connections are encrypted without asking again. After a lost link the app hands the waiting
  to Android (`autoConnect`): it connects as soon as the device shows up. It never starts a pairing by itself
  on the way back; a phone the device no longer knows (FORGET PHONES) drops its own pairing and pairs anew,
  once, then waits for PAIR AGAIN.
- Only one phone at a time: another phone finds the device again as soon as the first one disconnects.
- Both characteristics need an **encrypted, authenticated** link: nothing is read or written before
  the pairing. A phone that is not paired gets "insufficient authentication" and Android opens its
  pairing dialog by itself.
- The API over Bluetooth is what a logged-in web panel may do. A firmware update goes through the API
  too (section 5.1); map uploads are not part of version 1.

## 3. GATT

| | UUID | Properties |
|---|---|---|
| Service | `925dff37-0a2f-4bd5-aea5-3212459a14ee` | primary, advertised |
| **TO_DEVICE** | `925d0001-0a2f-4bd5-aea5-3212459a14ee` | write, write without response (encrypted, authenticated) |
| **FROM_DEVICE** | `925d0002-0a2f-4bd5-aea5-3212459a14ee` | notify (encrypted, authenticated) |

The phone asks for the largest ATT MTU it can (Android: 517); the device accepts up to 256. One
**chunk** fits one write or one notification: at most `MTU − 3` bytes.

## 4. Chunks and messages

Every chunk:

```
type (1) | id (1) | idx (2, big-endian) | data (0 .. MTU − 7)
```

- `type`: what the message is (section 5).
- `id`: the message number, chosen by the side that starts an exchange; the answer carries the same
  `id` (requests and answers can be told apart by `type`).
- `idx`: the chunk number within the message, from 0; bit 15 (`0x8000`) set on the **last** chunk.
  Even at the smallest MTU (23: 16 bytes a chunk) the 24 KB limit below fits.
- A message is the data of its chunks, in order. A chunk with `idx` 0 starts a new message of that
  `type`/`id` (an unfinished one with the same pair is dropped). A chunk out of order drops the
  message. Messages over **24 KB** are dropped.
- Either side may have one message of each type being sent at a time; different types may
  interleave.

## 5. Message types

| type | direction | data |
|---|---|---|
| `0x01` HELLO | phone → device | JSON `{"app":"sichmesh","v":1,"lang":"uk","device":"<phone name>"}` |
| `0x02` WELCOME | device → phone | JSON `{"proto":1,"board":"S3","name":"SICH-CBA4"}` (the node id, firmware version and the rest come with `status`) |
| `0x10` API | phone → device | `op` `\n` `body`: a read (`status`, `orlyk.msgs`, …) takes the query string as body (`id=14`); a change takes JSON (`{"id":14,"text":"…"}`) |
| `0x11` API_ANSWER | device → phone | HTTP-like status (u16, big-endian) then the JSON answer |
| `0x20` EVENT | device → phone | JSON, the same as the web panel's WebSocket (`{"t":"status",…}`) |
| `0x30` NET | device → phone | ORLYK relay exchange: `url_len (1) | url | request (320)`; the phone posts the request to `url + "/v1/x"` |
| `0x31` NET_ANSWER | phone → device | `http_status (u16, big-endian) | body` (body = 2188 bytes when 200; empty on a network error, status 0) |

- After connecting (and pairing), the phone sends HELLO; the device answers WELCOME and from then on
  sends an EVENT `status` every 2 seconds while connected and at once when something changes
  (chat, ORLYK).
- API names and answers are exactly those of `/api/<op>` in the web panel (`/` becomes `.`):
  `GET /api/orlyk/msgs?id=14` is `orlyk.msgs` with body `id=14`.
- NET: the device sends at most one at a time and waits up to 12 seconds for its NET_ANSWER; no
  answer counts as a network error and ORLYK tries again at its next rhythm tick. The phone must not
  change, keep or log the bytes; it sends them with `Content-Type: application/octet-stream` and
  no cookies, the same for every device.

### 5.1 Firmware update through the phone

Every device updates the same way: on Wi-Fi it reads its signed release feed itself (`src/fwnet.cpp`);
without Wi-Fi the app does it for the device it is connected to.

1. `status` carries `node.feed`: the URL of this board's feed (`latest.json`, signed with the release key in
   `latest.json.sig`, the same file the device reads over Wi-Fi; the app takes it only over https from
   `flasher.sichmesh.org`). The app downloads both, checks the signature
   with the public key (`include/web_keys.h`), checks `variant` = `node.board` and that `version` is newer than
   `node.fw`, and offers the update. Nothing happens without the user's OK.
2. On OK the app downloads the `.sfw` (`url`, `size`) and sends it:
   - `fw.begin` `{"hdr":"<the first 192 bytes, base64>","size":<whole file>}`. The device checks the signature of
     the header before anything else, the board variant, the size, and that the version is newer than the one
     running; then it opens the other slot. Answer `{"ok":true,"version":"…","t":"<token>","block":4096,"next":192}`.
     The token belongs to this transfer: `fw.data`, `fw.end` and `fw.abort` carry it as `"t"`, others get 409.
   - `fw.data` `{"t":…,"off":<offset in the file>,"d":"<at most block bytes, base64>"}`, from `next` on, one at a time.
     Answer `{"ok":true,"next":…,"pct":…}`. The same block sent again (its answer was lost) is taken once; a wrong
     offset gets 409 with the `next` the device expects.
   - `fw.end` `{"t":…}`: the image hash and the bootloader's image check; on success the device restarts into the new
     firmware 1.5 s after the answer (`{"ok":true,"restart":true}`), later while an SOS is on or was heard (the same
     rule as the update over Wi-Fi).
   - `fw.abort` `{"t":…}` stops it; 30 s without a block stop it too. The running firmware is never touched.
   - A lost link: the app waits up to 25 s for it to come back and goes on from `next`. A new `fw.begin` from the
     phone replaces its own earlier transfer that is still open.
3. The new firmware starts on probation, as after any update (`src/fwupd.h`): if it restarts or hangs in its first
   30 s, the bootloader goes back to the previous one. Settings, keys and files stay.

These operations answer only over Bluetooth (403 from the web panel, which has its own upload).
An update cannot start during an SOS, while another update is written or waits for its restart, while the device
updates itself over the internet, or while a new firmware is still on probation (409 with the reason).
`status` shows a running transfer as `xfer` `{"what":"firmware <version>","pct":…}`.

## 6. Which way ORLYK goes

On the device, each exchange: Wi-Fi with internet → HTTPS straight to the relay;
otherwise a connected, paired phone that said HELLO → NET through the phone; otherwise "no internet".
The device screen and the web panel show which (`online`, `online via phone`).

## 7. Code

- Device: `src/phonelink.h/.cpp` (NimBLE glue), `src/phonelink_core.h` (chunks and messages, pure
  C++, also built for the PC tests in `tools/phonelink_test/`).
- Android app: `sich-mesh-android`, `app/src/main/java/org/sichmesh/app/link/` (the same chunk rules in Kotlin,
  tested against chunks made by the device code). An iPhone app (`sich-mesh-ios`) comes later.
