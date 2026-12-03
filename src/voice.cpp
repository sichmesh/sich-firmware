// ============================================================
//  voice.cpp  -  see voice.h
//
//  Packet payload (protocol v2 type VOICE):
//    part     [0] 'V'  [1] clip id  [2] seq  [3] total  [4] quality 0..2  [5] frames in it  [6..] Codec2 frames
//    manifest [0] 'M'  [1] clip id  [2] total  [3] quality  [4..5] frames u16  [6..] per part 8 bytes:
//             SHA-256("SICH voice part v2" | sender node id u32 | the part's payload)[0..8]
//  Parts are not signed (64 B each would cost ~40 % more air); the manifest is (sent first and again last).
//  A part plays only if its hash is in a manifest whose signature checked out: no one can put words into
//  someone else's clip, and an old part played back later belongs to no current manifest.
//  Every packet but the last carries the same number of frames (fpp), so a
//  receiver knows where each one goes even if some are lost.
// ============================================================
#include <Arduino.h>
#include <Preferences.h>
#include <esp_heap_caps.h>
#include "psstack.h"
#include <codec2.h>
#include "voice.h"
#include "audio.h"
#include "buzzer.h"
#include "lora_mesh.h"
#include "gps.h"
#include "chat.h"
#include "seccore.h"

