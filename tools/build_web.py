#!/usr/bin/env python3
"""
build_web.py - pack the SICH web panel (S3) into a signed, encrypted package.

  python tools/build_web.py --keys <folder with web_sign_key.pem>
        -> release/sich-web.pkg  +  include/web_recovery.h

Input : tools/web/           the panel (index.html, app.js, app.css, fonts, ...)
        tools/web/VERSION    e.g. "1.00"  (stored as 100; the device refuses older packages)
        tools/web_recovery/recovery.html   the small page built into the firmware
Keys  : <keys>/web_sign_key.pem   private ECDSA P-256 key: never in a repo, never in a project folder
        the transport key: WEB_TRANSPORT_KEY in include/web_keys.h (inside the firmware, not a secret)

Package layout: see src/webpkg.h. Needs:  pip install cryptography
"""
import argparse, gzip, hashlib, os, struct, sys, time, re
from cryptography.hazmat.primitives import serialization, hashes
from cryptography.hazmat.primitives.asymmetric import ec, utils
from cryptography.hazmat.primitives.ciphers.aead import AESGCM

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
WEB = os.path.join(ROOT, 'tools', 'web')
CRYPTO = os.path.join(ROOT, 'tools', 'web_common', 'sichcrypto.js')

MIME = {'.html': 'text/html; charset=utf-8', '.js': 'application/javascript; charset=utf-8', '.mjs': 'text/javascript; charset=utf-8', '.css': 'text/css; charset=utf-8',
        '.svg': 'image/svg+xml', '.json': 'application/json', '.woff2': 'font/woff2', '.png': 'image/png',
        '.ico': 'image/x-icon', '.txt': 'text/plain; charset=utf-8', '.webmanifest': 'application/manifest+json'}
NO_GZIP = {'.woff2', '.png'}
# no longer used by the panel (the map moved from Leaflet to MapLibre): left out of the package, safe to delete
SKIP = {'vendor/leaflet.js', 'vendor/leaflet.css'}


def gz(data):
    return gzip.compress(data, compresslevel=9, mtime=0)


def collect():
    files = []
    for base, _, names in os.walk(WEB):
        for n in sorted(names):
            if n == 'VERSION' or n.startswith('.'):
                continue
            full = os.path.join(base, n)
            rel = os.path.relpath(full, WEB).replace(os.sep, '/')
            if rel in SKIP:
                continue
            ext = os.path.splitext(n)[1].lower()
            if ext not in MIME:
                sys.exit('unknown file type: ' + rel)
            data = open(full, 'rb').read()
            z = ext not in NO_GZIP
            files.append((rel, MIME[ext], z, gz(data) if z else data, len(data)))
    # shared login crypto (also inlined into the recovery page)
    data = open(CRYPTO, 'rb').read()
    files.append(('crypto.js', MIME['.js'], True, gz(data), len(data)))
    files.sort(key=lambda f: (f[0] != 'index.html', f[0]))
    return files


def payload(files, ver, built):
    head = bytearray(b'SICHWEB1' + struct.pack('<IIHH', ver, built, len(files), 0))
    data = bytearray()
    for path, mime, z, blob, _ in files:
        p, m = path.encode(), mime.encode()
        assert 0 < len(p) < 64 and 0 < len(m) < 40, path
        head += bytes([len(p)]) + p + bytes([len(m)]) + m + bytes([1 if z else 0]) + struct.pack('<II', len(data), len(blob))
        data += blob
    return bytes(head + data)


def transport_key():
    h = open(os.path.join(ROOT, 'include', 'web_keys.h'), encoding='utf-8').read()
    m = re.search(r'WEB_TRANSPORT_KEY\[32\]\s*=\s*\{([^}]*)\}', h)
    if not m:
        sys.exit('WEB_TRANSPORT_KEY not found in include/web_keys.h')
    k = bytes(int(x, 0) for x in m.group(1).replace('\n', ' ').split(',') if x.strip())
    if len(k) != 32:
        sys.exit('WEB_TRANSPORT_KEY: 32 bytes expected')
    return k


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--keys', required=True, help='folder with web_sign_key.pem (never in a repo)')
    args = ap.parse_args()
    ver_s = open(os.path.join(WEB, 'VERSION')).read().strip()
    a, b = ver_s.split('.')
    ver = int(a) * 100 + int(b)
    built = int(time.time())
    files = collect()
    pay = payload(files, ver, built)
    key = serialization.load_pem_private_key(open(os.path.join(args.keys, 'web_sign_key.pem'), 'rb').read(), None)
    der = key.sign(pay, ec.ECDSA(hashes.SHA256()))
    r, s = utils.decode_dss_signature(der)
    sig = r.to_bytes(32, 'big') + s.to_bytes(32, 'big')
    plain = b'SIG1' + sig + pay
    tk = transport_key()
    nonce = os.urandom(12)
    ct = AESGCM(tk).encrypt(nonce, plain, b'SICHPKG1')          # ct | tag
    pkg = b'SICHPKG1' + nonce + ct
    out = os.path.join(ROOT, 'release', 'sich-web.pkg')
    os.makedirs(os.path.dirname(out), exist_ok=True)
    open(out, 'wb').write(pkg)
    raw = sum(f[4] for f in files)
    print('panel v%s: %d files, %d KB raw -> %d KB package' % (ver_s, len(files), raw // 1024, len(pkg) // 1024))
    for f in files:
        print('  %-28s %7d -> %7d %s' % (f[0], f[4], len(f[3]), 'gz' if f[2] else ''))
    print('->', out)

    # the recovery page built into the firmware
    rec = open(os.path.join(ROOT, 'tools', 'web_recovery', 'recovery.html'), 'rb').read()
    assert b'/*SICHCRYPTO*/' in rec
    rec = rec.replace(b'/*SICHCRYPTO*/', open(CRYPTO, 'rb').read())
    z = gz(rec)
    rows = [', '.join('0x%02x' % x for x in z[i:i + 20]) for i in range(0, len(z), 20)]
    h = ('// made by tools/build_web.py from tools/web_recovery/recovery.html - do not edit\n'
         '#pragma once\n#include <stdint.h>\n'
         'static const uint32_t WEB_RECOVERY_LEN = %d;\n'
         'static const uint8_t WEB_RECOVERY_GZ[] = {\n  %s\n};\n') % (len(z), ',\n  '.join(rows))
    open(os.path.join(ROOT, 'include', 'web_recovery.h'), 'w').write(h)
    print('recovery page: %d -> %d bytes (gzip) -> include/web_recovery.h' % (len(rec), len(z)))


if __name__ == '__main__':
    main()
