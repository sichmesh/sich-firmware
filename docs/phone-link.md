# SICH phone link, version 1

How the **SICH Mesh** app on a phone talks to a SICH device over Bluetooth LE. One link carries
everything the app does with the device:

- the device's **API**: the same operations the web panel uses (`src/web_api.inc`: `status`,
  `chats`, `chat.send`, `nodes`, `orlyk`, `orlyk.send`, `net`, `net.invite`, `net.join`, `net.cancel`,
  `net.certify`, `net.exclude`, …), with the same JSON answers;
- **events**: the device tells the app when something changed (the same `status` the web panel gets
  over its WebSocket);
- **internet for ORLYK**: when the device has no Wi-Fi, it hands its relay exchange (320 bytes out,
  2188 back, `docs/orlyk-protocol.md`) to the phone, which posts it to the relay and returns the answer.

The keys, contacts and messages stay on the device. The phone is a screen and a way out to the
internet; for ORLYK it sees only sealed frames of a fixed size, exactly what the relay sees.

## 1. When Bluetooth is on

- Off after flashing. The user turns it on in SETTINGS > BLUETOOTH (or from the app's first-use help).
- On = the device advertises and accepts a connection. With no phone connected for **10 minutes**
  it turns itself off again (the radio is quiet, nothing to find). A paired phone that connects
  keeps it on; the user can turn it off at any time.
- Advertised name: the device name (`SICH-XXXX`), so the user picks the right one from a list.
- At most 3 phones are remembered (the Bluetooth stack's bond table). SETTINGS > BLUETOOTH > FORGET PHONES
  removes them all.

## 2. Pairing and security

- LE Secure Connections, **passkey shown on the device**: the device shows 6 digits, the phone
  asks for them. This proves the phone is talking to *this* device (no one in the middle).
- Bonded: the next connections are encrypted without asking again.
- Both characteristics need an **encrypted, authenticated** link: nothing is read or written before
  the pairing. A phone that is not paired gets "insufficient authentication" and Android opens its
  pairing dialog by itself.
- The API over Bluetooth is what a logged-in web panel may do. Firmware and map uploads are not part
  of version 1.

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

## 6. Which way ORLYK goes

On the device, each exchange: Wi-Fi with internet → HTTPS straight to the relay;
otherwise a connected, paired phone that said HELLO → NET through the phone; otherwise "no internet".
The device screen and the web panel show which (`online`, `online via phone`).

## 7. Code

- Device: `src/phonelink.h/.cpp` (NimBLE glue), `src/phonelink_core.h` (chunks and messages, pure
  C++, also built for the PC tests in `tools/phonelink_test/`).
- Android app: `sich-mesh-android`, `app/src/main/java/org/sichmesh/app/link/` (the same chunk rules in Kotlin,
  tested against chunks made by the device code). An iPhone app (`sich-mesh-ios`) comes later.
