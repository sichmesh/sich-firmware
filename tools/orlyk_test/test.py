#!/usr/bin/env python3
"""ORLYK: the device code (src/orlyk, built as sn_tool) against independent implementations.

  primitives   X25519 / HMAC / HKDF / AES-256-GCM  vs  pyca/cryptography (OpenSSL)
  handshake    Noise_XXpsk3_25519_AESGCM_SHA256    vs  noiseprotocol (both roles)
  ratchet      Double Ratchet with header encryption vs  ref_ratchet.py (the spec's pseudocode)
               with lost, reordered, replayed and forged frames
  session      the keys after the handshake, invite codes, mailbox names
"""
import os, random, subprocess, sys
from cryptography.hazmat.primitives.asymmetric.x25519 import X25519PrivateKey, X25519PublicKey
from cryptography.hazmat.primitives import hashes, hmac as chmac, serialization
from cryptography.hazmat.primitives.kdf.hkdf import HKDF
from cryptography.hazmat.primitives.ciphers.aead import AESGCM
from noise.connection import NoiseConnection, Keypair
import ref_ratchet as RR

HERE = os.path.dirname(os.path.abspath(__file__))
FAILS = 0
def check(c, m):
    global FAILS
    print(('ok   ' if c else 'FAIL ') + m); FAILS += 0 if c else 1

class Tool:
    def __init__(self):
        self.p = subprocess.Popen([os.path.join(HERE, 'sn_tool')], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, bufsize=1)
    def __call__(self, *a):
        self.p.stdin.write(' '.join(x if isinstance(x, str) else (x.hex() if x else '-') for x in a) + '\n'); self.p.stdin.flush()
        r = self.p.stdout.readline().strip()
        return r
    def close(self): self.p.stdin.close(); self.p.wait()

def pub_of(priv): return X25519PrivateKey.from_private_bytes(priv).public_key().public_bytes(serialization.Encoding.Raw, serialization.PublicFormat.Raw)
def hkdf(salt, ikm, info, L): return HKDF(hashes.SHA256(), L, salt, info).derive(ikm)
def hm(k, d): h = chmac.HMAC(k, hashes.SHA256()); h.update(d); return h.finalize()

T = Tool(); rnd = random.Random(7)

# ------------------------------------------------------------------ primitives
print('-- primitives vs pyca/cryptography')
check(T('pub', bytes.fromhex('77076d0a7318a57d3c16c17251b26645df4c2f87ebc0992ab177fba51db92c2a')) == '8520f0098930a754748b7ddcb43ef75a0dbf3a0d26381af4eba4a98eaa9b4e6a', 'X25519 RFC 7748 6.1: Alice public key')
a, b = bytes.fromhex('77076d0a7318a57d3c16c17251b26645df4c2f87ebc0992ab177fba51db92c2a'), bytes.fromhex('5dab087e624a8a4b79e17f8b83800ee66f3bb1292618b6fd1c2f8b27ff88e0eb')
ref = X25519PrivateKey.from_private_bytes(a).exchange(X25519PublicKey.from_public_bytes(pub_of(b)))
check(T('x25519', a, pub_of(b)) == ref.hex() == T('x25519', b, pub_of(a)), 'X25519 RFC 7748 6.1: shared secret, both ways = OpenSSL')
bad = 0
for i in range(300):
    x, y = os.urandom(32), os.urandom(32)
    r = X25519PrivateKey.from_private_bytes(x).exchange(X25519PublicKey.from_public_bytes(pub_of(y)))
    if T('pub', x) != pub_of(x).hex() or T('x25519', x, pub_of(y)) != r.hex(): bad += 1
    hi = bytearray(pub_of(y)); hi[31] |= 0x80                                     # RFC 7748: the top bit is masked
    if T('x25519', x, bytes(hi)) != r.hex(): bad += 1
