#!/usr/bin/env python3
"""Reference packets of other LoRa networks for tools/foreign_test (the scanner's decoder, src/foreign.cpp).

Made independently of src/foreign.cpp:
  Meshtastic  the official protobuf classes (pip install meshtastic) for Data / User / Position, the
              16-byte radio header and channel hash as in firmware 2.7.26 (RadioInterface.h, Channels.cpp),
              AES-CTR as in CryptoEngine.cpp (nonce = packet id u64 LE | from u32 LE | 0).
  MeshCore    the advert as Mesh::createAdvert() and AdvertDataBuilder::encodeTo() build it,
              Ed25519 (RFC 8032) from the 'cryptography' package.
  LoRaWAN     the MAC frame of LoRaWAN 1.0.x (MHDR, FHDR, join request).

python3 foreign_ref.py > ../foreign_test/expected.h
"""
import struct
from cryptography.hazmat.primitives.ciphers import Cipher, algorithms, modes
from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey
from cryptography.hazmat.primitives import serialization
from meshtastic.protobuf import mesh_pb2, portnums_pb2

DEFAULT_PSK = bytes([0xd4, 0xf1, 0xbb, 0x3a, 0x20, 0x29, 0x07, 0x59, 0xf0, 0xbc, 0xff, 0xab, 0xcf, 0x4e, 0x69, 0x01])


def xor_hash(b):
    h = 0
    for x in b:
        h ^= x
    return h


def mt_hash(name, key=DEFAULT_PSK):
    return xor_hash(name.encode()) ^ xor_hash(key)


def mt_ctr(key, frm, pid, data):
    nonce = struct.pack("<QII", pid, frm, 0)
    e = Cipher(algorithms.AES(key), modes.CTR(nonce)).encryptor()
    return e.update(data) + e.finalize()


def mt_packet(to, frm, pid, hop_limit, hop_start, ch, next_hop, relay, data, key=DEFAULT_PSK, want_ack=False):
    flags = (hop_limit & 7) | (0x08 if want_ack else 0) | ((hop_start & 7) << 5)
    hdr = struct.pack("<IIIBBBB", to, frm, pid, flags, ch, next_hop, relay)
    return hdr + (mt_ctr(key, frm, pid, data) if key else data)


def data_msg(port, payload):
    d = mesh_pb2.Data()
    d.portnum = port
    d.payload = payload
    return d.SerializeToString()


def user(uid, long_name, short_name, hw):
    u = mesh_pb2.User()
    u.id = uid
    u.long_name = long_name
    u.short_name = short_name
    u.hw_model = hw
    return u.SerializeToString()


def position(lat_i, lon_i, alt):
    p = mesh_pb2.Position()
    p.latitude_i = lat_i
    p.longitude_i = lon_i
    p.altitude = alt
    return p.SerializeToString()


def cut_utf8(b, room):
    """the longest prefix of whole UTF-8 characters that fits in room bytes (validUtf8PrefixLength)"""
    i = 0
    while i < len(b):
        c = b[i]
        n = 1 if c < 0x80 else 2 if c >> 5 == 6 else 3 if c >> 4 == 14 else 4
        if i + n > room:
            break
        i += n
    return b[:i]


def mc_key(seed_byte):
    sk = Ed25519PrivateKey.from_private_bytes(bytes([seed_byte]) * 32)
    pub = sk.public_key().public_bytes(serialization.Encoding.Raw, serialization.PublicFormat.Raw)
    return sk, pub


def mc_advert(seed_byte, ts, kind, name, lat=None, lon=None, route=1, path=b"", path_code=0, transport=None, break_sig=False):
    sk, pub = mc_key(seed_byte)
    app = bytearray([kind])
    if lat is not None:
        app[0] |= 0x10
        app += struct.pack("<ii", int(lat * 1e6), int(lon * 1e6))
    nb = cut_utf8(name.encode(), 32 - len(app))   # MAX_ADVERT_DATA_SIZE; cut on a character boundary
    if nb:
        app[0] |= 0x80
        app += nb
    msg = pub + struct.pack("<I", ts) + bytes(app)
    sig = bytearray(sk.sign(msg))
    if break_sig:
        sig[5] ^= 1
    payload = pub + struct.pack("<I", ts) + bytes(sig) + bytes(app)
    hdr = (4 << 2) | route
    out = bytes([hdr])
    if transport is not None:
        out += struct.pack("<HH", *transport)
    out += bytes([path_code]) + path + payload
    return out, pub


def c_bytes(name, b):
    return "static const uint8_t %s[] = {%s};" % (name, ", ".join("0x%02x" % x for x in b))


def c_str(s):
    return '"' + "".join("\\x%02x" % x for x in s.encode()) + '"'


