"""The Double Ratchet with header encryption, written straight from the Signal specification's
pseudocode (sections 3.2-3.5, 4.2-4.3) with pyca/cryptography. A second implementation to test
src/orlyk/sn_ratchet.cpp against. Same choices as docs/orlyk-protocol.md:
  KDF_RK_HE: HKDF-SHA256(salt=RK, ikm=DH, info "ORLYK1 ratchet", 96) -> RK, CK, NHK
  KDF_CK:    HMAC-SHA256(CK, 0x01) -> MK, HMAC-SHA256(CK, 0x02) -> CK
  ENCRYPT:   AES-256-GCM; key, nonce = HKDF-SHA256(no salt, MK, "ORLYK1 message", 44); AD = AD || enc_header
  HENCRYPT:  AES-256-GCM, random 12-byte nonce in front; header = dh(32) | pn u32 | n u32
"""
import os, copy
from cryptography.hazmat.primitives.asymmetric.x25519 import X25519PrivateKey, X25519PublicKey
from cryptography.hazmat.primitives import hashes, hmac, serialization
from cryptography.hazmat.primitives.kdf.hkdf import HKDF
from cryptography.hazmat.primitives.ciphers.aead import AESGCM
from cryptography.exceptions import InvalidTag

MAX_SKIP = 64
PT, HDR, BODY = 172, 68, 256

class Fail(Exception): pass

def GENERATE_DH():
    k = X25519PrivateKey.generate()
    return k, k.public_key().public_bytes(serialization.Encoding.Raw, serialization.PublicFormat.Raw)
def DH(pair, pub): return pair[0].exchange(X25519PublicKey.from_public_bytes(pub))
def KDF_RK_HE(rk, dh):
    o = HKDF(hashes.SHA256(), 96, rk, b'ORLYK1 ratchet').derive(dh); return o[:32], o[32:64], o[64:]
def _hm(k, d): h = hmac.HMAC(k, hashes.SHA256()); h.update(d); return h.finalize()
def KDF_CK(ck): return _hm(ck, b'\x02'), _hm(ck, b'\x01')          # (next CK, MK)
def ENCRYPT(mk, pt, ad):
    kn = HKDF(hashes.SHA256(), 44, None, b'ORLYK1 message').derive(mk); return AESGCM(kn[:32]).encrypt(kn[32:], pt, ad)
def DECRYPT(mk, ct, ad):
    kn = HKDF(hashes.SHA256(), 44, None, b'ORLYK1 message').derive(mk)
    try: return AESGCM(kn[:32]).decrypt(kn[32:], ct, ad)
    except InvalidTag: raise Fail()
def HEADER(dh_pair, pn, n): return dh_pair[1] + pn.to_bytes(4, 'big') + n.to_bytes(4, 'big')
def HENCRYPT(hk, header): nonce = os.urandom(12); return nonce + AESGCM(hk).encrypt(nonce, header, None)
def HDECRYPT(hk, enc):
    if hk is None: return None
    try: h = AESGCM(hk).decrypt(enc[:12], enc[12:], None)
    except InvalidTag: return None
    return h[:32], int.from_bytes(h[32:36], 'big'), int.from_bytes(h[36:40], 'big')

class State: pass

def init_alice(sk, bob_pub, shared_hka, shared_nhkb, ad):        # RatchetInitAliceHE
    s = State(); s.DHRs = GENERATE_DH(); s.DHRr = bob_pub
    s.RK, s.CKs, s.NHKs = KDF_RK_HE(sk, DH(s.DHRs, s.DHRr))
    s.CKr = None; s.Ns = s.Nr = s.PN = 0; s.MKSKIPPED = {}
    s.HKs = shared_hka; s.HKr = None; s.NHKr = shared_nhkb; s.AD = ad
    return s
def init_bob(sk, bob_priv, shared_hka, shared_nhkb, ad):         # RatchetInitBobHE
    s = State(); k = X25519PrivateKey.from_private_bytes(bob_priv)
    s.DHRs = (k, k.public_key().public_bytes(serialization.Encoding.Raw, serialization.PublicFormat.Raw)); s.DHRr = None
    s.RK = sk; s.CKs = s.CKr = None; s.Ns = s.Nr = s.PN = 0; s.MKSKIPPED = {}
    s.HKs = None; s.NHKs = shared_nhkb; s.HKr = None; s.NHKr = shared_hka; s.AD = ad
    return s

def encrypt(s, plaintext):                                      # RatchetEncryptHE
    if s.CKs is None: raise Fail()
    s.CKs, mk = KDF_CK(s.CKs)
    header = HEADER(s.DHRs, s.PN, s.Ns)
    enc_header = HENCRYPT(s.HKs, header)
    s.Ns += 1
    return enc_header + ENCRYPT(mk, plaintext, s.AD + enc_header)

def decrypt(s, body):                                           # RatchetDecryptHE (on a copy: a failure changes nothing)
    t = State(); t.__dict__ = {k: (dict(v) if isinstance(v, dict) else v) for k, v in s.__dict__.items()}
    enc_header, ct = body[:HDR], body[HDR:]
    pt = try_skipped(t, enc_header, ct)
    if pt is None:
        header, dh_ratchet = decrypt_header(t, enc_header)
        if dh_ratchet:
            skip(t, header[1]); dh_ratchet_he(t, header)
        skip(t, header[2])
        t.CKr, mk = KDF_CK(t.CKr); t.Nr += 1
        pt = DECRYPT(mk, ct, t.AD + enc_header)
    s.__dict__ = t.__dict__
    return pt

def try_skipped(s, enc_header, ct):
    for (hk, n), mk in list(s.MKSKIPPED.items()):
        h = HDECRYPT(hk, enc_header)
        if h is not None and h[2] == n:
            del s.MKSKIPPED[(hk, n)]
            return DECRYPT(mk, ct, s.AD + enc_header)
    return None
def decrypt_header(s, enc_header):
    h = HDECRYPT(s.HKr, enc_header)
    if h is not None: return h, False
    h = HDECRYPT(s.NHKr, enc_header)
    if h is not None: return h, True
    raise Fail()
def skip(s, until):
    if s.Nr + MAX_SKIP < until: raise Fail()
    if s.CKr is not None:
        while s.Nr < until:
            s.CKr, mk = KDF_CK(s.CKr); s.MKSKIPPED[(s.HKr, s.Nr)] = mk; s.Nr += 1
def dh_ratchet_he(s, header):
    s.PN = s.Ns; s.Ns = 0; s.Nr = 0
    s.HKs = s.NHKs; s.HKr = s.NHKr; s.DHRr = header[0]
    s.RK, s.CKr, s.NHKr = KDF_RK_HE(s.RK, DH(s.DHRs, s.DHRr))
    s.DHRs = GENERATE_DH()
    s.RK, s.CKs, s.NHKs = KDF_RK_HE(s.RK, DH(s.DHRs, s.DHRr))
