#!/usr/bin/env python3
"""
sichv2.py - the REFERENCE implementation of the SICH on-air protocol v2 (docs/sich-packet-v2.md).

The firmware (C++, mbedtls + Monocypher) must produce and accept exactly these bytes, and refuse exactly
what this refuses: `python3 sichv2.py` prints the test vectors, `python3 sichv2.py --header` writes
tools/sichv2_test/expected.h for the firmware's host test.

Primitives: AES-256-CCM (13-byte nonce, 12-byte tag), AES-256-ECB (header mask, trailer), HKDF-SHA256 (RFC 5869),
Ed25519 (RFC 8032), X25519 (RFC 7748), SHA-256. Needs: pip install cryptography
"""
import hashlib, hmac, struct, sys
from cryptography.hazmat.primitives.ciphers.aead import AESCCM
from cryptography.hazmat.primitives.ciphers import Cipher, algorithms, modes
from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey, Ed25519PublicKey
from cryptography.hazmat.primitives.asymmetric.x25519 import X25519PrivateKey, X25519PublicKey
from cryptography.hazmat.primitives import serialization

SUITE = 0x01            # AES-256-CCM-12 / HKDF-SHA256 / Ed25519 / X25519
TAG = 12
SID = 8                 # sender id: 64 bits (grinding a chosen one is out of reach; it is also 8 of the 13 nonce bytes)
HDR = SID + 5           # masked header: sid 8 | ctr 4 | hops+flags 1
INNER = 6               # inner header (encrypted)
SIG = 64
MIN_FRAME = HDR + INNER + TAG          # 31: the 16-byte mask sample always fits
MAX_FRAME = 255
MAX_BODY = MAX_FRAME - MIN_FRAME              # 224 (unsigned)
MAX_BODY_SIG = MAX_BODY - SIG                 # 160 (signed)
EPOCH0 = 1767225600     # 2026-01-01 00:00:00 UTC
EPOCH_LEN = 86400

# flags (header byte 12, bits 5..0); bits 7..6 = hops_left
F_SIG, F_DM, F_TRL, F_PROBE = 0x01, 0x02, 0x04, 0x08
F_RESERVED = 0x30       # must be 0, else drop
# F_PROBE: the start-up probe (a CTRQ, signed). Its "ctr" is a random number, not a counter, under its own nonce kind
# 0x03: a device that cannot yet trust its counter (spec 8) asks without spending one

# inner types
T_TEXT, T_NODE, T_POS, T_TELE, T_TRACE, T_VOICE, T_SOS, T_SOS_ALIVE, T_SOS_CANCEL, T_DM, T_REKEY, T_CTRQ, T_CTRA, T_CERT, \
    T_INVITE, T_WRAP = 0x01, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F, 0x10, 0x11
# 0x02 is reserved (the delivery receipt lives inside a DM)
# every other type must carry F_SIG (CTRA, CERT, REKEY: they carry their own signature; WRAP: checked against the
# founder's signed REKEY commit)
UNSIGNED_OK = {T_DM, T_SOS_ALIVE, T_VOICE, T_CTRA, T_CERT, T_REKEY, T_WRAP}

def le16(v): return struct.pack('<H', v)
def le32(v): return struct.pack('<I', v)
def sha256(*p): return hashlib.sha256(b''.join(p)).digest()

# ---------------------------------------------------------------- HKDF (RFC 5869)
def hkdf_extract(salt, ikm): return hmac.new(salt, ikm, hashlib.sha256).digest()
def hkdf_expand(prk, info, n=32):
    out, t, i = b'', b'', 1
    while len(out) < n:
        t = hmac.new(prk, t + info + bytes([i]), hashlib.sha256).digest(); out += t; i += 1
    return out[:n]

# ---------------------------------------------------------------- identities
P25519 = 2**255 - 19
# the 7 encodings (sign bit ignored) of the 8 small-order points of edwards25519, incl. the non-canonical y = p, p+1
# (derived from the curve equation, see tools/sichv2_ref; same list as libsodium's ge25519_has_small_order)
SMALL_ORDER = [bytes.fromhex(h) for h in (
    '0000000000000000000000000000000000000000000000000000000000000000',
    '0100000000000000000000000000000000000000000000000000000000000000',
    '26e8958fc2b227b045c3f489f2ef98f0d5dfac05d3c63339b13802886d53fc05',
    'c7176a703d4dd84fba3c0b760d10670f2a2053fa2c39ccc64ec7fd7792ac037a',
    'ecffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff7f',
    'edffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff7f',
    'eeffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff7f')]
def ed_pub_ok(pub):
    """a public key we accept from the air: canonical (y < p) and not of small order (anyone could sign for those)"""
    if len(pub) != 32: return False
    m = pub[:31] + bytes([pub[31] & 0x7F])
    if int.from_bytes(m, 'little') >= P25519: return False
    if m in SMALL_ORDER: return False
    try: Ed25519PublicKey.from_public_bytes(pub); return True
    except Exception: return False
def ed_pub(sk32): return Ed25519PrivateKey.from_private_bytes(sk32).public_key().public_bytes(serialization.Encoding.Raw, serialization.PublicFormat.Raw)
def ed_sign(sk32, msg): return Ed25519PrivateKey.from_private_bytes(sk32).sign(msg)
def ed_check(pub, sig, msg):
    if not ed_pub_ok(pub): return False
    try: Ed25519PublicKey.from_public_bytes(pub).verify(sig, msg); return True
    except Exception: return False
