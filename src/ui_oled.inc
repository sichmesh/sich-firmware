// ============================================================
//  ui_oled.inc  -  what the small 128x32 screen shows (driver: oled.cpp)
//
//  By priority:
//    our SOS on       -> inverted: SOS ACTIVE, the time on, broadcasts / ACK
//    an SOS heard     -> inverted: SOS + type, who and how far
//    a new message    -> who it is from + the text, for 30 s or until it is read
//    otherwise status -> a big clock; battery and unread on the right, EW when jammed
//  Useful when the main screen has dimmed. Included by main.cpp after ui_sos.inc.
// ============================================================

namespace oledui {
LGFX_Sprite spr;
bool     s_ok = false;
uint32_t s_msgT = 0;                         // a new message came at (0 = none)
char     s_from[32] = "", s_text[100] = "";

void begin() {
  if (!oled::present()) return;
  spr.setColorDepth(1);
  s_ok = spr.createSprite(oled::W, oled::H) != nullptr;
}
// a new message (not an SOS): shown until read or for 30 s
void message(uint32_t from, uint32_t peer, const char* text) {
  char f[16]; chat::peerName(from, f, sizeof(f));
  if (peer == chat::ALL) snprintf(s_from, sizeof(s_from), "# %s", f); else snprintf(s_from, sizeof(s_from), "%s", f);
  snprintf(s_text, sizeof(s_text), "%s", text);
  s_msgT = millis(); if (!s_msgT) s_msgT = 1;
}

// text: "·" is drawn as a dot, "°" as a ring, other symbols (⚠ ♪ ✉ ...) are left out
int put(const char* s, int x, int y, const lgfx::IFont* f, int c, bool measure = false) {
  spr.setFont(f); spr.setTextColor(c); spr.setTextDatum(textdatum_t::baseline_left);
  int cw = spr.textWidth("0"), cx = x;
  char run[128]; int rn = 0;
  auto flush = [&]() { if (!rn) return; run[rn] = 0; if (!measure) spr.drawString(run, cx, y); cx += spr.textWidth(run); rn = 0; };
  while (*s) {
    const uint8_t* u = (const uint8_t*)s;
    if (u[0] == 0xC2 && u[1] == 0xB7) { flush(); if (!measure) spr.fillRect(cx + cw / 2 - 1, y - 5, 2, 2, c); cx += cw; s += 2; continue; }
    if (u[0] == 0xC2 && u[1] == 0xB0) { flush(); if (!measure) spr.drawCircle(cx + 2, y - 8, 1, c); cx += 5; s += 2; continue; }
    if (u[0] >= 0xE2) {                                                       // a 3/4-byte symbol: left out
      flush(); s++; while (*s && ((uint8_t)*s & 0xC0) == 0x80) s++;
      if (cx == x && *s == ' ') s++;                                          // ...with its space, at the start
      continue;
    }
    if (rn < (int)sizeof(run) - 1) run[rn++] = *s;
    s++;
  }
  flush();
  return cx - x;
}
int width(const char* s, const lgfx::IFont* f) { return put(s, 0, 0, f, 1, true); }
// cut at a character boundary so it fits maxW (adds "...")
void fitTo(char* s, int maxW, const lgfx::IFont* f) {
  if (width(s, f) <= maxW) return;
  int n = strlen(s);
  while (n > 0) {
    n--; while (n > 0 && ((uint8_t)s[n] & 0xC0) == 0x80) n--;
    char t[128]; memcpy(t, s, n); strcpy(t + n, "..");
    if (width(t, f) <= maxW) { strcpy(s, t); return; }
  }
}
void right(const char* s, int y, const lgfx::IFont* f, int c) { put(s, oled::W - 1 - width(s, f), y, f, c); }
void mail(int x, int y, int c) {                                   // a small envelope, 9 x 7
  spr.drawRect(x, y, 9, 7, c); spr.drawLine(x, y, x + 4, y + 3, c); spr.drawLine(x + 8, y, x + 4, y + 3, c);
}

// the newest SOS heard that is still on (not answered / dismissed)
bool heardSos(sos::In& e) {
  for (int i = 0; i < sos::inCount(); i++)
    if (sos::inGet(i, e) && !e.cancelled && !e.dismissed && millis() - e.lastMs < 1800000UL) return true;
  return false;
}

void draw() {
  using os::fS; using os::fM;
  spr.fillScreen(0);
  char a[96], b[96];
  sos::In e;
  if (sos::active()) {                                             // our SOS is on the air
    spr.fillScreen(1);
    put("SOS", 1, 14, fM, 0);
    snprintf(a, sizeof(a), "%s", sos::typeName(sos::type())); put(a, 30, 13, fS, 0);
    uint32_t s = sos::elapsedMs() / 1000; snprintf(a, sizeof(a), "%02lu:%02lu", (unsigned long)(s / 60), (unsigned long)(s % 60));
    right(a, 13, fS, 0);
    snprintf(b, sizeof(b), "#%d \xC2\xB7 ACK %d \xC2\xB7 %s", sos::sent(), sos::ackCount(), mesh::radioOk() ? "LoRa ON" : "LoRa OFF");
    fitTo(b, 126, fS); put(b, 1, 29, fS, 0);
    return;
  }
  if (heardSos(e)) {                                               // someone else's SOS
    spr.fillScreen(1);
    char t[64], l[96]; bool hp, ak; os::sosShadeText(e.from, t, sizeof(t), l, sizeof(l), hp, ak);
    snprintf(a, sizeof(a), "SOS %s", sos::typeName(e.type)); fitTo(a, 104, fM); put(a, 1, 14, fM, 0);
    if (ak) right("ACK", 13, fS, 0);
    fitTo(l, 126, fS); put(l, 1, 29, fS, 0);
    return;
  }
  if (s_msgT && millis() - s_msgT < 30000 && chat::unread() > 0) {  // a new message
    mail(1, 4, 1);
    snprintf(a, sizeof(a), "%s", s_from); fitTo(a, 114, fM); put(a, 13, 13, fM, 1);
    snprintf(b, sizeof(b), "%s", s_text); fitTo(b, 126, fS); put(b, 1, 29, fS, 1);
    return;
  }
  // status: the clock as big as the 32 px allow; battery and unread on the right
  char hm[6]; gps::localHHMM(hm);
  spr.setFont(&fontOledClock); spr.setTextDatum(textdatum_t::baseline_left); spr.setTextColor(1);
  spr.drawString(hm, 0, 30);
  int bp = ::batteryCached();
  if (bp >= 0) { snprintf(a, sizeof(a), "%d%%", bp); right(a, 12, fS, 1); }
  if (ew::overall() == ew::JAM) { spr.fillRect(oled::W - 15, 19, 15, 12, 1); put("EW", oled::W - 14, 29, fS, 0); }
  else {
    int u = chat::unread();
    if (u) { snprintf(a, sizeof(a), "%d", u > 99 ? 99 : u); int w = width(a, fS); put(a, oled::W - 1 - w, 29, fS, 1); mail(oled::W - 13 - w, 21, 1); }
  }
}

// called from the loop: redraw twice a second; the driver sends only what changed
void tick() {
  if (!s_ok) return;
  static uint32_t t = 0;
  if (millis() - t < 500) return;
  t = millis();
  draw();
  oled::push((const uint8_t*)spr.getBuffer());
}
}  // namespace oledui