namespace voice {
namespace {

// ---- settings ----
int      s_q = 1, s_len = 1, s_mic = 1;
bool     s_auto = true, s_roger = true;
uint32_t s_to = 0xFFFFFFFFUL;
const int LEN_S[3] = {3, 5, 8};
const int C2MODE[3] = {CODEC2_MODE_700C, CODEC2_MODE_1300, CODEC2_MODE_2400};

void save() {
  Preferences p; p.begin("radio", false);
  p.putUChar("q", s_q); p.putUChar("len", s_len); p.putUChar("mic", s_mic);
  p.putBool("auto", s_auto); p.putBool("roger", s_roger);
  p.end();
}

// codec geometry for a quality level (same numbers on both ends).
// Fixed table: codec2_create() needs ~10 KB of stack (make_analysis_window),
// so it must never run on the 8 KB loopTask / radio task - only in the voice task.
// 700C: 320 samples / 4 B, 1300: 320 / 7 B, 2400: 160 / 6 B (checked in checkGeo()).
struct Geo { int spf, bpf, frameMs, fpp; };
constexpr int GEO_SPF[3] = {320, 320, 160};
constexpr int GEO_BPF[3] = {4, 7, 6};
Geo geo(int q) {
  if (q < 0 || q > 2) q = 1;
  Geo g;
  g.spf = GEO_SPF[q];
  g.bpf = GEO_BPF[q];
  g.frameMs = g.spf / 8;                            // 8 kHz
  g.fpp = (mesh::MAX_SICH_DM - 6) / g.bpf;          // one size for all: a part to one node goes in a DM (171 B)
  return g;
}
// runs once inside the voice task (deep stack): the library must agree with the table
void checkGeo() {
  for (int q = 0; q < 3; q++) {
    CODEC2* c = codec2_create(C2MODE[q]);
    if (!c) { Serial.printf("Voice q%d: codec2_create failed\n", q); continue; }
    int spf = codec2_samples_per_frame(c), bpf = codec2_bytes_per_frame(c);
    codec2_destroy(c);
    Geo g = geo(q);
    Serial.printf("Voice q%d: %d samples/frame, %d B/frame, %d frames/packet%s\n",
                  q, spf, bpf, g.fpp, (spf == g.spf && bpf == g.bpf) ? "" : "  << MISMATCH");
  }
}

SemaphoreHandle_t s_mx = nullptr;

constexpr int MAXPARTS = (mesh::MAX_SICH_SIGNED - 6) / 8;    // 18: one manifest holds all part hashes
// the part hash the manifest lists (bound to the sender: a part cannot move to another sender's clip)
void partHash(uint32_t from, const uint8_t* p, int len, uint8_t out[8]) {
  uint8_t b[18 + 4 + mesh::MAX_SICH_PAYLOAD], h[32];
  if (len > mesh::MAX_SICH_PAYLOAD) len = mesh::MAX_SICH_PAYLOAD;
  memcpy(b, "SICH voice part v2", 18); memcpy(b + 18, &from, 4); memcpy(b + 22, p, len);
  sec::sha256(b, 22 + len, h); memcpy(out, h, 8);
}

// ---- incoming reassembly ----
struct Rx {
  bool used; uint32_t from, to; uint8_t id, q, total, got[32]; uint16_t frames; int16_t rssi, snr; uint32_t last; uint8_t* buf;
  bool man; uint16_t manFrames; uint8_t mh[MAXPARTS][8];   // the checked manifest
  uint8_t ph[32][8];                                        // each received part's hash
};
constexpr int NRX = 4;
Rx       s_rx[NRX];
volatile uint32_t s_received = 0;
portMUX_TYPE s_rxMux = portMUX_INITIALIZER_UNLOCKED;     // radio task <-> voice task
constexpr int RXBUF = 32 * 240;

// ---- state ----
volatile State s_state = IDLE;
volatile int   s_part = 0, s_total = 0;
volatile uint32_t s_playId = 0;                  // chat entry being played, 0 = none
volatile bool  s_stop = false;
uint32_t       s_playT0 = 0, s_playMs = 0;
uint8_t        s_clipId = 0;
char           s_err[48] = "";
TaskHandle_t   s_task = nullptr;
QueueHandle_t  s_q2 = nullptr;
// state changes from two tasks (UI: REC; voice task: PLAYING) go through one critical section
portMUX_TYPE s_stMux = portMUX_INITIALIZER_UNLOCKED;
bool claim(State from, State to) {
  bool ok = false;
  portENTER_CRITICAL(&s_stMux);
  if (s_state == from) { s_state = to; ok = true; }
  portEXIT_CRITICAL(&s_stMux);
  return ok;
}
enum Job : uint8_t { J_SEND, J_PLAY, J_CHECK };
struct Msg { Job j; uint32_t arg; };

// ---- resampling 16 kHz <-> 8 kHz: windowed-sinc half-band low-pass ----
constexpr int NT = 31;
float s_h[NT];
void makeFilter() {
  const float fc = 0.22f;                           // of 16 kHz -> ~3.5 kHz
  float sum = 0;
  for (int i = 0; i < NT; i++) {
    int m = i - NT / 2;
    float x = m == 0 ? 2 * fc : sinf(2 * (float)M_PI * fc * m) / ((float)M_PI * m);
    float w = 0.54f - 0.46f * cosf(2 * (float)M_PI * i / (NT - 1));
    s_h[i] = x * w; sum += s_h[i];
  }
  for (float& v : s_h) v /= sum;
}
uint32_t down2(const int16_t* in, uint32_t n, int16_t* out) {
  uint32_t m = n / 2;
  for (uint32_t k = 0; k < m; k++) {
    float acc = 0; int c = 2 * k;
    for (int i = 0; i < NT; i++) { int j = c - i + NT / 2; if (j >= 0 && j < (int)n) acc += s_h[i] * in[j]; }
    out[k] = (int16_t)(acc > 32767 ? 32767 : (acc < -32768 ? -32768 : acc));
  }
  return m;
}
void up2(const int16_t* in, uint32_t m, int16_t* out) {   // out has 2m samples
  for (uint32_t k = 0; k < 2 * m; k++) {
    float acc = 0;
    for (int i = 0; i < NT; i++) {
      int j = (int)k - i + NT / 2;
      if (j >= 0 && (j & 1) == 0 && (uint32_t)(j / 2) < m) acc += s_h[i] * in[j / 2];
    }
    acc *= 2;
    out[k] = (int16_t)(acc > 32767 ? 32767 : (acc < -32768 ? -32768 : acc));
  }
}

// waveform for the chat bubble: ENV_N bars 0..15 (RMS per slice, scaled to the loudest)
void envelope(const int16_t* pcm, uint32_t n, uint8_t* env) {
  float r[chat::ENV_N] = {0}, mx = 1;
  for (int k = 0; k < chat::ENV_N; k++) {
    uint32_t a = n * k / chat::ENV_N, b = n * (k + 1) / chat::ENV_N;
    double acc = 0; for (uint32_t i = a; i < b; i++) acc += (double)pcm[i] * pcm[i];
    r[k] = b > a ? sqrtf((float)(acc / (b - a))) : 0;
    if (r[k] > mx) mx = r[k];
  }
  for (int k = 0; k < chat::ENV_N; k++) { int v = (int)(r[k] / mx * 15 + 0.5f); env[k] = v < 1 ? 1 : (v > 15 ? 15 : v); }
}

int16_t* s_pcm8 = nullptr;                          // 8 s at 8 kHz
int16_t* s_out  = nullptr;                          // 8 s at 16 kHz (playback)
constexpr uint32_t MAX8 = 8 * 8000 + 640;

// ---- jobs ----
void doSend() {
  uint32_t n16; const int16_t* pcm = audio::lastPcm(n16);
  if (!pcm || n16 < 4000) { strcpy(s_err, "too short - hold longer"); s_state = IDLE; return; }
  uint32_t n8 = down2(pcm, n16 > 2 * MAX8 ? 2 * MAX8 : n16, s_pcm8);
  const int q = s_q;
  Geo g = geo(q);
  CODEC2* c2 = codec2_create(C2MODE[q]);
  int frames = n8 / g.spf;
  uint8_t* enc = (uint8_t*)heap_caps_malloc(frames * g.bpf + 8, MALLOC_CAP_SPIRAM);
  if (!c2 || !enc) { if (c2) codec2_destroy(c2); free(enc); strcpy(s_err, "out of memory"); s_state = IDLE; return; }
  for (int f = 0; f < frames; f++) codec2_encode(c2, enc + f * g.bpf, s_pcm8 + f * g.spf);
  codec2_destroy(c2);
  uint8_t env[chat::ENV_N]; envelope(s_pcm8, frames * g.spf, env);

  int total = (frames + g.fpp - 1) / g.fpp;
  if (total > MAXPARTS) { total = MAXPARTS; frames = MAXPARTS * g.fpp; }
  uint32_t id = chat::addVoiceTx(s_to, q, frames, frames * g.frameMs, total, enc, frames * g.bpf, env);
  if (s_to == mesh::OPEN_CH) { strcpy(s_err, "open network: receive only"); chat::voiceTxProgress(id, 0, chat::FAILED); free(enc); s_state = IDLE; buzzer::error(); return; }
  if (!mesh::radioOk()) { strcpy(s_err, "LoRa is off"); chat::voiceTxProgress(id, 0, chat::FAILED); free(enc); s_state = IDLE; buzzer::error(); return; }
  // the legal airtime budget of the band
  const bool dir = s_to != 0xFFFFFFFFUL;                     // a clip to one node: every frame a DM
  uint32_t need = 2 * mesh::airtimeMs((dir ? mesh::DM_OVER : 31 + 64) + 6 + 8 * total);   // the manifest, twice
  for (int k = 0; k < total; k++) {
    int fr = (k == total - 1) ? frames - k * g.fpp : g.fpp;
    need += mesh::airtimeMs((dir ? mesh::DM_OVER : 31) + 6 + fr * g.bpf);
  }
  if (mesh::airUsedMs() + need > mesh::airLimitMs()) {
    snprintf(s_err, sizeof(s_err), "airtime limit: %lu s left", (unsigned long)((mesh::airLimitMs() > mesh::airUsedMs() ? mesh::airLimitMs() - mesh::airUsedMs() : 0) / 1000));
    chat::voiceTxProgress(id, 0, chat::FAILED); free(enc); s_state = IDLE; buzzer::error(); return;
  }
  s_state = SENDING; s_total = total; s_part = 0;
  uint8_t cid = ++s_clipId, pkt[256], man[mesh::MAX_SICH_SIGNED];
  auto part = [&](int k) {                                    // the payload of part k into pkt -> its length
    int fr = (k == total - 1) ? frames - k * g.fpp : g.fpp;
    pkt[0] = 'V'; pkt[1] = cid; pkt[2] = (uint8_t)k; pkt[3] = (uint8_t)total; pkt[4] = (uint8_t)q; pkt[5] = (uint8_t)fr;
    memcpy(pkt + 6, enc + k * g.fpp * g.bpf, fr * g.bpf);
    return 6 + fr * g.bpf;
  };
  const uint32_t me = mesh::nodeId();
  man[0] = 'M'; man[1] = cid; man[2] = (uint8_t)total; man[3] = (uint8_t)q; man[4] = (uint8_t)frames; man[5] = (uint8_t)(frames >> 8);
  for (int k = 0; k < total; k++) { int n = part(k); partHash(me, pkt, n, man + 6 + 8 * k); }
  const int manN = 6 + 8 * total;
  bool ok = mesh::sendSich(s_to, man, manN);
  for (int k = 0; k < total; k++) {
    int n = part(k);
    ok = mesh::sendSich(s_to, pkt, n) && ok;
    s_part = k + 1;
    chat::voiceTxProgress(id, (uint8_t)(k + 1), chat::SENDING);
    vTaskDelay(pdMS_TO_TICKS(30));
  }
  mesh::sendSich(s_to, man, manN);                            // again: a receiver that missed the first still checks the parts
  free(enc);
  chat::voiceTxProgress(id, (uint8_t)total, ok ? chat::SENT : chat::FAILED);
  if (!ok) strcpy(s_err, "transmit error");
  Serial.printf("Voice TX: %d frames (%d B/frame, q%d) in %d packets, %s\n", frames, g.bpf, q, total, ok ? "OK" : "FAIL");
  if (ok) { if (s_roger) { buzzer::tone(1200, 70); } buzzer::tx(); }
  s_state = IDLE;
}

// decode a clip into s_pcm8 (lost packets -> silence); returns 8 kHz samples
uint32_t decode(const uint8_t* data, int q, int frames, uint32_t gotMask) {
  Geo g = geo(q);
  CODEC2* c2 = codec2_create(C2MODE[q]);
  if (!c2) return 0;
  uint32_t n8 = 0;
  for (int f = 0; f < frames && n8 + g.spf <= MAX8; f++) {
    int pk = f / g.fpp;
    if (pk < 32 && (gotMask >> pk) & 1) codec2_decode(c2, s_pcm8 + n8, data + f * g.bpf);
    else memset(s_pcm8 + n8, 0, g.spf * 2);
    n8 += g.spf;
  }
  codec2_destroy(c2);
  return n8;
}

void doPlay(uint32_t id) {
  if (!claim(IDLE, PLAYING)) return;                 // recording / sending: do not play over it
  s_stop = false;
  uint8_t* data = nullptr; int bytes = 0; uint8_t q = 1, pkts = 0; uint16_t frames = 0; uint32_t mask = 0;
  if (!chat::voiceData(id, data, bytes, q, frames, mask, pkts)) { s_state = IDLE; return; }
  Geo g = geo(q);
  if (frames * g.bpf > bytes) frames = bytes / g.bpf;
  uint32_t n8 = decode(data, q, frames, mask);
  free(data);
  if (!n8 || s_stop) { s_state = IDLE; return; }
  up2(s_pcm8, n8, s_out);
  s_playId = id; s_playT0 = millis(); s_playMs = n8 / 8;
  buzzer::playPcm(s_out, n8 * 2, 1.0f);
  while (buzzer::pcmBusy() && !s_stop) vTaskDelay(pdMS_TO_TICKS(20));
  if (s_stop) buzzer::stopPcm();
  else if (s_roger) { buzzer::tone(1000, 60); vTaskDelay(pdMS_TO_TICKS(80)); }
  s_playId = 0;
  s_state = IDLE;
}

// finished or timed-out incoming clips -> the chat
void doCheck() {
  for (auto& slot : s_rx) {
    Rx r;
    bool take = false, done = false;
    int have = 0;
    portENTER_CRITICAL(&s_rxMux);
    if (slot.used) {
      for (int k = 0; k < slot.total; k++) have += slot.got[k];
      done = have == slot.total && slot.man;
      if (done || millis() - slot.last >= 3500) { r = slot; take = true; slot.used = false; slot.buf = nullptr; }
    }
    portEXIT_CRITICAL(&s_rxMux);
    if (!take) continue;
    if (!r.man) {                                            // no checked manifest: who said it is not known - not played
      Serial.printf("Voice RX from %08lx: no signed manifest, %d parts dropped\n", (unsigned long)r.from, have);
      free(r.buf); continue;
    }
    Geo g = geo(r.q);
    uint32_t mask = 0; int good = 0;
    for (int k = 0; k < r.total && k < MAXPARTS; k++) if (r.got[k] && !memcmp(r.ph[k], r.mh[k], 8)) { mask |= 1u << k; good++; }
    if (!good) { free(r.buf); continue; }
    have = good;
    int frames = r.manFrames;                                // from the signed manifest
    if (frames > r.total * g.fpp) frames = r.total * g.fpp;
    uint8_t env[chat::ENV_N] = {0};
    uint32_t n8 = decode(r.buf, r.q, frames, mask);
    if (n8) envelope(s_pcm8, n8, env);
    uint32_t id = chat::addVoiceRx(r.from, r.to, r.q, frames, frames * g.frameMs, r.total, mask, r.buf, frames * g.bpf, env, r.rssi, r.snr);
    free(r.buf);
    Serial.printf("Voice RX from %08lx: %d/%d packets, %d frames\n", (unsigned long)r.from, have, r.total, frames);
    s_received = s_received + 1;
    if (s_auto && s_state == IDLE && id) doPlay(id);
  }
}

void task(void*) {
  checkGeo();
  Serial.printf("Voice task: stack free %u B\n", (unsigned)uxTaskGetStackHighWaterMark(nullptr));
  for (;;) {
    Msg m;
    if (xQueueReceive(s_q2, &m, pdMS_TO_TICKS(250)) == pdTRUE) {
      if (m.j == J_SEND) doSend();
      else if (m.j == J_PLAY) doPlay(m.arg);
      else if (m.j == J_CHECK) {}
    }
    doCheck();
  }
}

// the slot of clip (from, id); a new one gets a buffer (call inside s_rxMux with `fresh` allocated outside)
// man: a checked manifest asks - a slot with no manifest yet and another shape (made up from unsigned parts) gives way
// to it (parts under someone's sid cannot block that sender's next clip)
Rx* slotFor(uint32_t from, uint32_t to, uint8_t id, uint8_t q, uint8_t total, uint8_t*& fresh, bool man = false) {
  for (auto& x : s_rx) if (x.used && x.from == from && x.id == id) {
    if (x.q == q && x.total == total) return &x;
    if (!man || x.man) return nullptr;
    x.used = false;                                          // (its buffer is reused below)
  }
  Rx* r = nullptr;
  for (auto& x : s_rx) if (!x.used) { r = &x; break; }
  if (!r) for (auto& x : s_rx) if (!x.man && (!r || x.last < r->last)) r = &x;   // a clip with a checked manifest stays
  if (!r) { r = &s_rx[0]; for (auto& x : s_rx) if (x.last < r->last) r = &x; }
  uint8_t* old = r->buf;
  *r = Rx{};
  r->buf = fresh; fresh = old;                               // the spare/old buffer is freed by the caller
  r->used = r->buf != nullptr; r->from = from; r->to = to; r->id = id; r->q = q; r->total = total;
  return r->used ? r : nullptr;
}
// radio task: copy the chunk and return
void onRadio(uint32_t from, uint32_t to, const uint8_t* p, int len, float rssi, float snr, bool verified) {
  if (len < 7) return;
  if (p[0] == 'M') {                                         // a manifest: only with a checked signature
    if (!verified) return;
    uint8_t id = p[1], total = p[2], q = p[3]; uint16_t frames = p[4] | (p[5] << 8);
    if (q > 2 || total == 0 || total > MAXPARTS || len < 6 + 8 * total) return;
    uint8_t* fresh = (uint8_t*)heap_caps_malloc(RXBUF, MALLOC_CAP_SPIRAM);
    portENTER_CRITICAL(&s_rxMux);
    Rx* r = slotFor(from, to, id, q, total, fresh, true);
    if (r && !r->man) { r->man = true; r->manFrames = frames; memcpy(r->mh, p + 6, 8 * total); }
    if (r) r->last = millis();
    portEXIT_CRITICAL(&s_rxMux);
    free(fresh);
    return;
  }
  if (p[0] != 'V') return;
  uint8_t id = p[1], seq = p[2], total = p[3], q = p[4], fr = p[5];
  if (q > 2 || total == 0 || total > MAXPARTS || seq >= total) return;
  Geo g = geo(q);
  if (6 + fr * g.bpf > len || fr > g.fpp) return;
  uint8_t h[8]; partHash(from, p, 6 + fr * g.bpf, h);
  uint8_t* fresh = (uint8_t*)heap_caps_malloc(RXBUF, MALLOC_CAP_SPIRAM);   // outside the lock
  portENTER_CRITICAL(&s_rxMux);
  Rx* r = slotFor(from, to, id, q, total, fresh);
  // with the manifest known only the listed part is taken (a forged one cannot take its place); before it, a later
  // copy may replace an earlier one (checked when the manifest comes)
  const bool fits = r && (!r->man || !memcmp(h, r->mh[seq], 8));
  if (fits && (!r->got[seq] || (r->man && memcmp(r->ph[seq], r->mh[seq], 8)) || (!r->man && memcmp(r->ph[seq], h, 8)))) {
    memcpy(r->buf + seq * g.fpp * g.bpf, p + 6, fr * g.bpf);
    memcpy(r->ph[seq], h, 8);
    r->got[seq] = 1;
    uint16_t end = seq * g.fpp + fr;
    if (end > r->frames) r->frames = end;
    r->rssi = (int16_t)rssi; r->snr = (int16_t)snr;
  }
  if (r) r->last = millis();
  portEXIT_CRITICAL(&s_rxMux);
  free(fresh);
}

}  // namespace

void begin() {
  Preferences p; p.begin("radio", true);
  s_q = p.getUChar("q", 1); s_len = p.getUChar("len", 1); s_mic = p.getUChar("mic", 1);
  s_auto = p.getBool("auto", true); s_roger = p.getBool("roger", true);
  p.end();
  if (s_q > 2) s_q = 1; if (s_len > 2) s_len = 1; if (s_mic > 2) s_mic = 1;
  buzzer::setMicGain(s_mic);
  makeFilter();
  s_mx = xSemaphoreCreateMutex();
  s_pcm8 = (int16_t*)heap_caps_malloc(MAX8 * 2, MALLOC_CAP_SPIRAM);
  s_out  = (int16_t*)heap_caps_malloc(MAX8 * 4, MALLOC_CAP_SPIRAM);
  s_q2 = xQueueCreate(4, sizeof(Msg));
  // Codec2 wants a deep stack
  taskInPsram(task, "voice", 32768, nullptr, 2, &s_task, 1);   // stack in PSRAM: the task never touches the flash
  mesh::setRawHandler(onRadio);
  if (!s_task) Serial.println("Voice: task not started (no RAM for its 32 KB stack)");
}

int  quality()            { return s_q; }
void setQuality(int q)    { if (q >= 0 && q <= 2) { s_q = q; save(); } }
int  lengthIdx()          { return s_len; }
void setLengthIdx(int i)  { if (i >= 0 && i <= 2) { s_len = i; save(); } }
int  maxSeconds()         { return LEN_S[s_len]; }
bool autoplay()           { return s_auto; }
void setAutoplay(bool on) { s_auto = on; save(); }
bool roger()              { return s_roger; }
void setRoger(bool on)    { s_roger = on; save(); }
int  micSens()            { return s_mic; }
void setMicSens(int s)    { if (s >= 0 && s <= 2) { s_mic = s; buzzer::setMicGain(s); save(); } }
uint32_t to()             { return s_to; }
void setTo(uint32_t id)   { s_to = id; }

State state()             { return s_state; }
int   sendPart()          { return s_part; }
int   sendTotal()         { return s_total; }
const char* lastError()   { return s_err; }

bool pttDown() {
  s_err[0] = 0;
  if (!s_q2) { strcpy(s_err, "no voice on this device"); return false; }   // begin() never ran (Heltec V4)
  if (!claim(IDLE, REC)) return false;
  buzzer::stopPcm();
  if (!audio::recStart(maxSeconds())) { strcpy(s_err, "microphone not ready"); s_state = IDLE; return false; }
  return true;
}
void pttUp(bool cancel) {
  if (s_state != REC) return;
  audio::recStop();
  if (cancel) { s_state = IDLE; strcpy(s_err, "cancelled"); return; }
  s_state = SENDING; s_part = 0; s_total = 0;
  Msg m{J_SEND, 0};
  if (xQueueSend(s_q2, &m, 0) != pdTRUE) { s_state = IDLE; strcpy(s_err, "busy, try again"); }
}

void play(uint32_t id) {
  if (s_state == PLAYING) { s_stop = true; return; }
  if (s_state != IDLE || !s_q2) return;                 // !s_q2: begin() never ran (Heltec V4: no speaker)
  Msg m{J_PLAY, id}; xQueueSend(s_q2, &m, 0);
}
void stop() { if (s_state == PLAYING) s_stop = true; }
uint32_t playingId() { return s_playId; }
float playProgress() { if (!s_playId || !s_playMs) return 0; float k = (float)(millis() - s_playT0) / s_playMs; return k > 1 ? 1 : k; }
uint32_t received() { return s_received; }

uint32_t clipAirMs() {
  Geo g = geo(s_q);
  int frames = maxSeconds() * 1000 / g.frameMs;
  int total = (frames + g.fpp - 1) / g.fpp;
  uint32_t ms = 0;
  for (int k = 0; k < total; k++) { int fr = (k == total - 1) ? frames - k * g.fpp : g.fpp; ms += mesh::airtimeMs(31 + 6 + fr * g.bpf); }
  ms += 2 * mesh::airtimeMs(31 + 64 + 6 + 8 * total);
  return ms;
}

}  // namespace voice
