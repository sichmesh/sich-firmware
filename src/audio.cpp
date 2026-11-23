// ============================================================
//  audio.cpp  -  SICH-P4 voice memo: onboard mic -> PSRAM -> speaker
//
//  The P4 board has one ES8311 codec for both directions (mic on I2S DIN
//  GPIO11, speaker on DOUT GPIO9, same 16 kHz clocks). buzzer.cpp owns the
//  codec and the full-duplex I2S; here:
//   • a reader task (high priority) pulls the mic samples off the DMA while
//     the UI redraws the level meter, so nothing is lost;
//   • after recording: DC/rumble removal and automatic gain (normalise),
//   • playback goes through the synthesizer's mixer (buzzer::playPcm).
// ============================================================
#include <Arduino.h>
#include <esp_heap_caps.h>
#include "audio.h"
#include "buzzer.h"

namespace audio {
namespace {
constexpr int    SR      = 16000;
constexpr int    MAX_SEC = 10;
constexpr int    BLOCK   = 256;                 // frames per read (16 ms)
int16_t*          s_buf = nullptr;              // mono 16 kHz, PSRAM
volatile uint32_t s_pos = 0, s_target = 0;
volatile int      s_peak = 0;                   // peak of the last block (for the meter)
volatile bool     s_rec = false;
uint32_t          s_len = 0;                    // samples of the last finished recording
TaskHandle_t      s_task = nullptr;

void readerTask(void*) {
  static int16_t st[BLOCK * 2];
  for (;;) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    buzzer::micFlush();                          // old samples from before the button press
    while (s_rec && s_pos < s_target) {
      size_t n = buzzer::micRead(st, BLOCK, 200);
      if (!n) continue;
      int pk = 0;
      uint32_t p = s_pos;
      for (size_t i = 0; i < n && p < s_target; i++, p++) {
        int v = ((int)st[2 * i] + (int)st[2 * i + 1]) / 2;   // the ADC is mono; whichever slot it uses
        s_buf[p] = (int16_t)v;
        int a = v < 0 ? -v : v;
        if (a > pk) pk = a;
      }
      s_pos = p;
      s_peak = pk;
    }
    s_rec = false;
  }
}

// remove DC and low rumble (1st-order high-pass ~80 Hz), then bring the peak to ~-2 dBFS
void clean(int16_t* b, uint32_t n) {
  if (!n) return;
  const float a = 0.969f;                       // exp(-2*pi*80/16000)
  float px = b[0], py = 0, peak = 1;
  static float tmpPeak;
  for (uint32_t i = 0; i < n; i++) {
    float x = b[i], y = a * (py + x - px);
    px = x; py = y;
    b[i] = (int16_t)(y > 32767 ? 32767 : (y < -32768 ? -32768 : y));
    float m = fabsf(y);
    if (m > peak) peak = m;
  }
  tmpPeak = peak;
  float g = 26000.0f / peak;
  if (g > 8.0f) g = 8.0f;                       // do not blow up pure noise
  if (g < 1.0f) g = 1.0f;
  for (uint32_t i = 0; i < n; i++) {
    float y = b[i] * g;
    b[i] = (int16_t)(y > 32767 ? 32767 : (y < -32768 ? -32768 : y));
  }
  Serial.printf("Voice: %u samples, peak %d -> gain x%.1f\n", (unsigned)n, (int)tmpPeak, g);
}
}  // namespace

void begin() {
  if (!s_buf) s_buf = (int16_t*)heap_caps_malloc(SR * MAX_SEC * sizeof(int16_t), MALLOC_CAP_SPIRAM);
  if (!s_task) xTaskCreatePinnedToCore(readerTask, "micRead", 4096, nullptr, 5, &s_task, 1);
  if (!s_buf) Serial.println("Voice: no PSRAM buffer");
}

void record(int seconds, void (*onChunk)(int peak, float progress)) {
  if (!s_buf || !s_task || !buzzer::audioReady()) { if (onChunk) onChunk(0, 1.0f); return; }
  if (seconds > MAX_SEC) seconds = MAX_SEC;
  buzzer::stopPcm();
  delay(150);                                   // let the start beep fade before the mic listens
  s_pos = 0; s_peak = 0; s_target = (uint32_t)seconds * SR; s_rec = true;
  xTaskNotifyGive(s_task);
  uint32_t t0 = millis();
  while (s_rec && s_pos < s_target) {
    if (onChunk) onChunk(s_peak, (float)s_pos / s_target);
    delay(30);
    if (millis() - t0 > (uint32_t)seconds * 1000 + 1500) break;   // mic delivers nothing: give up
  }
  s_rec = false;
  s_len = s_pos;
  if (s_len < SR / 4) {
    Serial.printf("Voice: only %u samples from the mic (I2S RX?)\n", (unsigned)s_len);
  }
  clean(s_buf, s_len);
  if (onChunk) onChunk(0, 1.0f);
}

void playLast() {
  if (!s_len) return;
  buzzer::playPcm(s_buf, s_len, 1.0f);
  uint32_t t0 = millis(), dur = s_len * 1000 / SR + 600;
  while (buzzer::pcmBusy() && millis() - t0 < dur) delay(20);
  buzzer::stopPcm();
}

bool recStart(int maxSeconds) {
  if (!s_buf || !s_task || !buzzer::audioReady() || s_rec) return false;
  if (maxSeconds > MAX_SEC) maxSeconds = MAX_SEC;
  buzzer::stopPcm();
  s_len = 0; s_pos = 0; s_peak = 0; s_target = (uint32_t)maxSeconds * SR; s_rec = true;
  xTaskNotifyGive(s_task);
  return true;
}
void recStop() {
  if (s_rec) { s_rec = false; delay(25); }          // let the reader finish its block
  s_len = s_pos;
  clean(s_buf, s_len);
}
bool recording()     { return s_rec && s_pos < s_target; }
float recSeconds()   { return (float)s_pos / SR; }
int  recPeak()       { return s_peak; }
const int16_t* lastPcm(uint32_t& n) { n = s_len; return s_buf; }

void beep(int freqHz, int ms) { buzzer::tone(freqHz, ms); }
bool hasRecording() { return s_len > 0; }

}  // namespace audio
