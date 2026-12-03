// Heltec V4 screen + button simulation: the real btn / oledui code of main_heltec.cpp on the host
#include "shim.h"
#include <vector>
uint32_t g_now = 1000; bool g_btnDown = false;
SerialT Serial; EspT ESP; std::map<std::string, int> g_prefs;
int g_restarts = 0, g_protects = 0, g_wipes = 0, g_fails = 0, g_checks = 0;
void EspT::restart() { g_restarts++; }
int g_battPct = 87;
namespace os { const char* sn() { return "6BF3"; } bool g_ua = false; int g_langSaves = 0; void saveLang() { g_langSaves++; } namespace settings { uint32_t g_scr = 60000; uint32_t screenMs() { return g_scr; } } }
namespace qs { int s_bright = 100; }
namespace mesh {
  bool g_on = false; uint32_t g_air = 12000;
  const char* ownerName() { return "SICH-6BF3"; } uint32_t nodeId() { return 0x8bb66bf3; } int nodeCount() { return 2; }
  bool isEnabled() { return g_on; } bool radioOk() { return g_on; } float freqMHz() { return 869.525f; } int sf() { return 9; } float bwKHz() { return 125; }
  int txPowerOut() { return 27; } const char* profileName() { return "SICH"; } const char* femName() { return "KCT8103L"; }
  uint32_t airLimitMs() { return 36000; } uint32_t airUsedMs() { return g_air; }
  bool setEnabled(bool on) { g_on = on; return on; }
  NodeInfo g_nodes[3] = {{0x593bf937, 40000, -91, 6, 0, false, 0, 0, 101, 0}, {0x0bad7001, 5000, -78, 9, 1, true, 50.45012, 30.52341, 87, 4012},
                         {0x41d002e7, 20UL * 60 * 1000, -110, -8, 2, false, 0, 0, -1, 0}};
  int nodeAll() { return 3; }
  bool nodeGet(int i, NodeInfo& o) { if (i < 0 || i > 2) return false; o = g_nodes[i]; return true; }
  uint8_t nodeRole(uint32_t id) { return id == 0x593bf937 ? 3 : 1; } bool nodeDmKey(uint32_t id) { return id == 0x593bf937; }
  bool nodeFind(uint32_t id, NodeInfo& o) { for (auto& n : g_nodes) if (n.id == id) { o = n; return true; } return false; }
  void nodeName(uint32_t id, char* o, int n) {
    if (id == 0x593bf937) snprintf(o, n, "Oleksandr S3 портативний");
    else if (id == 0xFFFFFFFFUL) snprintf(o, n, "SICHsich");
    else if (id == OPEN_CH) snprintf(o, n, "ВІДКРИТА \xC2\xB7 незахищено");
    else snprintf(o, n, "!%08x", (unsigned)id); }
}
namespace gps { void toLocal(time_t t, struct tm& m) { gmtime_r(&t, &m); } }
// ---- the chats: the open network, our channel, two personal ones
namespace chat {
  struct C { uint32_t peer; std::vector<Entry> e; int unread; };
  std::vector<C> g_c; int g_cleared = 0;
  Entry mk(uint32_t peer, uint32_t from, bool mine, const char* t, uint32_t ts, uint8_t kind = TEXT) {
    Entry e{}; e.id = ts; e.from = from; e.peer = peer; e.ts = ts; e.kind = kind; e.mine = mine; e.status = mine ? DELIVERED : RX; e.durMs = 4200;
    snprintf(e.text, sizeof(e.text), "%s", t); return e; }
  void reset() {
    g_c.clear(); g_cleared = 0;
    g_c.push_back({mesh::OPEN_CH, {mk(mesh::OPEN_CH, 0x12345678, false, "Хтось чує на 869?", 1794739000)}, 1});
    g_c.push_back({ALL, {mk(ALL, 0x593bf937, false, "Перевірка зв'язку, хто чує?", 1794739100), mk(ALL, mesh::nodeId(), true, "Чую тебе добре, 5 з 5", 1794739200),
                         mk(ALL, 0x593bf937, false, "", 1794739300, VOICE)}, 0});
    g_c.push_back({0x593bf937, {mk(0x593bf937, 0x593bf937, false, "Де зустрічаємось? Біля мосту о 15:00, візьми павербанк і ще одну антену на всякий випадок, бо там погано ловить і може знадобитися ретранслятор на пагорбі", 1794739400)}, 1});
    g_c.push_back({0x8a3f21c4, {mk(0x8a3f21c4, mesh::nodeId(), true, "test", 1794739500)}, 0});
  }
  int convCount() { return (int)g_c.size(); }
  bool conv(int i, Conv& o) { if (i < 0 || i >= (int)g_c.size()) return false; o = Conv{}; o.peer = g_c[i].peer; o.count = (int)g_c[i].e.size(); o.unread = g_c[i].unread; return true; }
  int convIndex(uint32_t p) { for (size_t i = 0; i < g_c.size(); i++) if (g_c[i].peer == p) return (int)i; return -1; }
  int count(uint32_t p) { int i = convIndex(p); return i < 0 ? 0 : (int)g_c[i].e.size(); }
  bool get(uint32_t p, int k, Entry& o) { int i = convIndex(p); if (i < 0 || k < 0 || k >= (int)g_c[i].e.size()) return false; o = g_c[i].e[k]; return true; }
  int unread() { int u = 0; for (auto& c : g_c) u += c.unread; return u; }
  int unread(uint32_t p) { int i = convIndex(p); return i < 0 ? 0 : g_c[i].unread; }
  void markRead(uint32_t p) { int i = convIndex(p); if (i >= 0) g_c[i].unread = 0; }
  int clearConv(uint32_t p) { int i = convIndex(p); if (i < 0) return 0; g_cleared++; int n = (int)g_c[i].e.size();
    if (p == ALL || p == mesh::OPEN_CH) g_c[i].e.clear(); else g_c.erase(g_c.begin() + i); return n; }
  void peerName(uint32_t p, char* o, int n) { mesh::nodeName(p, o, n); }
}
namespace mid { bool g_ready = true, g_own = false; bool ready() { return g_ready; } const char* netName() { return g_own ? "SICH-6BF3" : "SICHsich"; } bool founder() { return g_own; } }
namespace phonelink { State g_st = WAITING; uint32_t g_pk = 0, g_seq = 1; bool g_bond = false;
  State state() { return g_st; } uint32_t passkey() { return g_pk; } const char* phoneName() { return "samsung SM-F966B"; }
  bool failed() { return false; } bool hasBond() { return g_bond; } void setOn(bool on) { g_st = on ? WAITING : OFF; g_seq++; } bool isOn() { return g_st != OFF; } uint32_t seq() { return g_seq; } }
