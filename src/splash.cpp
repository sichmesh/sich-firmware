// ============================================================
//  splash.cpp  -  SICH boot screen
//
//  Вертикальна композиція, як була: емблема по центру, під нею напис
//  SICH, точковий індикатор прошивки і біжучий лог. Емблема й напис
//  зменшені масштабуванням, щоб усе влізло у висоту 240.
//
//  Усі координати рахуються від disp::W / disp::H, тож при зміні
//  повороту чи панелі макет підлаштується сам.
// ============================================================
#include "splash.h"
#include "logo.h"
#include "sich_word.h"
#include "config.h"
#include "buzzer.h"
#include <Arduino.h>

namespace splash {
namespace {

constexpr uint16_t BLK   = 0x0000;    // чорний = прозорий ключ для лого
constexpr uint16_t TRACK = 0x2124;    // незасвічена точка

// ───────── розмітка: вертикальна, як була, але стисла під висоту 240 ─────────
// Емблема й напис зменшені масштабуванням, щоб усе влізло без обрізання.
constexpr float LOGO_ZOOM  = 0.60f;                       // 120 -> 72 px
constexpr float WORD_ZOOM  = 0.72f;
constexpr int   LOGO_DH    = (int)(LOGO_H * LOGO_ZOOM);   // висота після масштабу
constexpr int   WORD_DH    = (int)(SICHWORD_H * WORD_ZOOM);

constexpr int CX      = disp::W / 2;
constexpr int LOGO_CY = 46;                               // центр емблеми
constexpr int TITLE_Y = LOGO_CY + LOGO_DH / 2 + 22;       // центр напису SICH

constexpr int DOTS    = 14;
constexpr int DOT_R   = 3;
constexpr int BAR_W   = 180;
constexpr int BAR_X   = (disp::W - BAR_W) / 2;
constexpr int BAR_Y   = TITLE_Y + WORD_DH / 2 + 22;       // ряд точок

constexpr int CODE_LINES = 5;
constexpr int CODE_LH    = 12;
constexpr int CODE_TOP   = BAR_Y + 16;                    // біжучий лог

// ───────── підсвітка (Arduino core 2.x і 3.x) ─────────
constexpr int BL_FREQ = 5000;
constexpr int BL_RES  = 8;
constexpr int BL_CH   = 7;
bool s_blReady = false;
void blSet(int duty) {
  if (duty < 0) duty = 0;
  if (duty > 255) duty = 255;
#if defined(ESP_ARDUINO_VERSION_MAJOR) && ESP_ARDUINO_VERSION_MAJOR >= 3
  if (!s_blReady) { ledcAttach(pin::DISP_BL, BL_FREQ, BL_RES); s_blReady = true; }
  ledcWrite(pin::DISP_BL, duty);
#else
  if (!s_blReady) { ledcSetup(BL_CH, BL_FREQ, BL_RES); ledcAttachPin(pin::DISP_BL, BL_CH); s_blReady = true; }
  ledcWrite(BL_CH, duty);
#endif
}

int s_pct = 0;

// ───────── рядки «прошивки» ─────────
const char* CODE_POOL[] = {
  "esp_image: verify header",
  "flash 0x010000  OK",
  "write 4096 bytes  OK",
  "crc32 0x8F3A2C  OK",
  "block 24/64  OK",
  "lora sx1262  init",
  "  freq 869.5 MHz  OK",
  "gps u-blox m10  init",
  "qmc5883 compass  OK",
  "nvs storage  load",
  "fs mount /spiffs  OK",
  "rf task -> core0  OK",
  "write 8192 bytes  OK",
  "block 51/64  OK",
  "verify image  OK",
};
constexpr int CODE_POOL_N = sizeof(CODE_POOL) / sizeof(CODE_POOL[0]);

String s_code[CODE_LINES];
int s_codeIdx = 0;
int s_frame   = 0;

void pushCode() {
  for (int i = 0; i < CODE_LINES - 1; i++) s_code[i] = s_code[i + 1];
  s_code[CODE_LINES - 1] = CODE_POOL[s_codeIdx % CODE_POOL_N];
  s_codeIdx++;
}

// від тьмяного до яскраво-зеленого: найстаріший рядок угорі
const uint16_t CODE_SHADE[CODE_LINES] = { 0x01A3, 0x0245, 0x0387, 0x054A, col::GREEN };

void drawCode(LGFX_Sprite& canvas) {
  canvas.fillRect(0, CODE_TOP - 2, disp::W, CODE_LINES * CODE_LH + 4, BLK);
  canvas.setFont(&fonts::Font0);
  canvas.setTextDatum(textdatum_t::top_left);
  for (int i = 0; i < CODE_LINES; i++) {
    if (s_code[i].length() == 0) continue;
    canvas.setTextColor(CODE_SHADE[i], BLK);
    canvas.drawString(s_code[i], BAR_X, CODE_TOP + i * CODE_LH);
  }
}

// нерухома частина: емблема по центру, під нею напис SICH
void drawBase(LGFX_Sprite& canvas) {
  canvas.fillScreen(BLK);

  // емблема, зменшена масштабуванням
  canvas.pushImageRotateZoom(CX, LOGO_CY,                 // куди (центр)
                             LOGO_W / 2.0f, LOGO_H / 2.0f, // центр у самому зображенні
                             0.0f, LOGO_ZOOM, LOGO_ZOOM,
                             LOGO_W, LOGO_H,
                             (const lgfx::rgb565_t*)LOGO_DATA, lgfx::rgb565_t(0));

  // напис SICH (Black Ops One, як на сайті)
  canvas.pushImageRotateZoom(CX, TITLE_Y,
                             SICHWORD_W / 2.0f, SICHWORD_H / 2.0f,
                             0.0f, WORD_ZOOM, WORD_ZOOM,
                             SICHWORD_W, SICHWORD_H,
                             (const lgfx::rgb565_t*)SICHWORD_DATA, lgfx::rgb565_t(0));
}

// точковий індикатор
void drawBar(LGFX_Sprite& canvas, int pct) {
  if (pct < 0) pct = 0;
  if (pct > 100) pct = 100;
  canvas.fillRect(BAR_X - DOT_R - 2, BAR_Y - DOT_R - 2,
                  BAR_W + 2 * DOT_R + 4, 2 * DOT_R + 4, BLK);
  float pitch = (float)BAR_W / DOTS;
  int lit = (int)((pct / 100.0f) * DOTS + 0.5f);
  for (int i = 0; i < DOTS; i++) {
    int dx = BAR_X + (int)(pitch * (i + 0.5f));
    canvas.fillCircle(dx, BAR_Y, DOT_R, (i < lit) ? col::GOLD : TRACK);
  }
  if (lit > 0 && lit <= DOTS) {
    int dx = BAR_X + (int)(pitch * ((lit - 1) + 0.5f));
    canvas.fillCircle(dx, BAR_Y, DOT_R, col::WHITE);   // світла головка
  }
}

}  // namespace

// ------------------------------------------------------------
void backlight(int duty) { blSet(duty); }

void run(LGFX_SICH& lcd, LGFX_Sprite& canvas) {
  s_pct = 0;
  s_codeIdx = 0; s_frame = 0;
  for (int i = 0; i < CODE_LINES; i++) s_code[i] = "";
  blSet(0);
  drawBase(canvas);
  drawBar(canvas, 0);
  drawCode(canvas);
  canvas.pushSprite(0, 0);
  buzzer::geigerOn(0);                                          // рідкі клацання
  for (int b = 0; b <= 255; b += 12) {
    blSet(b);
    buzzer::update();
    delay(16);
  }
  blSet(255);
}

// ------------------------------------------------------------
void fillTo(LGFX_Sprite& canvas, int pct, int durationMs) {
  if (pct < 0) pct = 0;
  if (pct > 100) pct = 100;
  int from = s_pct;
  if (pct == from) return;
  int dir = (pct > from) ? 1 : -1;
  int steps = (pct > from) ? (pct - from) : (from - pct);
  int perStep = durationMs / steps;
  if (perStep < 1) perStep = 1;
  for (int p = from; p != pct; p += dir) {
    drawBar(canvas, p + dir);
    if ((s_frame % 5) == 0) { pushCode(); drawCode(canvas); }
    s_frame++;
    canvas.pushSprite(0, 0);
    buzzer::geigerOn(p + dir);        // що ближче до кінця, то щільніше
    // дрібними кроками, щоб клацання встигали спрацьовувати вчасно
    for (int t = 0; t < perStep; t += 4) { buzzer::update(); delay(4); }
  }
  s_pct = pct;
}

// ------------------------------------------------------------
// Бар заповнився: замість логу — назва студії, коротка пауза.
void finish(LGFX_Sprite& canvas) {
  drawBar(canvas, 100);
  canvas.fillRect(0, CODE_TOP - 2, disp::W, CODE_LINES * CODE_LH + 4, BLK);
  canvas.setTextDatum(textdatum_t::middle_center);
  canvas.setFont(&fonts::FreeSans9pt7b);
  canvas.setTextColor(col::GOLD, BLK);
  canvas.drawString("BFU ELECTRONICS", CX,
                    CODE_TOP + (CODE_LINES * CODE_LH) / 2);
  canvas.pushSprite(0, 0);
  buzzer::geigerOff();
  buzzer::boot();                     // короткий висхідний акорд
  for (int t = 0; t < 1100; t += 4) { buzzer::update(); delay(4); }
}

}  // namespace splash
