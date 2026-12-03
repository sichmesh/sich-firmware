#!/usr/bin/env python3
"""
make_release.py - a release for the web flasher + the online updates: the SICH-S3 or the Heltec V4.

  python tools/make_release.py --keys <folder with web_sign_key.pem> --pkg <sich-web.pkg> \
         --flasher <web-flasher repo folder> [--channel beta]
  python tools/make_release.py --device heltec-v4 --keys <folder> --flasher <web-flasher repo folder>

Takes what PlatformIO built (.pio/build/<device>) and writes into the web-flasher repo
(the Heltec V4: no web panel and no maker names - it has neither Wi-Fi nor the scanner - and its own
variant, feed and entry in the list; the rest as for the S3):

  public/firmware/sich-s3/<VER>/
      bootloader.bin      0x0
      partitions.bin      0x8000
      boot_app0.bin       0xe000     (boots app0: the firmware written here)
      firmware.bin        0x10000
      sich-web-flash.bin  0x820000   the web panel (spiffs + webpkg::FLASH_SLOT)
      vendors.bin         0x920000   the maker names (spiffs + webpkg::VENDOR_SLOT)
      manifest.json       for the flasher (parts, not one factory image: without "clean install"
                          the settings in NVS and the device key stay)
      sich-s3-<VER>.sfw   the signed update (online updates, or the panel's UPDATE page)
  public/firmware/sich-s3/latest.json (+ .sig)   the feed the devices read (config.h FW_FEED_URL)
  public/firmware/devices.json                    this release added on top of the sich-s3 list

VER = FW_VERSION from include/config.h. The signing key never goes into any repo.
Release notes: tools/release_notes.json  { "<VER>": { "en": [...], "uk": [...] } }  (max 4 short lines)
"""
import argparse, csv, hashlib, json, os, re, struct, sys, time
from cryptography.hazmat.primitives import serialization, hashes
from cryptography.hazmat.primitives.asymmetric import ec, utils

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
# the devices: fwupd::variant(), the header with FW_FEED_URL, the flasher's name, and the entry made in
# devices.json the first time (its picture goes into the flasher repo's public/devices/)
DEVICES = {
    'sich-s3': {'variant': 's3', 'cfg': 'config.h', 'name': 'SICH S3', 'panel': True, 'entry': None},
    'heltec-v4': {'variant': 'heltec-v4', 'cfg': 'board_heltec_v4.h', 'name': 'Heltec V4', 'panel': False,
                  'entry': {'id': 'heltec-v4', 'name': 'Heltec V4', 'vendor': 'Heltec', 'chip': 'esp32-s3', 'reference': False,
                            'image': '/devices/heltec-v4.webp',
                            'specs': {'en': 'LoRa 868 · OLED · the SICH Mesh app over Bluetooth',
                                      'ua': 'LoRa 868 · OLED · застосунок SICH Mesh по Bluetooth'},
                            'releases': []}},
}
DEVICE = 'sich-s3'
VARIANT = 's3'                                   # (set from --device in main)
PANEL_SLOT, PANEL_MAX = 0x10000, 0x100000        # src/webpkg.h FLASH_SLOT / FLASH_MAX
VENDOR_SLOT, VENDOR_MAX = 0x110000, 0x0F0000     # src/webpkg.h VENDOR_SLOT / VENDOR_MAX
SITE = 'https://flasher.sichmesh.org'


def fw_version():
    m = re.search(r'#define\s+FW_VERSION\s+"([^"]+)"', open(os.path.join(ROOT, 'include', 'config.h'), encoding='utf-8').read())
    if not m:
        sys.exit('FW_VERSION not found in include/config.h')
    return m.group(1)


def feed_url():
    m = re.search(r'#define\s+FW_FEED_URL\s+"([^"]+)"', open(os.path.join(ROOT, 'include', DEVICES[DEVICE]['cfg']), encoding='utf-8').read())
    return m.group(1) if m else ''


