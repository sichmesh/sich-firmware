# every frame the firmware sent in m10_test, decoded by pyubx2 (an independent UBX implementation)
import sys
from collections import Counter
from pyubx2 import UBXReader, SET, POLL
data = open('frames.bin', 'rb').read()
i = 0; seen = Counter(); shown = set(); bad = 0
while i + 8 <= len(data):
    if data[i:i+2] != b'\xb5\x62': bad += 1; print('sync lost at', i); break
    n = data[i+4] | data[i+5] << 8; raw = data[i:i+8+n]; i += 8 + n
    cls, mid = raw[2], raw[3]
    mode = POLL if (cls, mid) == (0x06, 0x8b) or ((cls, mid) == (0x13, 0x80) and n == 0) else SET
    try:
        msg = UBXReader.parse(raw, msgmode=mode, validate=1)   # 1 = check the checksum
    except Exception as e:
        bad += 1; print('ERROR', raw[:8].hex(), e); continue
    seen[msg.identity] += 1
    if (msg.identity, n) not in shown and not (msg.identity == 'MGA-DBD' and n):
        shown.add((msg.identity, n)); print(msg)
print(dict(seen)); print('errors', bad)
sys.exit(1 if bad else 0)
