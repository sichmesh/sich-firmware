# ORLYK protocol, version 1 (draft)

ORLYK is how two SICH devices talk over the **internet** (LoRa is the other way, and separate).
The name honours Hryhor Orlyk (1702–1759), son of Hetman Pylyp Orlyk and an agent of Louis XV's
secret intelligence service (*Secret du Roi*), who carried his secrets across Europe all his life.

It aims to be anonymous as well as private: the relay in the middle learns neither what is said,
nor who talks to whom, nor when somebody actually writes.

Nothing here is new cryptography. Every piece is a published standard, used as published:

| Piece | Standard |
|---|---|
| Key agreement | X25519, RFC 7748 |
| Hash, MAC, KDF | SHA-256, HMAC (RFC 2104), HKDF (RFC 5869) |
| Encryption | AES-256-GCM (NIST SP 800-38D) |
| Making a contact | Noise Protocol Framework rev 34, pattern `Noise_XXpsk3_25519_AESGCM_SHA256` |
| Messages | Signal's Double Ratchet with header encryption (rev 4, sections 3 and 4) |

Code: `src/orlyk/` (device). Tests: `tools/orlyk_test/` (see the end).

## 1. What it protects, and what it does not

**Protected**

- Contents: end to end. Keys exist only on the two devices.
- Forward secrecy and recovery: every message has its own key; a stolen device key does not open
  earlier messages, and the conversation heals after a compromise (Double Ratchet).
- Who talks to whom: the relay sees mailbox names that are random, change with every message and
  cannot be linked to each other or to a device. It files them by a 2-byte *bucket* shared by many
  devices.
- When someone writes: every device exchanges one fixed-size request with the relay at a fixed pace,
  carrying a real frame or random bytes. Real frames and dummies look the same (§6).
- Identity: no phone number, account, name or address book. A contact is made with a one-time code.
- Forgery: every frame is authenticated; a changed bit is refused and leaves the state as it was.

**Not protected** (stated so nobody relies on it)

- The IP address of a device is seen by the relay and by its host. The relay keeps none; a host may
  (Railway does, 90 days). Use a VPN or Tor on the phone the device connects through if that matters.
- That a device uses ORLYK at all is visible to its network and the relay's host.
- The three frames of a handshake carry X25519 public keys in the clear, which a careful observer
  can tell from random bytes (no Elligator encoding yet). This reveals *that* a contact was made at
  that time, not by whom.
