#!/usr/bin/env python3
"""Build sich/vendors.bin - the maker names the DEVELOPER Wi-Fi / Bluetooth scanners show.

The table is not compiled into the firmware (620 KB would be a fifth of the image): it is a file
on the SD card that the firmware loads into PSRAM the first time a scanner needs it.
Source: tools/vendor_db_src.cpp (IEEE MA-L OUI list via netaddr + Bluetooth SIG company identifiers).

File layout (little-endian):
  "SICHVND1"  8 bytes
  u32 ouiN, compN, nameN, namesBytes
  u32 OUI_KEY[ouiN]    sorted 24-bit OUIs
  u16 OUI_NAME[ouiN]   -> name index
  u16 COMP_KEY[compN]  sorted Bluetooth company ids
  u16 COMP_NAME[compN] -> name index
  u32 NAME_OFF[nameN]  -> offset in NAMES
  NAMES               zero-terminated strings
  u32 crc32 of everything above (zlib / esp_rom_crc32_le(0, ...))
Usage: python3 gen_vendors_bin.py [vendor_db_src.cpp] [out.bin]
"""
import re, struct, sys, zlib, os
here = os.path.dirname(os.path.abspath(__file__))
src = sys.argv[1] if len(sys.argv) > 1 else os.path.join(here, 'vendor_db_src.cpp')
out = sys.argv[2] if len(sys.argv) > 2 else os.path.join(here, '..', 'release', 'sd', 'sich', 'vendors.bin')
t = open(src, encoding='latin-1').read()          # bytes 1:1 (the names keep their UTF-8)
def arr(name):
    m = re.search(r'\b' + name + r'\[(\d+)\]\s*=\s*\{(.*?)\};', t, re.S)
    v = [int(x, 0) for x in m.group(2).replace('\n', '').split(',') if x.strip()]
    assert len(v) == int(m.group(1)), name
    return v
oui_key, oui_name = arr('OUI_KEY'), arr('OUI_NAME')
comp_key, comp_name = arr('COMP_KEY'), arr('COMP_NAME')
name_off = arr('NAME_OFF')
m = re.search(r'NAMES\[\]\s*=\s*(.*?);\s*\}\s*//\s*namespace', t, re.S)
# each literal is unescaped on its own, like the C compiler does: "...\\0""01..." must not become \\001
names = b''.join(x.encode('latin-1').decode('unicode_escape').encode('latin-1')
                 for x in re.findall(r'"((?:[^"\\]|\\.)*)"', m.group(1)))   # (the last name ends in its own \\0)
assert oui_key == sorted(oui_key) and comp_key == sorted(comp_key)
assert max(name_off) < len(names) and names.endswith(b'\0')
body = b'SICHVND1' + struct.pack('<4I', len(oui_key), len(comp_key), len(name_off), len(names))
body += struct.pack('<%dI' % len(oui_key), *oui_key) + struct.pack('<%dH' % len(oui_name), *oui_name)
body += struct.pack('<%dH' % len(comp_key), *comp_key) + struct.pack('<%dH' % len(comp_name), *comp_name)
body += struct.pack('<%dI' % len(name_off), *name_off) + names
body += struct.pack('<I', zlib.crc32(body) & 0xFFFFFFFF)
os.makedirs(os.path.dirname(os.path.abspath(out)), exist_ok=True)
open(out, 'wb').write(body)
print('%s: %d bytes, %d OUIs, %d companies, %d names' % (out, len(body), len(oui_key), len(comp_key), len(name_off)))
