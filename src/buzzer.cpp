// ============================================================
//  buzzer.cpp — звук SICH-S3
//
//  Два джерела звуку, як розпаяно на платі:
//   • п'єзо-бузер на GPIO38 (ШІМ через LEDC) — сигнали інтерфейсу,
//     тріскотіння «Гейгера» на заставці, сирена SOS. Мелодії неблокуючі:
//     черга нот прокручується в update().
//   • динамік через MAX98357A + мікрофон INMP441 — на ОДНОМУ контролері
//     I2S у повному дуплексі (спільні BCLK 11 / WS 14): голосові
//     повідомлення, запис і сирена SOS. Задача на ядрі 0 постійно віддає
//     кадри в підсилювач (тиша — нулі), тож такт для мікрофона є завжди.
//
//  Формат I2S: 16 кГц, стерео, 32-бітні слоти. INMP441 (L/R на GND) кладе
//  24-бітний звук у лівий слот; MAX98357A (SD не підключений) грає
//  середнє лівого і правого — пишемо однаковий семпл в обидва.
// ============================================================
#include "buzzer.h"
#include "config.h"
#include <Preferences.h>
#include <driver/i2s.h>
#include <math.h>

namespace buzzer {
namespace {

// ─── п'єзо ───────────────────────────────────────────────────
constexpr int RES = 10;                     // розрядність LEDC

struct Note { int freq; uint16_t ms; };     // freq 0 = пауза
constexpr int MAX_NOTES = 16;
Note     s_queue[MAX_NOTES];
int      s_len = 0, s_pos = 0;
uint32_t s_until = 0;
bool     s_on = true;
bool     s_ready = false;

bool     s_geiger = false;
int      s_geigerLvl = 0;
uint32_t s_nextTick = 0, s_tickOff = 0;

void hwTone(int freq) {
  if (pin::BUZZER < 0) return;
  if (!s_ready) { ledcAttach(pin::BUZZER, 2000, RES); s_ready = true; }
  if (freq <= 0) { ledcWrite(pin::BUZZER, 0); return; }
  ledcWriteTone(pin::BUZZER, freq);
}

void play(const Note* notes, int n, bool force = false) {
  if ((!s_on && !force) || pin::BUZZER < 0) return;
  if (n > MAX_NOTES) n = MAX_NOTES;
  for (int i = 0; i < n; i++) s_queue[i] = notes[i];
  s_len = n; s_pos = 0; s_until = 0;        // update() підхопить першу ноту негайно
}

void geigerUpdate() {
  uint32_t now = millis();
  if (s_tickOff && now >= s_tickOff) { hwTone(0); s_tickOff = 0; }
  if (!s_geiger || !s_on || s_len) return;  // мелодія має пріоритет
  if (now < s_nextTick) return;
  hwTone(3200 + (int)random(-400, 400));    // клац: 2 мс високого тону
  s_tickOff = now + 2;
  int base = 400 - (s_geigerLvl * 375) / 100;   // 400 мс -> 25 мс
  int jitter = base / 2;
  s_nextTick = now + base + random(-jitter, jitter);
}

// ─── динамік + мікрофон (I2S) ────────────────────────────────
constexpr int SR    = 16000;
constexpr int CHUNK = 64;                   // кадрів за запис = 4 мс
constexpr i2s_port_t PORT = I2S_NUM_0;

bool  s_audioOk = false;
int   s_volPct  = 60;                       // NVS "vol"
int   s_micLvl  = 1;                        // 0 низька, 1 середня, 2 висока
volatile float s_gain = 1.0f;               // гучність динаміка, множник

const int16_t* volatile s_pcm = nullptr;    // голосовий запис, що грає зараз
volatile uint32_t s_pcmLen = 0, s_pcmPos = 0;
volatile float    s_pcmGain = 1.0f;
volatile uint32_t s_sirenUntil = 0;         // сирена SOS на динаміку (millis)

float volGain(int pct) { return pct <= 0 ? 0.0f : powf(10.0f, (pct - 100) / 50.0f); }   // 0 % тиша, далі -40..0 дБ

void spkTask(void*) {
  int32_t buf[CHUNK * 2];
  float   ph = 0;
  for (;;) {
    const int16_t* pcm = s_pcm;
    uint32_t len = s_pcmLen, pos = s_pcmPos;
    float g = s_gain, pg = s_pcmGain;
    bool siren = (int32_t)(s_sirenUntil - millis()) > 0;
    float f = ((millis() / 250) & 1) ? 770.0f : 960.0f;
    float sg = g < 0.7f ? 0.7f : g;         // сирена не тихіше ~70 %
    for (int i = 0; i < CHUNK; i++) {
      float v = 0;
      if (pcm && pos < len) v += pcm[pos++] * pg * g;
      if (siren) { v += 9000.0f * sg * (sinf(ph) > 0 ? 1.0f : -1.0f) * 0.6f; ph += 6.2831853f * f / SR; if (ph > 6.2831853f) ph -= 6.2831853f; }
      if (v > 32000) v = 32000; else if (v < -32000) v = -32000;
      int32_t s = ((int32_t)v) << 16;
      buf[2 * i] = s; buf[2 * i + 1] = s;
    }
    if (pcm) { if (pos >= len) { if (s_pcm == pcm) s_pcm = nullptr; } else if (s_pcm == pcm) s_pcmPos = pos; }
    size_t w;
    i2s_write(PORT, buf, sizeof(buf), &w, portMAX_DELAY);   // задає темп циклу
  }
}

bool audioInit() {
  if (pin::I2S_BCLK < 0) return false;
  i2s_config_t c = {};
  c.mode                 = (i2s_mode_t)(I2S_MODE_MASTER | I2S_MODE_TX | I2S_MODE_RX);
  c.sample_rate          = SR;
  c.bits_per_sample      = I2S_BITS_PER_SAMPLE_32BIT;   // INMP441: 24 біти в 32-бітному слоті
  c.channel_format       = I2S_CHANNEL_FMT_RIGHT_LEFT;
  c.communication_format = I2S_COMM_FORMAT_STAND_I2S;
  c.intr_alloc_flags     = ESP_INTR_FLAG_LEVEL1;
  c.dma_desc_num         = 4;
  c.dma_frame_num        = CHUNK;
  c.use_apll             = false;
  c.tx_desc_auto_clear   = true;
  if (i2s_driver_install(PORT, &c, 0, nullptr) != ESP_OK) { Serial.println("Audio: I2S install failed"); return false; }
  i2s_pin_config_t pc = {};
  pc.mck_io_num   = I2S_PIN_NO_CHANGE;
  pc.bck_io_num   = pin::I2S_BCLK;
  pc.ws_io_num    = pin::I2S_WS;
  pc.data_out_num = pin::I2S_AMP_DIN;
  pc.data_in_num  = pin::I2S_MIC_SD;
  if (i2s_set_pin(PORT, &pc) != ESP_OK) { Serial.println("Audio: I2S pins failed"); return false; }
  i2s_zero_dma_buffer(PORT);
  xTaskCreatePinnedToCore(spkTask, "spk", 4096, nullptr, 3, nullptr, 0);
  Serial.println("Audio: I2S full duplex up (INMP441 mic + MAX98357A speaker)");
  return true;
}

}  // namespace

// ─────────────────────────────────────────────────────────────
void begin() {
  Preferences p;
  p.begin("sich", true);
  s_on = p.getBool("buzz", true);
  s_volPct = p.getUChar("vol", 60);
  if (s_volPct > 100) s_volPct = 60;
  p.end();
  s_gain = volGain(s_volPct);
  hwTone(0);
  s_audioOk = audioInit();
}

void setEnabled(bool on) {
  s_on = on;
  Preferences p;
  p.begin("sich", false);
  p.putBool("buzz", on);
  p.end();
  if (!on) { hwTone(0); s_len = 0; }
}
bool isEnabled() { return s_on; }

void geigerOn(int level) {
  if (level < 0) level = 0;
  if (level > 100) level = 100;
  s_geigerLvl = level;
  s_geiger = true;
}
void geigerOff() { s_geiger = false; s_tickOff = 0; hwTone(0); }

void update() {
  geigerUpdate();
  if (!s_len) return;
  uint32_t now = millis();
  if (now < s_until) return;
  if (s_pos >= s_len) { hwTone(0); s_len = 0; return; }   // мелодія скінчилася
  const Note& n = s_queue[s_pos++];
  hwTone(n.freq);
  s_until = now + n.ms;
}

void tone(int freq, int ms) { Note n[1] = {{freq, (uint16_t)ms}}; play(n, 1); }

// ─── готові сигнали (п'єзо) ───────────────────
void click()   { Note n[1] = {{3000, 12}}; play(n, 1); }
void confirm() { Note n[2] = {{1400, 45}, {2100, 70}}; play(n, 2); }
void back()    { Note n[2] = {{1600, 40}, {1000, 55}}; play(n, 2); }
void rx()      { Note n[3] = {{1800, 55}, {0, 35}, {2400, 90}}; play(n, 3); }
void tx()      { Note n[2] = {{2200, 40}, {1700, 40}}; play(n, 2); }
void error()   { Note n[3] = {{700, 90}, {0, 60}, {700, 140}}; play(n, 3); }
void sos()     { Note n[6] = {{2600, 180}, {0, 90}, {2600, 180}, {0, 90}, {2600, 260}, {0, 40}}; play(n, 6); }
void boot()    { Note n[4] = {{1046, 70}, {1318, 70}, {1568, 70}, {2093, 130}}; play(n, 4); }

// SOS від когось: дворівнева сирена ~2 с на п'єзо і на динаміку,
// звучить навіть тоді, коли звуки інтерфейсу вимкнені
void alarm() {
  Note n[MAX_NOTES];
  for (int i = 0; i < 8; i++) n[i] = {i % 2 ? 2300 : 2900, 240};
  play(n, 8, true);
  s_sirenUntil = millis() + 2000;
}

// ─── динамік і мікрофон ──────────────────────────────────────
bool audioReady() { return s_audioOk; }

void setVolume(int pct) {
  if (pct < 0) pct = 0; if (pct > 100) pct = 100;
  s_volPct = pct;
  s_gain = volGain(pct);
}
int volume() { return s_volPct; }
void saveVolume() { Preferences p; p.begin("sich", false); p.putUChar("vol", (uint8_t)s_volPct); p.end(); }

// чутливість: цифрове підсилення 18 / 24 / 30 дБ (INMP441 сам не підсилює)
void setMicGain(int level) { s_micLvl = level < 0 ? 0 : (level > 2 ? 2 : level); }

size_t micRead(int16_t* stereo, size_t frames, uint32_t timeoutMs) {
  if (!s_audioOk) return 0;
  static int32_t raw[128 * 2];
  int shift = 13 - s_micLvl;                // 24-бітний звук у верхніх бітах слота
  size_t done = 0;
  uint32_t t0 = millis();
  while (done < frames) {
    size_t want = frames - done; if (want > 128) want = 128;
    size_t got = 0;
    uint32_t left = timeoutMs > (millis() - t0) ? timeoutMs - (millis() - t0) : 0;
    i2s_read(PORT, raw, want * 8, &got, pdMS_TO_TICKS(left));
    size_t n = got / 8;
    // INMP441 з L/R на GND говорить у лівому слоті; якщо драйвер поклав його у правий —
    // беремо той слот, де є звук (другий лишається нулем / шумом)
    int64_t aL = 0, aR = 0;
    for (size_t i = 0; i < n; i++) { aL += llabs((int64_t)raw[2 * i]); aR += llabs((int64_t)raw[2 * i + 1]); }
    int slot = aR > aL * 4 ? 1 : 0;
    for (size_t i = 0; i < n; i++) {
      int32_t v = raw[2 * i + slot] >> shift;
      if (v > 32767) v = 32767; else if (v < -32768) v = -32768;
      stereo[2 * (done + i)] = stereo[2 * (done + i) + 1] = (int16_t)v;
    }
    done += n;
    if (n < want) break;                    // час вийшов
  }
  return done;
}
void micFlush() {
  if (!s_audioOk) return;
  int32_t tmp[128];
  size_t got = 0;
  for (int i = 0; i < 64; i++)
    if (i2s_read(PORT, tmp, sizeof(tmp), &got, 0) != ESP_OK || got == 0) break;
}

void playPcm(const int16_t* mono, uint32_t samples, float gain) {
  if (!s_audioOk || !mono || !samples) return;
  s_pcm = nullptr;
  s_pcmLen = samples; s_pcmPos = 0; s_pcmGain = gain;
  s_pcm = mono;
}
bool pcmBusy() { return s_pcm != nullptr; }
void stopPcm() { s_pcm = nullptr; }

}  // namespace buzzer
