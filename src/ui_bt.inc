// ============================================================
//  ui_bt.inc  -  SETTINGS > BLUETOOTH: the SICH Mesh phone app (phonelink.h, docs/phone-link.md)
//
//  On / off, what the link is doing (waiting + the auto-off time, pairing, the phone that is in),
//  FORGET PHONES. The 6-digit pairing code itself is a window over any screen (otpui in ui_web.inc).
// ============================================================

namespace os {
namespace btui {

int s_sel = 0;
uint32_t s_arm = 0;                       // FORGET PHONES pressed once (3 s to press again)
uint32_t s_seen = 0, s_drawT = 0;

const char* stateText() {
  switch (phonelink::state()) {
    case phonelink::OFF:       return L("off", "вимкнено");
    case phonelink::WAITING:   return L("waiting for a phone", "чекає телефон");
    case phonelink::CONNECTED: return L("phone connected", "телефон підключено");
    case phonelink::PAIRING:   return L("pairing: type the code", "парування: введіть код");
    default:                   return L("the app is connected", "застосунок підключено");
  }
}
// SETTINGS row
void value(char* v) {
  phonelink::State st = phonelink::state();
  if (st == phonelink::OFF) snprintf(v, 96, "%s \xC2\xB7 %s", L("off", "вимкнено"), L("the SICH Mesh phone app", "застосунок SICH Mesh"));
  else if (st == phonelink::READY && phonelink::phoneName()[0]) snprintf(v, 96, "%s \xC2\xB7 %s", stateText(), phonelink::phoneName());
  else snprintf(v, 96, "%s", stateText());
}

void open() { s_sel = 0; s_arm = 0; }

void compose() {
  canvas.fillScreen(BG);
  hdr();
  sub("BLUETOOTH", stateText());
  phonelink::State st = phonelink::state();
  bool on = st != phonelink::OFF, armed = s_arm && millis() - s_arm < 3000;
  // row 0: on / off
  int y = CY0 + 2;
  cc(4, y, 312, 30, 5, s_sel == 0 ? FG12 : BG, s_sel == 0 ? AC : DIM, s_sel == 0 ? 2 : 1);
  if (s_sel == 0) txt("\xE2\x96\xB6", 10, y + 19, fS, AC);
  txt(L("PHONE APP", "ЗАСТОСУНОК"), 22, y + 20, fM, s_sel == 0 ? AC : FG);
  txt(on ? L("ON", "УВІМК") : L("OFF", "ВИМК"), 306, y + 20, fM, on ? AC : DIM, 1);
  // row 1: forget
  y += 36;
  cc(4, y, 312, 30, 5, s_sel == 1 ? FG12 : BG, s_sel == 1 ? AC : DIM, s_sel == 1 ? 2 : 1);
  if (s_sel == 1) txt("\xE2\x96\xB6", 10, y + 19, fS, AC);
  txt(armed ? L("AGAIN = FORGET", "ЩЕ РАЗ = ЗАБУТИ") : L("FORGET PHONES", "ЗАБУТИ ТЕЛЕФОНИ"), 22, y + 20, fM, s_sel == 1 ? AC : FG);
  txt(L("pair again after", "далі парувати знову"), 306, y + 19, fS, DIM, 1);
  // what is going on
  y += 50;
  char b[80];
  if (st == phonelink::WAITING) {
    uint32_t left = phonelink::offInMs();
    if (phonelink::hasBond()) snprintf(b, sizeof(b), "%s", L("waiting for the paired phone", "чекає на спарений телефон"));
    else snprintf(b, sizeof(b), "%s %u:%02u", L("turns off in", "вимкнеться за"), (unsigned)(left / 60000), (unsigned)(left / 1000 % 60));
    txt(L("the phone sees it as", "телефон бачить його як"), 160, y - 14, fS, DIM, 0);
    txt(wifinet::apSsid(), 160, y + 6, fL, AC, 0);
    txt(b, 160, y + 24, fS, FG, 0);
  } else if (st == phonelink::READY) {
    txt(phonelink::phoneName()[0] ? phonelink::phoneName() : L("SICH Mesh app", "застосунок SICH Mesh"), 160, y, fL, AC, 0);
    txt(L("ORLYK uses the phone's internet when there is no Wi-Fi", "ОРЛИК іде через інтернет телефона, коли немає Wi-Fi"), 160, y + 18, fS, FG, 0);
  } else if (st == phonelink::OFF && phonelink::failed()) {
    txt(L("Bluetooth did not start", "Bluetooth не запустився"), 160, y, fM, AC, 0);
    snprintf(b, sizeof(b), "RAM: %u KB %s (%s %u KB) / %s %u KB", (unsigned)phonelink::failedFreeKb(), L("free", "вільно"),
             L("block", "блок"), (unsigned)phonelink::failedBlockKb(), L("needs", "треба"), (unsigned)phonelink::needFreeKb());
    txt(L("not enough memory", "бракує пам'яті"), 160, y + 18, fS, FG, 0);
    txt(b, 160, y + 34, fS, DIM, 0);
  } else if (st == phonelink::OFF) {
    txt(L("1. turn it on here", "1. увімкніть тут"), 24, y - 4, fS, FG);
    txt(L("2. SICH Mesh on Android: CONNECT", "2. SICH Mesh на Android: ПІДКЛЮЧИТИ"), 24, y + 10, fS, FG);
    snprintf(b, sizeof(b), "%s %s", L("3. choose", "3. виберіть"), wifinet::apSsid());
    txt(b, 24, y + 24, fS, FG);
    txt(L("4. type the code shown here", "4. введіть код, який з'явиться тут"), 24, y + 38, fS, FG);
  } else txt(stateText(), 160, y, fM, AC, 0);
  txt(L("off by itself after 10 min without a phone", "вимикається сам за 10 хв без телефона"), 160, 208, fS, DIM, 0);
  foot(L("\xE2\x96\xB2\xE2\x96\xBC SELECT  \xE2\x8F\x8E CHANGE", "\xE2\x96\xB2\xE2\x96\xBC ВИБІР  \xE2\x8F\x8E ЗМІНИТИ"));
  s_seen = phonelink::seq(); s_drawT = millis();
}
bool needsRedraw() { return phonelink::seq() != s_seen || millis() - s_drawT >= 1000; }
void step(int d) { s_sel = s_sel + d < 0 ? 0 : s_sel + d > 1 ? 1 : s_sel + d; s_arm = 0; }
void press() {
  if (s_sel == 0) { phonelink::setOn(!phonelink::isOn()); buzzer::confirm(); return; }
  if (s_arm && millis() - s_arm < 3000) { phonelink::forgetAll(); s_arm = 0; buzzer::confirm(); }
  else s_arm = millis();
}

}  // namespace btui
}  // namespace os
namespace os { namespace settings { void btValue(char* v) { btui::value(v); } } }
