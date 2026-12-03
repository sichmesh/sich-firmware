// ============================================================
//  pointfmt.inc  -  a map POINT as chat text, and reading coordinates (pure functions)
//  Included inside namespace os by ui_os.inc (SICH-S3) and main_heltec.cpp (Heltec V4).
// ============================================================
// "◎ POINT 50.46321N 30.55213E": readable as plain text, goes through the chat (ACK, history)
void pointText(double la, double lo, char* o, int n) {
  snprintf(o, n, "\xE2\x97\x8E POINT %.5f%c %.5f%c", fabs(la), la < 0 ? 'S' : 'N', fabs(lo), lo < 0 ? 'W' : 'E');
}
// "50.46321°N 30.55213°E"
void llText(double la, double lo, char* o, int n, int dec = 5) {
  snprintf(o, n, "%.*f\xC2\xB0%c %.*f\xC2\xB0%c", dec, fabs(la), la < 0 ? 'S' : 'N', dec, fabs(lo), lo < 0 ? 'W' : 'E');
}
// two numbers "lat, lon" / "lat lon", each may end with N/S (E/W); false = not that format or out of range
bool parseLL(const char* s, double& la, double& lo) {
  // one number; the hemisphere letter may stand before or after it ("N50.46", "50.46 N", "50.46°N");
  // a letter together with a sign ("-50.1S") is ambiguous -> rejected
  auto num = [](const char*& p, double& v, char pos, char neg) -> bool {
    while (*p == ' ' || *p == ',' || *p == ';') p++;
    int hemi = 0;
    char c0 = *p & ~0x20;
    if (c0 == pos) { hemi = 1; p++; } else if (c0 == neg) { hemi = -1; p++; }
    while (*p == ' ') p++;
    bool sign = *p == '-' || *p == '+';
    char* e; v = strtod(p, &e);
    if (e == p) return false;
    p = e;
    if ((uint8_t)p[0] == 0xC2 && (uint8_t)p[1] == 0xB0) p += 2;       // optional °
    if (!hemi) {
      const char* q = p; while (*q == ' ') q++;
      char c = *q & ~0x20;
      if (c == pos) { hemi = 1; p = q + 1; } else if (c == neg) { hemi = -1; p = q + 1; }
    }
    if (hemi && sign) return false;
    if (hemi < 0) v = -v;
    return true;
  };
  const char* p = s;
  if (!num(p, la, 'N', 'S') || !num(p, lo, 'E', 'W')) return false;
  while (*p == ' ') p++;
  if (*p) return false;
  return la >= -90 && la <= 90 && lo >= -180 && lo <= 180 && !(la == 0 && lo == 0);
}
// a chat text that is a POINT (ours, or typed by hand: "POINT 50.1 30.2")
bool parsePoint(const char* t, double& la, double& lo) {
  if (!strncmp(t, "\xE2\x97\x8E", 3)) t += 3;
  while (*t == ' ') t++;
  if (strncmp(t, "POINT ", 6)) return false;
  return parseLL(t + 6, la, lo);
}