check(bad == 0, 'X25519: 300 random pairs = OpenSSL (also with the top bit set)')
check(T('x25519', os.urandom(32), bytes(32)) == 'ERR', 'X25519: a low-order public key (0) is refused')
bad = 0
for i in range(200):
    k, d = os.urandom(rnd.choice([16, 32, 64, 100])), os.urandom(rnd.randrange(0, 300))
    if T('hmac', k, d) != hm(k, d).hex(): bad += 1
    s, ikm, L = os.urandom(rnd.choice([0, 13, 32])), os.urandom(rnd.randrange(1, 80)), rnd.randrange(1, 200)
    info = rnd.choice(['ORLYK1_ratchet', 'x', 'keys'])   # one word: the tool reads space-separated arguments
    if T('hkdf', s, ikm, info, str(L)) != hkdf(s if s else None, ikm, info.encode(), L).hex(): bad += 1
    key, n, ad, pt = os.urandom(32), os.urandom(12), os.urandom(rnd.randrange(0, 70)), os.urandom(rnd.randrange(0, 260))
    ct = AESGCM(key).encrypt(n, pt, ad or None)
    if T('seal', key, n, ad, pt) != (ct.hex() or '-'): bad += 1
    if T('open', key, n, ad, ct) != (pt.hex() or '-'): bad += 1
    t = bytearray(ct); t[rnd.randrange(len(t))] ^= 1 << rnd.randrange(8)
    if T('open', key, n, ad, bytes(t)) != 'ERR': bad += 1
check(bad == 0, 'HMAC, HKDF, AES-256-GCM: 200 random cases each = OpenSSL; every flipped bit refused')

# ------------------------------------------------------------------ Noise
print('-- Noise_XXpsk3_25519_AESGCM_SHA256 vs noiseprotocol')
NAME = b'Noise_XXpsk3_25519_AESGCM_SHA256'
def py_party(initiator, s, psk, pro):
    c = NoiseConnection.from_name(NAME)
    c.set_as_initiator() if initiator else c.set_as_responder()
    c.set_keypair_from_private_bytes(Keypair.STATIC, s); c.set_psks(psk); c.set_prologue(pro); c.start_handshake()
    return c
def run_hs(c_init, psk_c=None, psk_py=None, tamper=None):
    """C plays one role, noiseprotocol the other. Returns (ok, details)."""
    sC, sP, psk, pro = os.urandom(32), os.urandom(32), os.urandom(32), b'ORLYK1'
    py = py_party(not c_init, sP, psk_py or psk, pro)
    assert T('hs', 'init' if c_init else 'resp', sC, psk_c or psk, pro) == 'OK'
    pays = [os.urandom(rnd.randrange(0, 40)) for _ in range(3)]
    try:
        for i in range(3):
            c_turn = (i % 2 == 0) == c_init
            if c_turn:
                m = T('W', pays[i]);
                if m == 'ERR': return False, 'C write %d' % i
                m = bytes.fromhex(m) if m != '-' else b''
                if tamper == i: m = bytes([m[0] ^ 1]) + m[1:]
                if py.read_message(m) != pays[i]: return False, 'py payload %d' % i
            else:
                m = py.write_message(pays[i])
                if tamper == i: m = bytes([m[0] ^ 1]) + m[1:]
                r = T('R', m)
                if r == 'ERR': return False, 'C read %d' % i
                if (bytes.fromhex(r) if r != '-' else b'') != pays[i]: return False, 'C payload %d' % i
    except Exception as e:
        return False, 'py refused %d: %s' % (i, type(e).__name__)
    k1, k2, h, rs = T('split').split()
    ok = py.handshake_finished and h == py.get_handshake_hash().hex() and rs == pub_of(sP).hex()
    pe, pd = py.noise_protocol.cipher_state_encrypt.k.hex(), py.noise_protocol.cipher_state_decrypt.k.hex()
    ok = ok and ((k1, k2) == ((pd, pe) if c_init else (pe, pd)))
    return ok, (k1, k2, h, py, sC, sP)
bad = 0
for i in range(40):
    ok, _ = run_hs(i % 2 == 0)
    if not ok: bad += 1; print('   ', _)