def partitions():
    out = {}
    for row in csv.reader(l for l in open(os.path.join(ROOT, 'partitions_sich_s3.csv')) if l.strip() and not l.lstrip().startswith('#')):
        r = [x.strip() for x in row]
        if len(r) >= 5:
            out[r[0]] = (int(r[3], 0), int(r[4], 0))
    return out


def signer(keys):
    key = serialization.load_pem_private_key(open(os.path.join(keys, 'web_sign_key.pem'), 'rb').read(), None)
    def sign(data):
        r, s = utils.decode_dss_signature(key.sign(data, ec.ECDSA(hashes.SHA256())))
        return r.to_bytes(32, 'big') + s.to_bytes(32, 'big')
    return sign


def make_sfw(img, version, built, sign):
    if img[0] != 0xE9:
        sys.exit('firmware.bin is not an ESP app image')
    if struct.unpack_from('<I', img, 32)[0] != 0xABCD5432:     # esp_app_desc_t after the first segment header
        sys.exit('app description not found in firmware.bin')
    if len(version) > 24:
        sys.exit('version longer than 24 characters')
    h = bytearray(128)
    h[0:8] = b'SICHFW01'
    h[8:8 + len(VARIANT)] = VARIANT.encode()
    h[24:24 + len(version)] = version.encode()
    struct.pack_into('<II', h, 48, built, len(img))
    h[56:88] = hashlib.sha256(img).digest()
    h[88:120] = img[32 + 144: 32 + 176]                         # app_elf_sha256
    return bytes(h) + sign(bytes(h)) + img