def x_pub(sk32): return X25519PrivateKey.from_private_bytes(sk32).public_key().public_bytes(serialization.Encoding.Raw, serialization.PublicFormat.Raw)
def x_dh(sk32, pub):
    """X25519; None for an all-zero result (a low-order public key: RFC 7748 6.1)"""
    try: r = X25519PrivateKey.from_private_bytes(sk32).exchange(X25519PublicKey.from_public_bytes(pub))
    except Exception: return None
    return None if r == bytes(32) else r
def sid_of(edpub): return sha256(b'SICH sid v2', edpub)[:SID]       # on air (masked), also 8 nonce bytes

# ---------------------------------------------------------------- network / epoch keys
def net_id_of(founder_edpub, nonce16): return sha256(b'SICH net id v2', founder_edpub, nonce16)[:8]
class Epoch:
    def __init__(self, E, net_id):
        prk = hkdf_extract(b'SICH v2 epoch' + bytes([SUITE]) + net_id, E)
        self.E, self.net_id = E, net_id
        self.k_aead = hkdf_expand(prk, b'aead')
        self.k_hp = hkdf_expand(prk, b'hp')
        self.next_E = hkdf_expand(prk, b'ratchet')
def ratchet(E, net_id, n=1):
    for _ in range(n): E = Epoch(E, net_id).next_E
    return E
def inject(E, fresh32): return hkdf_extract(E, fresh32)                 # rekey: E' = Extract(salt=E, ikm=fresh)
def epoch_of(unix): return 0 if unix < EPOCH0 else (unix - EPOCH0) // EPOCH_LEN

# ---------------------------------------------------------------- frame
def aes_ecb(key, block): e = Cipher(algorithms.AES(key), modes.ECB()).encryptor(); return e.update(block) + e.finalize()
def nonce(kind, ctr, sid): return bytes([kind]) + le32(ctr) + sid               # 1 + 4 + 8 = 13 bytes
def frame_kind(flags): return 0x03 if flags & F_PROBE else 0x01
def hdr_plain(hdr):
    h = bytearray(hdr); h[HDR - 1] &= 0x3F; return bytes(h)                    # hops_left zeroed (relays change it)
def aad_of(net_id, hdr): return b'SICHv2' + bytes([SUITE]) + net_id + hdr_plain(hdr)
def inner_hdr(typ, dest=0, t2s=0xFFFF, hop_start=3, rv=0):
    assert 0 <= hop_start <= 3 and 0 <= rv <= 15
    return bytes([typ]) + le16(dest) + le16(t2s) + bytes([(hop_start << 6) | (rv << 2)])
def sig_digest(inner, body): return sha256(inner, body)
def sig_msg(net_id, epoch, hdr, h32):
    """what Ed25519 signs: the header (sid, ctr, flags; hops zeroed), the epoch and a hash of inner|body.
       The hash form lets a neighbour keep a compact proof of a counter we used (CTRA, the copy detector)."""
    return b'SICH msg v2' + bytes([SUITE]) + net_id + le32(epoch) + hdr_plain(hdr) + h32
def policy_ok(typ, flags):
    if typ in (0x00, 0x02): return False                                       # not a type / reserved
    if bool(flags & F_DM) != (typ == T_DM): return False
    if (flags & F_TRL) and typ != T_TRACE: return False
    if not (flags & F_SIG) and typ not in UNSIGNED_OK: return False
    if (flags & F_SIG) and typ == T_DM: return False
    if (flags & F_PROBE) and (typ != T_CTRQ or not flags & F_SIG): return False
    return True
def mask_hdr(k_hp, frame):
    m = aes_ecb(k_hp, bytes(frame[HDR:HDR + 16]))
    for i in range(HDR): frame[i] ^= m[i]

# TRL: the traceroute trailer after the tag (diagnostic; integrity against outsiders only):
#   entry i (8 B) = r u8 | (id u32 LE | snr i8) ^ AES(hp, S ^ [0x80|i, r])[0..5] | AES(hp, S ^ [0x90|i, r, id, snr, prev tag])[0..2]
#   count byte = c ^ AES(hp, S ^ [0xC0])[0];  S = frame[HDR .. HDR+16];  at most 4 entries
TRL_MAX, TRL_ENT = 4, 8
def _blk(S, *xs):
    b = bytearray(S)
    for i, x in enumerate(xs):
        if x is not None: b[i] ^= x
    return bytes(b)
def _trl_tag(k_hp, S, i, r, ent5, prev2):
    b = bytearray(S); b[0] ^= 0x90 | i; b[1] ^= r
    for j in range(5): b[2 + j] ^= ent5[j]
    b[7] ^= prev2[0]; b[8] ^= prev2[1]
    return aes_ecb(k_hp, bytes(b))[:2]
def trl_split(k_hp, frame):
    """-> (frame without the trailer, [(id, snr)]) or (None, None) for a bad trailer; frame must carry F_TRL"""
    S = bytes(frame[HDR:HDR + 16])
    c = frame[-1] ^ aes_ecb(k_hp, _blk(S, 0xC0))[0]
    if c > TRL_MAX or len(frame) < MIN_FRAME + 1 + TRL_ENT * c: return None, None
    t = frame[len(frame) - 1 - TRL_ENT * c:len(frame) - 1]
    ent, prev = [], b'\x00\x00'
    for i in range(c):
        e = t[TRL_ENT * i:TRL_ENT * (i + 1)]; r = e[0]
        ks = aes_ecb(k_hp, _blk(S, 0x80 | i, r))
        p5 = bytes(e[1 + j] ^ ks[j] for j in range(5))
        if _trl_tag(k_hp, S, i, r, p5, prev) != bytes(e[6:8]): return None, None
        prev = bytes(e[6:8])
        ent.append((struct.unpack('<I', p5[:4])[0], struct.unpack('<b', p5[4:5])[0]))
    return frame[:len(frame) - 1 - TRL_ENT * c], ent