check(bad == 0, 'handshake: 40 runs, C as initiator and as responder: same hash, same keys, same remote static, payloads intact')
ok, why = run_hs(True, psk_c=os.urandom(32))
check(not ok, 'handshake: a wrong invite code (psk) fails (' + str(why)[:40] + ')')
ok, why = run_hs(False, psk_py=os.urandom(32))
check(not ok, 'handshake: a wrong invite code on the other side fails too')
for t in (0, 1, 2):
    ok, why = run_hs(t % 2 == 1, tamper=t)
    check(not ok, 'handshake: a changed byte in message %d is refused (%s)' % (t + 1, why))
ok, _ = run_hs(True)
check(ok and T('W', b'') == 'ERR' and T('R', os.urandom(64)) == 'ERR', 'handshake: after the third message nothing more is written or read')

# ------------------------------------------------------------------ session keys + invite + tokens
print('-- session keys, invite codes, mailbox names')
ok, (k1, k2, h, py, sC, sP) = run_hs(True)
mine = T('session').split()
o = hkdf(bytes.fromhex(h), bytes.fromhex(k1) + bytes.fromhex(k2), b'ORLYK1 session', 32 * 5 + 5 + 32)
check(mine == [o[0:32].hex(), o[32:64].hex(), o[64:96].hex(), o[96:128].hex(), o[128:160].hex(), o[160:165].hex()], 'session keys = HKDF(salt h, k1||k2, "ORLYK1 session")')
B32 = '0123456789ABCDEFGHJKMNPQRSTVWXYZ'
bad = 0
for i in range(200):
    text, raw = T('invite').split()
    v = int(raw, 16)
    if v >> 60: bad += 1
    s = ''.join(B32[(v >> (55 - 5 * j)) & 31] for j in range(12)); s = s[:4] + '-' + s[4:8] + '-' + s[8:]
    if s != text: bad += 1
    messy = text.lower().replace('-', ' ').replace('0', 'o').replace('1', 'l')
    if T('parse', ' ' + messy) != raw or T('parse', text) != raw: bad += 1
    rv, psk = T('ikeys', bytes.fromhex(raw)).split()
    kk = hkdf(b'ORLYK1 invite', bytes.fromhex(raw), b'keys', 64)
    if (rv, psk) != (kk[:32].hex(), kk[32:].hex()): bad += 1
    n = rnd.randrange(0, 2**32); key = os.urandom(32)
    if T('token', key, 'mb', str(n)) != hm(key, b'mb' + n.to_bytes(4, 'big'))[:16].hex(): bad += 1
check(bad == 0, 'invite: 200 codes, 60 bits, Crockford base32, read back from messy typing; keys + mailbox names = HKDF / HMAC')
check(T('parse', 'K7Q2-M9XD-4TP') == 'ERR' and T('parse', 'K7Q2-M9XD-4TPAA') == 'ERR' and T('parse', 'K7Q2-M9XD-4TPU') == 'ERR', 'invite: a short, long or wrong-letter code is refused')

# ------------------------------------------------------------------ Double Ratchet
print('-- Double Ratchet (header encryption) vs ref_ratchet.py')
class CSide:
    def __init__(self, tool): self.t = tool
    def enc(self, pt): r = self.t('E', pt); return None if r == 'ERR' else bytes.fromhex(r)
    def dec(self, body): r = self.t('D', body); return None if r == 'ERR' else bytes.fromhex(r)
class PySide:
    def __init__(self, st): self.s = st
    def enc(self, pt): return RR.encrypt(self.s, pt.ljust(RR.PT, b'\0'))
    def dec(self, body):
        try: return RR.decrypt(self.s, body)
        except RR.Fail: return None
def pair(c_is_alice, tool):
    sk, hka, nhkb, ad, bpriv = (os.urandom(32) for _ in range(5))
    if c_is_alice:
        assert tool('alice', sk, pub_of(bpriv), hka, nhkb, ad) == 'OK'
        return CSide(tool), PySide(RR.init_bob(sk, bpriv, hka, nhkb, ad))
    assert tool('bob', sk, bpriv, hka, nhkb, ad) == 'OK'
    return PySide(RR.init_alice(sk, pub_of(bpriv), hka, nhkb, ad)), CSide(tool)