def main():
    global DEVICE, VARIANT
    ap = argparse.ArgumentParser()
    ap.add_argument('--device', default='sich-s3', choices=sorted(DEVICES))
    ap.add_argument('--keys', required=True, help='folder with web_sign_key.pem (never in a repo)')
    ap.add_argument('--pkg', help='the web panel sich-web.pkg (build_web.py): the SICH-S3 only')
    ap.add_argument('--flasher', required=True, help='the web-flasher repo folder')
    ap.add_argument('--build', help='default: .pio/build/<device>')
    ap.add_argument('--channel', default='beta', choices=['beta', 'stable'])
    a = ap.parse_args()
    DEVICE = a.device; d = DEVICES[DEVICE]; VARIANT = d['variant']
    if d['panel'] and not a.pkg:
        sys.exit('--pkg is needed for %s' % DEVICE)
    a.build = a.build or os.path.join(ROOT, '.pio', 'build', DEVICE)

    ver = fw_version()
    sign = signer(a.keys)
    parts = partitions()
    spiffs, spiffs_len = parts['spiffs']
    app0, app0_len = parts['app0']
    otadata = parts['otadata'][0]
    notes = json.load(open(os.path.join(ROOT, 'tools', 'release_notes.json'), encoding='utf-8')).get(ver)
    if not notes:
        sys.exit('no notes for %s in tools/release_notes.json' % ver)
    for lang in ('en', 'uk'):
        if not 1 <= len(notes.get(lang, [])) <= 4:
            sys.exit('notes: 1..4 lines per language')

    b = a.build
    boot = open(os.path.join(b, 'bootloader.bin'), 'rb').read()
    ptab = open(os.path.join(b, 'partitions.bin'), 'rb').read()
    img = open(os.path.join(b, 'firmware.bin'), 'rb').read()
    fac = open(os.path.join(b, 'firmware.factory.bin'), 'rb').read()
    bootapp = fac[otadata:otadata + 0x2000]                     # boot_app0.bin as PlatformIO merged it
    if len(img) > app0_len:
        sys.exit('firmware does not fit app0')
    if fac[0x10000:0x10000 + len(img)] != img or fac[0:len(boot)] != boot or fac[0x8000:0x8000 + len(ptab)] != ptab:
        sys.exit('firmware.factory.bin is not made of these parts (stale build?)')

    if d['panel']:
        pkg = open(a.pkg, 'rb').read()
        if pkg[:8] != b'SICHPKG1':
            sys.exit('not a sich-web.pkg')
        panel = b'SICHFPK1' + struct.pack('<II', len(pkg), len(pkg) ^ 0xFFFFFFFF) + pkg
        panel += b'\xff' * ((-len(panel)) % 4096)
        if len(panel) > PANEL_MAX:
            sys.exit('panel too big for its flash slot')
        vend = open(os.path.join(ROOT, 'release', 'sd', 'sich', 'vendors.bin'), 'rb').read()
        if len(vend) > VENDOR_MAX:
            sys.exit('vendors.bin too big for its flash slot')

    built = int(time.time())
    sfw_name = '%s-%s.sfw' % (DEVICE, ver)
    sfw = make_sfw(img, ver, built, sign)

    base = os.path.join(a.flasher, 'public', 'firmware', DEVICE)
    out = os.path.join(base, ver)
    os.makedirs(out, exist_ok=True)
    files = [('bootloader.bin', boot, 0x0), ('partitions.bin', ptab, 0x8000), ('boot_app0.bin', bootapp, otadata),
             ('firmware.bin', img, app0)]
    if d['panel']:
        files += [('sich-web-flash.bin', panel, spiffs + PANEL_SLOT), ('vendors.bin', vend, spiffs + VENDOR_SLOT)]
    for name, data, _ in files:
        open(os.path.join(out, name), 'wb').write(data)
    open(os.path.join(out, sfw_name), 'wb').write(sfw)
    man = {'name': d['name'], 'version': ver, 'new_install_prompt_erase': True,
           'builds': [{'chipFamily': 'ESP32-S3', 'parts': [{'path': n, 'offset': o} for n, _, o in files]}]}
    open(os.path.join(out, 'manifest.json'), 'w', newline='\n').write(json.dumps(man, indent=2) + '\n')

    # the feed: exact bytes signed, the device checks latest.json.sig before reading a word of it
    url = '%s/firmware/%s/%s/%s' % (SITE, DEVICE, ver, sfw_name)
    feed = {'variant': VARIANT, 'version': ver, 'url': url, 'size': len(sfw),
            'notes': {'en': notes['en'], 'uk': notes['uk']}}
    fb = (json.dumps(feed, ensure_ascii=False, indent=2) + '\n').encode('utf-8')
    if feed_url() != '%s/firmware/%s/latest.json' % (SITE, DEVICE):
        sys.exit('config.h FW_FEED_URL does not point at this feed: ' + feed_url())
    open(os.path.join(base, 'latest.json'), 'wb').write(fb)
    open(os.path.join(base, 'latest.json.sig'), 'w', newline='\n').write(sign(fb).hex())

    # the flasher's list: newest first, this version replaces an older entry of the same version
    dpath = os.path.join(a.flasher, 'public', 'firmware', 'devices.json')
    devs = json.load(open(dpath, encoding='utf-8'))
    dev = next((x for x in devs if x['id'] == DEVICE), None)
    if dev is None:                                              # the first release of this device: its entry
        dev = json.loads(json.dumps(d['entry'])); devs.append(dev)
    rel = {'version': ver, 'channel': a.channel, 'manifest': '/firmware/%s/%s/manifest.json' % (DEVICE, ver),
           'notes': {'en': notes['en'], 'ua': notes['uk']}}
    dev['releases'] = [rel] + [r for r in dev['releases'] if r['version'] != ver]
    open(dpath, 'w', encoding='utf-8', newline='\n').write(json.dumps(devs, ensure_ascii=False, indent=2) + '\n')

    print('%s %s (%s)' % (d['name'], ver, a.channel))
    for name, data, off in files:
        print('  0x%06X  %-20s %9d B' % (off, name, len(data)))
    print('  %-30s %9d B' % (sfw_name, len(sfw)))
    print('  latest.json -> %s' % url)
    print('done: %s' % out)


if __name__ == '__main__':
    main()