namespace sos { bool g_on = false; int g_type = 0, g_starts = 0, g_stops = 0;
  bool start(int t) { g_on = true; g_type = t; g_starts++; return true; } void stop() { g_on = false; g_stops++; }
  bool active() { return g_on; } int type() { return g_type; } int inCount() { return 0; } bool inGet(int, In&) { return false; } }
namespace wifinet { const char* apSsid() { return "SICH-6BF3"; } }
namespace ks { State g_st = PLAIN; bool g_hmac = false; int g_err = 0;
  State state() { return g_st; } bool hmacError() { return g_hmac; }
  int protect(bool, const char*, char* rc) { g_protects++; if (g_err) return g_err; strcpy(rc, "123456789012345678901234"); return 0; }
  void wipe() { g_wipes++; } }

#include "ui_extract.inc"

// ---- driving
void step(uint32_t ms) { for (uint32_t t = 0; t < ms; t += 5) { g_now += 5; oledui::button(btn::poll()); oledui::tick(); } }
void press(uint32_t holdMs = 120) { g_btnDown = true; step(holdMs); g_btnDown = false; step(200); }
void check(bool ok, const char* what) { g_checks++; if (!ok) { g_fails++; printf("FAIL %s\n", what); } else printf("PASS %s\n", what); }
int g_shot = 0;
void shot(const char* name) {
  oledui::draw();
  char fn[96]; snprintf(fn, sizeof(fn), "out/%02d_%s.pbm", ++g_shot, name);
  FILE* f = fopen(fn, "wb"); fprintf(f, "P1\n128 64\n");
  for (int y = 0; y < 64; y++) { for (int x = 0; x < 128; x++) fputc(oledui::u8g2.pixel(x, y) ? '1' : '0', f); fputc('\n', f); }
  fclose(f);
}
// does any text run off the right edge? (a lit pixel in the last column of a row that is not the title bar)
// a turn filmed: frames every 30 ms from the press (for a GIF of the animation)
void film(const char* nm) {
  g_btnDown = true; step(60); g_btnDown = false;
  for (int f = 0; f < 11; f++) { char b[64]; snprintf(b, sizeof(b), "film_%s_%02d", nm, f); shot(b); step(30); }
  step(300);
}
bool clipped() { for (int y = 12; y < 64; y++) if (oledui::u8g2.pixel(127, y)) return true; return false; }