def conversation(alice, bob, steps, r):
    """random talk with losses, reordering, replays and forgeries; returns problems found"""
    probs = 0; pend = {0: [], 1: []}; sides = (alice, bob); got = set()
    first = alice.enc(b'hello'); pend[1].append((first, b'hello'))
    for step in range(steps):
        who = r.randrange(2)
        if r.random() < 0.55 and (who == 0 or bob_started[0]):
            pt = os.urandom(r.randrange(1, RR.PT)); body = sides[who].enc(pt)
            if body is None or len(body) != RR.BODY: probs += 1; continue
            if r.random() < 0.08: continue                       # lost for ever
            pend[1 - who].append((body, pt))
        dst = r.randrange(2)
        if pend[dst]:
            i = r.randrange(len(pend[dst])) if r.random() < 0.4 else 0   # often out of order
            body, pt = pend[dst].pop(i)
            if r.random() < 0.05:                                # a forged copy first: refused, state unchanged
                f = bytearray(body); f[r.randrange(len(f))] ^= 1 << r.randrange(8)
                if sides[dst].dec(bytes(f)) is not None: probs += 1
            out = sides[dst].dec(body)
            if out is None or out[:len(pt)] != pt: probs += 1
            if dst == 1: bob_started[0] = True
            if r.random() < 0.05 and sides[dst].dec(body) is not None: probs += 1   # a replay must fail
    return probs
bad = 0
for i in range(30):
    for c_alice in (True, False):
        bob_started = [False]
        alice, bob = pair(c_alice, T)
        bad += conversation(alice, bob, 120, random.Random(i * 2 + c_alice))
check(bad == 0, 'ratchet: 60 conversations (C as Alice and as Bob), 120 steps each: every frame read, lost/out-of-order/forged/replayed handled')
# C against C (two tool processes)
T2 = Tool(); sk, hka, nhkb, ad, bpriv = (os.urandom(32) for _ in range(5))
T('alice', sk, pub_of(bpriv), hka, nhkb, ad); T2('bob', sk, bpriv, hka, nhkb, ad)
bad = 0
for i in range(50):
    src, dst = (T, T2) if i % 3 else (T2, T)
    if src is T2 and i < 1: continue
    pt = os.urandom(50); body = src('E', pt)
    if body == 'ERR' or dst('D', bytes.fromhex(body))[:100] != pt.hex(): bad += 1
check(bad == 0, 'ratchet: device code to device code, 50 frames both ways')
# a gap bigger than MAX_SKIP is refused without harm
sk, hka, nhkb, ad, bpriv = (os.urandom(32) for _ in range(5))
T('alice', sk, pub_of(bpriv), hka, nhkb, ad); T2('bob', sk, bpriv, hka, nhkb, ad)
frames = [T('E', b'%d' % i) for i in range(70)]
check(T2('D', bytes.fromhex(frames[69])) == 'ERR', 'ratchet: a frame 69 ahead (MAX_SKIP 64) is refused')
check(T2('D', bytes.fromhex(frames[0]))[:2] == '30', 'ratchet: ... and the conversation goes on afterwards')
check(T2('D', os.urandom(256).hex()) == 'ERR', 'ratchet: random bytes (a dummy frame) are not taken for a message')
# a frame body looks like random bytes: no fixed bytes, no visible counters
bodies = [bytes.fromhex(T('E', b'same')) for _ in range(200)]
same = sum(1 for j in range(256) if len({b[j] for b in bodies}) == 1)
check(same == 0, 'ratchet: 200 bodies of the same text share no byte position (header encrypted, random nonce)')
T2.close(); T.close()
print('\nALL OK' if not FAILS else '\n%d FAILED' % FAILS); sys.exit(1 if FAILS else 0)
