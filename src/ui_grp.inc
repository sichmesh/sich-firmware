// ============================================================
//  ui_grp.inc  -  SETTINGS > SICH NETWORK: who we are in the network, joining, certificates (spec 10)
//
//  LIST  : INVITE (an 8-digit code for 10 min) / JOIN (another network) / CONFIRM A MEMBER (founder, admin) /
//          MAKE ADMIN (founder) / EXCLUDE (founder: a new network secret without that device) / NEW NETWORK
//  CODE  : the new device types the inviter's 8 digits (the wheel or the keys)
//  JOIN  : invite: the code and the time left -> done (who joined, its fingerprint) / why not
//          join: looking for the inviter -> receiving the network -> done / why not
//  PEERS : the nodes to certify -> SURE: its name and 64-bit fingerprint, read out against the one on the other
//          device's LIST page before pressing again; the certificate goes to that key (not to a node id)
// ============================================================

namespace os {
namespace grpui {
enum Mode { LIST, ARM, CODE, JOIN, PEERS, SURE, MSG };
enum Act { A_INVITE, A_JOIN, A_CONFIRM, A_ADMIN, A_EXCLUDE, A_NEW, A_N };
Mode s_mode = LIST;
int  s_sel = 0, s_act[A_N], s_actN = 0, s_flow = A_INVITE;
uint32_t s_arm = 0;
const char* s_msg = "";
char s_code[join::CODE_LEN + 1] = ""; int s_codeN = 0, s_wheel = 0;   // CODE: the digits typed, the wheel (0..9, <, OK)
uint32_t s_peer[64]; uint8_t s_peerEd[64][32]; bool s_peerDup[64]; int s_peerN = 0, s_peerSel = 0;

const char* roleName(uint8_t r) {
  switch (r) {
    case mid::ROLE_FOUNDER: return L("FOUNDER", "ЗАСНОВНИК");
    case mid::ROLE_ADMIN:   return L("ADMIN", "АДМІН");
    case mid::ROLE_MEMBER:  return L("MEMBER", "УЧАСНИК");
    default:                return L("NOT CONFIRMED", "НЕ ПІДТВЕРДЖЕНО");
  }
}
void value(char* v) {                                         // SETTINGS row
  if (!mid::ready()) { snprintf(v, 96, "%s", L("locked", "заблоковано")); return; }
  snprintf(v, 96, "%s \xC2\xB7 %s", mid::netName(), mid::outMe() ? L("EXCLUDED", "ВИКЛЮЧЕНО") : roleName(mid::myRole()));
}
void build() {
  s_actN = 0;
  if (!mid::ready()) return;
  if (mid::myRole() >= mid::ROLE_MEMBER) s_act[s_actN++] = A_INVITE;
  s_act[s_actN++] = A_JOIN;
  if (mid::myRole() >= mid::ROLE_ADMIN) s_act[s_actN++] = A_CONFIRM;
  if (mid::myRole() == mid::ROLE_FOUNDER) { s_act[s_actN++] = A_ADMIN; s_act[s_actN++] = A_EXCLUDE; }
  s_act[s_actN++] = A_NEW;
  if (s_sel >= s_actN) s_sel = s_actN ? s_actN - 1 : 0;
}
const char* actName(int a) {
  switch (a) {
    case A_INVITE:  return L("INVITE", "ЗАПРОСИТИ");
    case A_JOIN:    return L("JOIN A NETWORK", "ПРИЄДНАТИСЯ ДО МЕРЕЖІ");
    case A_CONFIRM: return L("CONFIRM A MEMBER", "ПІДТВЕРДИТИ УЧАСНИКА");
    case A_ADMIN:   return L("MAKE ADMIN", "ЗРОБИТИ АДМІНОМ");
    case A_EXCLUDE: return L("EXCLUDE", "ВИКЛЮЧИТИ");
    default:        return L("NEW NETWORK", "НОВА МЕРЕЖА");
  }
}
const char* actInfo(int a) {
  switch (a) {
    case A_INVITE:  return L("8 digits, 10 minutes", "8 цифр, 10 хвилин");
    case A_JOIN:    return L("this network is left", "поточну мережу буде залишено");
    case A_CONFIRM: return L("a device with no certificate", "пристрій без посвідчення");
    case A_ADMIN:   return L("may confirm members", "зможе підтверджувати учасників");
    case A_EXCLUDE: return L("a new network key without it", "новий ключ мережі без нього");
    default:        return L("this network is left", "поточну мережу буде залишено");
  }
}
// the nodes to certify: no certificate (confirm) / members (make admin)
void collect() {
  s_peerN = 0; s_peerSel = 0;
  const uint8_t want = s_flow == A_ADMIN ? mid::ROLE_MEMBER : mid::ROLE_NONE;
  {
    mid::Lock l;
    for (int i = 0; i < mid::peerCount() && s_peerN < 64; i++) {
      mid::Peer* p = mid::peerAt(i);
      if (p && (s_flow == A_EXCLUDE ? p->role != mid::ROLE_FOUNDER : p->role == want)) { s_peer[s_peerN] = p->id; memcpy(s_peerEd[s_peerN], p->ed, 32); s_peerN++; }
    }
  }
  // the same name twice: marked (a copied name; the fingerprint tells them apart)
  static char nm[64][25];
  for (int i = 0; i < s_peerN; i++) { mesh::nodeName(s_peer[i], nm[i], sizeof(nm[i])); s_peerDup[i] = false; }
  for (int i = 0; i < s_peerN; i++) for (int j = 0; j < s_peerN; j++) if (i != j && !strcmp(nm[i], nm[j])) s_peerDup[i] = true;
}
// 16 hex digits (64 bits) of SHA-256(ed): the two people read it to each other before a certificate is given
// (32 bits could be ground by a member making keys)
void fingerprint(const uint8_t ed[32], char* out) {
  uint8_t h[32]; sec::sha256(ed, 32, h);
  snprintf(out, 24, "%02X%02X %02X%02X %02X%02X %02X%02X", h[0], h[1], h[2], h[3], h[4], h[5], h[6], h[7]);
}
void open() { s_mode = LIST; s_sel = 0; s_arm = 0; build(); }
bool live() { return s_mode == JOIN || s_mode == CODE; }       // redrawn on its own while joining (and the cursor)
bool typing() { return s_mode == CODE; }
void codeClear() { volatile char* v = s_code; for (int i = 0; i <= join::CODE_LEN; i++) v[i] = 0; s_codeN = 0; s_wheel = 0; }
void codeAdd(char c) { if (s_codeN < join::CODE_LEN && c >= '0' && c <= '9') { s_code[s_codeN++] = c; s_code[s_codeN] = 0; } }
void codeDel() { if (s_codeN > 0) s_code[--s_codeN] = 0; }
void codeGo() {
  if (s_codeN != join::CODE_LEN) { buzzer::error(); return; }
  const bool ok = join::start(mesh::ownerName(), s_code);
  codeClear();
  if (ok) s_mode = JOIN; else { s_msg = L("did not work", "не вдалося"); s_mode = MSG; }
}
void key(uint8_t k) {                                          // CODE: the keys type the digits
  if (k == keyboard::K_ENTER) { codeGo(); return; }
  if (k == keyboard::K_BKSP || k == keyboard::K_DEL) { codeDel(); return; }
  if (k >= '0' && k <= '9') codeAdd((char)k);
}
// "1234 5678"
void codeFmt(const char* c, char* out) { snprintf(out, 12, "%.4s %.4s", c, c + 4); }
void mmss(uint32_t s, char* out) { snprintf(out, 8, "%u:%02u", (unsigned)(s / 60), (unsigned)(s % 60)); }

void compose() {
  canvas.fillScreen(BG);
  hdr();
  sub(L("SICH NETWORK", "МЕРЕЖА SICH"), mid::ready() ? roleName(mid::myRole()) : "");
  char b[96];
  if (s_mode == LIST || s_mode == ARM) {
    if (!s_actN) { txt(L("locked", "заблоковано"), 160, 120, fM, DIM, 0); foot(""); return; }
    const int off = s_sel > 4 ? s_sel - 4 : 0;               // 5 rows on screen (the founder has 6)
    for (int i = off; i < s_actN && i < off + 5; i++) {
      int y = 47 + (i - off) * 34; bool on = i == s_sel;
      cc(4, y, 312, 31, 5, on ? FG12 : BG, on ? AC : DIM, on ? 2 : 1);
      txt(actName(s_act[i]), 12, y + 14, fM, on ? AC : FG);
      snprintf(b, sizeof(b), "%s", actInfo(s_act[i])); fit(b, 290, fS);
      txt(b, 12, y + 27, fS, (s_act[i] == A_JOIN || s_act[i] == A_NEW) ? AC : DIM);
    }
    if (s_actN <= 4 && mid::myRole() != mid::ROLE_FOUNDER) {      // ours: read out to the founder / admin
      char fp[24]; fingerprint(mid::edPub(), fp); txt(fp, 160, 47 + s_actN * 34 + 18, fM, DIM, 0);
    }
    const bool arm = s_mode == ARM && millis() - s_arm < 3000;
    foot(arm ? L("\xE2\x8F\x8E AGAIN = YES", "\xE2\x8F\x8E ЩЕ РАЗ = ТАК") : L("\xE2\x96\xB2\xE2\x96\xBC SELECT  \xE2\x8F\x8E OPEN", "\xE2\x96\xB2\xE2\x96\xBC ВИБІР  \xE2\x8F\x8E ВІДКРИТИ"));
    return;
  }
  if (s_mode == PEERS) {
    if (!s_peerN) { txt(s_flow == A_EXCLUDE ? L("nobody", "нікого") : L("nobody to confirm", "нікого підтверджувати"), 160, 120, fM, DIM, 0); foot(L("HOLD = BACK", "УТРИМ. = НАЗАД")); return; }
    int off = s_peerSel > 4 ? s_peerSel - 4 : 0;
    for (int j = 0; j < 5 && off + j < s_peerN; j++) {
      int i = off + j, y = 47 + j * 34; bool on = i == s_peerSel;
      cc(4, y, 312, 31, 5, on ? FG12 : BG, on ? AC : DIM, on ? 2 : 1);
      char nm[40]; mesh::nodeName(s_peer[i], nm, sizeof(nm));
      if (s_peerDup[i]) { char t[44]; snprintf(t, sizeof(t), "! %s", nm); snprintf(nm, sizeof(nm), "%s", t); }
      fit(nm, 296, fM);
      txt(nm, 12, y + 21, fM, s_peerDup[i] ? AC : (on ? AC : FG));
    }
    foot(L("\xE2\x96\xB2\xE2\x96\xBC SELECT  \xE2\x8F\x8E OPEN", "\xE2\x96\xB2\xE2\x96\xBC ВИБІР  \xE2\x8F\x8E ВІДКРИТИ"));
    return;
  }
  if (s_mode == SURE) {
    const int i = s_peerSel;
    char nm[40]; mesh::nodeName(s_peer[i], nm, sizeof(nm)); fit(nm, 300, fM);
    txt(nm, 160, 80, fM, s_peerDup[i] ? AC : FG, 0);
    char fp[24]; fingerprint(s_peerEd[i], fp); txt(fp, 160, 118, fL, FG, 0);
    if (s_flow == A_EXCLUDE) {
      const bool arm = millis() - s_arm < 3000;
      txt(L("EXCLUDE FROM THE NETWORK?", "ВИКЛЮЧИТИ З МЕРЕЖІ?"), 160, 156, fM, AC, 0);
      foot(arm ? L("\xE2\x8F\x8E AGAIN = YES", "\xE2\x8F\x8E ЩЕ РАЗ = ТАК") : L("\xE2\x8F\x8E EXCLUDE", "\xE2\x8F\x8E ВИКЛЮЧИТИ"));
      return;
    }
    txt(L("THE SAME ON ITS SCREEN?", "ТАК САМО НА ЙОГО ЕКРАНІ?"), 160, 156, fM, AC, 0);
    foot(s_flow == A_ADMIN ? L("\xE2\x8F\x8E MAKE ADMIN", "\xE2\x8F\x8E ЗРОБИТИ АДМІНОМ") : L("\xE2\x8F\x8E CONFIRM", "\xE2\x8F\x8E ПІДТВЕРДИТИ"));
    return;
  }
  if (s_mode == MSG) { txt(s_msg, 160, 110, fM, AC, 0); foot(L("\xE2\x8F\x8E OK", "\xE2\x8F\x8E OK")); return; }
  if (s_mode == CODE) {
    txt(L("THE INVITER'S CODE", "КОД ЗАПРОШЕННЯ"), 160, 62, fM, DIM, 0);
    cc(60, 76, 200, 40, 6, BG, AC, 2);
    char d[16] = ""; for (int i = 0; i < join::CODE_LEN; i++) { char c[2] = {i < s_codeN ? s_code[i] : '_', 0}; strcat(d, c); if (i == 3) strcat(d, " "); }
    txt(d, 160, 104, fL, FG, 0);
    for (int i = 0; i < 12; i++) {
      int x = 4 + i * 26; bool on = i == s_wheel;
      cc(x, 132, 24, 26, 4, on ? FG12 : BG, on ? AC : DIM, on ? 2 : 1);
      char l[4]; if (i < 10) snprintf(l, sizeof(l), "%d", i); else snprintf(l, sizeof(l), "%s", i == 10 ? "<" : "OK");
      txt(l, x + 12, 150, i == 11 ? fS : fM, on ? AC : FG, 0);
    }
    foot(L("\xE2\x96\xB2\xE2\x96\xBC DIGIT  \xE2\x8F\x8E PICK  HOLD = BACK", "\xE2\x96\xB2\xE2\x96\xBC ЦИФРА  \xE2\x8F\x8E ВИБРАТИ  УТРИМ. = НАЗАД"), "", false);
    return;
  }
  // JOIN
  const join::State st = join::state();
  if (st == join::J_IDLE) { s_mode = LIST; build(); compose(); return; }   // (ended from the phone / the web panel)
  const bool inv = join::inviter();
  txt(inv ? L("INVITE", "ЗАПРОШЕННЯ") : L("JOINING", "ПРИЄДНАННЯ"), 160, 62, fM, DIM, 0);
  char tl[8]; mmss(join::secondsLeft(), tl);
  switch (st) {
    case join::J_WAIT:
      if (inv) {
        codeFmt(join::code(), b); txt(b, 160, 108, fL, FG, 0);
        txt(tl, 160, 140, fM, AC, 0);
      } else {
        txt(L("LOOKING FOR THE INVITER\xE2\x80\xA6", "ШУКАЮ ЗАПРОШЕННЯ\xE2\x80\xA6"), 160, 108, fM, AC, 0);
        txt(tl, 160, 136, fM, DIM, 0);
      }
      foot(L("HOLD = CANCEL", "УТРИМ. = СКАСУВАТИ"), "", false);
      break;
    case join::J_LINK:
      txt(inv ? L("HANDING THE NETWORK OVER\xE2\x80\xA6", "ПЕРЕДАЮ МЕРЕЖУ\xE2\x80\xA6") : L("RECEIVING THE NETWORK\xE2\x80\xA6", "ОТРИМУЮ МЕРЕЖУ\xE2\x80\xA6"), 160, 108, fM, AC, 0);
      if (inv) { snprintf(b, sizeof(b), "%s", join::peerName()); fit(b, 300, fM); txt(b, 160, 136, fM, FG, 0); }
      foot(L("HOLD = CANCEL", "УТРИМ. = СКАСУВАТИ"), "", false);
      break;
    case join::J_DONE:
      if (inv) {
        txt(L("JOINED", "ПРИЄДНАВСЯ"), 160, 92, fM, AC, 0);
        snprintf(b, sizeof(b), "%s", join::peerName()); fit(b, 300, fL); txt(b, 160, 120, fL, FG, 0);
        char fp[24]; fingerprint(join::peerEd(), fp); txt(fp, 160, 146, fM, DIM, 0);
        txt(roleName(join::grantedRole()), 160, 168, fS, join::grantedRole() ? FG : AC, 0);
      } else {
        txt(L("YOU ARE IN THE NETWORK", "ВИ В МЕРЕЖІ"), 160, 100, fM, AC, 0);
        snprintf(b, sizeof(b), "%s", mid::netName()); fit(b, 300, fL); txt(b, 160, 128, fL, FG, 0);
        txt(roleName(mid::myRole()), 160, 154, fS, mid::myRole() ? FG : AC, 0);
      }
      foot(L("\xE2\x8F\x8E OK", "\xE2\x8F\x8E OK"), "", false);
      break;
    default: {
      const join::Why w = join::why();
      txt(w == join::W_CODE ? L("WRONG CODE", "НЕПРАВИЛЬНИЙ КОД") : w == join::W_TRIES ? L("THE CODE IS USED UP", "КОД ВИЧЕРПАНО")
          : w == join::W_TIMEOUT ? L("TIME IS UP", "ЧАС ВИЙШОВ")
          : w == join::W_CANCEL ? L("CANCELLED", "СКАСОВАНО") : L("DID NOT WORK", "НЕ ВДАЛОСЯ"), 160, 116, fM, AC, 0);
      foot(L("\xE2\x8F\x8E OK", "\xE2\x8F\x8E OK"), "", false);
    }
  }
}
void step(int d) {
  if (s_mode == LIST || s_mode == ARM) { s_mode = LIST; s_sel = s_sel + d < 0 ? 0 : (s_sel + d >= s_actN ? s_actN - 1 : s_sel + d); return; }
  if (s_mode == CODE) { s_wheel = ((s_wheel + d) % 12 + 12) % 12; return; }
  if (s_mode == PEERS && s_peerN) s_peerSel = s_peerSel + d < 0 ? 0 : (s_peerSel + d >= s_peerN ? s_peerN - 1 : s_peerSel + d);
}
void startFlow() {
  switch (s_flow) {
    case A_INVITE: if (join::invite()) s_mode = JOIN; else { s_msg = L("did not work", "не вдалося"); s_mode = MSG; } return;
    case A_JOIN:   codeClear(); s_mode = CODE; return;
    case A_NEW: {
      char nm[24]; snprintf(nm, sizeof(nm), "SICH-%04X", (unsigned)(mesh::nodeId() & 0xFFFF));
      if (mid::createNetwork(nm)) { mesh::networkChanged(); s_msg = L("new network made", "нову мережу створено"); } else s_msg = L("did not work", "не вдалося");
      if (mid::ready()) mesh::identityReady();                  // a new network: announce ourselves in it
      s_mode = MSG; build(); return;
    }
    default: collect(); s_mode = PEERS; return;
  }
}
void press() {
  switch (s_mode) {
    case LIST:
    case ARM: {
      if (!s_actN) return;
      const int a = s_act[s_sel];
      if ((a == A_JOIN || a == A_NEW) && !(s_mode == ARM && s_flow == a && millis() - s_arm < 3000)) {   // leaving this network: twice
        s_flow = a; s_mode = ARM; s_arm = millis(); return;
      }
      s_flow = a; s_mode = LIST; startFlow(); return;
    }
    case PEERS:
      if (s_peerN) { s_mode = SURE; s_arm = 0; }
      return;
    case SURE:
      if (s_flow == A_EXCLUDE) {                                // (cannot be undone: twice)
        if (millis() - s_arm >= 3000 || !s_arm) { s_arm = millis(); return; }
        s_arm = 0;
        { uint8_t ed[1][32]; memcpy(ed[0], s_peerEd[s_peerSel], 32);
          if (mesh::excludeEds(ed, 1)) { buzzer::confirm(); s_msg = L("excluded", "виключено"); } else { buzzer::error(); s_msg = L("did not work", "не вдалося"); } }
        s_mode = MSG; build(); return;
      }
      if (mesh::certifyEd(s_peerEd[s_peerSel], s_flow == A_ADMIN ? mid::ROLE_ADMIN : mid::ROLE_MEMBER)) { buzzer::confirm(); s_msg = L("done", "готово"); }
      else { buzzer::error(); s_msg = L("did not work", "не вдалося"); }
      s_mode = MSG; return;
    case CODE:
      if (s_wheel < 10) codeAdd('0' + s_wheel); else if (s_wheel == 10) codeDel(); else codeGo();
      return;
    case JOIN: {
      const join::State st = join::state();
      if (st == join::J_DONE || st == join::J_FAILED) { join::idle(); s_mode = LIST; build(); }
      return;
    }
    default: s_mode = LIST; build(); return;
  }
}
// hold / Esc: false = leave the page
bool back() {
  if (s_mode == LIST) return false;
  if (s_mode == SURE) { s_mode = PEERS; return true; }
  if (s_mode == CODE) codeClear();
  if (s_mode == JOIN) {
    const join::State st = join::state();
    if (st == join::J_WAIT || st == join::J_LINK) { join::cancel(); return true; }
    join::idle();
  }
  s_mode = LIST; build(); return true;
}

}  // namespace grpui
}  // namespace os
namespace os { namespace settings { void grpValue(char* v) { grpui::value(v); } } }
