// ============================================================
//  sos.cpp  -  see sos.h
// ============================================================
#include "sos.h"
#include <Arduino.h>
#include <Preferences.h>
#include <ctype.h>
#include "chat.h"
#include "lora_mesh.h"
#include "gps.h"

namespace sos {
bool parseEx(const char* t, int& type, bool& hasPos, bool& lastFix, double& lat, double& lon, bool& cancel, bool& machine);
namespace {

portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;

// ---------------------------------------------------------------- ours
volatile bool s_on = false;
volatile uint8_t s_type = GENERAL;
uint32_t s_t0 = 0;                     // millis() of the start
volatile int s_sent = 0;
volatile uint32_t s_next = 0;          // millis() of the next repeat
volatile uint32_t s_cancelAt = 0;      // a second cancel copy, sent by the task
const char* volatile s_wait = "";
struct Ack { uint32_t id, t; };
constexpr int ACK_N = 16;
Ack s_acks[ACK_N]; int s_ackN = 0;

// ---------------------------------------------------------------- heard
constexpr int IN_N = 8;
constexpr uint32_t STALE_MS = 30UL * 60 * 1000;   // an SOS not heard for 30 min is over
In  s_in[IN_N]; int s_inN = 0;
uint32_t s_alarmQ[4]; int s_alH = 0, s_alT = 0;
uint32_t s_cancelQ[4]; int s_caH = 0, s_caT = 0;

const char* const NAMES[TYPE_N] = {"GENERAL", "MEDICAL", "UNDER FIRE"};

uint32_t interval(uint32_t el) { return el < 60000 ? 10000 : (el < 600000 ? 30000 : 60000); }

void saveState() {
  Preferences p; p.begin("sos", false); p.putBool("on", s_on); p.putUChar("type", s_type); p.putUShort("sent", (uint16_t)s_sent); p.end();
}
void saveAcks() {                       // the node ids that answered (survive a restart during an SOS)
  uint32_t ids[ACK_N]; int n;
  portENTER_CRITICAL(&s_mux); n = s_ackN; for (int i = 0; i < n; i++) ids[i] = s_acks[i].id; portEXIT_CRITICAL(&s_mux);
  Preferences p; p.begin("sos", false); p.putBytes("acks", ids, n * 4); p.end();
}

// "⚠ SOS MEDICAL 50.45012N 30.52341E #3"
int buildText(char* o, int n, int seq) {
  int k = snprintf(o, n, "\xE2\x9A\xA0 SOS %s ", NAMES[s_type]);
  if (gps::hasFix()) {
    double la = gps::lat(), lo = gps::lon();
    k += snprintf(o + k, n - k, "%.5f%c %.5f%c", fabs(la), la < 0 ? 'S' : 'N', fabs(lo), lo < 0 ? 'W' : 'E');
  } else if (gps::hasLastFix()) {
    double la = gps::lastLat(), lo = gps::lastLon();
    k += snprintf(o + k, n - k, "%.5f%c %.5f%c LAST", fabs(la), la < 0 ? 'S' : 'N', fabs(lo), lo < 0 ? 'W' : 'E');
  } else k += snprintf(o + k, n - k, "NO POS");
  k += snprintf(o + k, n - k, " #%d", seq);
  return k < n ? k : n - 1;
}

// one text to everyone straight on the air (repeats: not stored in the chat)
bool airSend(const char* t, bool repeat) {
  int len = strlen(t);
  if (!mesh::radioOk()) { s_wait = "LoRa is off"; return false; }
  uint32_t lim = repeat ? mesh::airLimitMs() * 85 / 100 : mesh::airLimitMs();   // repeats leave 15 % for chat, ACKs (relays stop at 60 %)
  if (mesh::airUsedMs() + mesh::airtimeMs(mesh::textPacketLen(len)) > lim) { s_wait = "airtime budget"; return false; }
  s_wait = "";
  if (repeat && !s_on) return false;
  return mesh::sendText(chat::ALL, t, len, false, mesh::newPacketId());
}

// one pass of the task (every 200 ms): the cancel copy, the next repeat
void step() {
  uint32_t now = millis();
  if (s_cancelAt && (int32_t)(now - s_cancelAt) >= 0) {
    if (airSend("\xE2\x9C\x93 SOS CANCELLED", false) || !mesh::radioOk()) s_cancelAt = 0;
    else s_cancelAt = now + 2000;
  }
  if (!s_on || (int32_t)(now - s_next) < 0) return;
  char t[80]; buildText(t, sizeof(t), s_sent + 1);
  if (!s_on) return;                            // cancelled meanwhile: no repeat after the cancel
  if (airSend(t, true)) {
    s_sent = s_sent + 1;
    saveState();
    s_next = now + interval(now - s_t0);
    Serial.printf("SOS: sent #%d (%s), next in %lu s\n", s_sent, t, (unsigned long)(interval(now - s_t0) / 1000));
  } else s_next = now + 2000;                   // budget / radio: try again soon
}
volatile bool s_acksDirty = false;      // saveAcks() wanted by the chat task: its stack is in PSRAM, so no flash writes there
void task(void*) {
  for (;;) {
    vTaskDelay(pdMS_TO_TICKS(200));
    if (s_acksDirty) { s_acksDirty = false; saveAcks(); }   // this task's stack is internal: NVS may be written here
    step();
  }
}

// ---------------------------------------------------------------- parsing
In* findIn(uint32_t from) { for (int i = 0; i < s_inN; i++) if (s_in[i].from == from) return &s_in[i]; return nullptr; }

// chat filter (chat task): true = a repeat, do not store it as a new message
bool onText(uint32_t from, uint32_t to, const char* t) {
  uint32_t now = millis();
  if (to == mesh::nodeId() && from != mesh::nodeId()) {           // a direct message while our SOS is on = ACK
    portENTER_CRITICAL(&s_mux);
    bool added = false;
    if (s_on) {
      bool have = false; for (int i = 0; i < s_ackN; i++) if (s_acks[i].id == from) have = true;
      if (!have && s_ackN < ACK_N) { s_acks[s_ackN++] = {from, now}; added = true; }
    }
    portEXIT_CRITICAL(&s_mux);
    if (added) s_acksDirty = true;                                 // saved by the SOS task (we run in the chat task)
  }
  if (to != chat::ALL) return false;
  int ty; bool hp, lf, cancel, machine; double la, lo;
  if (!parseEx(t, ty, hp, lf, la, lo, cancel, machine)) return false;
  bool repeat = false;
  portENTER_CRITICAL(&s_mux);
  In* e = findIn(from);
  if (cancel) {
    if (e && !e->cancelled) {
      e->cancelled = true; e->lastMs = now;
      s_cancelQ[s_caH] = from; s_caH = (s_caH + 1) % 4; if (s_caH == s_caT) s_caT = (s_caT + 1) % 4;
    } else if (e && e->cancelled && machine) repeat = true;      // the second copy of the cancel
  } else if (e && !e->cancelled && now - e->lastMs < STALE_MS) {  // the same SOS again
    e->count++; e->lastMs = now; e->type = ty;
    if (hp) { e->hasPos = true; e->lastFix = lf; e->lat = la; e->lon = lo; }
    repeat = machine;                                             // typed by a person: keep it in the chat
  } else if (e && e->cancelled && machine && now - e->lastMs < 30000) {
    repeat = true;                                                // a repeat that crossed the cancel on the air
  } else {                                                        // a new SOS
    if (!e) {
      if (s_inN < IN_N) e = &s_in[s_inN++];
      else { e = &s_in[0]; for (int i = 1; i < IN_N; i++) if (now - s_in[i].lastMs > now - e->lastMs) e = &s_in[i]; }   // the oldest
    }
    memset(e, 0, sizeof(*e));
    e->from = from; e->type = ty; e->hasPos = hp; e->lastFix = lf; e->lat = la; e->lon = lo;
    e->firstMs = e->lastMs = now; e->count = 1;
    s_alarmQ[s_alH] = from; s_alH = (s_alH + 1) % 4; if (s_alH == s_alT) s_alT = (s_alT + 1) % 4;
  }
  portEXIT_CRITICAL(&s_mux);
  return repeat;
}

}  // namespace

const char* typeName(int t) { return (t >= 0 && t < TYPE_N) ? NAMES[t] : NAMES[0]; }

// "SOS" [punctuation] [TYPE] [lat lon [LAST] | NO POS] [#n] [punctuation] - nothing else (so a reply like
// "SOS received, coming" is not an SOS). Coordinates need a decimal point or a hemisphere letter.
// machine = the format our firmware sends (⚠ ... #n): its repeats are dropped from the chat.
bool parseEx(const char* t, int& type, bool& hasPos, bool& lastFix, double& lat, double& lon, bool& cancel, bool& machine) {
  type = GENERAL; hasPos = lastFix = cancel = machine = false; lat = lon = 0;
  const char* p = t;
  auto sp = [&]() { while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') p++; };
  auto punct = [&]() { while (*p == '!' || *p == '.' || *p == ',' || *p == ':' || *p == ';' || *p == '-' || *p == ' ' || *p == '\n' || *p == '\r' || *p == '\t') p++; };
  auto kw = [&](const char* w) { int l = strlen(w); if (strncasecmp(p, w, l) || isalnum((uint8_t)p[l])) return false; p += l; return true; };
  sp();
  bool warn = !strncmp(p, "\xE2\x9A\xA0", 3), check = !strncmp(p, "\xE2\x9C\x93", 3);
  if (warn || check) p += 3;
  sp();
  if (!kw("SOS")) return false;
  punct();
  if (kw("CANCELLED") || kw("CANCELED") || kw("CANCEL")) { punct(); if (*p) return false; cancel = true; machine = check; return true; }
  if (kw("UNDER")) { sp(); if (!kw("FIRE")) return false; type = FIRE; }
  else if (kw("FIRE")) type = FIRE;
  else if (kw("MEDICAL")) type = MEDICAL;
  else if (kw("GENERAL") || kw("HELP")) type = GENERAL;
  sp();
  const char* q = p; double a, b;
  auto coord2 = [&](double& v, char pos, char neg) -> bool {
    while (*q == ' ' || *q == ',') q++;
    char* e; v = strtod(q, &e);
    if (e == q) return false;
    bool dot = memchr(q, '.', e - q) != nullptr;
    q = e;
    if ((uint8_t)q[0] == 0xC2 && (uint8_t)q[1] == 0xB0) q += 2;
    char c = toupper((uint8_t)*q); bool hemi = false;
    if (c == pos) { q++; hemi = true; } else if (c == neg) { v = -v; q++; hemi = true; }
    return dot || hemi;
  };
  if (coord2(a, 'N', 'S') && coord2(b, 'E', 'W') && a >= -90 && a <= 90 && b >= -180 && b <= 180 && !(a == 0 && b == 0)) {
    hasPos = true; lat = a; lon = b; p = q; sp();
    if (kw("LAST")) { lastFix = true; sp(); }
  } else if (kw("NO")) { sp(); if (!kw("POS")) return false; sp(); }
  bool seq = false;
  if (*p == '#') { p++; if (!isdigit((uint8_t)*p)) return false; while (isdigit((uint8_t)*p)) p++; seq = true; }
  punct();
  if (*p) return false;
  machine = warn && seq;
  return true;
}
bool parse(const char* t, int& type, bool& hasPos, bool& lastFix, double& lat, double& lon, bool& cancel) {
  bool m; return parseEx(t, type, hasPos, lastFix, lat, lon, cancel, m);
}

void begin() {
  chat::setTextFilter(onText);
  Preferences p; p.begin("sos", true); bool on = p.getBool("on", false); uint8_t ty = p.getUChar("type", 0);
  int sentBefore = p.getUShort("sent", 0); uint32_t ids[ACK_N]; size_t ab = on ? p.getBytes("acks", ids, sizeof(ids)) : 0; p.end();
  xTaskCreatePinnedToCore(task, "sos", 6144, nullptr, 1, nullptr, 1);
  if (on) {                                     // an SOS was on when the power went: go on with it
    s_type = ty < TYPE_N ? ty : GENERAL; s_t0 = millis(); s_sent = sentBefore; s_ackN = 0;
    for (size_t i = 0; i < ab / 4 && i < (size_t)ACK_N; i++) s_acks[s_ackN++] = {ids[i], millis()};
    s_next = millis() + 15000;                  // let the radio come up first
    s_on = true;
    Serial.println("SOS: resumed after a restart");
  }
}

bool start(int type) {
  if (!mesh::radioOk()) return false;
  portENTER_CRITICAL(&s_mux);
  s_type = type >= 0 && type < TYPE_N ? type : GENERAL;
  s_t0 = millis(); s_sent = 1; s_ackN = 0; s_cancelAt = 0;
  s_next = s_t0 + interval(0);
  s_on = true;
  portEXIT_CRITICAL(&s_mux);
  { Preferences p; p.begin("sos", false); p.remove("acks"); p.end(); }   // flash: never inside the critical section
  char t[80]; buildText(t, sizeof(t), 1);
  chat::sendText(chat::ALL, t);                 // the first one goes through the chat: it stays in the history
  saveState();
  return true;
}
void stop() {
  if (!s_on) return;
  s_on = false;
  saveState();
  chat::sendText(chat::ALL, "\xE2\x9C\x93 SOS CANCELLED");
  s_cancelAt = millis() + 6000;                 // and one more copy a little later
}
bool active() { return s_on; }
int  type() { return s_type; }
uint32_t elapsedMs() { return s_on ? millis() - s_t0 : 0; }
int  sent() { return s_sent; }
uint32_t intervalMs() { return interval(elapsedMs()); }
int32_t nextInMs() { return (int32_t)(s_next - millis()); }
const char* waitReason() { return s_on ? s_wait : ""; }
int  ackCount() { return s_ackN; }
bool ackGet(int i, uint32_t& id, uint32_t& ageMs) {
  bool ok = false;
  portENTER_CRITICAL(&s_mux);
  if (i >= 0 && i < s_ackN) { id = s_acks[i].id; ageMs = millis() - s_acks[i].t; ok = true; }
  portEXIT_CRITICAL(&s_mux);
  return ok;
}

int inCount() { return s_inN; }
bool inGet(int i, In& out) {
  bool ok = false;
  portENTER_CRITICAL(&s_mux);
  if (i >= 0 && i < s_inN) {                    // newest first
    int ord[IN_N]; for (int k = 0; k < s_inN; k++) ord[k] = k;
    uint32_t now = millis();
    for (int a = 1; a < s_inN; a++) for (int b = a; b > 0 && now - s_in[ord[b]].lastMs < now - s_in[ord[b - 1]].lastMs; b--) { int t = ord[b]; ord[b] = ord[b - 1]; ord[b - 1] = t; }
    out = s_in[ord[i]]; ok = true;
  }
  portEXIT_CRITICAL(&s_mux);
  return ok;
}
bool inFind(uint32_t from, In& out) {
  bool ok = false;
  portENTER_CRITICAL(&s_mux);
  In* e = findIn(from); if (e) { out = *e; ok = true; }
  portEXIT_CRITICAL(&s_mux);
  return ok;
}
int inActive() {
  int n = 0; uint32_t now = millis();
  portENTER_CRITICAL(&s_mux);
  for (int i = 0; i < s_inN; i++) if (!s_in[i].cancelled && now - s_in[i].lastMs < STALE_MS) n++;
  portEXIT_CRITICAL(&s_mux);
  return n;
}
bool takeAlarm(uint32_t& from) {
  bool ok = false;
  portENTER_CRITICAL(&s_mux);
  if (s_alT != s_alH) { from = s_alarmQ[s_alT]; s_alT = (s_alT + 1) % 4; ok = true; }
  portEXIT_CRITICAL(&s_mux);
  return ok;
}
bool takeCancel(uint32_t& from) {
  bool ok = false;
  portENTER_CRITICAL(&s_mux);
  if (s_caT != s_caH) { from = s_cancelQ[s_caT]; s_caT = (s_caT + 1) % 4; ok = true; }
  portEXIT_CRITICAL(&s_mux);
  return ok;
}
void ack(uint32_t from) {
  portENTER_CRITICAL(&s_mux);
  In* e = findIn(from); if (e) e->acked = true;
  portEXIT_CRITICAL(&s_mux);
  chat::sendText(from, "ACK SOS \xC2\xB7 on my way");
}
void dismiss(uint32_t from) {
  portENTER_CRITICAL(&s_mux);
  In* e = findIn(from); if (e) e->dismissed = true;
  portEXIT_CRITICAL(&s_mux);
}

}  // namespace sos
