#!/usr/bin/env python3
"""ORLYK end to end: device engines (src/orlyk/sn_engine, built as sn_engine_tool) talking through a
REAL sich-relay (node), with a simulated clock, lost exchanges, reboots and a stranger listening.

  RELAY=../../../sich-relay python3 engine_test.py
"""
import os, random, socket, subprocess, sys, time, urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
RELAY = os.environ.get('RELAY', os.path.join(HERE, '..', '..', '..', 'sich-relay'))
FAILS = 0
def check(c, m):
    global FAILS
    print(('ok   ' if c else 'FAIL ') + m); FAILS += 0 if c else 1

def free_port():
    s = socket.socket(); s.bind(('127.0.0.1', 0)); p = s.getsockname()[1]; s.close(); return p
PORT = free_port()
relay = subprocess.Popen(['node', os.path.join(RELAY, 'index.js')], env={**os.environ, 'PORT': str(PORT), 'SICH_TRUST_PROXY': '0', 'SICH_RATE': '100000', 'SICH_BURST': '100000'},
                         stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
relay.stdout.readline()                                    # the start line

tool = subprocess.Popen([os.path.join(HERE, 'sn_engine_tool')], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, bufsize=1,
                        env={**os.environ, 'ASAN_OPTIONS': 'detect_leaks=0'})
def T(*a):
    if a[0] in ('invite', 'join', 'send'): _T('time', a[1], NOW[0], UNIX + NOW[0] // 1000)   # the device sets its clock before each call
    return _T(*a)
def _T(*a):
    tool.stdin.write(' '.join(str(x) for x in a) + '\n'); tool.stdin.flush()
    return tool.stdout.readline().rstrip('\n')

NOW = [1_000_000]; UNIX = 1_790_000_000
SIZES = set()
def exchange(i, lose_req=False, lose_resp=False):
    T('time', i, NOW[0], UNIX + NOW[0] // 1000)
    r = T('req', i).split(' ', 1)[1]
    body = bytes.fromhex(r); SIZES.add(('req', len(body)))
    if lose_req: return
    q = urllib.request.Request('http://127.0.0.1:%d/v1/x' % PORT, data=body, method='POST', headers={'Content-Type': 'application/octet-stream'})
    out = urllib.request.urlopen(q, timeout=5).read(); SIZES.add(('resp', len(out)))
    if lose_resp: return
    assert T('resp', i, out.hex()) == 'OK'
def tick(engines, loss=0.0, rnd=random.Random(1)):
    NOW[0] += 5000
    for i in engines: exchange(i, rnd.random() < loss / 2, rnd.random() < loss / 2)
def until(engines, cond, max_ticks=60, loss=0.0):
    for t in range(max_ticks):
        if cond(): return t
        tick(engines, loss)
    return None
def contacts(i): r = T('contacts', i); return [] if r == '-' else [c.split(':') for c in r.strip(';').split(';')]
def msgs(i, cid): r = T('msgs', i, cid); return [] if r == '-' else [(m[0], int(m[1]), bytes.fromhex(m[3:]).decode() if m[3:] != '-' else '') for m in r.strip(';').split(';')]
H = lambda s: s.encode().hex()

for i in range(4): T('new', i)

# ---- 1. making a contact
code = T('invite', 0)
check(len(code) == 14 and code[4] == '-' and code[9] == '-', 'A shows an invite code: ' + code)
check(T('join', 1, code.lower().replace('-', ' ')) == 'OK', 'B types it (lower case, spaces)')
t = until([0, 1], lambda: T('pair', 0).split()[0] == '4' and T('pair', 1).split()[0] == '4')
check(t is not None, 'both sides finish the handshake through the relay (%s ticks of 5 s)' % t)
ca, cb = contacts(0), contacts(1)
check(len(ca) == 1 and len(cb) == 1 and ca[0][3] == cb[0][3] and ca[0][1] == 'U', 'one new unverified contact each, same safety number: ' + (ca[0][3] if ca else '?'))
A_B, B_A = ca[0][0], cb[0][0]
check(T('send', 0, A_B, H('before check')) == 'ERR', 'no text before the safety numbers are confirmed')
T('verify', 0, A_B, 'B'); T('verify', 1, B_A, 'A')

# ---- 2. messages
check(T('send', 0, A_B, H('Привіт, це ORLYK')) == 'OK', 'A sends a text')
t = until([0, 1], lambda: any(m[2] == 'Привіт, це ORLYK' for m in msgs(1, B_A)) and msgs(0, A_B)[-1][1] == 2)
check(t is not None, 'B gets it and A sees it delivered (%s ticks)' % t)
long = 'Довге повідомлення українською: ' + 'ґїєі ' * 40
long = long[:150]
check(len(long.encode()) > 163 and len(long.encode()) <= 320 and T('send', 1, B_A, H(long)) == 'OK', 'B sends a long text (%d bytes, two parts, split on a character)' % len(long.encode()))
t = until([0, 1], lambda: any(m[2] == long for m in msgs(0, A_B)) and msgs(1, B_A)[-1][1] == 2)
check(t is not None, 'A gets it whole, B sees it delivered (%s ticks)' % t)
check(T('send', 0, A_B, H('x' * 321)) == 'ERR', 'over 320 bytes is refused')

# ---- 3. a bad network: a third of the exchanges lost, both talking at once
sent = []
for k in range(12):
    w = k % 2; txt = 'msg %d from %s' % (k, 'AB'[w]); sent.append((w, txt))
    T('send', w, (A_B if w == 0 else B_A), H(txt))
    tick([0, 1], loss=0.33)
t = until([0, 1], lambda: all(any(m[2] == txt for m in msgs(1 - w, (B_A if w == 0 else A_B))) for w, txt in sent)
          and T('queued', 0) == '0' and T('queued', 1) == '0', max_ticks=200, loss=0.33)
check(t is not None, 'every message arrives once the network lets it, all acknowledged (%s more ticks)' % t)
dups = [txt for w, txt in sent if sum(1 for m in msgs(1 - w, (B_A if w == 0 else A_B)) if m[2] == txt) != 1]
check(not dups, 'no message shown twice')

# ---- 4. a reboot in the middle (state saved and loaded)
T('send', 0, A_B, H('before the reboot'))
T('save', 0); T('save', 1)
check(T('reboot', 0) == 'OK' and T('reboot', 1) == 'OK', 'both devices restart from their saved state')
t = until([0, 1], lambda: any(m[2] == 'before the reboot' for m in msgs(1, B_A)))
check(t is not None, 'a message queued before the restart still arrives')
T('send', 1, B_A, H('after the reboot'))
t = until([0, 1], lambda: any(m[2] == 'after the reboot' for m in msgs(0, A_B)))
check(t is not None, 'and the conversation goes on')

# ---- 5. a wrong code, and a stranger who listens to everything
code2 = T('invite', 2)
wrong = ('0' if code2[0] != '0' else '1') + code2[1:]
T('join', 3, wrong)
until([2, 3], lambda: False, max_ticks=12)
check(T('pair', 2).split()[0] in ('1', '2') and T('pair', 3).split()[0] == '3' and contacts(2) == [] and contacts(3) == [], 'a wrong code makes no contact on either side')
NOW[0] += 11 * 60 * 1000; tick([2, 3])
check(T('pair', 2).split()[0] == '5' and T('pair', 3).split()[0] == '5', 'after 10 minutes both give up (FAILED)')
check(contacts(2) == [] and contacts(3) == [], 'the stranger devices (polling the same relay all along) hold no contact and no message')

# ---- 6. what the relay saw
check(SIZES == {('req', 320), ('resp', 2188)}, 'every request was 320 bytes and every answer 2188, whatever they carried')
tool.stdin.close(); tool.wait(); relay.terminate()
print('\nALL OK' if not FAILS else '\n%d FAILED' % FAILS); sys.exit(1 if FAILS else 0)