def main():
    out = ["// made by tools/foreign_ref/foreign_ref.py - do not edit", "#pragma once", "#include <stdint.h>", ""]
    out.append("static const uint8_t MT_HASH_LONGFAST = 0x%02x;  // \"LongFast\" + the default key" % mt_hash("LongFast"))
    out.append("static const uint8_t MT_HASH_MEDIUMFAST = 0x%02x;" % mt_hash("MediumFast"))

    # 1. NODEINFO on LongFast, the default key, a Cyrillic name, 0 hops
    p = mt_packet(0xFFFFFFFF, 0xDEADBEEF, 0x1234ABCD, 3, 3, mt_hash("LongFast"), 0, 0xEF,
                  data_msg(portnums_pb2.NODEINFO_APP, user("!deadbeef", "Тест Вузол", "TV", mesh_pb2.HardwareModel.HELTEC_V3)))
    out.append(c_bytes("MT_NODEINFO", p))
    out.append("static const char* MT_NODEINFO_NAME = %s;" % c_str("Тест Вузол"))
    # 2. POSITION, 2 hops, Kyiv
    p = mt_packet(0xFFFFFFFF, 0x0A0B0C0D, 0x00C0FFEE, 5, 7, mt_hash("LongFast"), 0, 0x11,
                  data_msg(portnums_pb2.POSITION_APP, position(504500000, 305200000, 180)))
    out.append(c_bytes("MT_POSITION", p))
    # 3. TEXT on the default channel (the text itself is never shown)
    p = mt_packet(0xFFFFFFFF, 0x01020304, 0x00000042, 3, 3, mt_hash("LongFast"), 0, 0x04,
                  data_msg(portnums_pb2.TEXT_MESSAGE_APP, "привіт".encode()))
    out.append(c_bytes("MT_TEXT", p))
    # 4. a private channel (unknown hash): only the header
    p = mt_packet(0xFFFFFFFF, 0x55AA55AA, 0x00000777, 2, 4, 0x5A, 0, 0xAA, bytes(range(40)),
                  key=bytes(range(16)))
    out.append(c_bytes("MT_PRIVATE", p))
    # 5. NODEINFO on MediumFast (its own default hash)
    p = mt_packet(0xFFFFFFFF, 0xCAFE0001, 0x00000101, 3, 3, mt_hash("MediumFast"), 0, 0x01,
                  data_msg(portnums_pb2.NODEINFO_APP, user("!cafe0001", "Medium Node", "MN", mesh_pb2.HardwareModel.TBEAM)))
    out.append(c_bytes("MT_MEDIUM", p))
    # 6. a direct message (PKI): channel 0, to a node
    p = mt_packet(0x0A0B0C0D, 0xDEADBEEF, 0x00000999, 3, 3, 0, 0x0D, 0xEF, bytes(range(30)), key=None, want_ack=True)
    out.append(c_bytes("MT_PKI", p))

    # 7. MeshCore advert: a repeater with a position and a name, flood, 2 hops (1-byte hashes)
    pkt, pub = mc_advert(0x21, 1795000000, 2, "Вежа-1", -33.86, 151.21, route=1, path=b"\xaa\xbb", path_code=0x02)
    out.append(c_bytes("MC_ADVERT", pkt))
    out.append(c_bytes("MC_ADVERT_PUB", pub))
    out.append("static const char* MC_ADVERT_NAME = %s;" % c_str("Вежа-1"))
    # 8. the same advert with one bit of the signature wrong
    pkt, _ = mc_advert(0x21, 1795000000, 2, "Вежа-1", -33.86, 151.21, route=1, path=b"\xaa\xbb", path_code=0x02, break_sig=True)
    out.append(c_bytes("MC_ADVERT_BADSIG", pkt))
    # 9. a chat node, transport flood (4 transport bytes), no position, 2 hops of 2-byte hashes
    pkt, pub = mc_advert(0x42, 1795000100, 1, "alex", None, None, route=0, path=b"\x01\x02\x03\x04", path_code=0x42, transport=(0x1234, 0))
    out.append(c_bytes("MC_CHAT", pkt))
    out.append(c_bytes("MC_CHAT_PUB", pub))
    # 9b. a name longer than the advert allows: cut to the 32-byte app data
    pkt, _ = mc_advert(0x33, 1795000200, 3, "Кімната зустрічей біля річки", 50.1, 30.2)
    out.append(c_bytes("MC_LONGNAME", pkt))
    out.append("static const char* MC_LONGNAME_NAME = %s;" % c_str(cut_utf8("Кімната зустрічей біля річки".encode(), 32 - 9).decode()))
    # 10. a text message (encrypted): dest hash, src hash, MAC, ciphertext; direct route, no path
    out.append(c_bytes("MC_TXT", bytes([(2 << 2) | 2, 0x00, 0x5E, 0x6F, 0x01, 0x02]) + bytes(range(16))))

    # 11. LoRaWAN unconfirmed data up: DevAddr 260B1234, FCtrl ADR, FCnt 258, FPort 1
    out.append(c_bytes("LW_UP", bytes([0x40]) + struct.pack("<I", 0x260B1234) + bytes([0x80]) + struct.pack("<H", 258)
                       + bytes([0x01]) + bytes(range(8)) + bytes([0xA1, 0xB2, 0xC3, 0xD4])))
    # 12. LoRaWAN join request: JoinEUI, DevEUI 70B3D57ED0012345, DevNonce, MIC
    out.append(c_bytes("LW_JOIN", bytes([0x00]) + struct.pack("<Q", 0x0011223344556677) + struct.pack("<Q", 0x70B3D57ED0012345)
                       + struct.pack("<H", 0x0BEE) + bytes([1, 2, 3, 4])))
    # 13. not LoRaWAN 1.0 (major bits 01)
    out.append(c_bytes("LW_BADMAJOR", bytes([0x41]) + bytes(16)))
    print("\n".join(out))


if __name__ == "__main__":
    main()
