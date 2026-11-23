#!/usr/bin/env python3
"""The phone link's chunks (docs/phone-link.md section 4): the device code (src/phonelink_core.h, built as
pl_tool) against this independent Python version of the rules, the one the app's Dart code follows."""
import os, random, subprocess, sys
HERE = os.path.dirname(os.path.abspath(__file__))
FAILS = 0
def check(c, m):
    global FAILS
    print(('ok   ' if c else 'FAIL ') + m); FAILS += 0 if c else 1
MAX_MSG, LAST = 24 * 1024, 0x8000

def split(t, i, data, mtu):                      # the reference: section 4, written from the text
    if mtu < 23 or len(data) > MAX_MSG: return None
    room = min(mtu - 7, 512)
    n = max(1, -(-len(data) // room))
    if n > 0x8000: return None
    return [bytes([t, i]) + (k | (LAST if k == n - 1 else 0)).to_bytes(2, 'big') + data[k * room:(k + 1) * room] for k in range(n)]
class Assembler:
    def __init__(s): s.p = {}
    def feed(s, c):
        if len(c) < 4: return None
        t, i, x = c[0], c[1], int.from_bytes(c[2:4], 'big'); idx, last = x & 0x7FFF, bool(x & LAST)
        if idx == 0: s.p[t] = [i, 0, b'']
        st = s.p.get(t)
        if not st or st[0] != i or st[1] != idx: s.p.pop(t, None); return None
        st[2] += c[4:]; st[1] += 1
        if len(st[2]) > MAX_MSG: s.p.pop(t, None); return None
        if last: s.p.pop(t, None); return (t, i, st[2])
        return None

tool = subprocess.Popen([os.path.join(HERE, 'pl_tool')], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, bufsize=1)
def T(line): tool.stdin.write(line + '\n'); tool.stdin.flush(); return tool.stdout.readline().strip()
def tsplit(t, i, data, mtu):
    tool.stdin.write('split %d %d %d %s\n' % (t, i, mtu, data.hex() or '-')); tool.stdin.flush()
    out = []
    while True:
        l = tool.stdout.readline().strip()
        if l == 'ERR': return None
        if l == 'END': return out
        out.append(bytes.fromhex(l) if l != '-' else b'')
def tfeed(c):
    r = T('feed ' + (c.hex() or '-'))
    if r == '-': return None
    _, t, i, h = r.split(' '); return (int(t), int(i), bytes.fromhex(h) if h != '-' else b'')

rnd = random.Random(7)
# 1. the same chunks as the reference, for many sizes and MTUs
same = True
for k in range(400):
    mtu = rnd.choice([23, 24, 100, 185, 247, 256, 512, 517]); n = rnd.choice([0, 1, 2, 17, mtu - 6, mtu - 5, 2188, 320 + 30, rnd.randrange(0, 9000)])
    d = rnd.randbytes(n); t, i = rnd.choice([1, 2, 0x10, 0x11, 0x20, 0x30, 0x31]), rnd.randrange(256)
    if tsplit(t, i, d, mtu) != split(t, i, d, mtu): same = False; print('  differs:', t, i, n, mtu); break
check(same, 'device chunks = reference chunks (400 messages, MTU 23..517, 0..9000 bytes)')
check(tsplit(0x10, 1, b'x' * (MAX_MSG + 1), 256) is None and tsplit(0x10, 1, b'x' * (MAX_MSG + 1), 23) is None, 'over 24 KB: refused')
check(len(tsplit(0x10, 1, b'x' * MAX_MSG, 23)) == 1536, '24 KB fits even at the smallest MTU (1536 chunks of 16 bytes)')
check(len(tsplit(0x11, 9, b'', 256)) == 1 and tsplit(0x11, 9, b'', 256)[0] == bytes([0x11, 9, 0x80, 0]), 'an empty message is one chunk with the last bit')
# 2. the device puts back what the reference cut, also interleaved by type
ok = True
for k in range(150):
    mtu = rnd.choice([23, 185, 256, 517])
    top = 6000
    msgs = [(t, rnd.randrange(256), rnd.randbytes(rnd.randrange(0, top))) for t in rnd.sample([0x01, 0x10, 0x31], rnd.randrange(1, 4))]
    queues = [split(t, i, d, mtu) for t, i, d in msgs]
    got = []
    while any(queues):
        q = rnd.choice([q for q in queues if q])
        r = tfeed(q.pop(0))
        if r: got.append(r)
    if sorted(got) != sorted(msgs): ok = False; break
check(ok, 'device reassembles messages of different types sent at once (150 rounds)')
# 3. damage: a lost chunk, chunks out of order, a new message replacing an unfinished one
c = split(0x10, 5, bytes(range(256)) * 4, 100)
T('reset'); r = [tfeed(x) for x in c[:2] + c[3:]]
check(not any(r), 'a lost chunk: the message is dropped')
T('reset'); r = [tfeed(x) for x in [c[0], c[2], c[1]] + c[3:]]
check(not any(r), 'chunks out of order: dropped')
c2 = split(0x10, 6, b'second', 100)
T('reset'); r = [tfeed(x) for x in c[:3] + c2]
check(r[-1] == (0x10, 6, b'second'), 'a new message of the same type replaces the unfinished one')
T('reset'); r = [tfeed(x) for x in c[:2]]; T('reset'); r2 = [tfeed(x) for x in c[2:]]
check(not any(r2), 'after a reset (new connection) a half message is gone')
check(tfeed(b'\x10\x01\x80') is None, 'a chunk shorter than the header is ignored')
# 4. the ORLYK exchange sizes over a 256-byte MTU
net = split(0x30, 1, bytes([24]) + b'https://relay.sichmesh.org' [:24] + bytes(320), 256)
ans = split(0x31, 1, bytes([0, 200]) + bytes(2188), 256)
check(len(net) == 2 and len(ans) == 9, 'ORLYK: one exchange = 2 notifications out, 9 writes back (MTU 256): %d, %d' % (len(net), len(ans)))
tool.stdin.close(); tool.wait()
print('\nALL OK' if not FAILS else '\n%d FAILED' % FAILS); sys.exit(1 if FAILS else 0)
