# delivery under loss, many seeds: no message may stay undelivered (engine_test.py's first part sets up A and B)
import os, random, sys
src = open(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'engine_test.py')).read().split("# ---- 3. a bad network")[0]
exec(src)
worst = 0; stuck = 0
for seed in range(int(os.environ.get('SEEDS', '10'))):
    for loss in (0.1, 0.33, 0.5):
        r = random.Random(seed * 10 + int(loss * 100)); sent = []
        for k in range(10):
            w = k % 2; txt = 's%d L%s m%d' % (seed, loss, k); sent.append((w, txt)); T('send', w, (A_B if w == 0 else B_A), H(txt))
            NOW[0] += 5000
            for i in (0, 1): exchange(i, r.random() < loss / 2, r.random() < loss / 2)
        for t in range(300):
            ok = T('queued', 0) == '0' and T('queued', 1) == '0' and all(any(m[2] == txt for m in msgs(1 - w, (B_A if w == 0 else A_B))) for w, txt in sent)
            if ok: break
            NOW[0] += 5000
            for i in (0, 1): exchange(i, r.random() < loss / 2, r.random() < loss / 2)
        worst = max(worst, t); stuck += not ok
        print('seed %d loss %.2f: %s after %d ticks' % (seed, loss, 'all delivered' if ok else 'STUCK', t))
print('worst %d ticks, stuck %d' % (worst, stuck)); sys.exit(1 if stuck else 0)