- A frame sent again (the recipient was offline) goes to the same mailbox name each time.
- No post-quantum key agreement yet (planned: ML-KEM in the handshake, as Signal's PQXDH).
- The 5-symbol safety check has 40 bits; it stops a live man-in-the-middle, it is not a fingerprint.

## 2. Invite code

The device that invites makes 60 random bits and shows them as 12 Crockford base32 characters:
`K7Q2-M9XD-4TPA` (alphabet `0123456789ABCDEFGHJKMNPQRSTVWXYZ`; when reading, case, spaces and
dashes are ignored, `O` = `0`, `I`/`L` = `1`). The code is valid for 10 minutes and once.

```
rv, psk = HKDF-SHA256(salt = "ORLYK1 invite", ikm = the 8 code bytes, info = "keys", 64)
rendezvous mailbox i = HMAC-SHA256(rv, "rv" || u32be(i))[0..16]        i = 1, 2, 3
```

Sixty bits are enough because the code is never checked against anything an attacker can compute
offline: it is the Noise `psk`, mixed in with the ephemeral X25519 secrets. A wrong guess only fails
one live handshake.

## 3. Handshake: making a contact

`Noise_XXpsk3_25519_AESGCM_SHA256`, prologue `ORLYK1`. The device that typed the code is the
initiator; the device that showed it is the responder. Each has a long-term X25519 key pair.

```
-> e                         (rendezvous 1)   48 bytes: e, empty payload
<- e, ee, s, es              (rendezvous 2)  128 bytes: payload = the responder's first ratchet public key
-> s, se, psk                (rendezvous 3)   64 bytes: empty payload
```

Each message rides in a frame body of 256 bytes, the rest random. Both sides then derive:

```
k1, k2 = Noise Split()        h = the handshake hash
SK | HKa | NHKb | MB_i2r | MB_r2i | SAS(5) | ACK = HKDF-SHA256(salt = h, ikm = k1 || k2, info = "ORLYK1 session", 197)
```

Both screens show the 5 SAS bytes as 12 digits (`u40be(SAS) mod 10^12`, in groups of four). The two
people compare them (in person, by voice). A contact can send texts only after they confirm a match;
"different" deletes it. Each side keys 32 bytes: `ACK` is the acknowledgement key (section 5).

## 4. Messages: the Double Ratchet

The initiator is Alice, the responder Bob (spec 4.2 `RatchetInitAliceHE` / `RatchetInitBobHE` with
`SK`, Bob's ratchet key from message 2, `shared_hka = HKa`, `shared_nhkb = NHKb`). `AD = h`.

```
KDF_RK_HE(rk, dh) = HKDF-SHA256(salt = rk, ikm = dh, info = "ORLYK1 ratchet", 96) -> RK, CK, NHK
KDF_CK(ck)        = HMAC-SHA256(ck, 0x01) -> MK ;  HMAC-SHA256(ck, 0x02) -> next CK
ENCRYPT(mk, pt, ad): key || nonce = HKDF-SHA256(no salt, mk, "ORLYK1 message", 44); AES-256-GCM, AD = ad || enc_header
HENCRYPT(hk, hdr):   nonce = 12 random bytes; nonce || AES-256-GCM(hk, nonce, hdr)
header            = dh (32) | pn (u32 big-endian) | n (u32 big-endian)
MAX_SKIP = 64; at most 32 skipped message keys are kept per contact (the oldest goes first)
```

Frame body (256 bytes): `enc_header (12 + 40 + 16 = 68) | ciphertext (172) | tag (16)`.
A frame that fails is dropped and the ratchet state is left exactly as it was.

## 5. Inside a message (172 bytes, encrypted)

| Offset | Size | Field |
|---|---|---|
| 0 | 1 | type: 1 text, 3 hello (the initiator's first message: lets Bob start his sending chain) |
| 1 | 1 | flags (0) |
| 2 | 4 | message id (random, the same for both parts of a text) |
| 6 | 1 | part (0-based) |
| 7 | 1 | parts (1 or 2) |
| 8 | 1 | length of data (0..159) |
| 9 | 4 | cumulative acknowledgement: "I have every text of yours below this counter" |
| 13 | 159 | data (UTF-8, cut on a character boundary), then zeros |

A text is at most 320 bytes, so at most two parts. Texts the ratchet cannot send yet (Bob before the
hello) wait on the device, up to 8.

**Acknowledgements travel outside the ratchet**, so a lost or repeated one never moves or skips a
ratchet key. Each received text part is answered with a frame:

```
token = mailbox(MB_out of the receiver, "a0" | "a1" for part 0 | 1, message id)
body  = nonce (12) | AES-256-GCM(ACK, nonce, AD = "SNA" || 'I' | 'R' (the sender's role),
                                 { 2, part, id (u32be), cumulative ack (u32be) }) | random to 256
```

The sender watches the `a0` / `a1` mailbox of every part still outstanding. Any acknowledgement (or
any text, through its cumulative field) also clears every outstanding part with a lower counter.

Sending again:

- a text part is sent again every 20 s until acknowledged, for up to 24 hours (then: not delivered);
- at most 3 counters past the lowest unacknowledged one are in flight (the receiver watches 3 ahead);
- a receiver that sees a text it already has (its acknowledgement was lost) answers again, at most
  once per 15 s; it keeps watching the mailboxes of the last 12 texts it received for 2 minutes;
- when there is nothing else to send, the free slot carries a repeat acknowledgement of a recent text
  (every 30 s for 10 minutes after it arrived, then every 10 minutes for a day).

The sender keeps unacknowledged frames (encrypted, sealed on the device). The relay never keeps them
longer than its 60 seconds.

## 6. Mailboxes, buckets, rhythm

```
mailbox(key, label, c) = HMAC-SHA256(key, label (2 bytes) || u32be(c))[0..16]
texts:            mailbox(MB_dir, "mb", c)       c = 0, 1, 2 ... per direction, no gaps
acknowledgements: mailbox(MB_dir, "a0"/"a1", id) the direction of the one who acknowledges
rendezvous:       mailbox(RV, "rv", 1 | 2 | 3)   the three handshake messages
bucket(mailbox)        = (mailbox[0] << 8 | mailbox[1]) & mask           mask announced by the relay
```

A receiver keeps `cIn` (the lowest text counter it lacks) and a bitmap of what arrived above it, and
watches `cIn .. cIn+2` (accepts up to `cIn+3`) of each contact, the acknowledgement mailboxes of its
own outstanding parts, the recent-text mailboxes above, and the rendezvous mailbox of an open invite.

Each exchange asks for exactly 8 buckets: the ones it needs (rotating through them when there are
more than 8) and random ones to fill up, in random order, so neither the count nor the order says
anything. The relay's cursor is one number per request; the device keeps its own cursor for each
bucket (64 remembered, the least recently used goes first). A bucket it starts watching begins at the
newest relay position it has seen, and the request carries the lowest cursor of the buckets it asks
for. A relay restart (its numbers begin again) or a new mask resets them.

A device that has ORLYK on makes one exchange every 5 seconds (or 15 / 30 to save battery), and
always posts exactly one frame: a handshake message, a new or due text part, an acknowledgement, a
repeat acknowledgement, or 272 random bytes. Before any request that carries a frame made with a
new ratchet key, the device seals its state on the card, so a key is never used twice after a restart.
The relay protocol (sizes, cursor, the relay's 60-second memory) is in `sich-relay/src/protocol.js`.

## 6a. On the device

`src/orlyk.cpp`: a task on core 0 (16 KB stack) does the exchange over HTTPS (the relay's
certificate is checked against the Mozilla CA list built into the firmware, `data/x509_crt_bundle.bin`),
one kept-alive connection, User-Agent `SICH` for every device. The engine (about 69 KB) lives in PSRAM;
its state is sealed to this device with the vault key at `/sdcard/sich/orlyk.sx`. Settings (on,
relay, rhythm) are in NVS `orlyk`. Screens: MENU > ORLYK (`src/ui_net.inc`).

The web panel (1.11+) drives the same engine through `src/web_api.inc`: `GET /api/orlyk` (state,
contacts, a running invite with its QR as rows of 0/1), `GET /api/orlyk/msgs?id=`, and
`POST /api/orlyk/<set|invite|join|cancel|verify|rename|remove|read|send>`. A pairing started on the
screen shows in the panel and the other way round. `/api/status` carries `orlyk {on, link, unread, rev}`.

## 7. Tests

`tools/orlyk_test/test.py` runs the device code (built for the PC against the same mbedTLS 3.6.6
the device uses) against independent implementations:

- X25519 (RFC 7748 vectors and 300 random pairs, also with the top bit set), HMAC, HKDF and
  AES-256-GCM against pyca/cryptography (OpenSSL); every flipped bit refused; a low-order key refused.
- The handshake against the `noiseprotocol` Python package, in both roles: same hash, same keys,
  same remote key; a wrong code and any changed byte make it fail.
- The Double Ratchet against `ref_ratchet.py` (the spec's pseudocode in Python), both roles, 60
  conversations with lost, reordered, forged and replayed frames; a gap over MAX_SKIP refused; 200
  bodies of the same text share no byte position.
- Invite codes, session keys and mailbox names against HKDF / HMAC from OpenSSL.

`tools/orlyk_test/engine_test.py` runs two and more device engines against the real `sich-relay`
(node): pairing, texts both ways, a third of the exchanges lost, restarts from the saved state, a
wrong code, a stranger polling the same relay, and checks every request is 320 bytes and every answer
2188. `sweep.py` repeats the lossy part over 10 seeds at 10 %, 33 % and 50 % loss. The UI simulator
drives the device screens with the real engine on both ends.

Planned: a model of the handshake and mailbox scheme in Tamarin; an outside review.
