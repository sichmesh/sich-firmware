// Host test of src/scan.cpp: the channel list, the plan (watching, checks, catches, echoes, focus) and the
// findings. How well the plan hears nodes over time: scan_sim.cpp.
#include "scan.h"
#pragma GCC diagnostic ignored "-Wunused-variable"
#include "expected.h"
#include <stdio.h>
#include <string.h>
#include <math.h>

static int ok = 0, bad = 0;
#define CHECK(c) do { if (c) ok++; else { bad++; printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); } } while (0)

using namespace scan;
using namespace foreign;

static int find(int band, const char* label, float f) {
  for (int i = 0; i < targetCount(band); i++) if (!strcmp(target(band, i).label, label) && fabsf(target(band, i).freq - f) < 0.0005f) return i;
  return -1;
}

int main() {
  // the channel list: what the networks' sources say
  int lf = find(B868, "MT LongFast", 869.525f);
  CHECK(lf >= 0 && target(B868, lf).bw == 250.0f && target(B868, lf).sf == 11 && target(B868, lf).sync == 0x2B && !strcmp(target(B868, lf).mtCh, "LongFast"));
  CHECK(find(B868, "MT LongFast", 868.375f) >= 0);            // UA_868
  CHECK(find(B868, "MT MediumFast", 868.125f) >= 0);
  CHECK(find(B868, "MC SF8", 869.618f) >= 0 && target(B868, find(B868, "MC SF8", 869.618f)).bw == 62.5f);
  CHECK(find(B868, "LW 868.1 SF12", 868.1f) >= 0 && target(B868, find(B868, "LW 868.1 SF12", 868.1f)).sync == 0x34);
  CHECK(find(B433, "MT LongFast", 433.875f) >= 0 && find(B433, "MT LongFast", 434.375f) >= 0);
  CHECK(find(B433, "LW 433.175 SF7", 433.175f) >= 0);
  // every channel is within its module's band and has a sane LoRa setting; no two are the same
  for (int b = 0; b < BAND_N; b++)
    for (int i = 0; i < targetCount(b); i++) {
      const Target& t = target(b, i);
      if (b == B868) CHECK(t.freq > 863.0f && t.freq < 870.0f); else CHECK(t.freq > 433.0f && t.freq < 434.8f);
      CHECK(t.sf >= 7 && t.sf <= 12);
      CHECK(t.bw == 62.5f || t.bw == 125.0f || t.bw == 250.0f || t.bw == 500.0f);
      CHECK((t.proto == P_MESHTASTIC) == (t.mtCh != nullptr));
      for (int j = 0; j < i; j++) {
        const Target& u = target(b, j);
        CHECK(!(fabsf(u.freq - t.freq) < 0.0005f && u.bw == t.bw && u.sf == t.sf && u.sync == t.sync));
      }
    }
  // the Meshtastic slots, recomputed: 2.7.26 floor((end - start) / bw) slots, 2.8 round((end - start + spacing) /
  // (spacing + 2 padding + bw)) with the region's profile; slot djb2(preset name) % slots, or the region's fixed slot
  {
    auto djb2 = [](const char* s) { uint32_t h = 5381; while (*s) h = h * 33 + (uint8_t)*s++; return h; };
    struct R { float a, b, sp, pad; int fixed; bool v28; };
    const R r868[] = {{869.4f, 869.65f, 0, 0, 0, false}, {868.0f, 868.6f, 0, 0, 0, false}, {869.4f, 869.65f, 0, 0, 0, true},
                      {865.6f, 867.6f, 0.4f, 0.0375f, 0, true}, {869.4f, 869.65f, 0, 0.0104f, 1, true}};
    const R r433[] = {{433.0f, 434.0f, 0, 0, 0, false}, {433.0f, 434.7f, 0, 0, 0, false}, {433.0f, 434.0f, 0, 0, 0, true}, {433.0f, 434.7f, 0, 0, 0, true}};
    for (int b = 0; b < BAND_N; b++)
      for (int i = 0; i < targetCount(b); i++) {
        const Target& t = target(b, i);
        if (t.proto != P_MESHTASTIC) continue;
        bool any = false;
        const R* rs = b == B868 ? r868 : r433; int rn = b == B868 ? 5 : 4;
        for (int k = 0; k < rn; k++) {
          const R& r = rs[k];
          float w = r.sp + 2 * r.pad + t.bw / 1000.0f;
          if (r.b - r.a < w) continue;
          int n = r.v28 ? (int)lroundf((r.b - r.a + r.sp) / w) : (int)floorf((r.b - r.a) / w + 1e-4f);
          if (n < 1) continue;
          int ch = r.fixed ? r.fixed - 1 : (int)(djb2(t.mtCh) % n);
          float f = r.a + t.bw / 2000.0f + r.pad + ch * w;
          if (fabsf(f - t.freq) < 0.0005f) any = true;
        }
        CHECK(any);
      }
  }

  // ---- the plan
  int ua = find(B868, "MT LongFast", 868.375f), mc = find(B868, "MC SF8", 869.618f);
  int mf = find(B868, "MT MediumFast", 869.525f), ls = find(B868, "MT LongSlow", 869.4625f);
  CHECK(ua >= 0 && mc >= 0 && mf >= 0 && ls >= 0);
  CHECK(preamble(target(B868, lf)) == 16 && preamble(target(B868, mc)) == 32 && preamble(target(B868, find(B868, "LW 868.1 SF12", 868.1f))) == 8);
  CHECK(preamble(target(B868, find(B868, "MC SF10", 869.618f))) == 16);
  // the time a check may wait: the preamble minus what the receiver needs, minus the check itself
  auto win = [](int t) { const Target& g = target(B868, t); float s = (float)(1 << g.sf) / g.bw;
                         return (int)((preamble(g) - LOCK_SYMBOLS - cadSymbols(g)) * s) - STEP_MS; };
  auto cost = [](int t) { const Target& g = target(B868, t); return (int)(cadSymbols(g) * (float)(1 << g.sf) / g.bw + 0.999f) + STEP_MS; };
  CHECK(win(lf) > 55 && win(lf) < 65 && win(mc) > 80 && win(mf) < 25);
  uint32_t now = 1000, ms;
  int n868 = targetCount(B868);
  // a quiet band, a radio as fast as the plan thinks: every main channel is checked again within its window
  // except around a slow check of another channel (MeshCore SF12 takes
  // 135 ms), and the three of them barely fit: blind (a preamble there would be missed) less than 8% of the
  // time (in the worst case the receiver needs: LOCK_SYMBOLS of the preamble itself); every other channel is
  // checked within 30 s
  {
    setOn(B868, true);
    uint32_t last[64] = {}, side[64] = {}, t0 = now;
    double blind[64] = {};
    int checks = 0;
    for (; now < t0 + 60000; ) {
      int t = next(B868, now, ms);
      CHECK(ms == 0);
      if (last[t] && now - last[t] > (uint32_t)win(t)) blind[t] += now - last[t] - win(t);
      if (t != lf && t != ua && t != mc && now > t0 + 30000 && !side[t]) side[t] = now;
      last[t] = now; checks++;
      now += cost(t);
      onCad(B868, t, false, now);
    }
    CHECK(blind[lf] < 4800 && blind[ua] < 4800 && blind[mc] < 4800);
    int seen = 0;
    for (int i = 0; i < n868; i++) seen += i == lf || i == ua || i == mc || side[i];
    CHECK(seen == n868);
    CHECK(sweeps(B868) >= 2);
    printf("plan, a quiet minute: %d checks; blind on LongFast EU %.0f ms, UA %.0f ms, MeshCore %.0f ms; %u rounds of the rest\n",
           checks, blind[lf], blind[ua], blind[mc], sweeps(B868));
  }
  // a yes on a main channel: receive there (catchMs)
  CHECK(onCad(B868, ua, true, now));
  CHECK(catchMs(target(B868, lf)) == (uint32_t)(CATCH_SYMBOLS * 2048 / 250.0f) + 2);
  // a yes on another channel, nothing loud around: receive there, then one listening slice there
  now += 5000;
  CHECK(onCad(B868, mf, true, now));
  int t = next(B868, now, ms); CHECK(t == mf && ms == 1500);
  CHECK(next(B868, now, ms) != mf || ms == 0);
  // ... not again within 20 s
  now += 3000;
  CHECK(onCad(B868, mf, true, now));
  for (int i = 0; i < 50; i++) { t = next(B868, now, ms); CHECK(ms == 0); now += 20; onCad(B868, t, false, now); }
  // a yes elsewhere just after a yes on LongFast EU, nothing loud heard: both real, both received
  now += 30000;
  CHECK(onCad(B868, lf, true, now));
  CHECK(onCad(B868, mf, true, now + 100));
  CHECK(onCad(B868, ua, true, now + 200));
  next(B868, now + 200, ms);                             // (the slice for MediumFast)
  // no preamble after a yes: that channel is skipped a moment (the middle of a packet)
  now += 30000;
  onMiss(B868, lf, now);
  for (int i = 0; i < 8; i++) { t = next(B868, now, ms); CHECK(t != lf); now += 20; onCad(B868, t, false, now); }
  now += 300;
  { bool back = false; for (int i = 0; i < 8; i++) { t = next(B868, now, ms); back |= t == lf; now += 20; onCad(B868, t, false, now); } CHECK(back); }
  // a very loud node on LongFast EU (next to the device): a yes on UA first sends the module to check EU...
  onPacket(B868, lf, MT_NODEINFO, sizeof(MT_NODEINFO), true, -15, 9, now);
  now += 30000;
  CHECK(!onCad(B868, ua, true, now));
  t = next(B868, now, ms); CHECK(t == lf && ms == 0);
  // ... EU quiet: the yes on UA was real, receive there
  now += 21;
  CHECK(!onCad(B868, lf, false, now));
  t = next(B868, now, ms); CHECK(t == ua && ms == catchMs(target(B868, ua)));
  // ... EU busy: that was it, receive on EU
  now += 30000;
  CHECK(!onCad(B868, mc, true, now));
  t = next(B868, now, ms); CHECK(t == lf && ms == 0);
  CHECK(onCad(B868, lf, true, now + 21));
  t = next(B868, now + 30, ms); CHECK(ms == 0);
  // ... a yes elsewhere just after a yes on EU: its echo, no receive, no check of EU again
  now += 30000;
  CHECK(onCad(B868, lf, true, now));
  CHECK(!onCad(B868, mf, true, now + 100));
  CHECK(!onCad(B868, mc, true, now + 200));
  t = next(B868, now + 210, ms); CHECK(ms == 0);
  // two loud nodes (EU and MeshCore): a yes on UA checks EU, then MeshCore, then receives on UA
  onPacket(B868, mc, MC_ADVERT, sizeof(MC_ADVERT), true, -20, 9, now);
  now += 30000;
  CHECK(!onCad(B868, ua, true, now));
  t = next(B868, now, ms); CHECK(t == lf && ms == 0);
  now += 21; CHECK(!onCad(B868, lf, false, now));
  t = next(B868, now, ms); CHECK(t == mc && ms == 0);
  now += 21; CHECK(!onCad(B868, mc, false, now));
  t = next(B868, now, ms); CHECK(t == ua && ms == catchMs(target(B868, ua)));
  // ... and when MeshCore says yes there: receive on MeshCore
  now += 30000;
  CHECK(!onCad(B868, ua, true, now));
  t = next(B868, now, ms); CHECK(t == lf);
  now += 21; CHECK(!onCad(B868, lf, false, now));
  t = next(B868, now, ms); CHECK(t == mc);
  now += 21; CHECK(onCad(B868, mc, true, now));
  t = next(B868, now + 30, ms); CHECK(ms == 0 && t != ua);
  // ... a yes on a loud node's own channel is received at once; no preamble there: the other loud one now
  now += 30000;
  CHECK(onCad(B868, lf, true, now));
  onMiss(B868, lf, now + 70);
  t = next(B868, now + 70, ms); CHECK(t == mc && ms == catchMs(target(B868, mc)));
  onMiss(B868, mc, now + 110);                           // nothing there either: no further one
  t = next(B868, now + 110, ms); CHECK(ms == 0);
  // choosing a channel forgets a pending check or receive
  now += 30000;
  CHECK(!onCad(B868, ua, true, now));
  setFocus(B868, 3); setFocus(B868, -1);
  t = next(B868, now, ms); CHECK(ms == 0);
  { bool stale = false; for (int i = 0; i < 20; i++) { t = next(B868, now, ms); stale |= ms != 0; now += 20; onCad(B868, t, false, now); } CHECK(!stale); }
  // a packet on a channel that could be watched (LongSlow: long symbols) while the main ones already take
  // nearly all the time, and on one that cannot (MediumFast: its preamble is too short): a listening slice
  // every 30 s, each in turn
  clear(); setOn(B868, false); setOn(B868, true);
  now += 60000;
  onPacket(B868, ls, MT_NODEINFO, sizeof(MT_NODEINFO), true, -90, 3, now);
  onPacket(B868, mf, MT_MEDIUM, sizeof(MT_MEDIUM), true, -90, 3, now);
  {
    int lsN = 0, slices = 0, lsS = 0, mfS = 0;
    uint32_t end = now + 61000;
    while (now < end) {
      t = next(B868, now, ms);
      if (ms) { CHECK((t == mf || t == ls) && ms == 2000); slices++; lsS += t == ls; mfS += t == mf; now += ms; continue; }
      lsN += t == ls;
      now += cost(t); onCad(B868, t, false, now);
    }
    CHECK(lsN < 10);
    CHECK(slices >= 2 && slices <= 3 && lsS >= 1 && mfS >= 1);
  }
  // on 433, with a fast radio (2 ms around a check), a learned LongSlow fits next to the two main ones: watched
  {
    int l4 = find(B433, "MT LongFast", 433.875f), ls4 = find(B433, "MT LongSlow", 433.3125f);
    CHECK(l4 >= 0 && ls4 >= 0);
    setOn(B433, true);
    onPacket(B433, ls4, MT_NODEINFO, sizeof(MT_NODEINFO), true, -90, 3, now);
    int n4 = 0, sl4 = 0;
    for (uint32_t t4 = now, e4 = now + 20000; t4 < e4; ) {
      int c = next(B433, t4, ms);
      if (ms) { sl4++; t4 += ms; continue; }
      const Target& g = target(B433, c);
      n4 += c == ls4;
      t4 += (uint32_t)(cadSymbols(g) * (float)(1 << g.sf) / g.bw + 0.999f) + 2; onCad(B433, c, false, t4);
    }
    CHECK(n4 > 20 && sl4 == 0);
    setOn(B433, false);
  }
  // after 15 min without a packet: neither
  now += 16 * 60000;
  { bool slice = false; int lsN = 0;
    for (int i = 0; i < 3000; i++) { t = next(B868, now, ms); slice |= ms != 0; lsN += t == ls; now += cost(t); onCad(B868, t, false, now); }
    CHECK(!slice && lsN < 10); }
  // focus: always that channel
  setFocus(B868, 3);
  for (int i = 0; i < 5; i++) { t = next(B868, now, ms); CHECK(t == 3 && ms > 0); }
  setFocus(B868, -1);
  CHECK(next(B868, now, ms) >= 0 && ms == 0);

  // packets: nodes and heard
  clear();
  CHECK(nodeCount() == 0 && heardCount() == 0);
  onPacket(B868, lf, MT_NODEINFO, sizeof(MT_NODEINFO), true, -80, 7.5f, 5000);
  CHECK(nodeCount() == 1 && heardCount() == 1);
  Node nd; CHECK(node(0, nd) && nd.proto == P_MESHTASTIC && nd.id == 0xDEADBEEF && !strcmp(nd.name, MT_NODEINFO_NAME) && nd.rssi == -80);
  CHECK(activity(B868, lf).pkts == 1 && activity(B868, lf).rssi == -80);
  // its position later: the name stays
  {
    uint8_t b[sizeof(MT_POSITION)]; memcpy(b, MT_POSITION, sizeof(b));
    onPacket(B868, lf, b, sizeof(b), true, -70, 9, 6000);     // another node (0x0A0B0C0D) with a position
    CHECK(nodeCount() == 2 && node(0, nd) && nd.id == 0x0A0B0C0D && nd.hasPos && nd.latE7 == 504500000);
    CHECK(node(1, nd) && nd.id == 0xDEADBEEF && !strcmp(nd.name, MT_NODEINFO_NAME));
  }
  // a private-channel packet from the named node: header only, the name stays
  onPacket(B868, lf, MT_PRIVATE, sizeof(MT_PRIVATE), true, -90, 1, 7000);
  CHECK(nodeCount() == 3);
  CHECK(nodeById(P_MESHTASTIC, 0xDEADBEEF, nd) && !strcmp(nd.name, MT_NODEINFO_NAME) && nd.count == 1);
  // a damaged packet: counted as unknown LoRa, no node
  onPacket(B868, lf, MT_NODEINFO, sizeof(MT_NODEINFO), false, -100, -3, 8000);
  CHECK(nodeCount() == 3);
  Heard h; CHECK(heard(0, h) && h.f.proto == P_LORA && h.rssi == -100);
  CHECK(heard(1, h) && h.f.proto == P_MESHTASTIC && h.f.id == 0x55AA55AA);
  // MeshCore advert on a MeshCore channel; the bad-signature one gives no node
  int mc8 = find(B868, "MC SF8", 869.618f);
  onPacket(B868, mc8, MC_ADVERT, sizeof(MC_ADVERT), true, -95, -2, 9000);
  onPacket(B868, mc8, MC_ADVERT_BADSIG, sizeof(MC_ADVERT_BADSIG), true, -95, -2, 9100);
  CHECK(nodeCount() == 4 && node(0, nd) && nd.proto == P_MESHCORE && nd.kind == K_MC_REPEATER && nd.hasPos);
  // MeshCore bytes on a Meshtastic channel: never a MeshCore node there
  onPacket(B868, lf, MC_ADVERT, sizeof(MC_ADVERT), true, -95, -2, 9200);
  CHECK(nodeCount() <= 5);
  // LoRaWAN uplink
  int lw = find(B868, "LW 868.1 SF9", 868.1f);
  onPacket(B868, lw, LW_UP, sizeof(LW_UP), true, -110, -8, 9300);
  CHECK(nodeById(P_LORAWAN, 0x260B1234, nd) && nd.kind == K_LW_UP);
  // a LoRaWAN join (DevEUI ...D0012345) and data from DevAddr D0012345: two nodes, not one
  {
    int n0 = nodeCount();
    onPacket(B868, lw, LW_JOIN, sizeof(LW_JOIN), true, -108, -6, 9400);
    uint8_t up[sizeof(LW_UP)]; memcpy(up, LW_UP, sizeof(up)); uint32_t da = 0xD0012345; memcpy(up + 1, &da, 4);
    onPacket(B868, lw, up, sizeof(up), true, -109, -6, 9410);
    CHECK(nodeCount() == n0 + 2);
    CHECK(nodeById(P_LORAWAN, 0xD0012345, nd));
  }
  // the heard ring keeps the last 24, newest first
  for (int i = 0; i < 40; i++) onPacket(B433, 0, LW_UP, sizeof(LW_UP), true, -60 - i, 0, 10000 + i);
  CHECK(heardCount() == MAX_HEARD && heard(0, h) && h.rssi == -99 && h.band == B433);
  // more nodes than room: the least recent goes
  clear();
  for (uint32_t i = 0; i < MAX_NODES + 10; i++) {
    uint8_t b[sizeof(MT_PRIVATE)]; memcpy(b, MT_PRIVATE, sizeof(b));
    uint32_t id = 0x1000 + i; memcpy(b + 4, &id, 4);
    onPacket(B868, lf, b, sizeof(b), true, -50, 0, 20000 + i * 10);
  }
  CHECK(nodeCount() == MAX_NODES);
  CHECK(!nodeById(P_MESHTASTIC, 0x1000, nd) && nodeById(P_MESHTASTIC, 0x1000 + MAX_NODES + 9, nd));
  CHECK(node(0, nd) && nd.id == 0x1000 + MAX_NODES + 9);
  { static Node all[MAX_NODES]; int n = nodes(all, MAX_NODES); bool same = n == nodeCount();     // one copy = node(i) one by one
    for (int i = 0; i < n && same; i++) { Node a; same = node(i, a) && a.id == all[i].id; }
    CHECK(same); CHECK(nodes(all, 3) == 3); CHECK(posCount() == 0); }
  CHECK(node(MAX_NODES - 1, nd) && nd.id == 0x1000 + 10);
  CHECK(!node(MAX_NODES, nd));
  // bad arguments
  onPacket(5, 0, LW_UP, sizeof(LW_UP), true, 0, 0, 1); onPacket(B868, 999, LW_UP, sizeof(LW_UP), true, 0, 0, 1);
  onPacket(B868, 0, LW_UP, 0, true, 0, 0, 1);
  CHECK(next(7, 1, ms) == -1);
  setFocus(B868, 9999); CHECK(focus(B868) == -1);

  printf("%d checks, %d failed\n", ok + bad, bad);
  return bad ? 1 : 0;
}
