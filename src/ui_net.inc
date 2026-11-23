// ============================================================
//  ui_net.inc  -  MENU > ORLYK: the anonymous chat over the internet, on the device
//
//  One screen (SCR_NET) with modes:
//    LIST    on / off, INVITE, ADD BY CODE, the contacts, the rhythm, the server
//    INVITE  the 12-character code (+ QR) for the other person, the time it stays valid
//    JOIN    typing their code (CardKB, or the knob over the code alphabet), then waiting
//    VERIFY  the safety number of a new contact: the same on both screens = nobody in the middle
//    THREAD  the conversation; texts typed on the CardKB
//  The logic is in orlyk.cpp / src/orlyk; every engine call goes through orlyk::Lock.
// ============================================================

namespace os {
namespace net {

enum Mode : uint8_t { LIST, INVITE, JOIN, VERIFY, THREAD };
Mode     s_mode = LIST;
int      s_sel = 0, s_top = 0;                 // LIST: the chosen row, the first row shown
uint32_t s_cid = 0;                            // VERIFY / THREAD: the contact
char     s_code[16] = "";                      // JOIN: what was typed (12 code characters, no dashes)
int      s_pick = 0;                           // JOIN: the knob's place in ABC (+ DEL, OK)
bool     s_joinGo = false;                     // JOIN: the code went out (waiting for the other side)
bool     s_picked = false;                     // JOIN: the picker was moved (arrows / knob) since the last typed letter
char     s_name[24] = "";                      // VERIFY: the name for the contact
int      s_vf = 0;                             // VERIFY: 0 SAME, 1 DIFFERENT
uint32_t s_arm = 0;                            // a "press again" button (3 s)
char     s_draft[sn::MAX_TEXT + 1] = "";       // THREAD: the text being typed
int      s_pos = -1;                           // THREAD: 0 DELETE, 1 NUMBER, 2.. the messages, last = the input row
int      s_scroll = 0;
char     s_note[64] = ""; uint32_t s_noteT = 0;
uint32_t s_seenSeq = 0, s_drawT = 0;           // main.cpp redraws on a change / every half second

const char ABC[] = "0123456789ABCDEFGHJKMNPQRSTVWXYZ";   // Crockford base32 (no I L O U)
constexpr int NABC = 32, P_DEL = 32, P_OK = 33, NPICK = 34;

void note(const char* m) { snprintf(s_note, sizeof(s_note), "%s", m); s_noteT = millis(); }
bool noteOn() { return s_note[0] && millis() - s_noteT < 4000; }

const char* linkText() {
  if (!orlyk::ready()) return L("no memory", "немає пам'яті");
  switch (orlyk::link()) {
    case orlyk::L_OFF:        return L("off", "вимкнено");
    case orlyk::L_NO_WIFI:    return L("no Wi-Fi / phone", "немає Wi-Fi/телефона");
    case orlyk::L_NO_STORE:   return L("NO CARD", "НЕМАЄ КАРТКИ");
    case orlyk::L_CONNECTING: return L("connecting", "з'єднання");
    case orlyk::L_ONLINE:     return L("online", "онлайн");
    case orlyk::L_PHONE:      return L("online via phone", "онлайн через телефон");
    default:                    return L("server error", "помилка сервера");
  }
}
bool linkBad() { orlyk::Link l = orlyk::link(); return l == orlyk::L_NO_STORE || l == orlyk::L_ERROR; }
void nameOf(const sn::ContactView& v, char* o, int n) {
  if (v.name[0]) snprintf(o, n, "%s", v.name);
  else snprintf(o, n, "%s %u", L("CONTACT", "КОНТАКТ"), (unsigned)v.id);
}
const char* host() {                            // the server without "https://"
  const char* r = orlyk::relay();
  return strncmp(r, "https://", 8) ? r : r + 8;
}

// ---------------------------------------------------------------- MENU row
void menuInfo(char* sub, char* right) {
  if (!orlyk::ready()) { snprintf(sub, 96, "%s", L("did not start: no memory", "не запустився: немає пам'яті")); snprintf(right, 8, "!"); return; }
  int unread = 0, n;
  { orlyk::Lock k; n = k.e.contactCount(); sn::ContactView v; for (int i = 0; i < n; i++) if (k.e.contactView(i, v)) unread += v.unread; }
  if (!orlyk::isOn()) snprintf(sub, 96, "%s", L("anonymous chat over the internet", "анонімний чат через інтернет"));
  else if (unread) snprintf(sub, 96, "%d %s \xC2\xB7 %s", unread, unread > 1 ? L("new messages", "нових повідомлень") : L("new message", "нове повідомлення"), linkText());
  else snprintf(sub, 96, "%s \xC2\xB7 %d %s", linkText(), n, L("contacts", "контактів"));
  if (!orlyk::isOn()) snprintf(right, 8, "%s", L("OFF", "ВИМК"));
  else if (unread) snprintf(right, 8, "%02d", unread > 99 ? 99 : unread);
  else snprintf(right, 8, "%s", orlyk::link() == orlyk::L_ONLINE || orlyk::link() == orlyk::L_PHONE ? "ON" : "..");
}

// ---------------------------------------------------------------- LIST
// rows: 0 ORLYK on/off, 1 INVITE, 2 ADD BY CODE, 3.. contacts, then RHYTHM, SERVER
constexpr int RH = 28, VIS = 6;
int rows(int nc) { return 3 + nc + 2; }

void open() { s_mode = LIST; s_sel = 0; s_top = 0; s_arm = 0; s_note[0] = 0; }

void row(int y, bool sel, const char* l, const char* r, uint16_t rc = DIM, uint16_t lc = FG) {
  cc(4, y, 300, RH - 3, 5, sel ? FG12 : BG, sel ? AC : DIM, sel ? 2 : 1);
  if (sel) txt("\xE2\x96\xB6", 10, y + 17, fS, AC);
  char b[48]; snprintf(b, sizeof(b), "%s", l); fit(b, 170, fM);
  txt(b, 22, y + 18, fM, sel ? AC : lc);
  char c[48]; snprintf(c, sizeof(c), "%s", r); fit(c, 110, fS);
  txt(c, 298, y + 17, fS, rc, 1);
}

void composeList() {
  bool on = orlyk::isOn();
  char st[40]; snprintf(st, sizeof(st), "%s", on ? linkText() : L("off", "вимкнено"));
  sub(title(), st);
  orlyk::Lock k;
  int nc = k.e.contactCount(), N = rows(nc);
  if (s_sel >= N) s_sel = N - 1;
  if (s_sel < s_top) s_top = s_sel;
  if (s_sel > s_top + VIS - 1) s_top = s_sel - VIS + 1;
  for (int j = 0; j < VIS; j++) {
    int i = s_top + j; if (i >= N) break;
    int y = CY0 + j * RH; bool sel = i == s_sel;
    char r[48];
    if (i == 0) {
      if (on) snprintf(r, sizeof(r), "%s \xC2\xB7 %s", L("ON", "УВІМК"), linkText()); else snprintf(r, sizeof(r), "%s", L("OFF \xC2\xB7 press = on", "ВИМКНЕНО"));
      row(y, sel, title(), r, on && !linkBad() ? FG : AC);
    } else if (i == 1) row(y, sel, L("+ INVITE", "+ ЗАПРОСИТИ"), L("show a code", "показати код"));
    else if (i == 2) row(y, sel, L("+ ADD BY CODE", "+ ДОДАТИ ЗА КОДОМ"), L("type their code", "ввести їхній код"));
    else if (i < 3 + nc) {
      sn::ContactView v; if (!k.e.contactView(i - 3, v)) continue;
      char nm[32]; nameOf(v, nm, sizeof(nm));
      if (!v.verified) row(y, sel, nm, L("! check the number", "! звірити номер"), AC);
      else if (v.unread) { snprintf(r, sizeof(r), "%s: %d", L("new", "нові"), v.unread); row(y, sel, nm, r, AC, AC); }
      else { char t[6]; hhmm(v.lastHeard, t); snprintf(r, sizeof(r), "%s %s", L("heard", "чути"), t); row(y, sel, nm, v.lastHeard ? r : "", DIM); }
    } else if (i == 3 + nc) { snprintf(r, sizeof(r), "%s %d s", L("every", "кожні"), orlyk::pace()); row(y, sel, L("RHYTHM", "РИТМ"), r); }
    else row(y, sel, L("SERVER", "СЕРВЕР"), host());
  }
  if (!nc && s_top == 0) txt(L("no contacts yet \xC2\xB7 INVITE or ADD BY CODE", "контактів ще немає \xC2\xB7 запросіть або додайте"), 160, CY0 + 6 * RH - 4, fS, DIM, 0);
  // scrollbar
  if (N > VIS) {
    int h = VIS * RH - 3, th = h * VIS / N;
    canvas.fillRect(310, CY0, 4, h, DIM35);
    canvas.fillRect(310, CY0 + s_top * (h - th) / (N - VIS), 4, th, FG);
  }
  const char* right = "";
  char e[64] = "";
  if (noteOn()) right = s_note;
  else if (on && linkBad()) { snprintf(e, sizeof(e), "%s", orlyk::linkError()); fit(e, 170, fS); right = e; }
  foot(L("\xE2\x96\xB2\xE2\x96\xBC SELECT  \xE2\x8F\x8E OPEN", "\xE2\x96\xB2\xE2\x96\xBC ВИБІР  \xE2\x8F\x8E ВІДКРИТИ"), right);
}

// ---------------------------------------------------------------- INVITE
QRCode s_qr; uint8_t s_qrBuf[160]; char s_qrText[24] = ""; bool s_qrOk = false;
void makeQr(const char* code) {
  if (s_qrOk && !strcmp(code, s_qrText)) return;
  snprintf(s_qrText, sizeof(s_qrText), "%s", code);
  s_qrOk = qrcode_initText(&s_qr, s_qrBuf, 2, ECC_MEDIUM, code) == 0;
}
void mmss(uint32_t ms, char* o, int n) { snprintf(o, n, "%u:%02u", (unsigned)(ms / 60000), (unsigned)(ms / 1000 % 60)); }

void startInvite() {
  if (!orlyk::isOn()) orlyk::setOn(true);              // a code needs the server
  char c[15];
  bool ok; { orlyk::Lock k; ok = k.e.inviteStart(c); }
  if (!ok) { buzzer::error(); note(L("12 contacts already: delete one", "уже 12 контактів: видаліть один")); s_mode = LIST; return; }
  s_mode = INVITE; s_arm = 0;
}
// a pairing finished: on to the safety number
void toVerify(uint32_t id) {
  s_cid = id; s_mode = VERIFY; s_vf = 0; s_arm = 0;
  orlyk::Lock k; int ci = k.e.contactIndex(id); sn::ContactView v;
  s_name[0] = 0;
  for (int i = 0; i < k.e.contactCount(); i++) if (k.e.contactView(i, v) && v.id == id) { snprintf(s_name, sizeof(s_name), "%s", v.name); break; }
  (void)ci;
  kbl::init();
}

void waitLine(int y, sn::PairState ps) {
  const char* s;
  if (!orlyk::isOn() || orlyk::link() == orlyk::L_OFF) s = L("switched off", "вимкнено");
  else if (orlyk::link() == orlyk::L_NO_WIFI) s = L("no Wi-Fi or phone: SETTINGS > BLUETOOTH", "немає Wi-Fi чи телефона: НАЛАШТ. > BLUETOOTH");
  else if (linkBad()) s = orlyk::linkError();
  else if (ps == sn::P_INVITE_WAIT) s = L("waiting for the other device...", "чекаю інший пристрій...");
  else if (ps == sn::P_JOIN_WAIT) s = L("connecting to them...", "з'єднуюсь...");
  else s = L("they answered: finishing...", "відповіли: завершую...");
  char b[64]; snprintf(b, sizeof(b), "%s", s); fit(b, 300, fS);
  txt(b, 160, y, fS, linkBad() || orlyk::link() == orlyk::L_NO_WIFI ? AC : FG, 0);
}

void composeInvite() {
  sn::PairState ps; uint32_t left, done = 0; char code[16];
  { orlyk::Lock k; ps = k.e.pairState(); left = k.e.pairLeftMs(); snprintf(code, sizeof(code), "%s", k.e.inviteCode()); if (ps == sn::P_DONE) done = k.e.pairContactId(); }
  if (ps == sn::P_DONE && done) { toVerify(done); buzzer::confirm(); return; }
  char t[16] = ""; if (ps != sn::P_FAILED && ps != sn::P_NONE) mmss(left, t, sizeof(t));
  sub(L("INVITE", "ЗАПРОСИТИ"), t);
  if (ps == sn::P_FAILED || ps == sn::P_NONE) {
    txt(L("NOBODY CAME", "НІХТО НЕ ПІДКЛЮЧИВСЯ"), 160, 100, fM, AC, 0);
    txt(L("the code is no longer valid", "код більше не діє"), 160, 122, fS, FG, 0);
    foot(L("\xE2\x8F\x8E NEW CODE", "\xE2\x8F\x8E НОВИЙ КОД"));
    return;
  }
  // the code, in three groups (what the other person types)
  txt(L("tell them this code:", "скажіть цей код:"), 8, 62, fS, DIM);
  canvas.setFont(fL); canvas.setTextSize(2); canvas.setTextDatum(textdatum_t::baseline_left); canvas.setTextColor(AC);
  char g[5];
  for (int i = 0; i < 3; i++) { memcpy(g, code + i * 5, 4); g[4] = 0; canvas.drawString(g, 24, 104 + i * 38); }
  canvas.setTextSize(1);
  { char b[40]; snprintf(b, sizeof(b), "%s %s >", L("they:", "у них:"), title()); fit(b, 160, fS); txt(b, 236, 178, fS, DIM, 0); }
  txt(L("ADD BY CODE", "ДОДАТИ ЗА КОДОМ"), 236, 191, fS, FG, 0);
  // QR: the web panel (and a phone) can read it
  makeQr(code);
  if (s_qrOk) {
    int ms = 4, w = s_qr.size * ms, x = 236 - w / 2, y = 60;
    canvas.fillRect(x - 4, y - 4, w + 8, w + 8, AC);
    for (int yy = 0; yy < s_qr.size; yy++) for (int xx = 0; xx < s_qr.size; xx++)
      if (qrcode_getModule(&s_qr, xx, yy)) canvas.fillRect(x + xx * ms, y + yy * ms, ms, ms, BG);
  }
  waitLine(206, ps);
  foot(L("works once \xC2\xB7 10 min", "діє один раз \xC2\xB7 10 хв"), noteOn() ? s_note : "");
}

// ---------------------------------------------------------------- JOIN
void startJoin() { s_mode = JOIN; s_code[0] = 0; s_pick = 0; s_joinGo = false; s_picked = true; s_arm = 0; }
bool joinSubmit() {
  if (strlen(s_code) != 12) { buzzer::error(); note(L("12 characters", "потрібно 12 символів")); return false; }
  if (!orlyk::isOn()) orlyk::setOn(true);
  bool ok; int why; { orlyk::Lock k; ok = k.e.joinStart(s_code); why = k.e.joinErr(); }
  if (!ok) {                                               // say which step said no
    buzzer::error();
    note(why == sn::Engine::J_CODE ? L("not a valid code", "невірний код")
       : why == sn::Engine::J_FULL ? L("already 12 contacts", "вже 12 контактів")
       : why == sn::Engine::J_INIT ? L("key error (own key)", "помилка ключа (власний ключ)")
       :                             L("key error (new key)", "помилка ключа (новий ключ)"));
    return false;
  }
  s_joinGo = true; buzzer::confirm(); return true;
}
// one character typed / chosen (lower case, I L O as the parser reads them)
void joinAdd(char c) {
  c = (char)toupper((unsigned char)c);
  if (c == 'O') c = '0';
  if (c == 'I' || c == 'L') c = '1';
  if (!strchr(ABC, c) || !c) return;
  int l = strlen(s_code); if (l >= 12) return;
  s_code[l] = c; s_code[l + 1] = 0;
  if (l + 1 == 12) s_pick = P_OK;
}

void composeJoin() {
  sn::PairState ps = sn::P_NONE; uint32_t left = 0, done = 0;
  if (s_joinGo) { orlyk::Lock k; ps = k.e.pairState(); left = k.e.pairLeftMs(); if (ps == sn::P_DONE) done = k.e.pairContactId(); }
  if (s_joinGo && ps == sn::P_DONE && done) { toVerify(done); buzzer::confirm(); return; }
  char t[16] = ""; if (s_joinGo && ps == sn::P_JOIN_WAIT) mmss(left, t, sizeof(t));
  sub(L("ADD BY CODE", "ДОДАТИ ЗА КОДОМ"), t);
  // the 12 cells
  for (int i = 0; i < 12; i++) {
    int x = 11 + i * 23 + (i / 4) * 12, y = 54;
    bool cur = !s_joinGo && i == (int)strlen(s_code);
    cc(x, y, 20, 26, 3, BG, cur ? AC : DIM, cur ? 2 : 1);
    if (i < (int)strlen(s_code)) { char c[2] = {s_code[i], 0}; canvas.setFont(fL); canvas.setTextDatum(textdatum_t::baseline_center); canvas.setTextColor(AC); canvas.drawString(c, x + 10, y + 20); }
  }
  if (s_joinGo) {
    if (ps == sn::P_FAILED || ps == sn::P_NONE) {
      txt(L("NO ANSWER", "НЕМАЄ ВІДПОВІДІ"), 160, 120, fM, AC, 0);
      txt(L("check the code: it works once, 10 min", "перевірте код: діє один раз, 10 хв"), 160, 142, fS, FG, 0);
      foot(L("\xE2\x8F\x8E TYPE AGAIN", "\xE2\x8F\x8E ВВЕСТИ ЗНОВУ"));
    } else {
      txt(L("the code went out", "код надіслано"), 160, 120, fM, FG, 0);
      waitLine(142, ps);
      foot(L("HOLD = CANCEL", "УТРИМАТИ = СКАСУВАТИ"));
    }
    return;
  }
  // the knob's picker: the chosen symbol big, its neighbours around it
  canvas.drawFastHLine(0, 96, W, DIM35);
  for (int d = -4; d <= 4; d++) {
    int p = ((s_pick + d) % NPICK + NPICK) % NPICK, x = 160 + d * 34;
    const char* s; char c[2] = {0, 0};
    if (p < NABC) { c[0] = ABC[p]; s = c; } else s = p == P_DEL ? (d == 0 ? "<" : "\xE2\x97\x80") : "OK";
    if (d == 0) { cc(x - 16, 110, 32, 34, 5, FG20, AC, 2); canvas.setFont(fL); canvas.setTextDatum(textdatum_t::baseline_center); canvas.setTextColor(AC); canvas.drawString(s, x, 134); }
    else txt(s, x, 132, fM, abs(d) > 2 ? DIM : FG, 0);
  }
  txt(L("knob: choose \xC2\xB7 press: add", "крутити: вибір \xC2\xB7 натиск: додати"), 160, 166, fS, DIM, 0);
  txt(keyboard::present() ? L("or type it on the keyboard", "або наберіть на клавіатурі") : L("(a CardKB keyboard is quicker)", "(з клавіатурою CardKB швидше)"), 160, 180, fS, DIM, 0);
  foot(strlen(s_code) == 12 ? L("\xE2\x8F\x8E on OK = CONNECT", "\xE2\x8F\x8E на OK = З'ЄДНАТИ") : L("\xE2\x96\xB2\xE2\x96\xBC CHOOSE  \xE2\x8F\x8E ADD", "\xE2\x96\xB2\xE2\x96\xBC ВИБІР  \xE2\x8F\x8E ДОДАТИ"), noteOn() ? s_note : "");
}

// ---------------------------------------------------------------- VERIFY
void composeVerify() {
  sn::ContactView v; bool have = false;
  { orlyk::Lock k; for (int i = 0; i < k.e.contactCount(); i++) if (k.e.contactView(i, v) && v.id == s_cid) { have = true; break; } }
  if (!have) { s_mode = LIST; return; }
  char nm[32]; nameOf(v, nm, sizeof(nm));
  sub(L("SAFETY NUMBER", "НОМЕР БЕЗПЕКИ"), nm);
  txt(L("the same numbers on both screens?", "ті самі цифри на обох екранах?"), 160, 62, fS, FG, 0);
  char s[16]; sn::Engine::sasText(v.sas, s);
  canvas.setFont(fL); canvas.setTextSize(2); canvas.setTextDatum(textdatum_t::baseline_center); canvas.setTextColor(AC);
  char g[5];
  for (int i = 0; i < 3; i++) { memcpy(g, s + i * 5, 4); g[4] = 0; canvas.drawString(g, 58 + i * 102, 104); }
  canvas.setTextSize(1);
  txt(L("compare face to face or by a call", "звірте наживо або дзвінком"), 160, 122, fS, DIM, 0);
  // the name (CardKB)
  txt(L("NAME", "ІМ'Я"), 8, 146, fS, DIM);
  cc(46, 132, 270, 22, 4, BG, keyboard::present() ? FG : DIM);
  char shown[40]; snprintf(shown, sizeof(shown), "%s", s_name[0] ? s_name : (keyboard::present() ? L("type a name", "введіть ім'я") : nm));
  int tw = txt(shown, 52, 147, fS, s_name[0] ? AC : DIM);
  if (keyboard::present()) { if (s_name[0] && (millis() / 500) & 1) canvas.fillRect(54 + tw, 137, 5, 12, AC); kbl::tagBox(314, 132, 22); }
  // SAME / DIFFERENT
  bool armed = s_arm && millis() - s_arm < 3000;
  for (int b = 0; b < 2; b++) {
    int x = b ? 164 : 4; bool f = s_vf == b;
    cc(x, 168, 152, 30, 6, f ? FG30 : FG12, f ? AC : mix(DIM, AC, 0.4f), f ? 2 : 1);
    const char* l = b ? (armed ? L("AGAIN = DELETE", "ЩЕ РАЗ = ВИДАЛИТИ") : L("\xE2\x9C\x95 DIFFERENT", "\xE2\x9C\x95 РІЗНІ"))
                      : (v.verified ? L("\xE2\x9C\x93 SAVE", "\xE2\x9C\x93 ЗБЕРЕГТИ") : L("\xE2\x9C\x93 THE SAME", "\xE2\x9C\x93 ОДНАКОВІ"));
    txt(l, x + 76, 188, fM, f ? AC : FG, 0);
  }
  foot(v.verified ? L("checked earlier", "звірено раніше") : L("different = someone in the middle", "різні = хтось посередині"), noteOn() ? s_note : "");
}

// ---------------------------------------------------------------- THREAD
constexpr int TOP = 46, BOTTOM = 191, IY = 196, IH = 22, GAP = 6, COLS = 46, HEAD = 26;

void openThread(uint32_t id) { s_cid = id; s_mode = THREAD; s_draft[0] = 0; s_pos = -1; s_scroll = 0; s_arm = 0; kbl::init(); }

int bubbleH(const sn::Msg& m) {
  int st[8], ln[8]; int n = thread::wrap(m.text, COLS, st, ln, 8);
  return 8 + n * 13 + 13;
}
void meta(const sn::Msg& m, char* o, int n) {
  char t[6]; hhmm(m.unixT, t);
  if (!m.out) { snprintf(o, n, "%s", t); return; }
  switch (m.status) {
    case sn::M_QUEUED:    snprintf(o, n, "%s \xC2\xB7\xC2\xB7\xC2\xB7 %s", t, L("queued", "у черзі")); break;
    case sn::M_SENT:      snprintf(o, n, "%s \xE2\x9C\x93", t); break;
    case sn::M_DELIVERED: snprintf(o, n, "%s \xE2\x9C\x93\xE2\x9C\x93", t); break;
    default:              snprintf(o, n, "%s \xE2\x9C\x95 %s", t, L("not delivered", "не доставлено")); break;
  }
}
void bubble(const sn::Msg& m, int y, int h, bool sel) {
  int st[8], ln[8]; int n = thread::wrap(m.text, COLS, st, ln, 8);
  char mt[48]; meta(m, mt, sizeof(mt));
  canvas.setFont(fS);
  int maxc = 0;
  for (int k = 0; k < n; k++) { int c = 0; for (int i = 0; i < ln[k]; i++) if (((uint8_t)m.text[st[k] + i] & 0xC0) != 0x80) c++; if (c > maxc) maxc = c; }
  int w = maxc * 6 + 16, mw = strW(mt); if (w < mw + 16) w = mw + 16; if (w < 80) w = 80; if (w > 312) w = 312;
  int x = m.out ? 316 - w : 4;
  cc(x, y, w, h, 6, m.out ? FG12 : PN, sel ? AC : (m.out ? mix(DIM, AC, 0.3f) : DIM), sel ? 2 : 1);
  for (int k = 0; k < n; k++) {
    char line[200]; int ll = ln[k] < (int)sizeof(line) - 1 ? ln[k] : (int)sizeof(line) - 1;
    memcpy(line, m.text + st[k], ll); line[ll] = 0;
    txt(line, x + 8, y + 13 + k * 13, fS, m.out ? AC : FG);
  }
  txt(mt, m.out ? x + w - 8 : x + 8, y + h - 5, fS, m.out && m.status == sn::M_FAILED ? AC : DIM, m.out ? 1 : -1);
}

void composeThread() {
  orlyk::Lock k;
  sn::ContactView v; bool have = false;
  for (int i = 0; i < k.e.contactCount(); i++) if (k.e.contactView(i, v) && v.id == s_cid) { have = true; break; }
  if (!have) { s_mode = LIST; return; }
  if (v.unread) k.e.markRead(s_cid);
  char nm[32]; nameOf(v, nm, sizeof(nm));
  sub(nm, linkText());
  int n = k.e.msgCount(s_cid), IN = n + 2;
  if (s_pos < 0 || s_pos > IN) s_pos = IN;
  // the content, top to bottom: [DELETE | NUMBER] row, the messages; the input row stays below
  static int hs[sn::MAX_MSGS];
  int total = HEAD + GAP;
  for (int i = 0; i < n; i++) { sn::Msg m; hs[i] = k.e.msgGet(s_cid, i, m) ? bubbleH(m) : 20; total += hs[i] + GAP; }
  // keep the chosen item in view (s_scroll = px from the bottom of the content)
  if (s_pos == IN) s_scroll = 0;
  else {
    int below = 0;                                           // content under the chosen item
    int top, h;
    if (s_pos <= 1) { h = HEAD; for (int i = 0; i < n; i++) below += hs[i] + GAP; }
    else { int mi = s_pos - 2; h = hs[mi]; for (int i = mi + 1; i < n; i++) below += hs[i] + GAP; }
    int yb = BOTTOM + s_scroll - below; top = yb - h;
    if (yb > BOTTOM) s_scroll -= yb - BOTTOM;
    if (top < TOP) s_scroll += TOP - top;
    if (s_scroll < 0) s_scroll = 0;
  }
  canvas.setClipRect(0, TOP, W, BOTTOM - TOP);
  int y = BOTTOM + s_scroll;
  for (int i = n - 1; i >= 0 && y > TOP; i--) {
    y -= hs[i];
    if (y < BOTTOM) { sn::Msg m; if (k.e.msgGet(s_cid, i, m)) bubble(m, y, hs[i], s_pos == i + 2); }
    y -= GAP;
  }
  y -= HEAD;
  if (y + HEAD > TOP) {
    bool armed = s_arm && millis() - s_arm < 3000;
    cc(4, y, 150, HEAD - 4, 4, s_pos == 0 ? FG30 : BG, s_pos == 0 ? AC : DIM, s_pos == 0 ? 2 : 1);
    txt(armed ? L("AGAIN = DELETE", "ЩЕ РАЗ = ВИДАЛИТИ") : L("DELETE CONTACT", "ВИДАЛИТИ КОНТАКТ"), 79, y + 15, fS, s_pos == 0 ? AC : FG, 0);
    cc(162, y, 154, HEAD - 4, 4, s_pos == 1 ? FG30 : BG, s_pos == 1 ? AC : DIM, s_pos == 1 ? 2 : 1);
    txt(L("SAFETY NUMBER", "НОМЕР БЕЗПЕКИ"), 239, y + 15, fS, s_pos == 1 ? AC : FG, 0);
  }
  canvas.clearClipRect();
  if (!n) {
    txt(L("NO MESSAGES YET", "ЩЕ НЕМАЄ ПОВІДОМЛЕНЬ"), 160, 110, fM, DIM, 0);
    txt(L("end-to-end encrypted \xC2\xB7 the server keeps nothing", "наскрізне шифрування \xC2\xB7 сервер нічого не зберігає"), 160, 130, fS, DIM, 0);
  }
  // input row
  bool onIn = s_pos == IN;
  cc(4, IY, 240, IH, 5, BG, onIn ? AC : DIM);
  const char* tail = s_draft;
  int chars = 0; for (const char* q = s_draft; *q; q++) if (((uint8_t)*q & 0xC0) != 0x80) chars++;
  while (chars > 28) { tail++; while (((uint8_t)*tail & 0xC0) == 0x80) tail++; chars--; }
  char shown[200];
  if (s_draft[0]) snprintf(shown, sizeof(shown), "> %s%s", tail != s_draft ? "\xE2\x80\xA6" : "", tail);
  else snprintf(shown, sizeof(shown), "> %s", keyboard::present() ? L("type a message", "наберіть повідомлення") : L("needs a CardKB keyboard", "потрібна клавіатура CardKB"));
  int tw = txt(shown, 10, IY + 15, fS, s_draft[0] ? FG : DIM);
  if (s_draft[0] && (millis() / 500) & 1) canvas.fillRect(12 + tw, IY + 5, 5, 12, AC);
  kbl::tagBox(240, IY, IH);
  if (onIn) cc(248, IY, 68, IH, 5, FG30, AC, 2); else cc(248, IY, 68, IH, 5, FG12, mix(DIM, AC, 0.4f), 1);
  txt(L("SEND", "НАДІСЛ."), 282, IY + 16, fM, onIn ? AC : FG, 0);
  char pos[16] = ""; if (s_pos >= 2 && s_pos < IN) snprintf(pos, sizeof(pos), "%d / %d", s_pos - 1, n);
  if (noteOn()) foot(s_note, pos);
  else if (s_pos == 0) foot(L("\xE2\x8F\x8E twice = DELETE", "\xE2\x8F\x8E двічі = ВИДАЛИТИ"));
  else if (s_pos == 1) foot(L("\xE2\x8F\x8E SHOW", "\xE2\x8F\x8E ПОКАЗАТИ"));
  else if (s_pos < IN) foot(L("\xE2\x96\xB2\xE2\x96\xBC MESSAGES", "\xE2\x96\xB2\xE2\x96\xBC ПОВІДОМЛЕННЯ"), pos);
  else foot(L("\xE2\x8F\x8E SEND  \xE2\x96\xB2 MSGS", "\xE2\x8F\x8E НАДІСЛАТИ  \xE2\x96\xB2 ПОВІД."), keyboard::present() ? "TAB EN/UA" : "");
}

void sendDraft() {
  if (!s_draft[0]) { buzzer::error(); note(keyboard::present() ? L("type a message first", "спершу наберіть текст") : L("connect a CardKB keyboard", "підключіть клавіатуру CardKB")); return; }
  if (strlen(s_draft) > (size_t)sn::MAX_TEXT) { buzzer::error(); note(L("too long: 320 bytes at most", "задовго: до 320 байт")); return; }
  bool ok; { orlyk::Lock k; ok = k.e.send(s_cid, s_draft); }
  if (ok) { s_draft[0] = 0; s_scroll = 0; buzzer::confirm(); }
  else { buzzer::error(); note(L("not sent: the outbox is full", "не надіслано: черга повна")); }
}

// ---------------------------------------------------------------- the frame, the knob, the keys
void compose() {
  canvas.fillScreen(BG);
  hdr();
  if (!orlyk::ready()) {
    sub(title(), linkText());
    txt(L("DID NOT START", "НЕ ЗАПУСТИВСЯ"), 160, 110, fM, AC, 0);
    txt(L("not enough memory (PSRAM)", "не вистачило пам'яті (PSRAM)"), 160, 130, fS, FG, 0);
    foot("");
  } else for (int pass = 0; pass < 2; pass++) {
    Mode m0 = s_mode;
    switch (s_mode) {
      case INVITE: composeInvite(); break;
      case JOIN:   composeJoin(); break;
      case VERIFY: composeVerify(); break;
      case THREAD: composeThread(); break;
      default:     composeList(); break;
    }
    if (s_mode == m0) break;
    canvas.fillRect(0, SUB_Y, W, H - SUB_Y, BG);            // a pairing finished / the contact went: draw the new mode
  }
  s_seenSeq = orlyk::seq(); s_drawT = millis();
}
bool needsRedraw() { return orlyk::seq() != s_seenSeq || millis() - s_drawT >= 500; }

void step(int d) {
  switch (s_mode) {
    case LIST: { int nc; { orlyk::Lock k; nc = k.e.contactCount(); } int N = rows(nc); s_sel += d; if (s_sel < 0) s_sel = 0; if (s_sel >= N) s_sel = N - 1; break; }
    case JOIN: if (!s_joinGo) { s_pick = ((s_pick + d) % NPICK + NPICK) % NPICK; s_picked = true; } break;
    case VERIFY: s_vf = s_vf ? 0 : 1; s_arm = 0; break;
    case THREAD: { int n; { orlyk::Lock k; n = k.e.msgCount(s_cid); } int IN = n + 2; if (s_pos < 0) s_pos = IN;
      s_pos += d; if (s_pos < 0) s_pos = 0; if (s_pos > IN) s_pos = IN; s_arm = 0; break; }
    default: break;
  }
}

void press() {
  switch (s_mode) {
    case LIST: {
      int nc; uint32_t id = 0; bool ver = false;
      { orlyk::Lock k; nc = k.e.contactCount(); sn::ContactView v; if (s_sel >= 3 && s_sel < 3 + nc && k.e.contactView(s_sel - 3, v)) { id = v.id; ver = v.verified; } }
      if (s_sel == 0) { orlyk::setOn(!orlyk::isOn()); if (orlyk::isOn() && !wifinet::isConnected()) note(L("needs Wi-Fi with internet", "потрібен Wi-Fi з інтернетом")); }
      else if (s_sel == 1) startInvite();
      else if (s_sel == 2) startJoin();
      else if (id) { if (ver) openThread(id); else toVerify(id); }
      else if (s_sel == 3 + nc) { int p = orlyk::pace(); orlyk::setPace(p == 5 ? 15 : p == 15 ? 30 : 5); }
      else note(L("change it in the web panel", "змінюється у вебпанелі"));
      return;
    }
    case INVITE: {
      sn::PairState ps; { orlyk::Lock k; ps = k.e.pairState(); }
      if (ps == sn::P_FAILED || ps == sn::P_NONE) startInvite();
      return;
    }
    case JOIN: {
      if (s_joinGo) {
        sn::PairState ps; { orlyk::Lock k; ps = k.e.pairState(); }
        if (ps == sn::P_FAILED || ps == sn::P_NONE) { s_joinGo = false; s_pick = 0; }
        return;
      }
      if (s_pick == P_OK) { joinSubmit(); return; }
      if (s_pick == P_DEL) { int l = strlen(s_code); if (l) s_code[l - 1] = 0; return; }
      joinAdd(ABC[s_pick]);
      return;
    }
    case VERIFY: {
      if (s_vf == 0) {
        bool ok; { orlyk::Lock k; ok = k.e.verify(s_cid, s_name); }
        if (ok) { buzzer::confirm(); openThread(s_cid); }
        return;
      }
      if (s_arm && millis() - s_arm < 3000) {
        { orlyk::Lock k; k.e.remove(s_cid); }
        s_arm = 0; s_mode = LIST; s_sel = 0; buzzer::confirm(); note(L("contact deleted", "контакт видалено"));
      } else s_arm = millis();
      return;
    }
    case THREAD: {
      int n; { orlyk::Lock k; n = k.e.msgCount(s_cid); }
      if (s_pos == 0) {
        if (s_arm && millis() - s_arm < 3000) { { orlyk::Lock k; k.e.remove(s_cid); } s_arm = 0; s_mode = LIST; s_sel = 0; buzzer::confirm(); note(L("contact deleted", "контакт видалено")); }
        else s_arm = millis();
      } else if (s_pos == 1) toVerify(s_cid);
      else if (s_pos >= n + 2 || s_pos < 0) sendDraft();
      return;
    }
  }
}

// hold / Esc: true = it stayed on ORLYK
bool back() {
  switch (s_mode) {
    case LIST: return false;
    case INVITE: case JOIN: {
      orlyk::Lock k;
      if (k.e.pairState() != sn::P_DONE) k.e.pairCancel();
      s_mode = LIST; return true;
    }
    case VERIFY: s_mode = LIST; return true;               // an unchecked contact waits in the list (it cannot send yet)
    case THREAD: s_mode = LIST; return true;
  }
  return false;
}

// a CardKB key; true = it was taken (redraw)
bool onKey(uint8_t key) {
  if (key == keyboard::K_ESC) return false;
  switch (s_mode) {
    case JOIN:
      if (s_joinGo) return false;
      // Enter ('.' = the SICH-S3 keypad's Enter): after choosing with the arrows / knob it adds the chosen
      // symbol, like the knob's press (DEL / OK too); after typing the letters it connects (12 needed)
      if (key == keyboard::K_ENTER || key == '.') { if (s_picked || strlen(s_code) == 12) press(); else joinSubmit(); return true; }
      if (key == keyboard::K_BKSP || key == keyboard::K_DEL) { int l = strlen(s_code); if (l) s_code[l - 1] = 0; return true; }
      if (key == '-' || key == ' ') return true;
      if (keyboard::isPrintable(key)) { joinAdd((char)key); s_picked = false; return true; }
      return false;
    case VERIFY:
      if (key == keyboard::K_ENTER) { press(); return true; }
      if (key == '.') { if (kbl::dot(s_name, sizeof(s_name)) == 2) press(); return true; }
      return kbl::edit(s_name, sizeof(s_name), key);
    case THREAD:
      if (key == keyboard::K_UP || key == keyboard::K_DOWN || key == keyboard::K_LEFT || key == keyboard::K_RIGHT) return false;
      if (key == keyboard::K_ENTER) { s_pos = -1; sendDraft(); return true; }
      if (key == '.') { if (kbl::dot(s_draft, sizeof(s_draft)) == 2) { s_pos = -1; sendDraft(); } return true; }
      if (kbl::edit(s_draft, sizeof(s_draft), key)) { s_pos = -1; return true; }
      return false;
    default: return false;
  }
}

}  // namespace net
}  // namespace os
