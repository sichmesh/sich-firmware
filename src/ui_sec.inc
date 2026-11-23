// ============================================================
//  ui_sec.inc  -  the key store on the screen (keystore.h)
//
//  pinent : PIN / passphrase entry: knob = 0..9, <, OK; the CardKB types anything
//  lockui : the boot screen while the device is LOCKED (or its keys belong to another chip)
//  secui  : SETTINGS > SECURITY: bind to the chip, PIN, duress PIN, recovery code, erase everything
// ============================================================

namespace os {

// ================================================================ PIN entry
namespace pinent {
constexpr int MAXN = 64, WHEEL = 12;           // 0..9, "<" (delete), "OK"
char s_buf[MAXN + 1] = "";
int  s_n = 0, s_wheel = 0;
void wipeBuf(char* b, int n) { volatile char* v = b; for (int i = 0; i < n; i++) v[i] = 0; }
void clear() { wipeBuf(s_buf, sizeof(s_buf)); s_n = 0; s_wheel = 0; }
void add(char c) { if (s_n < MAXN) { s_buf[s_n++] = c; s_buf[s_n] = 0; } }
void del() { if (s_n > 0) s_buf[--s_n] = 0; }
void step(int d) { s_wheel = ((s_wheel + d) % WHEEL + WHEEL) % WHEEL; }
// 1 = OK pressed, 0 = edited
int press() { if (s_wheel < 10) add('0' + s_wheel); else if (s_wheel == 10) del(); else return 1; return 0; }
int key(uint8_t k) {
  if (k == keyboard::K_ENTER) return 1;
  if (k == keyboard::K_BKSP || k == keyboard::K_DEL) { del(); return 0; }
  if (keyboard::isPrintable(k)) add((char)k);
  return 0;
}
void draw(int y) {
  cc(4, y, 312, 30, 6, BG, AC, 2);
  char d[MAXN + 16] = ""; int n = s_n > 24 ? 24 : s_n;
  for (int i = 0; i < n; i++) strcat(d, "*");
  if (s_n > 24) { char c[12]; snprintf(c, sizeof(c), " %d", s_n); strcat(d, c); }
  int w = txt(d, 12, y + 21, fM, FG);
  if ((millis() / 500) & 1) canvas.fillRect(14 + w, y + 8, 7, 15, AC);
  for (int i = 0; i < WHEEL; i++) {
    int x = 4 + i * 26; bool on = i == s_wheel;
    cc(x, y + 38, 24, 26, 4, on ? FG12 : BG, on ? AC : DIM, on ? 2 : 1);
    char l[4]; if (i < 10) snprintf(l, sizeof(l), "%d", i); else snprintf(l, sizeof(l), "%s", i == 10 ? "<" : "OK");
    txt(l, x + 12, y + 56, i == 11 ? fS : fM, on ? AC : FG, 0);
  }
}
}  // namespace pinent

// ================================================================ LOCKED (boot)
namespace lockui {
const char* s_msg = nullptr;
bool     s_busy = false;
uint32_t s_wipeArm = 0;
int      s_newMsg = 0, s_sos = 0;             // heard while locked (nothing personal is shown)
void open() { pinent::clear(); s_msg = nullptr; s_busy = false; s_wipeArm = 0; }
void compose() {
  canvas.fillScreen(BG);
  hdr();
  const ks::State st = ks::state();
  if (st == ks::FOREIGN || st == ks::BROKEN) {
    sub(L("KEYS NOT USABLE", "КЛЮЧІ НЕДОСТУПНІ"));
    txt(st == ks::BROKEN ? L("the key records are damaged", "записи ключів пошкоджені")
        : ks::hmacError() ? L("the chip key did not answer", "ключ чипа не відповів")
        : L("these keys belong to another chip", "ці ключі з іншого чипа"), 160, 92, fM, AC, 0);
    txt(L("HOLD: restart and try again", "УТРИМАТИ: перезапустити і спробувати ще"), 160, 120, fS, FG, 0);
    txt(L("ERASE: the device starts as new", "СТЕРТИ: пристрій почне як новий"), 160, 138, fS, FG, 0);
    bool arm = s_wipeArm && millis() - s_wipeArm < 3000;
    foot(arm ? L("\xE2\x8F\x8E AGAIN = ERASE", "\xE2\x8F\x8E ЩЕ РАЗ = СТЕРТИ") : L("\xE2\x8F\x8E ERASE   HOLD = RESTART", "\xE2\x8F\x8E СТЕРТИ   УТРИМ. = ПЕРЕЗАПУСК"), "", false);
    return;
  }
  sub(L("LOCKED", "ЗАБЛОКОВАНО"), ks::chipBound() ? "PIN" : L("PASSPHRASE", "ФРАЗА"));
  if (s_busy) { txt(L("CHECKING\xE2\x80\xA6", "ПЕРЕВІРКА\xE2\x80\xA6"), 160, 120, fL, AC, 0); foot("", "", false); return; }
  pinent::draw(60);
  char b[64];
  uint32_t w = ks::waitMs();
  if (w) { snprintf(b, sizeof(b), "%s %u %s", L("wait", "зачекайте"), (unsigned)((w + 999) / 1000), L("s", "с")); txt(b, 160, 148, fM, AC, 0); }
  else if (s_msg) txt(s_msg, 160, 148, fM, AC, 0);
  if (ks::fails() > 0) {
    int left = ks::MAX_FAILS - ks::fails(); if (left < 0) left = 0;
    snprintf(b, sizeof(b), "%s %d", L("tries left before erasing:", "спроб до стирання:"), left);
    txt(b, 160, 168, fS, left <= 3 ? AC : DIM, 0);
  }
  if (s_newMsg || s_sos) {
    snprintf(b, sizeof(b), "%s%s %d", s_sos ? "SOS! " : "", L("new messages:", "нових повідомлень:"), s_newMsg);
    txt(b, 160, 190, fS, s_sos ? AC : FG, 0);
  }
  foot(L("\xE2\x8F\x8E DIGIT / OK   HOLD = <", "\xE2\x8F\x8E ЦИФРА / OK   УТРИМ. = <"), "", false);
}
void tryNow() {
  if (!pinent::s_n) return;
  if (ks::waitMs()) { buzzer::error(); return; }
  s_busy = true; compose(); present();
  int r = ks::unlock(pinent::s_buf);              // T_OK restarts the device here
  pinent::clear(); s_busy = false;
  if (r == ks::T_WRONG) { s_msg = L("wrong", "неправильно"); buzzer::error(); }
  else if (r == ks::T_WAIT) { s_msg = nullptr; buzzer::error(); }
  else if (r == ks::T_ERROR) { s_msg = L("error: try again", "помилка: спробуйте ще"); buzzer::error(); }
}
// the knob / keys while locked
void press() {
  const ks::State st = ks::state();
  if (st == ks::FOREIGN || st == ks::BROKEN) {
    if (s_wipeArm && millis() - s_wipeArm < 3000) { ks::wipe(); return; }
    s_wipeArm = millis(); return;
  }
  if (pinent::press() == 1) tryNow();
}
void back() {
  const ks::State st = ks::state();
  if (st == ks::FOREIGN || st == ks::BROKEN) { delay(200); ESP.restart(); return; }   // a glitch of the chip key: try again
  pinent::del();
}
void step(int d) { pinent::step(d); }
void key(uint8_t k) { if (pinent::key(k) == 1) tryNow(); }
}  // namespace lockui

// ================================================================ SETTINGS > SECURITY
namespace secui {
enum Mode { LIST, CONSENT, PIN1, PIN2, RC, WIPE, MSG };
enum Act { A_BIND, A_PIN, A_NOPIN, A_DUR, A_NODUR, A_WIPE, A_N };
Mode s_mode = LIST;
int  s_sel = 0;
int  s_act[A_N]; int s_actN = 0;
int  s_flow = A_PIN;                    // what PIN1/PIN2/CONSENT are for
char s_p1[pinent::MAXN + 1] = "";
char s_rc[ks::RC_DIGITS + 1] = "";
const char* s_msg = "";
uint32_t s_wipeArm = 0;
bool s_duressLost = false;
// the first start: the offer to bind the device key to the chip comes by itself, once (a copy of the flash of an
// unbound device makes a twin of it: same identity, same counters). "Later" = SETTINGS > SECURITY.
bool s_first = false, s_firstDone = false;
bool askedBefore() { Preferences p; p.begin("sec", true); bool a = p.getBool("asked", false); p.end(); return a; }
void markAsked() { Preferences p; p.begin("sec", false); p.putBool("asked", true); p.end(); }

const char* stateText() {
  if (ks::state() == ks::PLAIN) return L("not protected", "не захищено");
  if (ks::chipBound() && ks::pinSet()) return L("chip + PIN", "чип + PIN");
  if (ks::chipBound()) return L("bound to the chip", "прив'язано до чипа");
  return L("passphrase", "фраза");
}
void value(char* v) { snprintf(v, 96, "%s", stateText()); }      // SETTINGS row
void build() {
  s_actN = 0;
  if (!ks::chipBound() && !ks::pinSet() && ks::chipKey() == 0) s_act[s_actN++] = A_BIND;
  s_act[s_actN++] = A_PIN;
  if (ks::pinSet() && ks::chipBound()) s_act[s_actN++] = A_NOPIN;
  if (ks::pinSet()) s_act[s_actN++] = A_DUR;
  if (ks::duressSet()) s_act[s_actN++] = A_NODUR;
  s_act[s_actN++] = A_WIPE;
  if (s_sel >= s_actN) s_sel = s_actN - 1;
}
const char* actName(int a) {
  switch (a) {
    case A_BIND:  return L("BIND TO THIS CHIP", "ПРИВ'ЯЗАТИ ДО ЧИПА");
    case A_PIN:   return ks::pinSet() ? L("CHANGE PIN", "ЗМІНИТИ PIN") : L("SET PIN", "ВСТАНОВИТИ PIN");
    case A_NOPIN: return L("REMOVE PIN", "ПРИБРАТИ PIN");
    case A_DUR:   return ks::duressSet() ? L("CHANGE DURESS PIN", "ЗМІНИТИ ТРИВОЖНИЙ PIN") : L("DURESS PIN", "ТРИВОЖНИЙ PIN");
    case A_NODUR: return L("REMOVE DURESS PIN", "ПРИБРАТИ ТРИВОЖНИЙ PIN");
    default:      return L("ERASE EVERYTHING", "СТЕРТИ ВСЕ");
  }
}
const char* actInfo(int a) {
  switch (a) {
    case A_BIND:  return L("a copy of the memory is useless elsewhere", "копія пам'яті марна на іншому пристрої");
    case A_PIN:   return ks::chipKey() == -1 ? L("12+ characters", "12+ символів") : L("6+ digits", "6+ цифр");
    case A_NOPIN: return L("opens by itself on this chip", "відкривається сам на цьому чипі");
    case A_DUR:   return L("typed instead of the PIN: erases silently", "замість PIN: тихо стирає все");
    case A_NODUR: return "";
    default:      return L("keys, chats, settings", "ключі, чати, налаштування");
  }
}
void open() { s_first = false; s_mode = LIST; s_sel = 0; build(); pinent::clear(); pinent::wipeBuf(s_p1, sizeof(s_p1)); pinent::wipeBuf(s_rc, sizeof(s_rc)); }
// at start: true = show the offer now (not protected, the chip key slot is free, not asked before)
bool firstAsk() { return ks::state() == ks::PLAIN && ks::chipKey() == 0 && !askedBefore(); }
void openFirst() { open(); s_first = true; s_firstDone = false; s_flow = A_BIND; s_mode = CONSENT; }
bool firstDone() { bool d = s_firstDone; s_firstDone = false; return d; }    // the first-start offer is over: home
void done() { pinent::clear(); pinent::wipeBuf(s_p1, sizeof(s_p1)); }
const char* errText(int e) {
  switch (e) {
    case ks::E_SHORT: return ks::chipKey() == -1 ? L("at least 12 characters", "щонайменше 12 символів") : L("at least 6 digits", "щонайменше 6 цифр");
    case ks::E_BURN:  return L("could not write the chip key", "не вдалося записати ключ у чип");
    case ks::E_CHIP:  return L("the chip key is not usable", "ключ чипа недоступний");
    case ks::E_WRITE: return L("could not write to the memory", "помилка запису в пам'ять");
    case ks::E_SAME:  return L("must differ from the PIN", "має відрізнятися від PIN");
    case ks::E_MEM:   return L("not enough memory", "бракує пам'яті");
    case ks::E_CODE:  return L("24 digits are taken by the recovery code", "24 цифри зайняті кодом відновлення");
    default:          return L("did not work", "не вдалося");
  }
}
void busy(const char* t) {
  canvas.fillScreen(BG); hdr(); sub(L("SECURITY", "ЗАХИСТ"));
  txt(t, 160, 120, fL, AC, 0); foot("", "", false); present();
}
// run the chosen change; PIN1 holds the new PIN (or "")
void run(bool bind) {
  busy(L("PLEASE WAIT\xE2\x80\xA6", "ЗАЧЕКАЙТЕ\xE2\x80\xA6"));
  int e;
  if (s_flow == A_DUR || s_flow == A_NODUR) {
    e = ks::setDuress(s_flow == A_NODUR ? "" : s_p1);
    done(); build();
    s_msg = e ? errText(e) : L("done", "готово"); s_mode = MSG; return;
  }
  const bool hadDuress = ks::duressSet();
  e = ks::protect(bind, s_flow == A_NOPIN ? "" : s_p1, s_rc);
  done(); build();
  if (e) { s_msg = errText(e); s_mode = MSG; buzzer::error(); return; }
  s_duressLost = hadDuress;                                 // a new salt: the duress PIN has to be set again
  buzzer::confirm(); s_mode = RC;                           // a new recovery code every time: show it once
}
void compose() {
  canvas.fillScreen(BG);
  hdr();
  sub(L("SECURITY", "ЗАХИСТ"), stateText());
  if (s_mode == LIST) {
    for (int i = 0; i < s_actN; i++) {
      int y = 47 + i * 34; bool on = i == s_sel;
      cc(4, y, 312, 31, 5, on ? FG12 : BG, on ? AC : DIM, on ? 2 : 1);
      txt(actName(s_act[i]), 12, y + 14, fM, on ? AC : (s_act[i] == A_WIPE ? AC : FG));
      char t[64]; snprintf(t, sizeof(t), "%s", actInfo(s_act[i])); fit(t, 290, fS);
      txt(t, 12, y + 27, fS, DIM);
    }
    foot(L("\xE2\x96\xB2\xE2\x96\xBC SELECT  \xE2\x8F\x8E OPEN", "\xE2\x96\xB2\xE2\x96\xBC ВИБІР  \xE2\x8F\x8E ВІДКРИТИ"));
  } else if (s_mode == CONSENT && s_first) {
    txt(L("Protect this device's keys?", "Захистити ключі пристрою?"), 160, 64, fM, FG, 0);
    txt(L("a key is written into the chip: IRREVERSIBLE", "ключ записується в чип: НЕЗВОРОТНО"), 160, 92, fS, AC, 0);
    txt(L("a copy of the memory is useless elsewhere", "копія пам'яті марна на іншому пристрої"), 160, 112, fS, FG, 0);
    txt(L("USB / web flashing keep working", "прошивка через USB і веб працює далі"), 160, 130, fS, FG, 0);
    txt(L("later: SETTINGS > SECURITY", "пізніше: НАЛАШТУВАННЯ > ЗАХИСТ"), 160, 156, fS, DIM, 0);
    foot(L("\xE2\x8F\x8E YES   HOLD = LATER", "\xE2\x8F\x8E ТАК   УТРИМ. = ПІЗНІШЕ"));
  } else if (s_mode == CONSENT) {
    txt(L("Write a key into the chip?", "Записати ключ у чип?"), 160, 72, fM, FG, 0);
    txt(L("IRREVERSIBLE: one fuse block of the chip", "НЕЗВОРОТНО: одна комірка чипа"), 160, 98, fS, AC, 0);
    txt(L("USB / web flashing keep working", "прошивка через USB і веб працює далі"), 160, 118, fS, FG, 0);
    txt(L("the data cannot move to another board", "дані не перенести на іншу плату"), 160, 136, fS, FG, 0);
    foot(L("\xE2\x8F\x8E WRITE   HOLD = NO", "\xE2\x8F\x8E ЗАПИСАТИ   УТРИМ. = НІ"));
  } else if (s_mode == PIN1 || s_mode == PIN2) {
    const bool dur = s_flow == A_DUR;
    txt(s_mode == PIN1 ? (dur ? L("new duress PIN", "новий тривожний PIN") : L("new PIN", "новий PIN"))
                       : L("the same again", "ще раз те саме"), 6, 56, fS, DIM);
    pinent::draw(62);
    char t[64]; snprintf(t, sizeof(t), "%s", actInfo(A_PIN)); txt(t, 160, 150, fS, DIM, 0);
    if (ks::chipKey() == -1) txt(L("NOT BOUND TO THE CHIP: use a long phrase", "БЕЗ ПРИВ'ЯЗКИ ДО ЧИПА: довга фраза"), 160, 168, fS, AC, 0);
    foot(L("\xE2\x8F\x8E DIGIT / OK   HOLD = BACK", "\xE2\x8F\x8E ЦИФРА / OK   УТРИМ. = НАЗАД"));
  } else if (s_mode == RC) {
    txt(L("RECOVERY CODE", "КОД ВІДНОВЛЕННЯ"), 160, 58, fM, AC, 0);
    char g[40]; snprintf(g, sizeof(g), "%.4s %.4s %.4s", s_rc, s_rc + 4, s_rc + 8);
    txt(g, 160, 94, fL, FG, 0);
    snprintf(g, sizeof(g), "%.4s %.4s %.4s", s_rc + 12, s_rc + 16, s_rc + 20);
    txt(g, 160, 124, fL, FG, 0);
    txt(L("write it down, keep it apart from the device", "запишіть і зберігайте окремо від пристрою"), 160, 156, fS, FG, 0);
    txt(L("opens it instead of the PIN; shown once", "відкриває замість PIN; показується один раз"), 160, 172, fS, DIM, 0);
    foot(L("\xE2\x8F\x8E WRITTEN DOWN", "\xE2\x8F\x8E ЗАПИСАВ"), "", false);
  } else if (s_mode == WIPE) {
    txt(L("Erase everything?", "Стерти все?"), 160, 84, fL, AC, 0);
    txt(L("keys, chats, contacts, settings", "ключі, чати, контакти, налаштування"), 160, 112, fS, FG, 0);
    bool arm = s_wipeArm && millis() - s_wipeArm < 3000;
    foot(arm ? L("\xE2\x8F\x8E AGAIN = ERASE", "\xE2\x8F\x8E ЩЕ РАЗ = СТЕРТИ") : L("\xE2\x8F\x8E ERASE   HOLD = NO", "\xE2\x8F\x8E СТЕРТИ   УТРИМ. = НІ"));
  } else {
    txt(s_msg, 160, 110, fM, AC, 0);
    foot(L("\xE2\x8F\x8E OK", "\xE2\x8F\x8E OK"));
  }
}
void step(int d) {
  if (s_mode == LIST) { s_sel = s_sel + d < 0 ? 0 : (s_sel + d >= s_actN ? s_actN - 1 : s_sel + d); return; }
  if (s_mode == PIN1 || s_mode == PIN2) pinent::step(d);
}
void pinDone() {
  if (s_mode == PIN1) { memcpy(s_p1, pinent::s_buf, sizeof(s_p1)); pinent::clear(); s_mode = PIN2; return; }
  const bool same = strcmp(s_p1, pinent::s_buf) == 0;
  pinent::clear();
  if (!same) { done(); s_msg = L("the two do not match", "не збігаються"); s_mode = MSG; buzzer::error(); return; }
  if (s_flow == A_PIN && !ks::chipBound() && ks::chipKey() == 0) { s_mode = CONSENT; return; }   // first: the chip key (asked)
  run(false);
}
void press() {
  switch (s_mode) {
    case LIST: {
      s_flow = s_act[s_sel];
      if (s_flow == A_BIND) s_mode = CONSENT;
      else if (s_flow == A_PIN || s_flow == A_DUR) { pinent::clear(); s_mode = PIN1; }
      else if (s_flow == A_NOPIN || s_flow == A_NODUR) { done(); run(false); }
      else { s_wipeArm = 0; s_mode = WIPE; }
      return;
    }
    case CONSENT:
      if (s_first) markAsked();
      run(true);
      if (s_first && s_mode == MSG) s_first = false;            // it failed: the message, then the list
      return;
    case PIN1: case PIN2: if (pinent::press() == 1) pinDone(); return;
    case RC:
      pinent::wipeBuf(s_rc, sizeof(s_rc)); build();
      if (s_duressLost) { s_duressLost = false; s_msg = L("set the duress PIN again", "встановіть тривожний PIN ще раз"); s_mode = MSG; }
      else if (s_first) { s_first = false; s_firstDone = true; s_mode = LIST; }   // the first-start offer: back home
      else s_mode = LIST;
      return;
    case WIPE:
      if (s_wipeArm && millis() - s_wipeArm < 3000) { busy(L("ERASING\xE2\x80\xA6", "СТИРАННЯ\xE2\x80\xA6")); ks::wipe(); return; }
      s_wipeArm = millis(); return;
    default: s_mode = LIST; build(); return;
  }
}
void key(uint8_t k) { if ((s_mode == PIN1 || s_mode == PIN2) && pinent::key(k) == 1) pinDone(); }
// hold / Esc: false = leave the page
bool back() {
  if (s_mode == CONSENT && s_first) { markAsked(); s_first = false; s_firstDone = true; return false; }   // "later"
  if (s_mode == LIST) return false;
  if (s_mode == RC) return true;                      // the code is shown until it is confirmed
  done(); s_mode = LIST; build(); return true;
}
bool typing() { return s_mode == PIN1 || s_mode == PIN2; }

}  // namespace secui
}  // namespace os
namespace os { namespace settings { void secValue(char* v) { secui::value(v); } } }