def trl_append(k_hp, frame, node_id, snr4, r):
    f = bytearray(frame); mask_hdr(k_hp, f)
    if not (f[HDR - 1] & F_TRL): return None
    base, ent = trl_split(k_hp, frame)
    if base is None or len(ent) >= TRL_MAX or len(frame) + TRL_ENT > MAX_FRAME: return None
    S = bytes(frame[HDR:HDR + 16]); c = len(ent)
    old = frame[len(base):len(frame) - 1]
    prev = old[-2:] if c else b'\x00\x00'
    p5 = le32(node_id) + struct.pack('<b', snr4)
    ks = aes_ecb(k_hp, _blk(S, 0x80 | c, r))
    e = bytes([r]) + bytes(p5[j] ^ ks[j] for j in range(5)) + _trl_tag(k_hp, S, c, r, p5, prev)
    return bytes(base) + bytes(old) + e + bytes([(c + 1) ^ aes_ecb(k_hp, _blk(S, 0xC0))[0]])

def build(ep, epoch, sid, ctr, inner, body, hops=3, flags=0, sk=None):
    assert len(sid) == SID and not flags & (F_RESERVED | 0xC0) and hops <= (inner[5] >> 6) and policy_ok(inner[0], flags)
    hdr = sid + le32(ctr) + bytes([(hops << 6) | flags])
    pt = inner + body
    if flags & F_SIG: pt += ed_sign(sk, sig_msg(ep.net_id, epoch, hdr, sig_digest(inner, body)))
    ct = AESCCM(ep.k_aead, tag_length=TAG).encrypt(nonce(frame_kind(flags), ctr, sid), pt, aad_of(ep.net_id, hdr))
    f = bytearray(hdr + ct)
    mask_hdr(ep.k_hp, f)
    if flags & F_TRL: f += bytes([0 ^ aes_ecb(ep.k_hp, _blk(bytes(f[HDR:HDR + 16]), 0xC0))[0]])   # empty trailer
    assert MIN_FRAME <= len(f) <= MAX_FRAME
    return bytes(f)

def parse(ep, frame):
    """-> dict or None (not ours / damaged / against the type policy). The signature is NOT checked here."""
    if len(frame) < MIN_FRAME or len(frame) > MAX_FRAME: return None
    f = bytearray(frame); mask_hdr(ep.k_hp, f)
    sid, ctr, b = bytes(f[0:SID]), struct.unpack('<I', f[SID:SID + 4])[0], f[HDR - 1]
    hops, flags = b >> 6, b & 0x3F
    if flags & F_RESERVED: return None
    trail = []
    if flags & F_TRL:
        base, trail = trl_split(ep.k_hp, frame)
        if base is None: return None
        f = f[:len(base)]
    try: pt = AESCCM(ep.k_aead, tag_length=TAG).decrypt(nonce(frame_kind(flags), ctr, sid), bytes(f[HDR:]), aad_of(ep.net_id, bytes(f[:HDR])))
    except Exception: return None
    inner, rest = pt[:INNER], pt[INNER:]
    if len(inner) < INNER or (inner[5] & 3) or (inner[5] >> 6) < hops: return None     # reserved bits; hops_left <= hop_start
    if not policy_ok(inner[0], flags): return None
    sig = None
    if flags & F_SIG:
        if len(rest) < SIG: return None
        rest, sig = rest[:-SIG], rest[-SIG:]
    return dict(trail=trail, sid=sid, ctr=ctr, hops=hops, flags=flags, hdr=bytes(f[:HDR]), type=inner[0],
                dest=struct.unpack('<H', inner[1:3])[0], t2s=struct.unpack('<H', inner[3:5])[0],
                hop_start=inner[5] >> 6, rv=(inner[5] >> 2) & 15, inner=inner, body=rest, sig=sig)
def sig_ok(edpub, net_id, epoch, p):
    return p['sig'] is not None and ed_check(edpub, p['sig'], sig_msg(net_id, epoch, p['hdr'], sig_digest(p['inner'], p['body'])))
def evidence_ok(edpub, net_id, epoch, sid, ctr, flags, h32, sig):
    """a compact proof that `sid` signed a frame with counter `ctr` (CTRA, copy detector)"""
    return ed_check(edpub, sig, sig_msg(net_id, epoch, sid + le32(ctr) + bytes([flags & 0x3F]), h32))

def relay(ep, frame):
    """a relay: hops_left - 1, masked again (the AEAD stays valid: hops_left is outside the AAD)"""
    f = bytearray(frame); mask_hdr(ep.k_hp, f)
    h = f[HDR - 1] >> 6
    if h == 0 or f[HDR - 1] & F_RESERVED: return None
    f[HDR - 1] = ((h - 1) << 6) | (f[HDR - 1] & 0x3F)
    mask_hdr(ep.k_hp, f)
    return bytes(f)

# ---------------------------------------------------------------- direct messages (spec 7: X3DH, one fresh key per message)
# The outer frame: F_DM, type DM, unsigned. Body = sid_B 8 | eph 32 | CCM(K, dm_type u8 | content).
#   DH1 = X25519(x_A, prekey_B)  DH2 = X25519(eph, x_B)  DH3 = X25519(eph, prekey_B)
#   PRK = Extract(salt "SICH v2 dm" | suite | net_id | ed_A | ed_B | e_B u32 | eph, DH1 | DH2 | DH3);  K = Expand(PRK, "dm")
# Only the holder of x_A (or B) can compute DH1: a member cannot forge a DM in another's name.
# eph is erased after sending and prekey_B after its epoch: forward secrecy.
DM_TEXT, DM_ACK, DM_VOICE = 1, 2, 3
DM_HEAD = SID + 32                                                       # sid_B | eph
DM_MAX = MAX_BODY - DM_HEAD - TAG - 1                                    # 171 bytes of content
def _dm_key(net_id, ed_a, ed_b, e_b, eph_pub, dh1, dh2, dh3):
    if ed_a == ed_b or None in (dh1, dh2, dh3): return None
    prk = hkdf_extract(b'SICH v2 dm' + bytes([SUITE]) + net_id + ed_a + ed_b + le32(e_b) + eph_pub, dh1 + dh2 + dh3)
    return hkdf_expand(prk, b'dm')