int main() { setvbuf(stdout, nullptr, _IONBF, 0);
  for (int lang = 0; lang < 2; lang++) {
    os::g_ua = lang; const char* L = lang ? "uk" : "en";
    // fresh state
    chat::reset(); sos::g_on = false; sos::g_starts = sos::g_stops = 0;
    g_prefs.clear(); oledui::s_mode = oledui::M_PAGES; oledui::s_view = oledui::V_DRUM; oledui::s_sec = 0; oledui::s_dark = false;
    oledui::s_msgAt = 0; mesh::g_on = false; phonelink::g_st = phonelink::WAITING; phonelink::g_pk = 0; ks::g_st = ks::PLAIN; ks::g_hmac = false; ks::g_err = 0;
    g_protects = g_wipes = g_restarts = 0;
    oledui::begin();
    // ---- the boot screen (the S3's, in one colour): half way, and at the end
    { namespace B = oledui::boot; B::s_n = 0; B::s_pct = 0;
      char fn[64]; auto save = [&](const char* nm) { snprintf(fn, sizeof(fn), "out/%02d_%s_%s.pbm", ++g_shot, L, nm); FILE* f = fopen(fn, "wb"); fprintf(f, "P1\n128 64\n");
        for (int y = 0; y < 64; y++) { for (int x = 0; x < 128; x++) fputc(oledui::u8g2.pixel(x, y) ? '1' : '0', f); fputc('\n', f); } fclose(f); };
      B::fadeIn(); B::result("DISPLAY", "OK", true); B::progress(8);
      B::result("LORA 868MHZ", "OK", true); B::progress(30, 200);
      B::result("STORAGE", "SD", true); B::progress(45, 150); save("boot_mid");
      B::progress(62, 150); B::result("BLUETOOTH", "ON", true); B::progress(80, 150); B::result("MESH", "OFF", false); B::progress(100, 500);
      save("boot_done");
      check(B::s_pct == 100 && B::s_n == 5, "boot: five self-test lines, 100%");
      bool clip = false; for (int y = 12; y < 64; y++) if (oledui::u8g2.pixel(127, y) && y != 12 && y != 50 && !(y >= 12 && y <= 15) && !(y >= 47 && y <= 50)) clip = true;
      check(!clip, "boot: nothing runs off the right edge"); }
    // ---- no keys question on this board: no PIN here, so the chip key is never written (heltec-v4.md)
    step(200); check(g_protects == 0 && oledui::s_mode == oledui::M_PAGES, "no keys question at the start, no eFuse");
    char nm[48];
    // ---- the drum: a press turns it (one row up, animated), a hold opens the item in the middle
    using namespace oledui;
    int seen = 0;
    for (int i = 0; i < S_N; i++) {
      int before = s_sec; seen |= 1 << before;
      static const char* SN[] = {"chats", "nodes", "sos", "radio", "device"};
      snprintf(nm, sizeof(nm), "%s_drum_%s", L, SN[before]); shot(nm);
      g_btnDown = true; step(60); g_btnDown = false; step(40);
      if (i == 0) { snprintf(nm, sizeof(nm), "%s_drum_turning", L); shot(nm); check(animating(), "a turn is animated"); }
      step(300);
      check(s_sec == (before + 1) % S_N && s_view == V_DRUM, "a press = the next item");
    }
    check(seen == 31, "all 5 items reached");
    if (lang) film("drum");
    auto hold1 = [&]() { g_btnDown = true; step(1200); g_btnDown = false; step(200); };
    auto hold3 = [&]() { g_btnDown = true; step(3200); g_btnDown = false; step(200); };
    auto toSec = [&](int k) { for (int g = 0; g < 8 && s_sec != k; g++) press(); };
    auto toRow = [&](int k) { for (int g = 0; g < 40 && s_lsSel != k; g++) press(); };
    // ---- RADIO: a hold on its first row turns it on / off; BACK returns to the same item of the drum
    toSec(S_RADIO); hold1();
    check(s_view == V_RADIO && s_lsSel == 0 && !mesh::g_on, "hold on the drum: RADIO opens (nothing turned on by that hold)");
    snprintf(nm, sizeof(nm), "%s_radio_off", L); shot(nm);
    hold1(); check(mesh::g_on, "hold on RADIO: on");
    snprintf(nm, sizeof(nm), "%s_radio_on", L); shot(nm);
    press(); step(300); snprintf(nm, sizeof(nm), "%s_radio_freq", L); shot(nm);
    hold1(); check(mesh::g_on && s_view == V_RADIO, "a hold on an information row: nothing");
    toRow(RADIO_N - 1); snprintf(nm, sizeof(nm), "%s_radio_back", L); shot(nm);
    hold1(); check(s_view == V_DRUM && s_sec == S_RADIO, "BACK: the drum, on RADIO");
    // ---- NODES: newest first, the old one (20 min) not listed; a hold = a personal chat
    toSec(S_NODES); hold1();
    check(s_view == V_NODES && nodesN() == 3, "NODES: the two heard in 15 min + BACK");
    snprintf(nm, sizeof(nm), "%s_nodes", L); shot(nm);
    check(s_ids[0] == 0x0bad7001, "the newest first");
    hold1(); check(s_view == V_NODE && s_ndId == 0x0bad7001, "hold on a node: its card");
    snprintf(nm, sizeof(nm), "%s_node_info", L); shot(nm); check(!clipped(), "the node card fits");
    press(); check(s_view == V_NODES && s_ids[s_lsSel] == 0x0bad7001, "press: the nodes, on the same node");
    press(); step(300); snprintf(nm, sizeof(nm), "%s_nodes_2", L); shot(nm);
    hold1(); check(s_view == V_NODE && s_ndId == 0x593bf937, "hold on the other node: its card");
    snprintf(nm, sizeof(nm), "%s_node_info_2", L); shot(nm); check(!clipped(), "the second card fits");
    hold1(); check(s_view == V_NODES, "hold on a card: back to the nodes");
    goView(V_DRUM);
    // ---- SOS: opening it never sends; 1 s on a type nothing; 3 s sends; 3 s on ACTIVE cancels
    toSec(S_SOS); g_btnDown = true; step(3500); g_btnDown = false; step(200);
    check(s_view == V_SOSOUT && sos::g_starts == 0, "a 3.5 s hold on the drum's SOS opens it, sends nothing");
    snprintf(nm, sizeof(nm), "%s_sos_types", L); shot(nm);
    hold1(); check(sos::g_starts == 0, "1 s on SOS GENERAL: nothing");
    press(); step(300);
    g_btnDown = true; step(2000); snprintf(nm, sizeof(nm), "%s_sos_holding", L); shot(nm); step(1200); g_btnDown = false; step(200);
    check(sos::g_starts == 1 && sos::g_type == 1, "3 s on SOS MEDICAL: sent");
    snprintf(nm, sizeof(nm), "%s_sos_active", L); shot(nm);
    hold3(); check(sos::g_stops == 1 && !sos::active(), "3 s on SOS ACTIVE: cancelled");
    { s_lsSel = 0; step(61000); check(s_dark, "dark on SOS GENERAL");          // a pocket: a long hold on a dark screen
      int st = sos::g_starts, sp = sos::g_stops; g_btnDown = true; step(4000); g_btnDown = false; step(200);
      check(sos::g_starts == st && sos::g_stops == sp && !s_dark, "a 4 s hold on a dark screen only wakes it: no SOS"); }
    toRow(sosN() - 1); hold1(); check(s_view == V_DRUM && s_sec == S_SOS, "SOS BACK");
    mesh::g_on = false; toSec(S_SOS); hold1(); snprintf(nm, sizeof(nm), "%s_sos_radio_off", L); shot(nm);
    hold3(); check(sos::g_starts == 1, "radio off: no SOS");
    goView(V_DRUM); mesh::g_on = true;
    // ---- DEVICE: Bluetooth on / off, the language
    toSec(S_DEV); hold1(); check(s_view == V_DEV, "DEVICE opens");
    snprintf(nm, sizeof(nm), "%s_device", L); shot(nm);
    mid::g_own = true; press(); step(300); press(); step(300); snprintf(nm, sizeof(nm), "%s_device_bt", L); shot(nm); mid::g_own = false;
    { bool was = phonelink::isOn(); hold1(); check(phonelink::isOn() != was, "hold on BLUETOOTH: toggled"); hold1(); check(phonelink::isOn() == was, "and back"); }
    press(); step(300);
    { bool ua = os::g_ua; hold1(); check(os::g_ua != ua && os::g_langSaves > 0, "hold on LANGUAGE: switched, saved"); os::g_ua = ua; }
    toRow(DEV_N - 1); hold1(); check(s_view == V_DRUM && s_sec == S_DEV, "DEVICE BACK");
    // ---- the chats: the open network, our channel, the personal ones, BACK
    for (int g = 0; g < 8 && s_sec != S_CHATS; g++) press();
    g_btnDown = true; step(1200); g_btnDown = false; step(200);
    check(s_view == V_CHATS && s_chSel == 0, "hold on CHATS: the list");
    snprintf(nm, sizeof(nm), "%s_chats", L); shot(nm);
    if (lang) { film("chats"); for (int g = 0; g < 4; g++) press(); }   // round to the first again
    press(); step(300); snprintf(nm, sizeof(nm), "%s_chats_net", L); shot(nm);
    press(); step(300); snprintf(nm, sizeof(nm), "%s_chats_dm", L); shot(nm);
    g_btnDown = true; step(1200); g_btnDown = false; step(200);
    check(s_view == V_THREAD && s_thPeer == 0x593bf937 && s_thSel == 0 && chat::unread(0x593bf937) == 0, "hold: the chat, newest card, read");
    snprintf(nm, sizeof(nm), "%s_thread_long", L); shot(nm); check(!clipped(), "a long message fits");
    if (lang) { film("thread"); press(); press(); }               // round to the newest again
    press(); step(300); check(s_thSel == 1, "press: the next card");
    snprintf(nm, sizeof(nm), "%s_thread_delete", L); shot(nm); check(!clipped(), "DELETE fits");
    g_btnDown = true; step(1500); snprintf(nm, sizeof(nm), "%s_thread_delete_holding", L); shot(nm);
    g_btnDown = false; step(200);
    check(chat::g_cleared == 0 && s_view == V_THREAD, "1.5 s on DELETE: nothing");
    press(); step(300); check(s_thSel == 2, "press: BACK");
    snprintf(nm, sizeof(nm), "%s_thread_back", L); shot(nm);
    { int before = chat::g_cleared; g_btnDown = true; step(500);          // holding BACK, a message comes in: never a delete
      chat::g_c[chat::convIndex(0x593bf937)].e.push_back(chat::mk(0x593bf937, 0x593bf937, false, "ще одне", 1794739450));
      oledui::message(0x593bf937, 0x593bf937, "ще одне", false); step(3000); g_btnDown = false; step(200);
      check(chat::g_cleared == before && chat::convIndex(0x593bf937) >= 0, "a hold on BACK while a message comes: nothing deleted");
      chat::g_c[chat::convIndex(0x593bf937)].e.pop_back();
      s_view = V_THREAD; s_thSel = 2; }
    press(); step(300); check(s_thSel == 0, "the cards go round");
    press(); step(300);
    g_btnDown = true; step(3200); g_btnDown = false; step(200);
    check(chat::g_cleared == 1 && chat::convIndex(0x593bf937) < 0 && s_view == V_CHATS, "3 s on DELETE: the personal chat is gone, back to the list");
    // our channel: cleared, stays
    chatsSel(chat::convIndex(chat::ALL));
    g_btnDown = true; step(1200); g_btnDown = false; step(200);
    snprintf(nm, sizeof(nm), "%s_thread_voice", L); shot(nm);
    check(s_view == V_THREAD && s_thPeer == chat::ALL, "the channel opens");
    for (int g = 0; g < 20 && s_thSel != chat::count(chat::ALL); g++) press();
    snprintf(nm, sizeof(nm), "%s_thread_clear", L); shot(nm); check(!clipped(), "CLEAR fits");
    g_btnDown = true; step(3200); g_btnDown = false; step(200);
    check(chat::count(chat::ALL) == 0 && chat::convIndex(chat::ALL) >= 0 && s_view == V_CHATS && s_chSel == chat::convIndex(chat::ALL), "3 s on CLEAR: the channel stays (empty), the list on it");
    // BACK on the list: the drum
    for (int g = 0; g < 20 && s_chSel != chat::convCount(); g++) press();
    snprintf(nm, sizeof(nm), "%s_chats_back", L); shot(nm);
    g_btnDown = true; step(1200); g_btnDown = false; step(200);
    check(s_view == V_DRUM && s_sec == S_CHATS, "hold on BACK: the drum");
    chat::reset();
    // ---- the screen goes dark, a press only wakes it
    step(61000);
    check(oledui::s_dark, "dark after the screen timeout");
    int pg = oledui::s_sec; press();
    check(!oledui::s_dark && oledui::s_sec == pg && oledui::s_view == oledui::V_DRUM, "a press on a dark screen only wakes it");
    // ---- a message opens its page and wakes the screen
    step(61000);
    oledui::message(0x593bf937, chat::ALL, lang ? "Привіт з S3! Як чути? Перевірка зв'язку між пристроями через ретрансляцію, довгий текст." : "Hello from the S3! How do you hear me? A long text to wrap over the lines.", false);
    step(200);
    check(oledui::s_view == oledui::V_THREAD && oledui::s_thPeer == chat::ALL && oledui::s_thSel == 0 && !oledui::s_dark, "message: its chat, the newest card, screen on");
    snprintf(nm, sizeof(nm), "%s_msg_channel", L); shot(nm); check(!clipped(), "message card fits");
    oledui::message(0x593bf937, chat::ALL, "SOS", true); step(200);
    check(oledui::s_view == oledui::V_SOS, "an SOS heard: its page");
    snprintf(nm, sizeof(nm), "%s_sos", L); shot(nm); check(!clipped(), "SOS page fits");
    press(); check(oledui::s_view == oledui::V_DRUM, "press: back to the drum");
    { char t[64] = "a\xE2\x80\x99" "b \xE2\x80\x94 c\xE2\x80\xA6 \xC2\xAB" "d\xC2\xBB e\xC2\xB7" "f"; oledui::punct(t);
      check(!strcmp(t, "a'b - c... \"d\" e|f"), "typographic punctuation -> plain"); }

    // ---- pairing: the code shows over any page, even the keys question
    phonelink::g_st = phonelink::PAIRING; phonelink::g_pk = 48213; phonelink::g_seq++; step(200);
    oledui::draw(); check(oledui::u8g2.getStrWidth("048213") > 0, "pairing: the code page drawn");
    snprintf(nm, sizeof(nm), "%s_pairing", L); shot(nm);
    oledui::message(0x593bf937, chat::ALL, "x", false); step(200);
    check(oledui::s_view != oledui::V_THREAD, "a message during pairing keeps the code on screen");
    step(120000); check(!oledui::s_dark, "pairing keeps the screen on");
    phonelink::g_st = phonelink::READY; phonelink::g_pk = 0; phonelink::g_seq++; step(200);
    snprintf(nm, sizeof(nm), "%s_bt_ready", L); shot(nm); check(!clipped(), "bt page fits");
    check(g_protects == 0, "nothing on this board ever writes the chip key");
    // ---- keys that do not open: two fresh 3 s holds erase
    ks::g_st = ks::FOREIGN; oledui::setMode(oledui::M_LOCK); step(300);
    snprintf(nm, sizeof(nm), "%s_lock", L); shot(nm); check(!clipped(), "lock page fits");
    g_btnDown = true; step(1500); g_btnDown = false; step(200);
    check(oledui::s_mode == oledui::M_LOCK, "1.5 s hold on LOCK: nothing");
    g_btnDown = true; step(3200); g_btnDown = false; step(200);
    check(oledui::s_mode == oledui::M_WIPE && g_wipes == 0, "3 s hold: the erase question, nothing erased");
    snprintf(nm, sizeof(nm), "%s_wipe", L); shot(nm); check(!clipped(), "wipe page fits");
    press(); check(oledui::s_mode == oledui::M_LOCK && g_wipes == 0, "press = no");
    g_btnDown = true; step(3200); g_btnDown = false; step(200);
    g_btnDown = true; step(3200); g_btnDown = false; step(200);
    check(g_wipes == 1, "two 3 s holds: erased");
    ks::g_hmac = true; oledui::setMode(oledui::M_LOCK); step(300);
    snprintf(nm, sizeof(nm), "%s_lock_hmac", L); shot(nm); check(!clipped(), "hmac lock page fits");
    press(); check(g_restarts == 1, "chip key did not answer: press = restart");
    // radio off page, BT off page
    oledui::setMode(oledui::M_PAGES);
  }
  printf("[heltec sim] %d checks, %d failed\n", g_checks, g_fails);
  return g_fails ? 1 : 0;
}