def dm_send_key(net_id, ed_a, ed_b, x_a_sk, x_b, pre_b, e_b, eph_sk):
    """A -> B: K, or None (a low-order key / the same identity)"""
    return _dm_key(net_id, ed_a, ed_b, e_b, x_pub(eph_sk), x_dh(x_a_sk, pre_b), x_dh(eph_sk, x_b), x_dh(eph_sk, pre_b))
def dm_recv_key(net_id, ed_a, ed_b, x_b_sk, x_a, pre_b_sk, e_b, eph):
    """B, for one of its prekeys (this epoch's and the previous one): K, or None"""
    return _dm_key(net_id, ed_a, ed_b, e_b, eph, x_dh(pre_b_sk, x_a), x_dh(x_b_sk, eph), x_dh(pre_b_sk, eph))
# the outer frame's epoch, counter and inner header (with its time), the recipient and eph are in the AAD
def dm_ad(net_id, sid_a, ctr, epoch, inner, sid_b, eph):
    return b'SICHdm' + net_id + sid_a + le32(ctr) + le32(epoch) + inner + sid_b + eph
def dm_seal(k, net_id, sid_a, ctr, epoch, inner, sid_b, eph, dm_type, content):
    """-> the DM frame body: sid_B | eph | CCM"""
    assert len(content) <= DM_MAX and len(sid_b) == SID and len(eph) == 32
    ct = AESCCM(k, tag_length=TAG).encrypt(nonce(0x02, ctr, sid_a), bytes([dm_type]) + content,
                                            dm_ad(net_id, sid_a, ctr, epoch, inner, sid_b, eph))
    return sid_b + eph + ct
def dm_head(body):
    """-> (sid_B, eph) or None"""
    return (body[:SID], body[SID:DM_HEAD]) if len(body) >= DM_HEAD + TAG + 1 else None
def dm_open(k, net_id, sid_a, ctr, epoch, inner, body):
    h = dm_head(body)
    if h is None or k is None: return None
    try: pt = AESCCM(k, tag_length=TAG).decrypt(nonce(0x02, ctr, sid_a), body[DM_HEAD:], dm_ad(net_id, sid_a, ctr, epoch, inner, h[0], h[1]))
    except Exception: return None
    return (pt[0], pt[1:])

# ---------------------------------------------------------------- SOS hash chain (bound to the sender)
SOS_STEP_MAX = 1024
def _sos_step(sid, sos_id, i, h): return sha256(b'SICH sos v2', sid, le32(sos_id), le16(i), h)[:16]
def sos_chain(seed32, sid, sos_id, n):
    """h[n] = seed-derived, h[i-1] = H(sid, sos_id, i, h[i]); h[0] goes into the signed SOS frame; repeat i reveals h[i]"""
    h = [None] * (n + 1)
    h[n] = sha256(b'SICH sos seed v2', seed32, sid, le32(sos_id))[:16]
    for i in range(n, 0, -1): h[i - 1] = _sos_step(sid, sos_id, i, h[i])
    return h
def sos_check(anchor, anchor_i, sid, sos_id, i, hi):
    """hi is link i of the chain whose link anchor_i (already trusted: h0 from the signed SOS, or the last accepted) is anchor"""
    if anchor_i < 0 or i <= anchor_i or i - anchor_i > SOS_STEP_MAX or i > 0xFFFF: return False
    x = hi
    for k in range(i, anchor_i, -1): x = _sos_step(sid, sos_id, k, x)
    return x == anchor

# ---------------------------------------------------------------- certificates (spec 10.2)
# A member / admin certificate: the issuer's Ed25519 signature over the network, the role, the subject's key and the
# epoch it was issued in. Admins are certified by the founder; members by the founder or an admin. On air (CERT,
# unsigned: the certificate proves itself) and inside the join message.
ROLE_MEMBER, ROLE_ADMIN = 1, 2
CERT_N = 1 + 4 + SID + 64                                                # role | issued | issuer sid | sig = 77
def cert_msg(net_id, role, subject_ed, issued, issuer_sid):
    return b'SICH cert v2' + bytes([SUITE]) + net_id + bytes([role]) + subject_ed + le32(issued) + issuer_sid
def cert_make(issuer_sk, net_id, role, subject_ed, issued):
    isid = sid_of(ed_pub(issuer_sk))
    return bytes([role]) + le32(issued) + isid + ed_sign(issuer_sk, cert_msg(net_id, role, subject_ed, issued, isid))
def cert_ok(issuer_ed, net_id, subject_ed, cert):
    if len(cert) != CERT_N or cert[0] not in (ROLE_MEMBER, ROLE_ADMIN): return False
    issued, isid, sig = struct.unpack('<I', cert[1:5])[0], cert[5:5 + SID], cert[5 + SID:]
    if sid_of(issuer_ed) != isid: return False
    return ed_check(issuer_ed, sig, cert_msg(net_id, cert[0], subject_ed, issued, isid))

# ---------------------------------------------------------------- joining with an invite code (spec 10.1: CPace on X25519)
JOIN_MAGIC = b'SJ\x03'
JOIN_HDR = 13                                       # "SJ" 3 | kind | hops | session 8
J_HELLO, J_REPLY, J_ID, J_NET, J_DONE = 1, 2, 3, 5, 6
INVITE_DIGITS = 8
# Elligator2 (Monocypher 4 crypto_elligator_map, bit for bit: the top 2 bits of the input are ignored)
_A, _A2 = 486662, 486662 ** 2 % P25519
_SQRTM1 = pow(2, (P25519 - 1) // 4, P25519)
_UFACTOR = (-2 * _SQRTM1) % P25519
def _invsqrt(x):
    p = P25519
    t0 = pow(x, (p - 5) // 8, p); q = t0 * t0 * x % p
    isr = t0 * _SQRTM1 % p if q in (p - 1, p - _SQRTM1) else t0
    return isr, (q == 1 or q == p - 1 or x == 0)
def elligator_map(hidden):
    p = P25519
    r = (int.from_bytes(hidden, 'little') & ((1 << 254) - 1)) % p
    r = r * r % p
    t1 = 2 * r % p
    u = (t1 + 1) % p
    t2 = u * u % p
    t3 = (_A2 * t1 - t2) * _A % p
    t1 = t2 * u % p * t3 % p
    t1, sq = _invsqrt(t1)
    u = 1 if sq else r * _UFACTOR % p
    t1 = t1 * t1 % p
    u = (-(u * _A % p * t3 % p * t2 % p * t1)) % p
    return u.to_bytes(32, 'little')
def invite_gen(code, sess):
    """the CPace generator from the 8-digit code (ASCII) and the 8-byte session chosen by the joiner"""
    assert len(code) == INVITE_DIGITS and code.isdigit() and len(sess) == 8
    return elligator_map(sha256(b'SICH invite g v2', code.encode(), sess))
def invite_share(sk, g):
    """Y = X25519(sk, G); None if zero"""
    return x_dh(sk, g)
def invite_keys(sess, y_j, y_m, k):
    """-> (T, tag_M, tag_J, K_m->j, K_j->m) or None; k = X25519(b, Y_J) = X25519(a, Y_M)"""
    if k is None or k == bytes(32) or y_j == y_m: return None
    t = sha256(b'SICH invite t v2', sess, y_j, y_m)
    prk = hkdf_extract(t, k)
    kc = hkdf_expand(prk, b'SICH invite conf v2')
    tag_m = hmac.new(kc, b'M' + t, hashlib.sha256).digest()[:16]
    tag_j = hmac.new(kc, b'J' + t, hashlib.sha256).digest()[:16]
    return t, tag_m, tag_j, hkdf_expand(prk, b'SICH join m->j v2'), hkdf_expand(prk, b'SICH join j->m v2')
def join_seal(k, kind, part, t, pt):           # kind 0x03 = member -> joiner, 0x04 = joiner -> member; one key per direction
    return AESCCM(k, tag_length=TAG).encrypt(bytes([kind, part]) + bytes(11), pt, b'SICHjoin' + t)
# inside the sealed join messages: J proves its key ("id"), M signs what it hands over ("net")
JOIN_SIG_LABEL = {1: b'SICH join id v2', 2: b'SICH join net v2'}
def join_sig(sk, kind, t, data): return ed_sign(sk, JOIN_SIG_LABEL[kind] + t + data)
def join_sig_ok(pub, kind, t, data, sig): return ed_check(pub, sig, JOIN_SIG_LABEL[kind] + t + data)
def join_open(k, kind, part, t, ct):
    if k is None or k == bytes(32): return None
    try: return AESCCM(k, tag_length=TAG).decrypt(bytes([kind, part]) + bytes(11), ct, b'SICHjoin' + t)
    except Exception: return None

# ---------------------------------------------------------------- excluding members: a new network secret (spec 13)
# REKEY (unsigned frame; any member passes it on): gen u16 | e u32 | commit 32 | n u8 | sid 8 x n | founder sig 64
#   commit = H(net, gen, e, E');  sig = Ed25519(founder, "SICH rekey v2" | suite | net | everything before the sig)
# WRAP (unsigned): gen u16 | e u32 | sid 8 | pe u32 | eph 32 | CCM(K_w, E') 44   (pe: the epoch of the recipient's prekey)
#   K_w from X25519(eph, x) | X25519(eph, prekey): once the prekey is erased, a recorded WRAP stays closed
REKEY_MAX_OUT = 12
WRAP_HEAD = 2 + 4 + SID + 4 + 32
WRAP_N = WRAP_HEAD + 32 + TAG                                            # 94
def rekey_commit(net_id, gen, e, e_new): return sha256(b'SICH rekey c v2', net_id, le16(gen), le32(e), e_new)
def rekey_msg(net_id, head): return b'SICH rekey v2' + bytes([SUITE]) + net_id + head
def rekey_body(founder_sk, net_id, gen, e, e_new, out_sids):
    assert len(out_sids) <= REKEY_MAX_OUT
    head = le16(gen) + le32(e) + rekey_commit(net_id, gen, e, e_new) + bytes([len(out_sids)]) + b''.join(out_sids)
    return head + ed_sign(founder_sk, rekey_msg(net_id, head))
def rekey_parse(founder_ed, net_id, body):
    """-> (gen, e, commit, [sid]) or None (malformed / not the founder's signature)"""
    if len(body) < 39 + SIG: return None
    n = body[38]
    if n > REKEY_MAX_OUT or len(body) != 39 + SID * n + SIG: return None
    head = body[:-SIG]
    if not ed_check(founder_ed, body[-SIG:], rekey_msg(net_id, head)): return None
    return struct.unpack('<H', body[:2])[0], struct.unpack('<I', body[2:6])[0], body[6:38], [body[39 + SID * i:47 + SID * i] for i in range(n)]
def _wrap_key(net_id, head, dh1, dh2):
    if dh1 is None or dh2 is None: return None
    return hkdf_expand(hkdf_extract(b'SICH rekey wrap v2' + net_id + head, dh1 + dh2), b'wrap')
def wrap_seal(net_id, gen, e, sid, x_target, pre_target, pe, eph_sk, e_new):
    head = le16(gen) + le32(e) + sid + le32(pe) + x_pub(eph_sk)
    k = _wrap_key(net_id, head, x_dh(eph_sk, x_target), x_dh(eph_sk, pre_target))
    if k is None: return None
    return head + AESCCM(k, tag_length=TAG).encrypt(bytes([0x05]) + bytes(12), e_new, head)
def wrap_open(net_id, x_sk, prekeys, my_sid, body, commit):
    """-> (gen, e, E') or None: for us, opens with our x and the prekey of its epoch (prekeys: {epoch: sk}), and E'
       matches the founder's signed commit"""
    if len(body) != WRAP_N or body[6:6 + SID] != my_sid: return None
    gen, e, pe = struct.unpack('<H', body[:2])[0], struct.unpack('<I', body[2:6])[0], struct.unpack('<I', body[14:18])[0]
    head, eph = body[:WRAP_HEAD], body[18:WRAP_HEAD]
    if pe not in prekeys: return None
    k = _wrap_key(net_id, head, x_dh(x_sk, eph), x_dh(prekeys[pe], eph))
    if k is None: return None
    try: e_new = AESCCM(k, tag_length=TAG).decrypt(bytes([0x05]) + bytes(12), body[WRAP_HEAD:], head)
    except Exception: return None
    if not hmac.compare_digest(rekey_commit(net_id, gen, e, e_new), commit): return None
    return gen, e, e_new

# ---------------------------------------------------------------- test vectors
def hx(b): return b.hex()
def vectors():
    out = []
    P = lambda k, v: out.append((k, v))
    sk_a = sha256(b'test identity A')                                    # Ed25519 seeds
    sk_b = sha256(b'test identity B')
    xa, xb = sha256(b'test x25519 A'), sha256(b'test x25519 B')
    pa, pb = sha256(b'test prekey A e2'), sha256(b'test prekey B e2')
    A, B = ed_pub(sk_a), ed_pub(sk_b)
    sa_, sb_ = sid_of(A), sid_of(B)
    net = net_id_of(A, bytes(range(16)))
    E0 = sha256(b'test epoch secret 0')
    e = 330                                                              # 2026-11-27
    E = ratchet(E0, net, 3)
    ep = Epoch(E, net)
    P('ED_PUB_A', hx(A)); P('SID_A', hx(sa_)); P('ED_PUB_B', hx(B)); P('SID_B', hx(sb_))
    P('NET_ID', hx(net)); P('E3', hx(E)); P('K_AEAD', hx(ep.k_aead)); P('K_HP', hx(ep.k_hp))
    P('INJECT', hx(inject(E, bytes(range(32)))))
    # 1. signed broadcast text
    inner = inner_hdr(T_TEXT, 0, 1234, 3, 0)
    f1 = build(ep, e, sa_, 0x01020304, inner, 'Слава Україні'.encode(), 3, F_SIG, sk_a)
    P('FRAME1', hx(f1))
    p = parse(ep, f1); assert p and p['body'] == 'Слава Україні'.encode() and sig_ok(A, net, e, p)
    assert not sig_ok(B, net, e, p) and not sig_ok(A, net, e + 1, p)
    P('FRAME1_DIGEST', hx(sig_digest(p['inner'], p['body'])))
    assert evidence_ok(A, net, e, sa_, 0x01020304, F_SIG, sig_digest(p['inner'], p['body']), p['sig'])
    assert not evidence_ok(A, net, e, sa_, 0x01020305, F_SIG, sig_digest(p['inner'], p['body']), p['sig'])
    f1r = relay(ep, f1); P('FRAME1R', hx(f1r)); assert parse(ep, f1r)['hops'] == 2 and sig_ok(A, net, e, parse(ep, f1r))
    # 2. DM from A to B (X3DH: B's prekey of epoch e, a fresh eph)
    eph_sk = sha256(b'test dm eph 1'); eph = x_pub(eph_sk)
    k_ab = dm_send_key(net, A, B, xa, x_pub(xb), x_pub(pb), e, eph_sk)
    assert k_ab == dm_recv_key(net, A, B, xb, x_pub(xa), pb, e, eph)
    assert dm_recv_key(net, A, B, xb, x_pub(xa), pa, e, eph) != k_ab                  # another prekey: another key
    assert dm_recv_key(net, A, B, xb, x_pub(xa), pb, e - 1, eph) != k_ab              # the prekey's epoch is bound
    assert dm_recv_key(net, B, B, xb, x_pub(xa), pb, e, eph) is None                  # the same identity
    assert dm_send_key(net, A, B, xa, bytes(32), x_pub(pb), e, eph_sk) is None        # a low-order key
    P('DM_EPH', hx(eph)); P('DM_K', hx(k_ab))
    i2 = inner_hdr(T_DM, struct.unpack('<H', sb_[:2])[0], 0xFFFF, 3, 0)
    body2 = dm_seal(k_ab, net, sa_, 7, e, i2, sb_, eph, DM_TEXT, b'hello B')
    f2 = build(ep, e, sa_, 7, i2, body2, 3, F_DM)
    P('FRAME2', hx(f2)); p = parse(ep, f2)
    assert dm_head(p['body']) == (sb_, eph) and dm_open(k_ab, net, p['sid'], p['ctr'], e, p['inner'], p['body']) == (DM_TEXT, b'hello B')
    assert dm_open(k_ab, net, p['sid'], p['ctr'], e + 1, p['inner'], p['body']) is None                   # another epoch: refused
    bad2 = bytearray(body2); bad2[0] ^= 1                                                                 # the recipient is bound
    assert dm_open(k_ab, net, p['sid'], p['ctr'], e, p['inner'], bytes(bad2)) is None
    assert len(dm_seal(k_ab, net, sa_, 8, e, i2, sb_, eph, DM_TEXT, bytes(DM_MAX))) == MAX_BODY
    ack = dm_seal(k_ab, net, sa_, 8, e, i2, sb_, eph, DM_ACK, le32(7) + bytes([0]))
    P('DM_ACK_CT', hx(ack[DM_HEAD:]))
    # 3. SOS chain
    h = sos_chain(sha256(b'test sos seed'), sa_, 0xABCD0001, 8)
    P('SOS_H0', hx(h[0])); P('SOS_H3', hx(h[3]))
    assert sos_check(h[0], 0, sa_, 0xABCD0001, 3, h[3]) and sos_check(h[3], 3, sa_, 0xABCD0001, 5, h[5])
    assert not sos_check(h[0], 0, sb_, 0xABCD0001, 3, h[3]) and not sos_check(h[3], 3, sa_, 0xABCD0001, 3, h[3])
    # 4. join with an invite code (CPace): code 12345678, session 0x10..0x17
    sess = bytes(range(16, 24))
    g = invite_gen('12345678', sess); P('INVITE_G', hx(g))
    assert invite_gen('12345679', sess) != g and invite_gen('12345678', bytes(8)) != g
    a_sk, b_sk = sha256(b'test join J'), sha256(b'test join M')
    y_j, y_m = invite_share(a_sk, g), invite_share(b_sk, g)
    P('INVITE_YJ', hx(y_j)); P('INVITE_YM', hx(y_m))
    kj = invite_keys(sess, y_j, y_m, x_dh(a_sk, y_m)); km = invite_keys(sess, y_j, y_m, x_dh(b_sk, y_j))
    assert kj == km and kj is not None
    t, tag_m, tag_j, kmj, kjm = km
    P('INVITE_T', hx(t)); P('INVITE_TAG_M', hx(tag_m)); P('INVITE_TAG_J', hx(tag_j)); P('JOIN_KMJ', hx(kmj)); P('JOIN_KJM', hx(kjm))
    gw = invite_gen('87654321', sess)                                     # a joiner with a wrong code: other keys, other tags
    yw = invite_share(a_sk, gw)
    assert invite_keys(sess, yw, y_m, x_dh(b_sk, yw))[1] != invite_keys(sess, yw, y_m, x_dh(a_sk, y_m))[1]
    assert invite_keys(sess, y_j, y_j, x_dh(b_sk, y_j)) is None and invite_keys(sess, y_j, y_m, None) is None
    js = join_seal(kmj, 0x03, 0, t, b'network'); P('JOIN_SEAL', hx(js)); assert join_open(kmj, 0x03, 0, t, js) == b'network'
    assert join_open(bytes(32), 0x03, 0, t, js) is None
    # 4b. certificates: A (the founder) makes B an admin; B certifies C as a member; a CERT frame of C (unsigned)
    sk_c = sha256(b'test identity C'); C = ed_pub(sk_c); sc_ = sid_of(C)
    ca = cert_make(sk_a, net, ROLE_ADMIN, B, e); P('CERT_ADMIN_B', hx(ca)); assert cert_ok(A, net, B, ca)
    cm = cert_make(sk_b, net, ROLE_MEMBER, C, e + 1); P('CERT_MEMBER_C', hx(cm)); assert cert_ok(B, net, C, cm)
    assert not cert_ok(A, net, C, cm) and not cert_ok(B, net, A, cm) and not cert_ok(B, b'x' * 8, C, cm)
    assert not cert_ok(B, net, C, bytes([ROLE_ADMIN]) + cm[1:])                         # the role is signed
    js_id = join_sig(sk_c, 1, t, C + x_pub(sha256(b'test x25519 C')) + bytes([4]) + b'Ivan')
    P('JOIN_ID_SIG', hx(js_id)); assert join_sig_ok(C, 1, t, C + x_pub(sha256(b'test x25519 C')) + bytes([4]) + b'Ivan', js_id)
    assert not join_sig_ok(C, 2, t, C + x_pub(sha256(b'test x25519 C')) + bytes([4]) + b'Ivan', js_id)   # the label is signed
    cb = C + cm + B + ca                                   # CERT body: subject ed | cert | issuing admin ed | its cert
    f5 = build(ep, e, sc_, 11, inner_hdr(T_CERT), cb, 3, 0)
    P('FRAME5', hx(f5)); p = parse(ep, f5); assert p and p['body'] == cb and p['sig'] is None
    # 5. TRACE request with the trailer, relayed twice (each relay adds itself)
    f3 = build(ep, e, sa_, 9, inner_hdr(T_TRACE, struct.unpack('<H', sb_[:2])[0], 0xFFFF, 3, 0), bytes([0]) + le32(9), 3, F_SIG | F_TRL, sk_a)
    P('FRAME3', hx(f3))
    f3 = relay(ep, f3); f3 = trl_append(ep.k_hp, f3, 0x11223344, -12, 0x5A)
    f3 = relay(ep, f3); f3 = trl_append(ep.k_hp, f3, 0x55667788, 20, 0xC3)
    P('FRAME3R', hx(f3))
    p = parse(ep, f3); assert p and p['trail'] == [(0x11223344, -12), (0x55667788, 20)] and p['hops'] == 1 and sig_ok(A, net, e, p)
    bad = bytearray(f3); bad[-3] ^= 1; assert parse(ep, bytes(bad)) is None           # an outsider changed a trailer entry
    # 6. the start-up probe: random 0xA1B2C3D4 instead of a counter, nonce kind 0x03; body = target sid | what 2 | challenge 8
    f4 = build(ep, e, sa_, 0xA1B2C3D4, inner_hdr(T_CTRQ), sa_ + bytes([2]) + bytes(range(8)), 3, F_SIG | F_PROBE, sk_a)
    P('FRAME4', hx(f4)); p = parse(ep, f4); assert p and p['flags'] == F_SIG | F_PROBE and sig_ok(A, net, e, p)
    # 7. excluding C: REKEY (the founder A's signature inside; passed on by B here) and a WRAP of the new secret for B
    e_new = inject(E, sha256(b'test rekey fresh'))
    rk = rekey_body(sk_a, net, 1, e, e_new, [sc_])
    P('REKEY_COMMIT', hx(rk[6:38])); P('REKEY_SIG', hx(rk[-SIG:]))
    f6 = build(ep, e, sb_, 12, inner_hdr(T_REKEY), rk, 3, 0)
    P('FRAME6', hx(f6)); p = parse(ep, f6); assert p and p['sig'] is None
    gen1, e1, commit, outs = rekey_parse(A, net, p['body']); assert (gen1, e1, outs) == (1, e, [sc_])
    assert rekey_parse(B, net, p['body']) is None                                          # only the founder's
    bk = bytearray(rk); bk[0] ^= 1; assert rekey_parse(A, net, bytes(bk)) is None
    w = wrap_seal(net, 1, e, sb_, x_pub(xb), x_pub(pb), e, sha256(b'test wrap eph'), e_new)
    assert len(w) == WRAP_N
    P('WRAP_B', hx(w))
    assert wrap_open(net, xb, {e: pb}, sb_, w, commit) == (1, e, e_new)
    assert wrap_open(net, xb, {e: pa}, sb_, w, commit) is None                            # the prekey is needed (erased: closed)
    assert wrap_open(net, xb, {e + 1: pb}, sb_, w, commit) is None
    assert wrap_open(net, xa, {e: pb}, sb_, w, commit) is None and wrap_open(net, xb, {e: pb}, sa_, w, commit) is None
    assert wrap_open(net, xb, {e: pb}, sb_, w, rekey_commit(net, 2, e, e_new)) is None    # another commit
    bw = bytearray(w); bw[0] ^= 1; assert wrap_open(net, xb, {e: pb}, sb_, bytes(bw), commit) is None   # gen is bound
    f7 = build(ep, e, sa_, 13, inner_hdr(T_WRAP), w, 3, 0)
    P('FRAME7', hx(f7)); assert parse(ep, f7)['body'] == w
    # an INVITE (signed): seconds left 600
    f8 = build(ep, e, sb_, 14, inner_hdr(T_INVITE), le16(600), 3, F_SIG, sk_b)
    P('FRAME8', hx(f8)); assert sig_ok(B, net, e, parse(ep, f8))
    # negative checks
    bad = bytearray(f1); bad[20] ^= 1; assert parse(ep, bytes(bad)) is None
    assert parse(Epoch(ratchet(E, net), net), f1) is None
    assert not ed_pub_ok(bytes(32)) and not ed_pub_ok(SMALL_ORDER[2]) and ed_pub_ok(A)
    # the type policy: an unsigned TEXT, or a DM without F_DM, does not parse (built here by hand)
    for ty, fl in ((T_TEXT, 0), (T_DM, 0), (T_TEXT, F_DM), (T_POS, F_TRL | F_SIG), (T_CTRQ, 0), (T_TEXT, F_PROBE | F_SIG), (T_CTRQ, F_PROBE),
                   (T_REKEY, F_DM), (T_INVITE, 0), (T_WRAP, F_DM), (0x02, F_SIG), (0x00, F_SIG)):
        hdr = sa_ + le32(77) + bytes([(3 << 6) | fl]); inn = inner_hdr(ty)
        ct = AESCCM(ep.k_aead, tag_length=TAG).encrypt(nonce(frame_kind(fl), 77, sa_), inn + bytes(70), aad_of(net, hdr))
        fx = bytearray(hdr + ct); mask_hdr(ep.k_hp, fx)
        if fl & F_TRL: fx += bytes([aes_ecb(ep.k_hp, _blk(bytes(fx[HDR:HDR + 16]), 0xC0))[0]])
        assert parse(ep, bytes(fx)) is None, (ty, fl)
    # inner reserved bits set: refused
    hdr = sa_ + le32(78) + bytes([(3 << 6) | F_SIG]); inn = bytearray(inner_hdr(T_TEXT)); inn[5] |= 1
    ct = AESCCM(ep.k_aead, tag_length=TAG).encrypt(nonce(0x01, 78, sa_), bytes(inn) + bytes(70), aad_of(net, hdr))
    fx = bytearray(hdr + ct); mask_hdr(ep.k_hp, fx); assert parse(ep, bytes(fx)) is None
    P('FRAME_BAD_INNER', hx(bytes(fx)))
    return out

if __name__ == '__main__':
    v = vectors()
    if '--header' in sys.argv:
        print('// generated by tools/sichv2_ref/sichv2.py --header (do not edit)\n#pragma once')
        for k, val in v:
            print('static const char* %s = "%s";' % (k, val))
    else:
        for k, val in v: print('%-16s %s' % (k, val))
