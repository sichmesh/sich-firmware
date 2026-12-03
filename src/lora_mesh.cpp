// ============================================================
//  lora_mesh.cpp  -  RadioLib SX1262: the SICH mesh (own packet format, relaying)
//  Runtime on/off + editable params + NVS persistence.
//  SICH-P4: E22-900M30S (SX1262) on SPI3 (GPIO 2/3/4) via the J6 header.
//  The second module, E22-400M30S (SX1268), shares the bus; in this build it
//  is only brought up and put to sleep (dual-band mesh comes later).
// ============================================================
#include <RadioLib.h>
#include "psstack.h"
#ifndef SIM_HOST
#include "esp_memory_utils.h"
#endif
#include <Preferences.h>
#include "config.h"
#include "lora_mesh.h"
#include "sichv2.h"
#include "meshid.h"
#include "join.h"
#include "seccore.h"
#ifndef SICH_HELTEC_V4
#include "mcpx.h"
#endif
#include "gps.h"
#include "scan.h"
#include "monocypher/monocypher.h"
#ifdef SIM_HOST
#include <stdlib.h>
#define DBGP(...) do { if (getenv("DBG")) { fprintf(stderr, "[%08x] ", (unsigned)s_myId); fprintf(stderr, __VA_ARGS__); fprintf(stderr, "\n"); } } while (0)
#else
#define DBGP(...) do {} while (0)
#endif
// every frame from the air in the log (env flag SICH_RX_LOG): where a message stops on its way in
#if defined(SICH_RX_LOG) && !defined(SIM_HOST)
#define RXLOG(...) Serial.printf(__VA_ARGS__)
#else
#define RXLOG(...) do {} while (0)
#endif

namespace {

SPIClass loraSPI(HSPI);                       // HSPI = SPI3 on the ESP32-S3 (the screen is on SPI2)
SX1262   lora = new Module(pin::LORA_NSS, pin::LORA_DIO1,
                           pin::LORA_NRST, pin::LORA_BUSY, loraSPI);
// ---- SICH-S3: the 433 module is a RECEIVER ONLY (EW scanner) ----
// Two 1 W E22 modules sit centimetres apart. To make sure they can never
// transmit into each other, and never both at once:
//  1. the 433 object below refuses every transmit path of RadioLib (transmit,
//     startTransmit, transmitDirect, staging a TX mode) — it cannot send at all;
//  2. its output power is also set to the minimum (-9 dBm) after every begin,
//     in case a future RadioLib version adds a path we do not override;
//  3. before the 868 module sends, the 433 one is taken out of receive
//     (standby) — all of it under one radio mutex, so it cannot overlap;
//  4. the shared RXEN wire goes LOW while the 868 sends (RF switch table below):
//     the 433 module's antenna switch is then open on both paths.
class Rx1268 : public SX1268 {
 public:
  using SX1268::SX1268;
  int16_t transmit(const uint8_t*, size_t, uint8_t = 0) override { return blocked(); }
  int16_t startTransmit(const uint8_t*, size_t, uint8_t = 0) override { return blocked(); }
  int16_t transmitDirect(uint32_t = 0) override { return blocked(); }
  int16_t stageMode(RadioModeType_t mode, RadioModeConfig_t* cfg) override {
    if (mode == RADIOLIB_RADIO_MODE_TX) return blocked();
    return SX1268::stageMode(mode, cfg);
  }
 private:
  static int16_t blocked() { Serial.println("LoRa 433: TRANSMIT BLOCKED (receive-only module)"); return RADIOLIB_ERR_UNSUPPORTED; }
};
Rx1268   lora433(new Module(pin::L2_NSS, pin::L2_DIO1,
                            pin::L2_NRST, pin::L2_BUSY, loraSPI));   // SICH-S3: own NRST (GPIO10)
constexpr int8_t P433_MIN = -9;                   // SX1268 minimum output power, dBm

// SICH-S3 RF switch: RXEN of BOTH modules is one wire (GPIO13); TXEN of each
// module is its own DIO2 (jumper on the module) -> setDio2AsRfSwitch(true).
// The 433 module only ever listens (EW scanner), so RXEN stays HIGH all the
// time and goes LOW only while the 868 module transmits (RXEN and TXEN high
// together would open both paths of the E22's switch at once).
// every unused slot must be RADIOLIB_NC: a 0 there would mean "GPIO0" (the microSD CS)
static_assert(Module::RFSWITCH_MAX_PINS == 5, "RadioLib changed RFSWITCH_MAX_PINS: update RF_PINS");
#ifndef SICH_HELTEC_V4
const uint32_t RF_PINS[Module::RFSWITCH_MAX_PINS] = {(uint32_t)pin::LORA_RXEN, RADIOLIB_NC, RADIOLIB_NC, RADIOLIB_NC, RADIOLIB_NC};
const Module::RfSwitchMode_t RF_TABLE[] = {
  {Module::MODE_IDLE, {HIGH}},
  {Module::MODE_RX,   {HIGH}},
  {Module::MODE_TX,   {LOW}},
  END_OF_MODE_TABLE,
};
void rfSwitch868() { lora.setRfSwitchTable(RF_PINS, RF_TABLE); lora.setDio2AsRfSwitch(true); }
constexpr float lnaDb() { return 0.0f; }          // SICH-S3: the readings as they always were
#else
// Heltec V4: DIO2 switches the FEM between TX and RX; the FEM's other pin goes with it (RadioLib's table):
// GC1109  CPS (GPIO46): HIGH = full PA while sending, LOW otherwise
// KCT8103L CTX (GPIO5): HIGH while sending, LOW = receive through its LNA
enum Fem : uint8_t { FEM_NONE = 0, FEM_GC1109, FEM_KCT8103L };
Fem s_fem = FEM_NONE;
const uint32_t RF_PINS_GC[Module::RFSWITCH_MAX_PINS]  = {(uint32_t)pin::FEM_GC_CPS, RADIOLIB_NC, RADIOLIB_NC, RADIOLIB_NC, RADIOLIB_NC};
const uint32_t RF_PINS_KCT[Module::RFSWITCH_MAX_PINS] = {(uint32_t)pin::FEM_KCT_CTX, RADIOLIB_NC, RADIOLIB_NC, RADIOLIB_NC, RADIOLIB_NC};
const Module::RfSwitchMode_t RF_TABLE[] = {
  {Module::MODE_IDLE, {LOW}},
  {Module::MODE_RX,   {LOW}},
  {Module::MODE_TX,   {HIGH}},
  END_OF_MODE_TABLE,
};
void rfSwitch868() {
  if (s_fem == FEM_GC1109) lora.setRfSwitchTable(RF_PINS_GC, RF_TABLE);
  else if (s_fem == FEM_KCT8103L) lora.setRfSwitchTable(RF_PINS_KCT, RF_TABLE);
  lora.setDio2AsRfSwitch(true);
}
// the FEM's supply on, which FEM (once), enabled
void femOn() {
  pinMode(pin::FEM_PWR, OUTPUT); digitalWrite(pin::FEM_PWR, HIGH);
  delay(5);
  if (s_fem == FEM_NONE) {
    pinMode(pin::FEM_CSD, INPUT); delay(1);
    s_fem = digitalRead(pin::FEM_CSD) == HIGH ? FEM_KCT8103L : FEM_GC1109;
    Serial.printf("LoRa FEM: %s\n", s_fem == FEM_KCT8103L ? "KCT8103L (V4.3)" : "GC1109 (V4.2)");
  }
  pinMode(pin::FEM_CSD, OUTPUT); digitalWrite(pin::FEM_CSD, HIGH);
  int other = s_fem == FEM_KCT8103L ? pin::FEM_KCT_CTX : pin::FEM_GC_CPS;
  pinMode(other, OUTPUT); digitalWrite(other, LOW);
}
void femOff() {
  if (s_fem == FEM_NONE) return;
  digitalWrite(pin::FEM_CSD, LOW);
  digitalWrite(s_fem == FEM_KCT8103L ? pin::FEM_KCT_CTX : pin::FEM_GC_CPS, LOW);
  if (s_fem == FEM_KCT8103L) digitalWrite(pin::FEM_PWR, LOW);   // the GC1109 is at uA with CSD low (kept powered)
}
// the KCT8103L receives through its LNA: the chip reads that much more than the antenna has (Meshtastic
// LoRaFEMInterface.cpp: KCT8103L_LNA_GAIN_DB = 23); every RSSI of the 868 module is given at the antenna
float lnaDb() { return s_fem == FEM_KCT8103L ? 23.0f : 0.0f; }
#endif
bool     s_433ok = false;
bool     s_868ok = false;   // the 868 module answered (BUSY went low)

volatile bool s_rxFlag = false;
volatile uint32_t s_txSeq = 0;              // grows on every 868 transmission (the EW 433 row made meanwhile is dropped)
int16_t tx868(const uint8_t* data, size_t len);   // THE only way the 868 module sends (below, call with s_radioMtx held)
void IRAM_ATTR onRxIRQ() { s_rxFlag = true; }

// ---- settings (persisted in NVS) ----
bool    s_want   = false;                 // user intent (default OFF)
bool    s_active = false;                 // radio actually running
float   s_freq   = radio::FREQ_MHZ;
uint8_t s_sf     = radio::SF;
float   s_bw     = radio::BW_KHZ;
uint8_t s_cr     = radio::CR;
uint8_t s_sync   = radio::SYNC_WORD;
int8_t  s_txp    = radio::TX_POWER;       // SX1262 output power (dBm)
bool    s_relay  = true;                  // pass on others' packets (a mesh needs it; the sender gets an implicit ACK)
char    s_name[25] = "";                  // our node name ("" = SICH-xxxx)
bool    s_sharePos = true;                // our GPS position goes into the announcements
uint32_t s_myId  = 0;                     // our node id: the first 4 bytes of our v2 sid (mid::myId)
bool    s_spiUp  = false;

// ---- relaying (spec 6.7): a small queue (under s_radioMtx). Each copy waits 0.2-1.5 s (a weaker signal sooner:
// that node reaches further), is dropped when a neighbour passes the same frame on first, and waits while
// a packet is coming in (no blind talking over a frame in the air)
// Frames of senders not checked yet (held, spec 6.7) have their own small share of the band.
struct RelayEnt { bool used, unv, jn; uint8_t f[256]; int n; uint32_t due; uint8_t key[16]; uint8_t hops, tries, copies; };
// joining frames (spec 10.1) are passed on only by members that heard a certified member's signed INVITE (until it
// ends, 10 min at most), each once (a ring of 32), only kinds and lengths a join has, 24 in 10 min at most, 12 per
// session and 6 sessions, in their own share of the band (30 %, fixed hour): junk cannot eat the relays' share
uint32_t s_joinRelayUntil = 0;
uint8_t  s_joinSeen[32][16]; int s_joinSeenPos = 0;
uint32_t s_joinRelayT0 = 0; int s_joinRelayN = 0;
struct JoinSess { uint8_t id[8]; uint8_t n; };
JoinSess s_joinSess[6]; int s_joinSessN = 0;
uint32_t s_joinRelayAirT0 = 0, s_joinRelayAir = 0;
constexpr int RQ = 6;
RelayEnt s_rq[RQ];
constexpr uint32_t RELAY_PCT = 60, RELAY_UNV_PCT = 10;   // of the band's hourly budget: all relays / of not-yet-checked senders

// frames already handled, by (sid 8 | ctr 4 | tag 4): copies passed on by others are not handled twice.
// The tag is in the key: a forged frame with someone's (sid, ctr) cannot hide the real one
struct SeenKey { uint8_t k[16]; };
constexpr int SEEN_N = 64;
SeenKey s_seen[SEEN_N];
int     s_seenPos = 0;
bool seenKey(const uint8_t k[16]) { for (const SeenKey& e : s_seen) if (!memcmp(e.k, k, 16)) return true; return false; }
void markSeen(const uint8_t k[16]) { memcpy(s_seen[s_seenPos].k, k, 16); s_seenPos = (s_seenPos + 1) % SEEN_N; }
void unmarkSeen(const uint8_t k[16]) { for (SeenKey& e : s_seen) if (!memcmp(e.k, k, 16)) memset(e.k, 0, 16); }

// ---- regions (see lora_mesh.h): bands where we may transmit, ERP cap (dBm) ----
struct Band { float lo, hi; int8_t erp; };
// ERC 70-03 Annex 1 h1.4 / h1.5 / h1.7, EN 300 220-2 V3.3.1 Table 4 bands L / M / O; Ofcom IR 2030 1/16, 1/19
// (the UK has no general 865-868 MHz row); NKEK Res. 361 row 102 (Ukraine: 868.0-868.6 only)
const Band BANDS_868M[] = {{868.0f, 868.6f, 14}};
const Band BANDS_EU[]   = {{865.0f, 868.0f, 14}, {868.0f, 868.6f, 14}, {869.4f, 869.65f, 27}};
const Band BANDS_UK[]   = {{868.0f, 868.6f, 14}, {869.4f, 869.65f, 27}};
struct RegionDef { const char* name; const Band* bands; int n; };
const RegionDef REGIONS[] = {
  {"868.0-868.6 MHz (UA / EU / UK)",               BANDS_868M, 1},
  {"EU: 865-868.6 + 869.40-869.65 MHz",            BANDS_EU,   3},
  {"UK: 868.0-868.6 + 869.40-869.65 MHz",          BANDS_UK,   2},
  {"FREE: 850-930 MHz, full power (own responsibility)", nullptr, 0},
};
constexpr int REGION_N = sizeof(REGIONS) / sizeof(REGIONS[0]);
uint8_t s_region  = 0;
int16_t s_antG10  = 21;                    // antenna gain, 0.1 dBi
constexpr float FREE_LO = 850.0f, FREE_HI = 930.0f;   // the E22-900M30S range (FREE)

// the band of the region that holds the whole channel; nullptr = none
constexpr float GUARD_MHZ = 0.010f;          // 10 kHz from each band edge (TCXO error, spectral skirts)
const Band* bandOf(float f, float bw) {
  float lo = f - bw / 2000.0f, hi = f + bw / 2000.0f;
  const RegionDef& r = REGIONS[s_region];
  for (int i = 0; i < r.n; i++) {
    const Band& b = r.bands[i];
    if (lo >= b.lo + GUARD_MHZ - 0.0005f && hi <= b.hi - GUARD_MHZ + 0.0005f) return &b;
    // 869.40-869.65 MHz is exactly 250 kHz: band O allows 250 kHz occupied bandwidth, i.e. one channel at 869.525
    if (b.lo == 869.4f && fabsf(f - 869.525f) < 0.0015f && bw <= 250.0f) return &b;
  }
  return nullptr;
}
int chipCap(float f, float bw) {
  if (s_region == mesh::REG_FREE) return (f >= FREE_LO && f <= FREE_HI) ? mesh::CHIP_MAX : -128;   // the module's range
  const Band* b = bandOf(f, bw);
  if (!b) return -128;
  // conducted = ERP + 2.15 - antenna gain - 1 dB margin, then the chip power the board's PA turns into at most that
  int cond10 = b->erp * 10 + 21 - s_antG10 - 10;     // (0.1 dB, rounded down)
  return mesh::chipOf(cond10 >= 0 ? cond10 / 10 : -((-cond10 + 9) / 10));
}
int8_t txpEff() { int c = chipCap(s_freq, s_bw); if (c == -128) c = -9; return s_txp < c ? s_txp : (int8_t)c; }

// ---- the SICH network's own radio settings (868.075-868.325 MHz: the 865-868.6 sub-band, 1 % duty cycle) ----
// the SICH network channel of each region (devices in one area pick the same region)
struct NetCh { float freq, bw; uint8_t sf, cr; };
const NetCh NET_CH[] = {
  {868.2000f, 250.0f, 11, 5},   // REG_868M: 868.075-868.325 MHz, 25 mW ERP, 1 %
  {869.5775f, 125.0f, 11, 5},   // REG_EU:   869.515-869.640 MHz, 500 mW ERP, 10 % - BW 125 kHz: +3 dB vs the
  {869.5775f, 125.0f, 11, 5},   // REG_UK:   250 kHz channel others use there (SX1262 datasheet Table 3-8)
  {868.2000f, 250.0f, 11, 5},   // REG_FREE: the user's own channel (this is only the starting point)
};
static_assert(sizeof(NET_CH) / sizeof(NET_CH[0]) == REGION_N, "a network channel per region");
const NetCh& net() { return NET_CH[s_region]; }
constexpr uint8_t NET_SYNC = 0x12;

inline void     put32(uint8_t* b, uint32_t v) { memcpy(b, &v, 4); }        // the ESP32 is little-endian, as the packet
inline uint32_t get32(const uint8_t* b) { uint32_t v; memcpy(&v, b, 4); return v; }

SemaphoreHandle_t s_radioMtx = nullptr;   // guards all SPI radio access

// ---- our own airtime, for the legal duty-cycle budget (last hour) ----
// one bucket per minute of the last hour (a per-packet list would drop packets once more than it holds fit in an hour)
struct AirMin { uint32_t minute; uint32_t ms; };
constexpr int AIR_N = 60;
AirMin s_air[AIR_N] = {};
void noteAir(uint32_t ms) {
  uint32_t m = millis() / 60000UL; AirMin& b = s_air[m % AIR_N];
  if (b.minute != m) { b.minute = m; b.ms = 0; }
  b.ms += ms;
}
AirMin s_airU[AIR_N] = {};                    // ... of relays of senders not checked yet
void noteAirUnv(uint32_t ms) {
  uint32_t m = millis() / 60000UL; AirMin& b = s_airU[m % AIR_N];
  if (b.minute != m) { b.minute = m; b.ms = 0; }
  b.ms += ms;
}
uint32_t airUsedUnv() {
  uint32_t m = millis() / 60000UL, sum = 0;
  for (const AirMin& b : s_airU) if (b.ms && m - b.minute < AIR_N) sum += b.ms;
  return sum;
}
uint32_t airUsedNow() {                       // ms on air in the last 60 minutes
  uint32_t m = millis() / 60000UL, sum = 0;
  for (const AirMin& b : s_air) if (b.ms && m - b.minute < AIR_N) sum += b.ms;
  return sum;
}

// ---- voice (рація) packets: handed to voice.cpp; texts + ACKs: handed to chat.cpp ----
mesh::RawHandler  s_voiceCb = nullptr;
mesh::TextHandler s_textCb  = nullptr;
mesh::AckHandler  s_ackCb   = nullptr;

// routing ACKs we owe (a DM to us with want_ack): sent by rxTask outside the radio lock
struct AckOwed { uint32_t to, reqId; };
constexpr int ACKQ = 6;
AckOwed  s_ackQ[ACKQ];
volatile int s_ackHead = 0, s_ackTail = 0;
void queueAck(uint32_t to, uint32_t reqId) {
  int n = (s_ackHead + 1) % ACKQ;
  if (n == s_ackTail) return;                  // full: the sender will retry anyway
  s_ackQ[s_ackHead] = {to, reqId};
  s_ackHead = n;
}

// ---- message ring (thread-safe) ----
constexpr int RING = 20;
mesh::Message (&s_ring)[RING] = psArray<mesh::Message, RING>();
int  s_count = 0, s_start = 0;
volatile int  s_unread = 0;
volatile bool s_new    = false;
SemaphoreHandle_t s_msgMtx = nullptr;

// ---- heard nodes (unique senders, with last-seen time) ----
constexpr int      MAXNODES = 48;
constexpr uint32_t NODE_TTL = 15UL * 60UL * 1000UL;   // active window: 15 min
constexpr int HIST = 24;                                // RSSI samples kept per node
struct NodeSeen {
  uint32_t id; uint32_t last; int16_t rssi; int16_t snr; uint8_t hops;
  char     name[25], shortName[5];                      // from its NODE packet
  bool     hasPos; int32_t latI, lonI, alt; uint32_t posT;   // POS (1e-7 deg, m), when received
  int8_t   batt; uint16_t mv; uint32_t teleT;            // TELE (-1 = unknown)
  int8_t   hist[HIST]; uint32_t histT[HIST]; uint8_t histPos, histN;
};
NodeSeen (&s_nodes)[MAXNODES] = psArray<NodeSeen, MAXNODES>();
int      s_nodeN = 0;

void registerNode(uint32_t from, float rssi, float snr, uint8_t hops) {
  if (from == 0) return;
  xSemaphoreTake(s_msgMtx, portMAX_DELAY);
  uint32_t now = millis();
  int f = -1;
  for (int i = 0; i < s_nodeN; i++) if (s_nodes[i].id == from) { f = i; break; }
  if (f < 0) {
    if (s_nodeN < MAXNODES) f = s_nodeN++;
    else { f = 0; for (int i = 1; i < s_nodeN; i++) if (s_nodes[i].last < s_nodes[f].last) f = i; }
    memset(&s_nodes[f], 0, sizeof(NodeSeen));
    s_nodes[f].id = from;
    s_nodes[f].batt = -1;
  }
  NodeSeen& nd = s_nodes[f];
  nd.hist[nd.histPos] = (int8_t)(rssi < -127 ? -127 : rssi); nd.histT[nd.histPos] = now;
  nd.histPos = (nd.histPos + 1) % HIST; if (nd.histN < HIST) nd.histN++;
  s_nodes[f].last = now;
  s_nodes[f].rssi = (int16_t)rssi;
  s_nodes[f].snr  = (int16_t)snr;
  s_nodes[f].hops = hops;
  xSemaphoreGive(s_msgMtx);
}

// ------------------------------------------------------------
//  NVS load / save
// ------------------------------------------------------------
void loadSettings() {
  Preferences p; p.begin("sich", true);
  s_want    = p.getBool("radio_on", false);       // S3: own key, so a "radio_on" kept by another firmware does not count
  // radio settings saved by the SICH format only: settings kept by another firmware are not used
  const bool own = p.getUChar("lora_fmt", 0) == mesh::PKT_VER;
  s_region = p.getUChar("lora_reg", mesh::REG_868M); if (s_region >= REGION_N) s_region = mesh::REG_868M;
  s_freq = own ? p.getFloat("lora_freq", net().freq) : net().freq;
  s_sf   = own ? p.getUChar("lora_sf",   net().sf)   : net().sf;
  s_bw   = own ? p.getFloat("lora_bw",   net().bw)   : net().bw;
  s_cr   = own ? p.getUChar("lora_cr",   net().cr)   : net().cr;
  s_sync = own ? p.getUChar("lora_sync", NET_SYNC) : NET_SYNC;
  s_txp  = (int8_t)p.getChar("lora_txp", radio::TX_POWER);
  s_antG10 = p.getShort("ant_gain", 21);
  // whatever NVS holds, only sane values reach the radio
  if (s_antG10 < 0 || s_antG10 > 150) s_antG10 = 21;
  if (s_txp < -9 || s_txp > 22) s_txp = radio::TX_POWER;
  if (s_sf < 7 || s_sf > 12) s_sf = net().sf;
  if (s_cr < 5 || s_cr > 8) s_cr = net().cr;
  if (!(s_bw == 62.5f || s_bw == 125.0f || s_bw == 250.0f || s_bw == 500.0f)) s_bw = net().bw;
  if (!(s_freq >= 850.0f && s_freq <= 930.0f)) s_freq = net().freq;
  s_relay = own ? p.getBool("lora_relay", true) : true;
  s_sharePos = p.getBool("share_pos", true);
  p.getString("node_name", s_name, sizeof(s_name));
  p.end();
}
void saveSettings() {
  Preferences p; p.begin("sich", false);
  p.putBool("radio_on", s_want);
  p.putUChar("lora_fmt", mesh::PKT_VER);
  if (p.isKey("lora_prof")) p.remove("lora_prof");
  p.putFloat("lora_freq", s_freq);
  p.putUChar("lora_sf", s_sf);
  p.putFloat("lora_bw", s_bw);
  p.putUChar("lora_cr", s_cr);
  p.putUChar("lora_sync", s_sync);
  p.putChar("lora_txp", s_txp);
  p.putUChar("lora_reg", s_region);
  p.putShort("ant_gain", s_antG10);
  p.putBool("lora_relay", s_relay);
  p.putBool("share_pos", s_sharePos);
  p.putString("node_name", s_name);
  p.end();
}

// ------------------------------------------------------------
//  Reading SICH packets
// ------------------------------------------------------------
// texts must be clean UTF-8 without control characters (rejects garbage from encrypted channels)
bool cleanUtf8(const uint8_t* t, int n) {
  for (int i = 0; i < n;) {
    uint8_t c = t[i];
    if (c < 0x20 && c != '\n') return false;
    int l = c < 0x80 ? 1 : (c >= 0xF0 && c < 0xF5) ? 4 : (c >= 0xE0 && c < 0xF0) ? 3 : (c >= 0xC2 && c < 0xE0) ? 2 : 0;
    if (!l || i + l > n) return false;
    for (int k = 1; k < l; k++) if ((t[i + k] & 0xC0) != 0x80) return false;
    i += l;
  }
  return true;
}

void storeMessage(const uint8_t* txt, int tlen, uint32_t from, float rssi, float snr) {
  if (tlen <= 0) return;
  if (tlen > 159) tlen = 159;
  xSemaphoreTake(s_msgMtx, portMAX_DELAY);
  int idx = (s_start + s_count) % RING;
  if (s_count < RING) s_count++;
  else                s_start = (s_start + 1) % RING;
  memcpy(s_ring[idx].text, txt, tlen);
  s_ring[idx].text[tlen] = 0;
  s_ring[idx].from = from;
  s_ring[idx].rssi = (int16_t)rssi;
  s_ring[idx].snr  = (int16_t)snr;
  s_unread++; s_new = true;
  xSemaphoreGive(s_msgMtx);
}

// ---- who we are on the mesh (NODE / POS / TELE every 15 min) ----
int      (*s_battFn)() = nullptr;
volatile bool s_annNow = false;
uint32_t s_nextAnn = 0;
bool     s_wasActive = false;
constexpr uint32_t ANN_EVERY = 15UL * 60 * 1000;

// ---- PING = traceroute (TRACE) ----
volatile uint32_t s_pingTo = 0, s_pingId = 0, s_pingT0 = 0, s_pingRtt = 0;
volatile uint8_t  s_pingState = 0;                    // 0 none, 1 to send, 2 waiting, 3 answered, 5 not sent
uint32_t s_pingRoute[8]; volatile int s_pingN = 0;
volatile uint32_t s_pingTimeout = 30000;
volatile uint32_t s_pingSeq = 0;                       // which ping() the current state belongs to
float    s_pingRssi = 0, s_pingSnr = 0, s_pingUp = 0; volatile bool s_pingHasUp = false;

// ---- SNIFFER: every packet the radio received (also CRC errors / foreign / encrypted) ----
constexpr int SNIFF_N = 64;
mesh::SniffPkt (&s_sniff)[SNIFF_N] = psArray<mesh::SniffPkt, SNIFF_N>();
int      s_sniffPos = 0, s_sniffN = 0;
uint32_t s_sniffTotal = 0, s_sniffCrc = 0;
void sniffNote(const uint8_t* p, int len, float rssi, float snr, bool crcOk);
struct TrOwed { uint32_t to, reqId; uint32_t route[8]; int n; int8_t snr[8]; int sn; };
TrOwed   s_trOwed; volatile bool s_trPend = false;

NodeSeen* nodeById(uint32_t id) {                     // s_msgMtx held
  for (int i = 0; i < s_nodeN; i++) if (s_nodes[i].id == id) return &s_nodes[i];
  return nullptr;
}
// copy a text field: clean UTF-8 only, cut on a character boundary
void copyStr(char* dst, int cap, const uint8_t* src, int n) {
  if (n >= cap) { n = cap - 1; while (n > 0 && (src[n] & 0xC0) == 0x80) n--; }
  if (!cleanUtf8(src, n)) { dst[0] = 0; return; }
  memcpy(dst, src, n); dst[n] = 0;
}
// NODE: flags u8, short name 4 B (zero padded), long name UTF-8
void parseNode(uint32_t from, const uint8_t* b, int n) {
  if (n < 5) return;
  char ln[25] = "", sn[5] = "";
  int sl = 0; while (sl < 4 && b[1 + sl]) sl++;
  copyStr(sn, sizeof(sn), b + 1, sl);
  copyStr(ln, sizeof(ln), b + 5, n - 5);
  xSemaphoreTake(s_msgMtx, portMAX_DELAY);
  NodeSeen* nd = nodeById(from);
  if (nd) { if (ln[0]) strcpy(nd->name, ln); if (sn[0]) strcpy(nd->shortName, sn); }
  xSemaphoreGive(s_msgMtx);
}
// POS: lat i32, lon i32 (1e-7 deg), alt i32 (m), time u32
void parsePos(uint32_t from, const uint8_t* b, int n) {
  if (n < 12) return;
  int32_t la = (int32_t)get32(b), lo = (int32_t)get32(b + 4), al = (int32_t)get32(b + 8);
  if (!la && !lo) return;                                 // no position in it
  if (la < -900000000 || la > 900000000 || lo < -1800000000 || lo > 1800000000) return;
  xSemaphoreTake(s_msgMtx, portMAX_DELAY);
  NodeSeen* nd = nodeById(from);
  if (nd) { nd->hasPos = true; nd->latI = la; nd->lonI = lo; nd->alt = al; nd->posT = millis(); }
  xSemaphoreGive(s_msgMtx);
}
// TELE: battery u8 (255 = unknown), mV u16 (0 = unknown), uptime u32
void parseTele(uint32_t from, const uint8_t* b, int n) {
  if (n < 3) return;
  int batt = b[0] == 255 ? -1 : (b[0] > 101 ? 101 : b[0]);
  uint16_t mv = (uint16_t)(b[1] | (b[2] << 8));
  if (batt < 0 && !mv) return;
  xSemaphoreTake(s_msgMtx, portMAX_DELAY);
  NodeSeen* nd = nodeById(from);
  if (nd) {
    if (batt >= 0) nd->batt = (int8_t)batt;
    if (mv && mv < 30000) nd->mv = mv;
    nd->teleT = millis();
  }
  xSemaphoreGive(s_msgMtx);
}
// TRACE: kind u8, reqId u32, n u8, relays n x u32, m u8, SNR x4 m x i8 (up to 8 of each); false = malformed
struct Trace { uint8_t kind; uint32_t reqId; uint32_t route[8]; int n; int8_t snr[8]; int sn; };
bool parseTrace(const uint8_t* b, int len, Trace& t) {
  if (len < 7) return false;
  t.kind = b[0]; t.reqId = get32(b + 1); t.n = b[5];
  int i = 6;
  if (t.kind > 1 || t.n > 8 || i + 4 * t.n + 1 > len) return false;
  for (int k = 0; k < t.n; k++) t.route[k] = get32(b + i + 4 * k);
  i += 4 * t.n;
  t.sn = b[i++];
  if (t.sn > 8 || i + t.sn > len) return false;
  memcpy(t.snr, b + i, t.sn);
  return true;
}
int buildTrace(uint8_t* b, const Trace& t) {
  int i = 0;
  b[i++] = t.kind; put32(b + i, t.reqId); i += 4;
  b[i++] = (uint8_t)t.n; for (int k = 0; k < t.n; k++) { put32(b + i, t.route[k]); i += 4; }
  b[i++] = (uint8_t)t.sn; memcpy(b + i, t.snr, t.sn); i += t.sn;
  return i;
}
int8_t snr4(float snr) { long v = lroundf(snr * 4); return (int8_t)(v < -128 ? -128 : v > 127 ? 127 : v); }

// a v2 frame to pass on: one hop less under a new mask (the AEAD stays valid); a ping request (F_TRL) also
// gets us and how we heard it in its trailer (spec 4.1). Queued under s_radioMtx; rxStep sends it.
void queueRelay(const v2::EpochKeys& k, const uint8_t* f, int len, bool trl, float snr, const uint8_t key[16], uint8_t hopsLeft, bool unv) {
  if (len <= 0 || len > 255) return;
  uint8_t b[256]; memcpy(b, f, len);
  if (!v2::relay(k, b, len)) return;
  if (trl) { int m = v2::trlAppend(k, b, len, s_myId, snr4(snr), (uint8_t)esp_random()); if (m) len = m; }
  RelayEnt* e = nullptr;
  for (RelayEnt& x : s_rq) if (!x.used) { e = &x; break; }
  if (!e) return;                                            // the queue is full: dropped (others relay it too)
  float w = (snr + 20.0f) / 30.0f; w = w < 0 ? 0 : (w > 1 ? 1 : w);   // -20 dB .. +10 dB -> 0 .. 1
  e->used = true; e->unv = unv; e->jn = false; memcpy(e->f, b, len); e->n = len; memcpy(e->key, key, 16);
  e->hops = hopsLeft ? hopsLeft - 1 : 0; e->tries = 0; e->copies = 0;
  e->due = millis() + 200 + (uint32_t)(w * 1000) + esp_random() % 300;
}
// a neighbour passed this frame on: ours is not needed. hops_left is not authenticated (an outsider can flip it),
// so one copy cancels only when it has exactly the hops ours would have (and that is not the last hop); otherwise
// it takes two copies (a copy flipped to 0 hops does not stop the flood alone)
void relayHeard(const uint8_t key[16], uint8_t hopsLeft) {
  for (RelayEnt& x : s_rq) {
    if (!x.used || memcmp(x.key, key, 16)) continue;
    if ((hopsLeft == x.hops && x.hops > 0) || ++x.copies >= 2) x.used = false;
  }
}

// someone pings us (answer with the route), or the answer to our ping
void onTrace(uint32_t from, uint32_t pid, const uint8_t* pl, int plen, bool dup, float rssi, float snr) {
  Trace t; if (!parseTrace(pl, plen, t)) return;
  if (t.kind == 0) {
    static uint32_t lastFrom = 0, lastMs = 0;                       // one answer per asker per 30 s
    if (dup || s_trPend || (from == lastFrom && millis() - lastMs < 30000)) return;
    lastFrom = from; lastMs = millis();
    s_trOwed.to = from; s_trOwed.reqId = t.reqId ? t.reqId : pid; s_trOwed.n = t.n; s_trOwed.sn = t.sn;
    memcpy(s_trOwed.route, t.route, sizeof(t.route)); memcpy(s_trOwed.snr, t.snr, sizeof(t.snr));
    if (s_trOwed.sn < 8) s_trOwed.snr[s_trOwed.sn++] = snr4(snr);      // how we heard the request
    s_trPend = true;
  } else if (t.reqId && t.reqId == s_pingId && s_pingState == 2 && from == s_pingTo) {   // only the node we pinged
    for (int k = 0; k < t.n; k++) s_pingRoute[k] = t.route[k];
    s_pingN = t.n;
    s_pingRtt = millis() - s_pingT0;
    s_pingRssi = rssi; s_pingSnr = snr;                             // the answer as we heard it
    s_pingHasUp = t.sn > 0; s_pingUp = t.sn ? t.snr[t.sn - 1] / 4.0f : 0;   // our request as the far end heard it
    s_pingState = 3;
  }
}

// Tasks whose stack is in PSRAM (chat, voice: psstack.h) must never reach the flash: sending takes a counter
// (txBegin writes a reservation now and then) and reads a frame that came in meanwhile (handlePacket -> the peers'
// tops log). So their sends run in rxTask (internal stack) while they wait.
struct Job { bool (*fn)(void*); void* arg; bool res; SemaphoreHandle_t done; };
QueueHandle_t s_jobQ = nullptr;
bool viaRx(bool (*fn)(void*), void* arg) {
#ifndef SIM_HOST
  int here = 0;
  if (s_jobQ && esp_ptr_external_ram(&here)) {
    StaticSemaphore_t sb; Job j{fn, arg, false, xSemaphoreCreateBinaryStatic(&sb)};
    Job* jp = &j;
    if (xQueueSend(s_jobQ, &jp, portMAX_DELAY) != pdTRUE) return false;
    xSemaphoreTake(j.done, portMAX_DELAY);
    return j.res;
  }
#endif
  return fn(arg);
}
// ---- protocol v2 (docs/sich-packet-v2.md): the frames on air ----
// the frames we sent lately (counter + tag): our own frame heard back from a relay is not a copy of this device
struct Mine { uint32_t ctr; uint8_t tag[4]; };
constexpr int MINE_N = 64;
Mine s_mine[MINE_N]; int s_minePos = 0;
portMUX_TYPE s_mineMux = portMUX_INITIALIZER_UNLOCKED;   // encodeV2 runs in several tasks (a torn entry = a false alarm)
void noteMine(uint32_t ctr, const uint8_t* tag) {
  portENTER_CRITICAL(&s_mineMux);
  s_mine[s_minePos].ctr = ctr; memcpy(s_mine[s_minePos].tag, tag, 4); s_minePos = (s_minePos + 1) % MINE_N;
  portEXIT_CRITICAL(&s_mineMux);
}
void mineCheck(uint32_t ctr, const uint8_t* tag, bool& mine, bool& other) {
  mine = other = false;
  portENTER_CRITICAL(&s_mineMux);
  for (const Mine& m : s_mine) if (m.ctr == ctr) { if (!memcmp(m.tag, tag, 4)) mine = true; else other = true; }
  portEXIT_CRITICAL(&s_mineMux);
}
// texts we sent: their frames, for byte-identical retries and to turn a counter back into the caller's id (ACKs)
struct TxEnt { uint32_t id, ctr, t; int16_t n; uint8_t tag[v2::TAG]; uint8_t f[256]; uint32_t to, pre; };   // pre: the receiver's prekey epoch a DM was sealed to
constexpr int TXC = 16;
TxEnt (&s_txc)[TXC] = psArray<TxEnt, TXC>();
int s_txcPos = 0;
SemaphoreHandle_t s_txcMtx = nullptr;
bool txIdOf(uint32_t ctr, uint32_t& id, const uint8_t* tag = nullptr) {
  bool ok = false;
  xSemaphoreTake(s_txcMtx, portMAX_DELAY);
  for (int i = 0; i < TXC; i++)
    if (s_txc[i].n > 0 && s_txc[i].ctr == ctr && (!tag || !memcmp(s_txc[i].tag, tag, v2::TAG))) { id = s_txc[i].id; ok = true; break; }
  xSemaphoreGive(s_txcMtx);
  return ok;
}
// 2-second steps since the start of epoch e, from a real clock only (0xFFFF = not known): receivers use it to
// refuse old frames (spec 8), so a guess would do harm
uint16_t t2sFor(uint32_t e) {
  if (!mid::timeFromClock()) return 0xFFFF;
  const uint32_t f = mid::timeFloor(), start = v2::EPOCH0 + e * v2::EPOCH_LEN;
  if (f < start) return 0xFFFF;
  const uint32_t d = (f - start) / 2;
  return d > 65534 ? 0xFFFF : (uint16_t)d;
}
// the inner header's dest: a hint (the first 2 bytes of the receiver's sid, never 0 = everyone); the full sid is
// the first 8 bytes of the body (spec 4)
uint16_t destHint(const uint8_t sid[v2::SID]) { uint16_t v = sid[0] | (sid[1] << 8); return v ? v : 1; }
// a logical packet (type + the payload layout used inside this file) -> a v2 frame; 0 = cannot send
// (no identity yet / LOCKED / no counter / too long / a direct one to a node whose key we do not know)
// a recipient whose prekey we do not have (or only an old one): its NODE is asked for ("who is", spec 7)
// receivers whose prekey a DM waits for (under mid::Lock): each asked on its own, again only after WHO_AGAIN
struct KeyWant { bool on; uint8_t sid[v2::SID]; uint32_t asked; };
KeyWant s_keyWant[4];
// a receiver's prekey we may seal a DM to (spec 7). It keeps the prekeys of its own epoch and the one before, so
// the prekey is good while the receiver is still in the epoch its NODE named: a prekey of our epoch or the one
// before; or one from a NODE heard in the last 12 h (that is the receiver's own epoch then, even when its clock is
// days behind ours: a device that was off catches up slowly, spec 9), at most 30 epochs back. An old NODE played
// back never gets here (refresh takes only a NODE that is new: the replay window).
constexpr uint32_t PRE_TRUST_MS = 12UL * 3600 * 1000;
bool preFresh(const mid::Peer* p) {
  if (!p || !p->preOk) return false;
  const uint32_t e = mid::epoch();
  if (p->preEpoch + 1 >= e) return true;
  return p->preEpoch + 30 >= e && millis() - p->preMs < PRE_TRUST_MS;
}
void wantKey(const uint8_t sid[v2::SID]) {
  KeyWant* e = nullptr;
  for (KeyWant& w : s_keyWant) if (w.on && !memcmp(w.sid, sid, v2::SID)) return;   // waiting already (its ask time stays)
  for (KeyWant& w : s_keyWant) if (!w.on) { e = &w; break; }
  if (!e) { e = &s_keyWant[0]; for (KeyWant& w : s_keyWant) if (w.asked && (!e->asked || w.asked < e->asked)) e = &w; }   // full: the longest asked goes
  memcpy(e->sid, sid, v2::SID); e->on = true; e->asked = 0;
}
// a direct text / receipt / voice clip: a DM only the receiver opens (spec 7: X3DH with a fresh key per message)
int encodeDm(uint32_t to, uint8_t dmType, const uint8_t* pl, int plen, uint8_t* out, uint32_t* ctrOut, uint8_t* tagOut, uint8_t hl, uint32_t* preOut = nullptr) {
  if (plen < 0 || plen > v2::DM_MAX) return 0;
  uint8_t ed[32], x[32], pre[32], sidB[v2::SID]; uint32_t eB = 0;
  {
    mid::Lock l;
    mid::Peer* p = mid::peerById(to);
    static uint32_t s_dmLogT = 0, s_dmLogTo = 0;      // (the chat retries every 3 s: one line in 30 s per receiver)
    const bool dmLog = to != s_dmLogTo || millis() - s_dmLogT >= 30000;
    if (!p) { if (dmLog) { s_dmLogTo = to; s_dmLogT = millis(); RXLOG("DM to %08lx: not a node we know\n", (unsigned long)to); } return 0; }   // nothing to address
    if (!preFresh(p)) {                                // no (fresh) prekey: its NODE first
      if (dmLog) { s_dmLogTo = to; s_dmLogT = millis(); RXLOG("DM to %08lx: no prekey (%s, its epoch %lu, ours %lu): asking its NODE\n", (unsigned long)to, p->preOk ? "old" : "none", (unsigned long)p->preEpoch, (unsigned long)mid::epoch()); }
      wantKey(p->sid); return 0;
    }
    memcpy(ed, p->ed, 32); memcpy(x, p->x, 32); memcpy(pre, p->pre, 32); memcpy(sidB, p->sid, v2::SID); eB = p->preEpoch;
  }
  uint8_t ephSk[32], eph[32], k[32];
  sec::random(ephSk, 32); v2::xPub(ephSk, eph);
  const bool kok = v2::dmSendKey(mid::netId(), mid::edPub(), ed, mid::xSk(), x, pre, eB, ephSk, k);
  crypto_wipe(ephSk, 32);
  if (!kok) { crypto_wipe(k, 32); return 0; }
  mid::Tx t;
  if (!mid::txBegin(t)) { crypto_wipe(k, 32); return 0; }
  if (hl > mesh::HOPS) hl = mesh::HOPS;
  v2::Inner in; in.type = v2::T_DM; in.dest = destHint(sidB); in.t2s = t2sFor(t.epoch); in.hopStart = hl; in.rv = mid::rv() & 15;
  uint8_t inner[v2::INNER]; v2::innerPack(in, inner);
  uint8_t body[v2::MAX_BODY];
  const int bn = v2::dmSeal(k, t.netId, t.sid, t.ctr, t.epoch, inner, sidB, eph, dmType, pl, plen, body, sizeof(body));
  crypto_wipe(k, 32);
  int n = bn > 0 ? v2::build(t.k, t.netId, t.epoch, t.sid, t.ctr, hl, v2::F_DM, in, body, bn, nullptr, out) : 0;
  crypto_wipe(&t.k, sizeof(t.k)); crypto_wipe(body, sizeof(body));
  if (n <= 0) return 0;
  const uint8_t* tg = out + n - v2::TAG;
  noteMine(t.ctr, tg);
  if (ctrOut) *ctrOut = t.ctr;
  if (tagOut) memcpy(tagOut, tg, v2::TAG);
  if (preOut) *preOut = eB;
  return n;
}
int encodeV2(uint32_t to, uint8_t type, const uint8_t* pl, int plen, uint8_t* out, uint32_t* ctrOut, uint8_t* tagOut = nullptr, uint8_t hl = mesh::HOPS, uint32_t* preOut = nullptr) {
  using namespace mesh;
  if (!mid::ready() || plen < 0 || plen > v2::MAX_BODY) return 0;
  if (to != BROADCAST && (type == T_TEXT || type == T_ACK || type == T_APP))
    return encodeDm(to, type == T_TEXT ? v2::DM_TEXT : type == T_ACK ? v2::DM_ACK : v2::DM_VOICE, pl, plen, out, ctrOut, tagOut, hl, preOut);
  if (type == T_ACK) return 0;                        // (0x02 is not a frame type: receipts live inside DMs)
  uint8_t body[v2::MAX_FRAME + 8]; int bn = 0; uint8_t flags = v2::F_SIG;
  const bool direct = to != BROADCAST;
  uint16_t dest = 0;
  if (direct) {
    if (type != T_TRACE) return 0;                    // (texts, receipts, clips to one: DMs, above)
    mid::Lock l;
    mid::Peer* p = mid::peerById(to);
    if (!p) return 0;                                 // not a node we know: nothing to address
    memcpy(body, p->sid, v2::SID); bn = v2::SID; dest = destHint(p->sid);
  }
  switch (type) {
    case T_NODE: {                                    // in: flags u8, short 4, long; out: flags | epoch | ed | x | prekey | short | long
      if (plen < 5 || direct) return 0;
      body[bn++] = pl[0];
      put32(body + bn, mid::epoch()); bn += 4;
      memcpy(body + bn, mid::edPub(), 32); bn += 32;
      memcpy(body + bn, mid::xPub(), 32); bn += 32;
      memcpy(body + bn, mid::prekeyPub(), 32); bn += 32;
      memcpy(body + bn, pl + 1, plen - 1); bn += plen - 1;
      break;
    }
    case T_POS: {                                     // in: lat, lon, alt i32, t; out: alt i16
      if (plen < 16) return 0;
      memcpy(body + bn, pl, 8);
      int32_t al = (int32_t)get32(pl + 8); if (al < -32768) al = -32768; if (al > 32767) al = 32767;
      body[bn + 8] = (uint8_t)al; body[bn + 9] = (uint8_t)(al >> 8);
      memcpy(body + bn + 10, pl + 12, 4); bn += 14;
      break;
    }
    case T_TRACE:
      if (plen > 0 && pl[0] == 0) flags |= v2::F_TRL;  // a request: the relays add themselves to the trailer
      memcpy(body + bn, pl, plen); bn += plen; break;
    case T_APP:
      if (plen > 0 && pl[0] == 'V') flags = 0;          // voice parts: unsigned, checked by the signed manifest 'M' (spec 5)
      memcpy(body + bn, pl, plen); bn += plen; break;
    case T_CTRA:
    case T_CERT:
      flags = 0;                                        // spec 8 / 10.2: a proof signed by its subject / issuer
      memcpy(body + bn, pl, plen); bn += plen; break;
    default:
      memcpy(body + bn, pl, plen); bn += plen; break;
  }
  if (bn > ((flags & v2::F_SIG) ? v2::MAX_BODY_SIG : v2::MAX_BODY)) return 0;   // before a counter is used
  mid::Tx t;
  if (!mid::txBegin(t)) return 0;
  if (hl > HOPS) hl = HOPS;
  v2::Inner in; in.type = type; in.dest = dest; in.t2s = t2sFor(t.epoch); in.hopStart = hl; in.rv = mid::rv() & 15;
  int n = v2::build(t.k, t.netId, t.epoch, t.sid, t.ctr, hl, flags, in, body, bn, (flags & v2::F_SIG) ? mid::edSk64() : nullptr, out);
  crypto_wipe(&t.k, sizeof(t.k));
  if (n <= 0) return 0;
  const uint8_t* tg = out + n - ((flags & v2::F_TRL) ? 1 : 0) - v2::TAG;
  noteMine(t.ctr, tg);
  if (ctrOut) *ctrOut = t.ctr;
  if (tagOut) memcpy(tagOut, tg, v2::TAG);
  return n;
}
struct RxV2 { v2::Parsed p; v2::EpochKeys k; uint32_t e; bool open, old; };
RxV2 s_rx;                                            // rxTask only
bool decodeV2(const uint8_t* f, int n, RxV2& r) {
  if (!mid::ready()) return false;
  const uint32_t E = mid::epoch();
  const int ORDER[3] = {0, -1, 1};
  for (int d : ORDER) {
    if (d < 0 && E == 0) continue;
    uint32_t e = E + d;
    if (mid::keys(e, r.k) && v2::parse(r.k, mid::netId(), f, n, r.p)) { r.e = e; r.open = false; r.old = false; return true; }
  }
  r.old = false;
  if (mid::openOn()) { mid::openKeys(r.k); if (v2::parse(r.k, mid::openNetId(), f, n, r.p)) { r.e = 0; r.open = true; return true; } }
  for (uint32_t e = E + 2; e <= E + 30; e++)          // a device that slept: catch up (spec 9)
    if (mid::keys(e, r.k) && v2::parse(r.k, mid::netId(), f, n, r.p)) { r.e = e; r.open = false; return true; }
  const uint32_t oe = mid::rekeyEpoch();              // the secret before the last REKEY (7 days): a member that did not move
  for (uint32_t e = oe; e <= oe + 8; e++)
    if (mid::oldKeys(e, r.k) && v2::parse(r.k, mid::netId(), f, n, r.p)) { r.e = e; r.open = false; r.old = true; return true; }
  return false;
}
void sniffDecoded(uint32_t from, uint32_t to, uint32_t id, uint8_t hops, uint8_t hopLimit, int type, bool voice);
volatile uint32_t s_rxAttacks = 0;                   // frames of our network that did not check out (signature / stale)
volatile uint32_t s_ownCopy = 0;                     // a frame signed with OUR key that we did not send: a copy of this device

// ---- signed frames from a sender whose NODE we do not have yet: held (not shown) until its NODE checks out ----
// 16 places, at most 2 per sender (and 2 for the open network); when full a random place not holding a frame to us
// goes, and its key leaves the seen list so the sender's retry is held again
// asked: when its sender was last asked "who is" (0 = not yet); trav: hops the frame came over (the ask goes as far)
struct Pend { bool used, ready, open, direct; uint8_t trav; uint8_t f[256]; int n; float rssi, snr; uint32_t t, asked; uint8_t sid[v2::SID]; uint8_t key[16]; };
constexpr int PEND_DIRECT = 8;                        // held frames addressed to us: at most half the places
constexpr int PENDN = 16;
Pend (&s_pend)[PENDN] = psArray<Pend, PENDN>();      // under s_radioMtx
volatile bool s_pendReady = false;
bool holdPending(const uint8_t* raw, int len, float rssi, float snr, const uint8_t sid[v2::SID], bool open, bool direct, uint8_t trav, const uint8_t key[16]) {
  int same = 0, opens = 0, directs = 0; uint32_t asked = 0;
  for (Pend& x : s_pend) if (x.used) {
    if (!memcmp(x.sid, sid, v2::SID) && x.open == open) { same++; if (x.asked) asked = x.asked; }
    if (x.open) opens++;
    if (x.direct) directs++;
  }
  if (same >= 2 || (open && opens >= 2)) return false;
  Pend* e = nullptr;
  if (direct && directs >= PEND_DIRECT) {             // the oldest frame to us goes (made-up senders cannot fill the queue)
    for (Pend& x : s_pend) if (x.used && x.direct && (!e || x.t < e->t)) e = &x;
  }
  if (!e) for (Pend& x : s_pend) if (!x.used) { e = &x; break; }
  if (!e) {
    int cand[PENDN], c = 0;
    for (int i = 0; i < PENDN; i++) if (!s_pend[i].direct) cand[c++] = i;
    if (!c) { for (Pend& x : s_pend) if (x.direct && (!e || x.t < e->t)) e = &x; }
    else e = &s_pend[cand[esp_random() % c]];
  }
  if (e->used) unmarkSeen(e->key);                    // its sender's retry is held again later
  e->used = true; e->ready = false; e->open = open; e->direct = direct; e->trav = trav; memcpy(e->f, raw, len); e->n = len;
  e->rssi = rssi; e->snr = snr; e->t = millis(); e->asked = asked; memcpy(e->sid, sid, v2::SID); memcpy(e->key, key, 16);
  return true;
}
// someone already asked "who is" this sender: our held frames of it count as asked (no storm of asks)
void whoHeard(const uint8_t sid[v2::SID]) {
  uint32_t now = millis(); if (!now) now = 1;
  for (Pend& x : s_pend) if (x.used && !x.open && !memcmp(x.sid, sid, v2::SID)) x.asked = now;
}
void pendRelease(const uint8_t sid[v2::SID], bool open) {
  for (Pend& x : s_pend) if (x.used && x.open == open && !memcmp(x.sid, sid, v2::SID)) { x.ready = true; s_pendReady = true; }
}
// relays of not-yet-checked senders: at most 2 per sender in 5 min (and their own share of the budget, rxStep)
struct UnvRelay { uint8_t sid[v2::SID]; uint32_t t; uint8_t n; };
UnvRelay s_unvRelay[8];
bool unvRelayOk(const uint8_t sid[v2::SID]) {
  const uint32_t now = millis();
  for (UnvRelay& u : s_unvRelay) if (!memcmp(u.sid, sid, v2::SID) && now - u.t < 5UL * 60 * 1000) { if (u.n >= 2) return false; u.n++; return true; }
  UnvRelay* e = &s_unvRelay[0]; for (UnvRelay& u : s_unvRelay) if (u.t < e->t) e = &u;
  memcpy(e->sid, sid, v2::SID); e->t = now; e->n = 1;
  return true;
}
// "who is this?" (CTRQ, signed): the sender of a held frame is asked for its NODE, again only after 3.5 min (it
// answers a CTRQ at most every 3 min). The ask times live in the held frames themselves (a small table of senders
// let made-up senders push each other out and be asked again and again); one ask per 10 s, 6 an hour in all, only
// as many hops as the frame came over, and a neighbour's ask for the same sender counts as ours
constexpr uint32_t WHO_AGAIN = 210000UL;
constexpr int WHO_HOUR = 6;
uint32_t s_whoLast = 0, s_whoT[WHO_HOUR] = {}; uint8_t s_whoI = 0, s_whoN = 0;   // the last 12 asks (a sliding hour)
bool whoRoom() { return s_whoN < WHO_HOUR || millis() - s_whoT[s_whoI] >= 3600000UL; }
// the next sender to ask (under s_radioMtx): frames for us first, then senders never asked, then the oldest frame
Pend* whoNext() {
  const uint32_t now = millis(); Pend* best = nullptr;
  for (Pend& x : s_pend) {
    if (!x.used || x.ready || x.open || (x.asked && now - x.asked < WHO_AGAIN)) continue;
    if (!best || (x.direct && !best->direct) ||
        (x.direct == best->direct && ((!x.asked && best->asked) || (!x.asked == !best->asked && x.t < best->t)))) best = &x;
  }
  return best;
}
// CTRA owed: a peer's start-up probe asks for the highest counter we saw from it (spec 8). Only probes cause them
// (not old frames played back), at most one per peer in 10 min, one in total per 30 s
struct CtraOwed { bool used; uint8_t sid[v2::SID]; uint8_t ch[8]; mid::Evidence ev; uint32_t due; };
CtraOwed s_ctra[2]; uint32_t s_ctraLast = 0;
// A probe played back (no counter, maybe no time in it) gets no second answer: after one, the peer has to send a
// checked frame of its own first
void queueCtra(mid::Peer* p, const uint8_t ch[8]) {
  if (!p->ev.any || p->probeAns || (p->ctraMs && millis() - p->ctraMs < 10UL * 60 * 1000)) return;
  CtraOwed* e = nullptr;
  for (CtraOwed& x : s_ctra) if (x.used && !memcmp(x.sid, p->sid, v2::SID)) return;
  for (CtraOwed& x : s_ctra) if (!x.used) { e = &x; break; }
  if (!e) return;
  p->ctraMs = millis(); p->probeAns = true;
  e->used = true; memcpy(e->sid, p->sid, v2::SID); memcpy(e->ch, ch, 8); e->ev = p->ev; e->due = millis() + 300 + esp_random() % 2000;
}
// our start-up check (spec 8): the probe's random challenge, the best proof heard back for it
uint8_t  s_bootCh[8]; volatile bool s_bootWait = false, s_bootGot = false; uint32_t s_bootMax = 0;
// our NODE for a node that asked: a new node's "everyone, yours please" (boot / ask) at most every 15 min and
// only while under 30 % of the band's budget; a direct "who are you?" (CTRQ: our frames wait unshown there until it
// comes) every 3 min, under 80 %. Over the budget it waits and tries again.
volatile uint32_t s_nodeReplyAt = 0, s_nodeReplyLast = 0; uint8_t s_nodeReplyPct = 30, s_nodeReplyTries = 0;
volatile uint32_t s_certDue = 0;                      // our certificate (CERT) goes out then: after our NODE, a join, a new role
void wantNodeReply(uint32_t inMs, uint32_t minGapMs) {
  DBGP("node reply wanted (at %u, last %u, now %u)", (unsigned)s_nodeReplyAt, (unsigned)s_nodeReplyLast, (unsigned)millis());
  const uint8_t pct = minGapMs < 10UL * 60 * 1000 ? 80 : 30;
  if (s_nodeReplyLast && millis() - s_nodeReplyLast < minGapMs) return;
  uint32_t at = millis() + inMs + esp_random() % (minGapMs < 10UL * 60 * 1000 ? 4000 : 28000); if (!at) at = 1;   // many answer "yours please": spread out
  if (!s_nodeReplyAt || (int32_t)(at - s_nodeReplyAt) < 0) s_nodeReplyAt = at;   // a pending one may come sooner
  if (pct > s_nodeReplyPct || s_nodeReplyTries == 0) s_nodeReplyPct = pct;
  s_nodeReplyTries = 0;
}
// a lost ACK: a direct text seen again (the sender's retry) is ACKed again - only a text we ACKed in the last
// 2 min, at most twice, at most every 20 s (a recorded text replayed for hours gets nothing)
struct ReAck { uint32_t from, ctr, t0, t; uint8_t n; };
ReAck s_reack[8];
void ackedNow(uint32_t from, uint32_t ctr) {
  ReAck* e = &s_reack[0]; for (ReAck& a : s_reack) if (a.t0 < e->t0) e = &a;
  e->from = from; e->ctr = ctr; e->t0 = e->t = millis(); e->n = 0;
}
bool reAckOk(uint32_t from, uint32_t ctr) {
  const uint32_t now = millis();
  for (ReAck& a : s_reack) if (a.from == from && a.ctr == ctr && a.t0) {
    if (now - a.t0 > 120000 || a.n >= 2 || now - a.t < 20000) return false;
    a.n++; a.t = now; return true;
  }
  return false;
}

// a DM to us from a known sender: tried with our prekeys of this epoch and the one before (spec 7)
bool openDm(mid::Peer* pr, const v2::Parsed& p, uint32_t e, uint8_t* out, int& outN, uint8_t& dmType) {
  if (p.bodyN < v2::DM_HEAD + 1 + v2::TAG) return false;
  const uint8_t* eph = p.body + v2::SID;
  for (int i = 0; i < 2; i++) {
    uint8_t sk[32], k[32]; uint32_t pe = 0;
    if (!mid::prekeyAt(i, pe, sk)) continue;
    bool ok = v2::dmRecvKey(mid::netId(), pr->ed, mid::edPub(), mid::xSk(), pr->x, sk, pe, eph, k);
    crypto_wipe(sk, 32);
    ok = ok && v2::dmOpen(k, mid::netId(), p.sid, p.ctr, e, p.inner, p.body, p.bodyN, dmType, out, v2::DM_MAX, outN);
    crypto_wipe(k, 32);
    if (ok) return true;
  }
  return false;
}
// excluding members (spec 13): a REKEY and WRAPs to send in the old secret's keys - the founder's round to every
// certified member it knows, and a helper's answer to a frame of a member still on the old secret (once per 10 min
// per member). One frame every 3 s at most, up to 50 % of the band's budget.
struct Help { bool used, rk; uint8_t sid[v2::SID]; uint32_t e; };
constexpr int HELPN = 72;                         // the founder's round: the REKEY + a WRAP for each of 64 members
Help s_help[HELPN];
uint32_t s_helpLast = 0, s_movedMs = 0; volatile bool s_movedDue = false;
bool helpQueue(const uint8_t sid[v2::SID], uint32_t e, bool rk) {
  for (Help& h : s_help) if (h.used && !memcmp(h.sid, sid, v2::SID)) { if (rk) h.rk = true; return true; }
  for (Help& h : s_help) if (!h.used) { h.used = true; h.rk = rk; memcpy(h.sid, sid, v2::SID); h.e = e; return true; }
  return false;
}
void helpLate(mid::Peer* pr, uint32_t e) {
  if (!pr || pr->role < mid::ROLE_MEMBER || pr->role == mid::ROLE_FOUNDER || mid::excluded(pr->sid)) return;
  const uint32_t now = millis();
  if (pr->helpMs && now - pr->helpMs < 600000UL) return;           // once per 10 min per member (kept with the member)
  pr->helpMs = now ? now : 1;
  helpQueue(pr->sid, e, true);
}

// a joining frame of someone else's session: passed on while an INVITE we heard is open (rxTask, s_radioMtx held)
void joinRelay(const uint8_t* f, int len, float snr) {
  if (len > 255 || !s_relay || !mid::ready() || !s_joinRelayUntil || (int32_t)(millis() - s_joinRelayUntil) >= 0) return;
  const uint8_t hb = f[4], left = hb & 3, start = (hb >> 2) & 3;
  if ((hb & 0xF0) || left > start) return;
  const uint8_t kind = f[3];                         // HELLO 45, REPLY 61, ID 170..194, NET 27..255, DONE 27
  const bool shape = (kind == 1 && len == 45) || (kind == 2 && len == 61) || (kind == 3 && len >= 170 && len <= 194) ||
                     (kind == 5 && len >= 27) || (kind == 6 && len == 27);
  if (!shape) return;
  uint8_t b[256]; memcpy(b, f, len); b[4] = 0;
  uint8_t h[32]; sec::sha256(b, len, h);
  for (auto& k : s_joinSeen) if (!memcmp(k, h, 16)) { relayHeard(h, left); return; }   // a copy: maybe ours is not needed
  memcpy(s_joinSeen[s_joinSeenPos], h, 16); s_joinSeenPos = (s_joinSeenPos + 1) % 32;
  if (!left) return;
  if (millis() - s_joinRelayT0 >= 600000UL) { s_joinRelayT0 = millis(); s_joinRelayN = 0; s_joinSessN = 0; }
  if (s_joinRelayN >= 24) return;
  JoinSess* js = nullptr;
  for (int i = 0; i < s_joinSessN; i++) if (!memcmp(s_joinSess[i].id, f + 5, 8)) js = &s_joinSess[i];
  if (!js) { if (s_joinSessN >= 6) return; js = &s_joinSess[s_joinSessN++]; memcpy(js->id, f + 5, 8); js->n = 0; }
  if (js->n >= 12) return;
  RelayEnt* e = nullptr;
  for (RelayEnt& x : s_rq) if (!x.used) { e = &x; break; }
  if (!e) return;
  s_joinRelayN++; js->n++;
  b[4] = (uint8_t)((start << 2) | (left - 1));
  float w = (snr + 20.0f) / 30.0f; w = w < 0 ? 0 : (w > 1 ? 1 : w);
  e->used = true; e->unv = false; e->jn = true; memcpy(e->f, b, len); e->n = len; memcpy(e->key, h, 16);
  e->hops = left - 1; e->tries = 0; e->copies = 0;
  e->due = millis() + 200 + (uint32_t)(w * 1000) + esp_random() % 300;
}

// one received frame (rxTask, s_radioMtx held). replay: a held frame handled again after its sender's NODE
void handlePacket(const uint8_t* raw, int len, float rssi, float snr, bool replay = false) {
  using namespace mesh;
  RxV2& r = s_rx;
  if (join::isJoinFrame(raw, len)) { if (!replay && !join::onRx(raw, len)) joinRelay(raw, len, snr); return; }   // joining (spec 10.1): outside the mesh frames
  if (!decodeV2(raw, len, r)) { if (!replay) RXLOG("RX %d B: does not open (another network / damaged)\n", len); return; }   // (counted by the sniffer)
  v2::Parsed& p = r.p;
  RXLOG("RX %d B: type %d%s, %d hops left%s\n", len, (int)p.in.type, r.open ? " open network" : r.old ? " old secret" : "", (int)p.hops, replay ? " (held, now checked)" : "");
  if (r.old) {                                       // the old secret (spec 13): a member that did not move - never shown or passed on
    if (replay || !memcmp(p.sid, mid::mySid(), v2::SID)) return;
    mid::Lock lk;
    mid::Peer* q = mid::peerBySid(p.sid, false);
    // only a frame it signed itself, newer than anything we heard from it (a recorded one, or one made up by the
    // excluded device under its sid, gets nothing), from a member not heard on the new secret since we moved
    if (!q || !p.sig || !v2::sigOk(q->ed, mid::netId(), r.e, p) || (q->win.any && p.ctr <= q->win.top)) return;
    if (s_movedMs && q->lastMs && (int32_t)(q->lastMs - s_movedMs) > 0) return;
    if (p.in.type == T_NODE && p.bodyN >= 105 && !memcmp(p.body + 5, q->ed, 32))
      mid::refresh(q, p.body + 37, p.body + 69, get32(p.body + 1));   // its x and prekey: for its WRAP
    helpLate(q, r.e);
    return;
  }
  uint32_t from = mid::idOfSid(p.sid);
  uint8_t type = p.in.type;
  const uint8_t hops = p.in.hopStart - p.hops;
  const bool open = r.open;
  const bool probe = p.flags & v2::F_PROBE;
  const uint8_t* netid = open ? mid::openNetId() : mid::netId();
  // addressing: a direct frame carries the receiver's full sid first in its body (spec 4)
  const uint8_t* body = p.body; int bodyN = p.bodyN;
  bool direct = p.in.dest != 0, forUs = true;
  uint32_t to = BROADCAST;
  const bool dm = type == v2::T_DM;
  if (direct) {
    if (bodyN < v2::SID || !(type == T_TRACE || dm)) return;   // (a text / clip to one is a DM: spec 7)
    forUs = !memcmp(body, mid::mySid(), v2::SID) && !open;
    to = forUs ? s_myId : mid::idOfSid(body);
    if (!dm) { body += v2::SID; bodyN -= v2::SID; }
  } else if (dm) return;
  uint8_t key[16]; memcpy(key, p.sid, v2::SID); put32(key + v2::SID, p.ctr); memcpy(key + 12, p.tag, 4);
  if (!memcmp(p.sid, mid::mySid(), v2::SID)) {       // our own sid, passed on by someone
    bool mine = false, other = false; mineCheck(p.ctr, p.tag, mine, other);
    if (mine) {
      uint32_t id;
      if (!direct && s_ackCb && txIdOf(p.ctr, id, p.tag)) s_ackCb(0, id, true, true);   // the very text we sent: implicit ACK
    } else if (!probe && !seenKey(key) && p.sig && v2::sigOk(mid::edPub(), netid, r.e, p) && (other || p.ctr >= mid::ctrPeek())) {
      // signed with OUR key: a counter we used for another frame, or one we have not used yet - a copy of this
      // device sends. (An old frame of ours played back again is neither: ignored.) Our counter goes past it.
      s_ownCopy = s_ownCopy + 1; markSeen(key);
      mid::ctrAtLeast(p.ctr);
    }
    relayHeard(key, p.hops);
    return;
  }
  mid::Lock lk;
  mid::Peer* pr = mid::peerBySid(p.sid, open);
  if (pr) from = pr->id;
  sniffDecoded(from, to, p.ctr, hops, p.hops, type, type == T_APP && bodyN > 0 && (body[0] == 'V' || body[0] == 'M'));
  if (!replay && seenKey(key)) {                     // a copy of a frame we handled: maybe ours needs no relay
    relayHeard(key, p.hops);
    if (dm && forUs && pr && !pr->win.fresh(p.ctr, true) && reAckOk(from, p.ctr)) queueAck(from, p.ctr);   // its retry: our ACK was lost
    // (reAckOk knows only texts we ACKed: a receipt or a clip part never gets one)
    return;
  }
  if (!replay) markSeen(key);
  // spec 8: a frame with a real-clock time far older than our uptime floor is a replay. The uptime floor has no clock
  // credit in it, so it is never past the real time: a GPS spoofer cannot make us drop honest frames
  if (p.in.t2s != 0xFFFF && !open) {
    const uint64_t ft = (uint64_t)v2::EPOCH0 + (uint64_t)r.e * v2::EPOCH_LEN + 2ull * p.in.t2s;
    if ((uint64_t)mid::uptimeFloor() > ft + 12ull * 3600) { RXLOG("RX: dropped, its time is over 12 h old (a replay?)\n"); return; }
  }
  // relays: our network only (the open network is receive-only, spec 17), not what is for us alone
  const bool canRelay = !replay && !open && s_relay && !(direct && forUs) && p.hops > 0;
  const bool trl = (p.flags & v2::F_TRL) && type == T_TRACE;

  // ---- who sent it (spec 4/5): signatures checked against the key from the sender's NODE (a DM: its key)
  bool verified = false, bound = false;
  uint8_t dmPlain[v2::DM_MAX]; int dmN = 0; uint8_t dmType = 0;
  uint32_t se = 0;
  if (type == T_NODE) {                              // flags | epoch | ed | x | prekey | short 4 | long
    if (!p.sig || bodyN < 105 || direct) return;
    const uint8_t* ed = body + 5;
    uint8_t sid[v2::SID]; v2::sidOf(ed, sid);
    if (memcmp(sid, p.sid, v2::SID) || !v2::edPubOk(ed) || !v2::sigOk(ed, netid, r.e, p)) { s_rxAttacks = s_rxAttacks + 1; return; }
    se = get32(body + 1);
    const bool known = pr != nullptr;
    bool hadX = false; if (pr) for (int i = 0; i < 32; i++) hadX |= pr->x[i] != 0;
    pr = mid::bind(p.sid, ed, open);
    if (!pr) return;                                 // not acceptable / no room (the table is full of established peers)
    from = pr->id;
    verified = true; bound = !known || !hadX;        // (a known peer without x: DMs from it wait held, spec 7)
  } else if (p.sig) {
    if (!pr) {                                       // not known yet: held until its NODE comes (spec 6.5), not shown
      if (!replay && !probe) {
        const bool held = holdPending(raw, len, rssi, snr, p.sid, open, direct && forUs, hops, key);
        DBGP("held type %d from %08x (%d)", type, (unsigned)from, (int)held);
        RXLOG("RX: sender not known yet, held until its NODE (%s)\n", held ? "kept" : "no room");
        if (canRelay && unvRelayOk(p.sid)) queueRelay(r.k, raw, len, trl, snr, key, p.hops, true);   // CCM: our network's frame
      } else if (!replay && canRelay && unvRelayOk(p.sid)) queueRelay(r.k, raw, len, trl, snr, key, p.hops, true);   // a probe: others may know it
      return;
    }
    if (!v2::sigOk(pr->ed, netid, r.e, p)) { s_rxAttacks = s_rxAttacks + 1; RXLOG("RX: signature does not check: dropped\n"); return; }   // forged: not passed on
    verified = true;
  } else if (dm) {                                   // a DM (spec 7): only the receiver can open it
    if (!forUs) {                                    // passed on like any frame of our network (a stranger's: the small share)
      RXLOG("RX: a DM from %08lx to %08lx (not us): passed on\n", (unsigned long)from, (unsigned long)to);
      if (canRelay && (pr || unvRelayOk(p.sid))) queueRelay(r.k, raw, len, false, snr, key, p.hops, !pr);
      return;
    }
    bool xk = false; if (pr) for (int i = 0; i < 32; i++) xk |= pr->x[i] != 0;
    if (!pr || !xk) {                                // its sender's keys are not known yet (x is not kept in flash): its NODE first
      if (!replay) { if (pr) unmarkSeen(key); holdPending(raw, len, rssi, snr, p.sid, open, true, hops, key); }
      RXLOG("RX: a DM to us, its sender's keys not known yet: held until its NODE\n");
      return;
    }
    if (!openDm(pr, p, r.e, dmPlain, dmN, dmType)) { s_rxAttacks = s_rxAttacks + 1; RXLOG("RX: a DM to us from %08lx does not open: dropped\n", (unsigned long)from); return; }
    type = dmType == v2::DM_TEXT ? T_TEXT : dmType == v2::DM_ACK ? T_ACK : dmType == v2::DM_VOICE ? T_APP : 0;
    if (!type) return;
    body = dmPlain; bodyN = dmN;
    verified = true;
  } else if (type == T_APP) {                        // an unsigned voice part (spec 8): its own window per sender
    if (pr) { if (!mid::heardWeak(pr, p.ctr)) return; }
    else if (!(canRelay && unvRelayOk(p.sid))) { if (canRelay) return; }   // a stranger's: as little as any unchecked sender
  }
  if (verified && !probe) {                          // (a probe's "counter" is a random number: no window, no proof)
    uint8_t h[32]; v2::sigDigest(p, h);
    const mid::Heard hr = mid::heard(pr, p.ctr, r.e, p.flags, h, p.sig);
    if (hr == mid::H_COPY) return;                   // two frames for one counter: a copy of that device (alarm counted)
    if (hr == mid::H_DUP) {                          // older than what we saw: a replay / a retry (or the sender went back: its probe asks)
      RXLOG("RX: counter %lu not newer than heard from %08lx: dropped\n", (unsigned long)p.ctr, (unsigned long)from);
      if (type == T_TEXT && direct && forUs && reAckOk(from, p.ctr)) queueAck(from, p.ctr);   // a retry: our ACK was lost
      return;
    }
    pr->probeAns = false;                            // it spoke: its next start-up probe may be answered again
    if (type == T_NODE) {
      mid::refresh(pr, body + 37, body + 69, se);    // its x / prekey (of its own epoch): only from a NODE that is new
      if (!open) mid::heardState(se, r.e, p.sid);    // its epoch, as it says (spec 9)
    }
  } else if (!verified && type != T_APP && type != T_CTRA && type != T_CERT && type != v2::T_REKEY && type != v2::T_WRAP) return;
  // relays: checked frames; voice parts (a known sender's inside its window, a stranger's on the small share);
  // never a CTRA (it answers a neighbour's probe: sent with no hops)
  if (canRelay && !dm && type != T_CTRA && type != T_CERT && type != v2::T_REKEY && type != v2::T_WRAP) queueRelay(r.k, raw, len, trl, snr, key, p.hops, !verified && !pr);
  if (bound) { pendRelease(p.sid, open); DBGP("bound %08x", (unsigned)from); }   // its held frames: checked now
  if (verified && !open) registerNode(from, rssi, snr, hops);

  // ---- the payload in the layout the handlers below know
  uint8_t plb[v2::MAX_FRAME + 48]; const uint8_t* pl = body; int plen = bodyN;
  if (type == T_NODE) {                              // -> flags, short 4, long
    plb[0] = body[0]; memcpy(plb + 1, body + 101, bodyN - 101); pl = plb; plen = 1 + bodyN - 101;
  } else if (type == T_POS && bodyN >= 14) {         // -> alt i32
    memcpy(plb, body, 8); int16_t al = (int16_t)(body[8] | (body[9] << 8)); put32(plb + 8, (uint32_t)(int32_t)al);
    memcpy(plb + 12, body + 10, 4); pl = plb; plen = 16;
  } else if (type == T_TRACE && bodyN > 0 && body[0] == 0) {   // a request: its route is in the trailer
    Trace t; if (!parseTrace(body, bodyN, t)) return;
    t.n = p.trlN; t.sn = p.trlN;
    for (int i = 0; i < p.trlN; i++) { t.route[i] = p.trlId[i]; t.snr[i] = p.trlSnr[i]; }
    plen = buildTrace(plb, t); pl = plb;
  } else if (type == T_ACK && bodyN >= 5) {          // ref = our frame counter -> the caller's id
    uint32_t id; if (!txIdOf(get32(body), id)) return;
    put32(plb, id); plb[4] = body[4]; pl = plb; plen = 5;
  }
  bool ackIt = type == T_TEXT && direct && forUs;   // a direct text to us: ACK it
  const uint32_t pid = p.ctr;

  switch (type) {
    case T_TEXT:
      if (plen <= 0 || plen > MAX_TEXT || !cleanUtf8(pl, plen)) return;   // garbage: no message, no ACK
      if (forUs) {
        if (!open) storeMessage(pl, plen, from, rssi, snr);       // the open network: only its own thread
        bool took = s_textCb ? s_textCb(from, open ? OPEN_CH : to, pid, (const char*)pl, plen, rssi, snr, hops) : true;
        if (!took) ackIt = false;                                // not stored: let the sender retry
      }
      break;
    case T_ACK:                                                  // the receiver of our direct text got it
      if (forUs && direct && plen >= 5 && s_ackCb) s_ackCb(from, get32(pl), pl[4] == 0, false);
      ackIt = false;
      break;
    case T_APP:                                                  // voice: parts unsigned, the manifest 'M' signed (voice.cpp checks)
      if (plen > 0 && s_voiceCb && forUs && !open) s_voiceCb(from, to, pl, plen, rssi, snr, verified);
      break;
    case T_NODE:
      if (!open) parseNode(from, pl, plen);
      RXLOG("NODE from %08lx%s\n", (unsigned long)from, open ? " (open network)" : "");
      if (!open && plen > 0 && (pl[0] & 1)) wantNodeReply(2000, 15UL * 60 * 1000);   // a node that came up asks for ours
      break;
    case T_POS:   if (!open) parsePos(from, pl, plen); break;
    case T_TELE:  if (!open) parseTele(from, pl, plen); break;
    case T_TRACE: if (direct && forUs) onTrace(from, pid, pl, plen, false, rssi, snr); break;
    case T_CTRQ:                                                 // target sid 8 | what (1 your NODE, 2 my counter) [| challenge 8]
      if (open || plen < 9) return;
      if (probe) {                                               // a peer started: show it the highest counter we saw from it
        if (pl[8] == 2 && plen >= 17 && !memcmp(pl, p.sid, v2::SID)) queueCtra(pr, pl + 9);
      } else if (pl[8] == 1) {
        if (!memcmp(pl, mid::mySid(), v2::SID)) { RXLOG("CTRQ from %08lx: wants our NODE\n", (unsigned long)from); wantNodeReply(1000, 3UL * 60 * 1000); }
        else whoHeard(pl);                                       // someone asked already: ours is not needed
      }
      break;
    case T_CTRA: {                                               // target 8 | challenge 8 | ctr | epoch | flags | h 32 | sig 64
      if (open || plen < 8 + 8 + 4 + 4 + 1 + 32 + 64) return;
      const uint8_t* ch = pl + 8;
      const uint32_t c = get32(pl + 16), ce = get32(pl + 20); const uint8_t cf = pl[24];
      const uint8_t* h = pl + 25; const uint8_t* sg = pl + 57;
      if (!memcmp(pl, mid::mySid(), v2::SID)) {
        // a proof we signed, answering THIS start's probe (a recorded old CTRA does not count)
        if (memcmp(ch, s_bootCh, 8) || !v2::evidenceOk(mid::edPub(), netid, ce, mid::mySid(), c, cf, h, sg)) return;
        if (s_bootWait) { if (!s_bootGot || c > s_bootMax) s_bootMax = c; s_bootGot = true; }
        else mid::ctrAtLeast(c);                                 // late: never below it
      } else if (mid::Peer* q = mid::peerBySid(pl, false)) {     // about another node
        if (!v2::evidenceOk(q->ed, netid, ce, q->sid, c, cf, h, sg)) return;   // (before anything)
        for (CtraOwed& x : s_ctra) if (x.used && !memcmp(x.sid, pl, v2::SID) && !memcmp(x.ch, ch, 8) && c >= x.ev.ctr) x.used = false;   // answered
        if (q->ev.any && q->ev.ctr == c && memcmp(q->ev.h, h, 32)) mid::heard(q, c, ce, cf, h, sg);   // two proofs, one counter: the copy detector
      }
      break;
    }
    case v2::T_REKEY: {                                          // the founder excluded someone (spec 13): its signature inside
      if (open) return;
      const int rk = mid::rekeyIn(pl, plen);
      if (rk == 2) s_movedDue = true;
      if (rk == 1 && canRelay) queueRelay(r.k, raw, len, false, snr, key, p.hops, true);   // new here: on to the others (small share)
      break;
    }
    case v2::T_WRAP:                                             // the new secret for one member (spec 13)
      if (open || plen != v2::WRAP_N) return;
      if (!memcmp(pl + 6, mid::mySid(), v2::SID)) { if (mid::wrapIn(pl, plen)) s_movedDue = true; }
      else if (canRelay) {                                       // someone else's: only of a REKEY we know (ours, or the one we wait on)
        const uint16_t wg = (uint16_t)(pl[0] | (pl[1] << 8));
        if (wg && (wg == mid::gen() || wg == mid::pendingGen())) queueRelay(r.k, raw, len, false, snr, key, p.hops, true);
      }
      break;
    case T_INVITE:                                               // a member's invite is open: pass joining frames on (spec 10.1)
      if (!open && verified && pr && pr->role >= mid::ROLE_MEMBER && plen >= 2) {   // (only a certified member invites)
        uint32_t secs = (uint32_t)pl[0] | ((uint32_t)pl[1] << 8);
        secs = secs + 90 > 600 ? 600 : secs + 90;
        s_joinRelayUntil = millis() + secs * 1000; if (!s_joinRelayUntil) s_joinRelayUntil = 1;
      }
      break;
    case T_CERT: {                                               // subject ed | cert [| admin ed | admin cert] (spec 10.2)
      if (open || plen < 32) return;
      uint8_t ssid[v2::SID]; v2::sidOf(pl, ssid);
      mid::Peer* q = mid::peerBySid(ssid, false);
      const uint8_t before = q ? q->role : (memcmp(pl, mid::edPub(), 32) ? 0 : mid::myRole());
      bool news = false;
      const uint8_t got = mid::certIn(pl, plen, &news);
      // passed on only when it was news here, or once a day per subject, in the small share of the band
      // (an old one replayed again and again goes nowhere)
      if (got && news && canRelay) queueRelay(r.k, raw, len, false, snr, key, p.hops, true);
      if (got && !memcmp(pl, mid::edPub(), 32) && got > before) s_certDue = millis() + 2000;   // ours: tell the others
      break;
    }
    default: return;                                             // a type this version does not know
  }
  if (ackIt) { queueAck(from, pid); ackedNow(from, pid); }
}

// ------------------------------------------------------------
//  Radio bring-up / shutdown  (call with s_radioMtx held)
// ------------------------------------------------------------
volatile uint32_t s_resetGen = 0;   // P4: grew on every shared-NRST reset; S3 has one NRST per module, so it stays 0
volatile float    s_ownNoise = 0; volatile uint32_t s_ownNoiseSeq = 0;   // own-channel noise samples (rxTask)
volatile bool     s_paused = false; // the 868 module is lent to the EW sweep: no mesh RX / TX
volatile bool     s_resumeQuiet = false;   // the mesh came back from the EW sweep: no "hello" announce for that
// why the last bring-up of the 868 failed, in words (shown on the RADIO page)
char s_why[64] = "";
// SICH-S3: the radios' power switches are on the MCP23017 - without it, that is the reason
#ifndef SICH_HELTEC_V4
bool mcpOk() { return mcpx::present(); }
void noMcp() { char sc[40]; mcpx::scanText(sc, sizeof(sc)); snprintf(s_why, sizeof(s_why), "no MCP23017 \xC2\xB7 %s", sc); }
#else
bool mcpOk() { return true; }
void noMcp() {}
#endif
void why(const char* what, int st) {
  const char* m;
  switch (st) {
    case RADIOLIB_ERR_CHIP_NOT_FOUND:     m = "chip does not answer"; break;
    // the chip's own status byte (SX1261/2 datasheet 13.5.2): it answered, but...
    case RADIOLIB_ERR_SPI_CMD_TIMEOUT:    m = "chip command timed out"; break;
    case RADIOLIB_ERR_SPI_CMD_INVALID:    m = "chip refused the command"; break;
    case RADIOLIB_ERR_SPI_CMD_FAILED:     m = "chip could not execute"; break;
    case RADIOLIB_ERR_INVALID_TCXO_VOLTAGE: m = "TCXO voltage not allowed"; break;
    case RADIOLIB_ERR_INVALID_FREQUENCY:  m = "frequency rejected"; break;
    case RADIOLIB_ERR_INVALID_BANDWIDTH:
    case RADIOLIB_ERR_INVALID_SPREADING_FACTOR:
    case RADIOLIB_ERR_INVALID_CODING_RATE: m = "LoRa settings rejected"; break;
    case RADIOLIB_ERR_INVALID_OUTPUT_POWER: m = "power rejected"; break;
    default:                              m = "error"; break;
  }
  snprintf(s_why, sizeof(s_why), "%s: %s (%d)", what, m, st);
}
// what the 868 chip answers to "read register 0x0320" (its version text "SX126..."), by hand:
// 53 58 31 32 = fine; FF FF.. = nothing drives MISO (NSS or MISO wire); 00 00.. = MISO held low;
// other bytes = the chip hears garbage (SCK / MOSI wire)
void rawProbe868(char* out, int n) {
  pinMode(pin::L1_BUSY, INPUT);
  uint32_t t0 = millis(); while (digitalRead(pin::L1_BUSY) == HIGH && millis() - t0 < 50) delay(1);
  uint8_t tx[8] = {0x1D, 0x03, 0x20, 0x00, 0, 0, 0, 0}, rx[8];
  loraSPI.beginTransaction(SPISettings(1000000, MSBFIRST, SPI_MODE0));
  digitalWrite(pin::L1_NSS, LOW);
  for (int i = 0; i < 8; i++) rx[i] = loraSPI.transfer(tx[i]);
  digitalWrite(pin::L1_NSS, HIGH);
  loraSPI.endTransaction();
  snprintf(out, n, "%02X %02X %02X %02X", rx[4], rx[5], rx[6], rx[7]);
}
// SX126x OpError (GetDeviceErrors, datasheet 13.6.1): which block of the chip failed
void opErrText(uint16_t e, char* o, int n) {
  o[0] = 0;
  struct { uint16_t b; const char* t; } B[] = {
    {RADIOLIB_SX126X_XOSC_START_ERR, "TCXO/XOSC did not start"}, {RADIOLIB_SX126X_PLL_LOCK_ERR, "PLL no lock"},
    {RADIOLIB_SX126X_IMG_CALIB_ERR, "image cal"}, {RADIOLIB_SX126X_PLL_CALIB_ERR, "PLL cal"}, {RADIOLIB_SX126X_ADC_CALIB_ERR, "ADC cal"},
    {RADIOLIB_SX126X_RC13M_CALIB_ERR, "RC13M cal"}, {RADIOLIB_SX126X_RC64K_CALIB_ERR, "RC64K cal"}, {RADIOLIB_SX126X_PA_RAMP_ERR, "PA ramp"}};
  for (auto& x : B) if (e & x.b) { int l = strlen(o); snprintf(o + l, n - l, "%s%s", l ? ", " : "", x.t); }
}

// RadioLib keeps get/clearDeviceErrors protected: the two commands by hand, as rawProbe868 does
// (SX1261/2 datasheet 13.6: GetDeviceErrors 0x17 -> status, OpError[15:8], OpError[7:0]; ClearDeviceErrors 0x07 0x00 0x00)
uint16_t chipErrors868() {
  uint32_t t0 = millis(); while (digitalRead(pin::L1_BUSY) == HIGH && millis() - t0 < 50) delay(1);
  uint8_t tx[4] = {0x17, 0, 0, 0}, rx[4];
  loraSPI.beginTransaction(SPISettings(1000000, MSBFIRST, SPI_MODE0));
  digitalWrite(pin::L1_NSS, LOW);
  for (int i = 0; i < 4; i++) rx[i] = loraSPI.transfer(tx[i]);
  digitalWrite(pin::L1_NSS, HIGH);
  loraSPI.endTransaction();
  return (uint16_t)(rx[2] << 8 | rx[3]);
}
void chipErrorsClear868() {
  uint32_t t0 = millis(); while (digitalRead(pin::L1_BUSY) == HIGH && millis() - t0 < 50) delay(1);
  loraSPI.beginTransaction(SPISettings(1000000, MSBFIRST, SPI_MODE0));
  digitalWrite(pin::L1_NSS, LOW);
  loraSPI.transfer(0x07); loraSPI.transfer(0); loraSPI.transfer(0);
  digitalWrite(pin::L1_NSS, HIGH);
  loraSPI.endTransaction();
}

bool radioApply() {
  // begin() resets the chip, sets the TCXO on DIO3 and calibrates every block. A calibration that fails
  // (the chip answers "could not execute", -707) is read back from its error register and tried again:
  // a TCXO that starts a little late after power-up passes on the next try.
  int st = RADIOLIB_ERR_UNKNOWN; uint16_t opErr = 0;
  for (int tryN = 1; tryN <= 3; tryN++) {
    if (chipCap(s_freq, s_bw) == -128) { s_freq = net().freq; s_bw = net().bw; }   // never on air outside the region
    st = lora.begin(s_freq, s_bw, s_sf, s_cr, s_sync, txpEff(), radio::PREAMBLE, radio::TCXO_V, false);
    if (st == RADIOLIB_ERR_NONE) { if (tryN > 1) Serial.printf("LoRa 868: started on try %d\n", tryN); break; }
    opErr = (st == RADIOLIB_ERR_CHIP_NOT_FOUND) ? 0 : chipErrors868();
    char et[80]; opErrText(opErr, et, sizeof(et));
    Serial.printf("LoRa begin fail %d (try %d/3), chip errors 0x%04X %s\n", st, tryN, opErr, et);
    bool setting = (st <= RADIOLIB_ERR_INVALID_BANDWIDTH && st >= RADIOLIB_ERR_INVALID_OUTPUT_POWER) ||
                   (st <= RADIOLIB_ERR_INVALID_CURRENT_LIMIT && st >= RADIOLIB_ERR_INVALID_GAIN);
    if (st == RADIOLIB_ERR_CHIP_NOT_FOUND || st == RADIOLIB_ERR_INVALID_TCXO_VOLTAGE || setting) break;   // nothing a retry changes
    chipErrorsClear868();
    delay(30);
  }
  if (st != RADIOLIB_ERR_NONE) {
    if (mcpOk()) {
      why("start", st);
      if (opErr) { char et[60]; opErrText(opErr, et, sizeof(et)); int l = strlen(s_why); snprintf(s_why + l, sizeof(s_why) - l, " \xC2\xB7 %s", et); }
      if (st == RADIOLIB_ERR_CHIP_NOT_FOUND) { char rb[16]; rawProbe868(rb, sizeof(rb)); snprintf(s_why, sizeof(s_why), "868 no SPI reply, reads %s", rb);
                                               Serial.printf("LoRa 868: register 0x0320 reads %s (want 53 58 31 32)\n", rb); }
    }
    else noMcp();
    return false;
  }
  rfSwitch868();                                // TXEN = DIO2, RXEN = GPIO13 (low only while sending)
  lora.setRxBoostedGainMode(true);
  lora.setPacketReceivedAction(onRxIRQ);
  st = lora.startReceive();
  if (st != RADIOLIB_ERR_NONE) { Serial.printf("LoRa RX fail %d\n", st); why("receive", st); return false; }
  s_why[0] = 0;
  return true;
}

void spiUp() {
  if (s_spiUp) return;
  // both NSS lines idle high before the bus starts (10k pull-ups on the board too)
  pinMode(pin::L1_NSS, OUTPUT); digitalWrite(pin::L1_NSS, HIGH);
  if (pin::L2_NSS >= 0) { pinMode(pin::L2_NSS, OUTPUT); digitalWrite(pin::L2_NSS, HIGH); }
#ifndef SICH_HELTEC_V4
  if (pin::SD_CS >= 0) { pinMode(pin::SD_CS, OUTPUT); digitalWrite(pin::SD_CS, HIGH); }   // a microSD on the same bus stays deselected
#endif
  if (pin::LORA_RXEN >= 0) { pinMode(pin::LORA_RXEN, OUTPUT); digitalWrite(pin::LORA_RXEN, HIGH); }   // shared RXEN: receive path open
  loraSPI.begin(pin::LORA_SCK, pin::LORA_MISO, pin::LORA_MOSI);
  s_spiUp = true;
}

// Fast presence check. RadioLib's begin() on a missing module spends ~10 s
// per radio retrying (findChip x10 with 1 s timeouts) — the screen stays black
// and it looks like a hang. A present SX126x pulls BUSY low within a few ms
// after NRST; with nothing plugged in, the pull-up keeps BUSY high.
bool modulePresent(int busyPin, int rstPin) {
  pinMode(rstPin, OUTPUT);
  digitalWrite(rstPin, LOW);
  delay(2);
  digitalWrite(rstPin, HIGH);
  pinMode(busyPin, INPUT_PULLUP);
  uint32_t t0 = millis();
  bool seen = false;
  while (millis() - t0 < 100) {
    if (digitalRead(busyPin) == LOW) { seen = true; break; }
    delay(1);
  }
  pinMode(busyPin, INPUT);
  return seen;
}

// 433 module: not used by the mesh — init once and keep it asleep until the
// EW scanner needs it.
void park433() {
  if (pin::L2_NSS < 0) { s_433ok = false; return; }   // no 433 module on this board
  spiUp();
  if (!modulePresent(pin::L2_BUSY, pin::L2_NRST)) {
    s_433ok = false;
    Serial.println("LoRa 433 (SX1268): no module (BUSY stays high)");
    return;
  }
  int st = lora433.begin(radio_cfg::FREQ_433, 125.0f, 9, 7, RADIOLIB_SX126X_SYNC_WORD_PRIVATE,
                         P433_MIN, 8, radio::TCXO_V, false);
  s_433ok = (st == RADIOLIB_ERR_NONE);
  if (s_433ok) { lora433.setOutputPower(P433_MIN); lora433.setDio2AsRfSwitch(true); lora433.sleep(); }
  Serial.printf("LoRa 433 (SX1268): %s (%d)\n", s_433ok ? "OK, sleep" : "not found", st);
}

bool radioPowerOn() {
  // radio power: the 5 V rail directly (or the MCP23017 switch PA0, on by default)
  if (pin::LORA_PWR >= 0) { pinMode(pin::LORA_PWR, OUTPUT); digitalWrite(pin::LORA_PWR, HIGH); delay(100); }
  spiUp();
#ifdef SICH_HELTEC_V4
  femOn();
#endif
  if (!modulePresent(pin::L1_BUSY, pin::L1_NRST)) {
    s_868ok = false;
    Serial.println("LoRa 868 (SX1262): no module (BUSY stays high)");
    if (mcpOk()) snprintf(s_why, sizeof(s_why), "868 module not found (BUSY)");
    else noMcp();
    return false;
  }
  s_868ok = true;
  return radioApply();
}

void radioPowerOff() {
  lora.sleep();
#ifdef SICH_HELTEC_V4
  femOff();
#endif
  if (pin::LORA_PWR >= 0) digitalWrite(pin::LORA_PWR, LOW);
}

// ------------------------------------------------------------
//  Building SICH packets
// ------------------------------------------------------------
// LoRa time on air (Semtech AN1200.13), explicit header, CRC on; no SPI access, so any task may call it
uint32_t airtimeOf(int len) {
  float tsym = (float)(1 << s_sf) / (s_bw * 1000.0f) * 1000.0f;         // ms
  int de = tsym > 16.0f ? 1 : 0;
  int cr = s_cr > 4 ? s_cr - 4 : 1;                                       // 4/5 .. 4/8 -> 1..4
  float num = 8.0f * len - 4.0f * s_sf + 28 + 16;
  float den = 4.0f * (s_sf - 2 * de);
  int nPay = 8 + (int)fmaxf(ceilf(num / den) * (cr + 4), 0.0f);
  float t = (radio::PREAMBLE + 4.25f) * tsym + nPay * tsym;
  return (uint32_t)(t + 0.999f);
}
// an ACK for the sender's frame counter reqId (signed, spec 5)
int buildAck(uint8_t* b, uint32_t to, uint32_t reqId) {
  uint8_t pl[5]; put32(pl, reqId); pl[4] = 0;        // error: none
  return encodeV2(to, mesh::T_ACK, pl, 5, b, nullptr);
}

// a packet that arrived while we were about to transmit: read it first (call with s_radioMtx held)
void drainRx() {
  if (!s_active || !s_rxFlag) return;
  s_rxFlag = false;
  if (!(lora.getIrqFlags() & RADIOLIB_SX126X_IRQ_RX_DONE)) return;
  uint8_t buf[256];
  int len = lora.getPacketLength();
  if (len <= 0 || len > 255) return;
  int st = lora.readData(buf, len);
  if (st == RADIOLIB_ERR_NONE) { sniffNote(buf, len, lora.getRSSI() - lnaDb(), lora.getSNR(), true); handlePacket(buf, len, lora.getRSSI() - lnaDb(), lora.getSNR()); }
  else if (st == RADIOLIB_ERR_CRC_MISMATCH) sniffNote(buf, len, lora.getRSSI() - lnaDb(), lora.getSNR(), false);
}

// a REKEY (h.rk) or the WRAP for h.sid, in the old secret's keys of epoch h.e (spec 13); unsigned, 3 hops
bool sendOld(const Help& h) {
  uint8_t body[v2::MAX_BODY]; int bn = 0; uint8_t type;
  if (h.rk) { bn = mid::rekeyBody(body); type = v2::T_REKEY; }
  else {
    mid::Lock l; mid::Peer* p = mid::peerBySid(h.sid);
    if (!p || !mid::wrapFor(p, body)) return false;
    bn = v2::WRAP_N; type = v2::T_WRAP;
  }
  if (bn <= 0) return false;
  mid::Tx t;
  if (!mid::txBegin(t)) return false;
  crypto_wipe(&t.k, sizeof(t.k));
  if (!mid::oldKeys(h.e, t.k)) return false;
  v2::Inner in; in.type = type; in.t2s = t2sFor(h.e); in.hopStart = mesh::HOPS; in.rv = (mid::gen() - 1) & 15;
  uint8_t b[256];
  const int n = v2::build(t.k, t.netId, h.e, t.sid, t.ctr, mesh::HOPS, 0, in, body, bn, nullptr, b);
  crypto_wipe(&t.k, sizeof(t.k));
  if (n <= 0 || mesh::airUsedMs() + airtimeOf(n) > mesh::airLimitMs()) return false;
  noteMine(t.ctr, b + n - v2::TAG);
  bool ok = false;
  xSemaphoreTake(s_radioMtx, portMAX_DELAY);
  drainRx();
  if (s_active) { ok = tx868(b, n) == RADIOLIB_ERR_NONE; noteAir(airtimeOf(n)); noteAirUnv(airtimeOf(n)); lora.startReceive(); s_rxFlag = false; }
  xSemaphoreGive(s_radioMtx);
  return ok;
}

// certificates we issued that could not go out (the band's budget): tried again every minute, an hour at most
struct CertOut { uint8_t b[mid::CERT_MAX]; int n; uint32_t t; uint8_t tries; };
CertOut s_certOut[4];

// one packet from us, sent right away (call from rxTask only, outside the RX lock)
bool txData(uint32_t to, uint8_t type, const uint8_t* pl, int plen, uint32_t id, uint8_t hl = mesh::HOPS) {
  (void)id;                                           // v2: the frame counter is the id on air
  if (plen < 0 || plen > v2::MAX_BODY) return false;
  uint8_t b[256];
  int n = encodeV2(to, type, pl, plen, b, nullptr, nullptr, hl);
  if (n <= 0) return false;
  if (mesh::airUsedMs() + airtimeOf(n) > mesh::airLimitMs()) return false;   // the band's duty cycle (the counter is spent: fine)
  bool ok = false;
  xSemaphoreTake(s_radioMtx, portMAX_DELAY);
  drainRx();
  if (s_active) { ok = tx868(b, n) == RADIOLIB_ERR_NONE; noteAir(airtimeOf(n)); lora.startReceive(); s_rxFlag = false; }
  xSemaphoreGive(s_radioMtx);
  return ok;
}
void ownName(char* ln, char* sn) {
  if (s_myId == 0 && mid::ready()) s_myId = mid::myId();
  if (s_name[0]) snprintf(ln, 25, "%s", s_name); else snprintf(ln, 25, "SICH-%04X", (unsigned)(s_myId & 0xFFFF));
  snprintf(sn, 5, "%04X", (unsigned)(s_myId & 0xFFFF));
}
// our NODE packet; ask = the others answer with theirs; boot = we just started: neighbours show us our counter (CTRA)
bool sendNode(bool ask, bool boot = false) {
  uint8_t pl[32]; int n = 0;
  char ln[25], sn[5]; ownName(ln, sn);
  pl[n++] = (ask ? 1 : 0) | (boot ? 2 : 0);
  memset(pl + n, 0, 4); memcpy(pl + n, sn, strnlen(sn, 4)); n += 4;
  int l = strlen(ln); memcpy(pl + n, ln, l); n += l;
  bool ok = txData(mesh::BROADCAST, mesh::T_NODE, pl, n, esp_random());
  Serial.printf("Mesh: announced \"%s\"%s\n", ln, ok ? "" : " (not sent)");
  return ok;
}
// our certificate (spec 10.2), when we have one: the others count us as a member
bool sendCert() {
  uint8_t b[mid::CERT_MAX]; const int n = mid::certBody(b);
  return n > 0 && txData(mesh::BROADCAST, mesh::T_CERT, b, n, 0);
}
// the start-up probe (spec 8): a signed CTRQ "my counter?" with a random challenge; its "ctr" is a random number
// under its own nonce kind, so a device that cannot trust its counter yet spends none
bool sendProbe() {
  mid::Tx t;
  if (!mid::txProbe(t)) return false;
  esp_fill_random(s_bootCh, 8); s_bootGot = false; s_bootMax = 0;
  uint8_t body[v2::SID + 1 + 8]; memcpy(body, t.sid, v2::SID); body[v2::SID] = 2; memcpy(body + v2::SID + 1, s_bootCh, 8);
  v2::Inner in; in.type = mesh::T_CTRQ; in.t2s = t2sFor(t.epoch); in.hopStart = 0; in.rv = mid::rv() & 15;   // no hops: the neighbours
  uint8_t f[256];
  int n = v2::build(t.k, t.netId, t.epoch, t.sid, t.ctr, 0, v2::F_SIG | v2::F_PROBE, in, body, sizeof(body), mid::edSk64(), f);
  crypto_wipe(&t.k, sizeof(t.k));
  if (n <= 0 || mesh::airUsedMs() + airtimeOf(n) > mesh::airLimitMs()) return false;
  bool ok = false;
  xSemaphoreTake(s_radioMtx, portMAX_DELAY);
  drainRx();
  if (s_active) { ok = tx868(f, n) == RADIOLIB_ERR_NONE; noteAir(airtimeOf(n)); lora.startReceive(); s_rxFlag = false; }
  xSemaphoreGive(s_radioMtx);
  DBGP("probe sent (%d B)", n);
  return ok;
}
// NODE + POS (GPS fix and sharing on) + TELE (battery known), one per call:
// step 1, 2, 3; the RX loop keeps serving packets between the steps
uint8_t  s_annStep = 0;
volatile bool s_nodeForce = true;                     // the first one / after a name change: NODE at once
uint32_t s_annT = 0;
bool     s_annWantResp = false;
uint32_t s_bootDue = 0, s_confirmBy = 0; bool s_bootSent = false;   // the counter check after a start (spec 8)
void announceStep() {
  uint8_t pl[24]; int n = 0;
  static uint8_t cnt = 0;                                          // 15-min rounds
  if (s_annStep == 1) {
    if (mesh::airUsedMs() > mesh::airLimitMs() / 2) { s_annStep = 0; return; }   // keep the budget for messages
    if (s_annWantResp || s_nodeForce || cnt % 8 == 0) {                                    // NODE (~230 B) every 2 h, + CERT
      if (sendNode(s_annWantResp)) {
        s_nodeForce = false;                                                               // (not sent: the forced one stays due)
        if (mid::myRole() == mid::ROLE_MEMBER || mid::myRole() == mid::ROLE_ADMIN) s_certDue = millis() + 1500;
      }
    }
    s_annWantResp = false;
  } else if (s_annStep == 2) {
    static double lastLat = 1000, lastLon = 1000;
    bool moved = false;
    if (gps::hasFix()) { double dl = (gps::lat() - lastLat) * 111000.0, dn = (gps::lon() - lastLon) * 111000.0 * cos(gps::lat() * 0.0174533); moved = dl * dl + dn * dn > 50.0 * 50.0; }
    if (s_sharePos && gps::hasFix() && (moved || cnt % 4 == 0)) {             // POS: when it moved 50 m, else hourly
      lastLat = gps::lat(); lastLon = gps::lon();
      put32(pl + n, (uint32_t)(int32_t)lround(gps::lat() * 1e7)); n += 4;
      put32(pl + n, (uint32_t)(int32_t)lround(gps::lon() * 1e7)); n += 4;
      put32(pl + n, (uint32_t)(int32_t)lround(gps::altM())); n += 4;
      put32(pl + n, gps::timeValid() ? (uint32_t)time(nullptr) : 0); n += 4;
      txData(mesh::BROADCAST, mesh::T_POS, pl, n, esp_random());
      Serial.println("Mesh: position sent");
    }
  } else if (s_annStep == 3) {
    int bat = s_battFn ? s_battFn() : -1;
    if (bat >= 0 && cnt % 4 == 0) {                                          // TELE: hourly
      pl[n++] = (uint8_t)(bat > 101 ? 101 : bat);
      pl[n++] = 0; pl[n++] = 0;                                    // mV: not measured
      put32(pl + n, millis() / 1000); n += 4;                       // uptime
      txData(mesh::BROADCAST, mesh::T_TELE, pl, n, esp_random());
      Serial.printf("Mesh: battery %d%% sent\n", bat);
    }
  }
  if (s_annStep >= 3) { s_annStep = 0; cnt++; } else s_annStep++;
  s_annT = millis() + 1500;
}

// ------------------------------------------------------------
//  Background RX task (core 0)
// ------------------------------------------------------------
// one received packet into the sniffer ring (its header and type when it is a SICH packet)
void sniffNote(const uint8_t* p, int len, float rssi, float snr, bool crcOk) {
  using namespace mesh;
  SniffPkt k; memset(&k, 0, sizeof(k));
  k.ms = millis(); time_t t = time(nullptr); k.utc = t > 1600000000 ? (uint32_t)t : 0;
  k.rssi = (int16_t)lroundf(rssi); k.snr = snr; k.len = (uint8_t)len; k.crcOk = crcOk; k.type = -1;
  k.rawN = len < (int)sizeof(k.raw) ? len : sizeof(k.raw); memcpy(k.raw, p, k.rawN);
  (void)crcOk;                                          // v2: nothing is readable before the keys (sniffDecoded fills it in)
  xSemaphoreTake(s_msgMtx, portMAX_DELAY);
  k.seq = ++s_sniffTotal; if (!crcOk) s_sniffCrc++;
  s_sniff[s_sniffPos] = k; s_sniffPos = (s_sniffPos + 1) % SNIFF_N; if (s_sniffN < SNIFF_N) s_sniffN++;
  xSemaphoreGive(s_msgMtx);
}

// the newest sniffer entry is the frame just decoded: its header as we could read it with our keys
void sniffDecoded(uint32_t from, uint32_t to, uint32_t id, uint8_t hops, uint8_t hopLimit, int type, bool voice) {
  xSemaphoreTake(s_msgMtx, portMAX_DELAY);
  if (s_sniffN) {
    mesh::SniffPkt& k = s_sniff[(s_sniffPos - 1 + SNIFF_N) % SNIFF_N];
    k.hdr = true; k.from = from; k.to = to; k.id = id; k.hops = hops; k.hopLimit = hopLimit; k.relay = 0; k.type = (int16_t)type; k.voice = voice;
  }
  xSemaphoreGive(s_msgMtx);
}

void rxStep();
void rxTask(void*) {
  for (;;) { rxStep(); vTaskDelay(pdMS_TO_TICKS(5)); }
}
// one round of the radio task (also driven directly by tools/mesh_test)
void runJobs() {
  Job* j;
  while (s_jobQ && xQueueReceive(s_jobQ, &j, 0) == pdTRUE) { j->res = j->fn(j->arg); xSemaphoreGive(j->done); }
}
void rxStep() {
  runJobs();
  // joining (spec 10.1): its frames at the normal power (members that heard our INVITE pass them on)
  {
    // their own share: 30% of the band's hourly budget at most, the rest stays for messages and SOS
    static uint32_t s_joinAirT0 = 0, s_joinAir = 0;
    if (millis() - s_joinAirT0 >= 3600000UL) { s_joinAirT0 = millis(); s_joinAir = 0; }
    uint8_t jf[256]; const int jn = join::txDue(jf);
    const uint32_t ja = jn > 0 ? airtimeOf(jn) : 0;
    if (jn > 0 && s_active && mesh::airUsedMs() + ja <= mesh::airLimitMs() && s_joinAir + ja <= mesh::airLimitMs() / 100 * 30) {
      xSemaphoreTake(s_radioMtx, portMAX_DELAY);
      drainRx();
      bool sent = false;
      if (s_active) { sent = tx868(jf, jn) == RADIOLIB_ERR_NONE; noteAir(ja); lora.startReceive(); s_rxFlag = false; }
      xSemaphoreGive(s_radioMtx);
      if (sent) { s_joinAir += ja; join::txSent(ja); }           // only what really went out moves the session on
    }
    if (join::takeJoined()) { mesh::networkChanged(); sendNode(true); s_certDue = millis() + 2000; }   // the new network: who we are (theirs please)
    uint16_t secs = 0;                                         // our invite is open: members near us pass joining frames on
    if (join::announceDue(secs)) { uint8_t q[2] = {(uint8_t)secs, (uint8_t)(secs >> 8)}; if (txData(mesh::BROADCAST, mesh::T_INVITE, q, 2, 0)) join::announced(); }
  }
  if (s_movedDue) { s_movedDue = false; s_movedMs = millis() ? millis() : 1; for (RelayEnt& x : s_rq) x.used = false; sendNode(false); s_certDue = millis() + 2000; }   // on the new secret: who we are
  if (s_active && millis() - s_helpLast >= 3000 && mesh::airUsedMs() <= mesh::airLimitMs() / 100 * 50 &&
      airUsedUnv() <= mesh::airLimitMs() / 100 * RELAY_UNV_PCT) {
    Help h = {}; bool any = false;
    xSemaphoreTake(s_radioMtx, portMAX_DELAY);
    for (Help& x : s_help) if (x.used) { h = x; any = true; if (!x.rk) x.used = false; else x.rk = false; break; }
    xSemaphoreGive(s_radioMtx);
    if (any) { s_helpLast = millis(); sendOld(h); }
  }
  if (s_certDue && (int32_t)(millis() - s_certDue) >= 0) { s_certDue = 0; sendCert(); }
  for (CertOut& c : s_certOut) if (c.n && (!c.t || millis() - c.t >= 60000)) {
    c.t = millis() ? millis() : 1;
    if (txData(mesh::BROADCAST, mesh::T_CERT, c.b, c.n, 0) || ++c.tries >= 60) { c.n = 0; c.tries = 0; }
    break;
  }
  static uint8_t buf[256];
  {
    if (s_active && s_rxFlag) {
      s_rxFlag = false;
      xSemaphoreTake(s_radioMtx, portMAX_DELAY);
      if (s_active && (lora.getIrqFlags() & RADIOLIB_SX126X_IRQ_RX_DONE)) {   // not the TX_DONE of our own packet
        int len = lora.getPacketLength();
        if (len > 255) len = 255;
        int st  = len > 0 ? lora.readData(buf, len) : RADIOLIB_ERR_UNKNOWN;
        if (st == RADIOLIB_ERR_NONE && len > 0) {
          sniffNote(buf, len, lora.getRSSI() - lnaDb(), lora.getSNR(), true);
          RXLOG("LoRa RX %d B, RSSI %.0f, SNR %.1f\n", len, lora.getRSSI() - lnaDb(), lora.getSNR());
          handlePacket(buf, len, lora.getRSSI() - lnaDb(), lora.getSNR());
        } else if (st == RADIOLIB_ERR_CRC_MISMATCH && len > 0) {
          sniffNote(buf, len, lora.getRSSI() - lnaDb(), lora.getSNR(), false);
          RXLOG("LoRa RX %d B: CRC error, RSSI %.0f, SNR %.1f\n", len, lora.getRSSI() - lnaDb(), lora.getSNR());
        }
        lora.startReceive();
      } else if (s_active) lora.startReceive();
      xSemaphoreGive(s_radioMtx);
    }
    // own-channel noise for the EW monitor (instant RSSI between packets, every 200 ms)
    static uint32_t tN = 0;
    if (s_active && !s_rxFlag && millis() - tN >= 200) {
      tN = millis();
      xSemaphoreTake(s_radioMtx, portMAX_DELAY);
      if (s_active && !s_rxFlag) {
        uint16_t f = lora.getIrqFlags();
        if (!(f & (RADIOLIB_SX126X_IRQ_PREAMBLE_DETECTED | RADIOLIB_SX126X_IRQ_HEADER_VALID | RADIOLIB_SX126X_IRQ_RX_DONE))) {
          float r = lora.getRSSI(false);
          // a receiver never reads more than about -20 dBm of channel noise: 0 / -0.5 dBm is the chip
          // answering zeros on SPI (a bad contact), not jamming - such samples are dropped
          if (r > -140.0f && r < -20.0f) { s_ownNoise = r - lnaDb(); s_ownNoiseSeq = s_ownNoiseSeq + 1; }
        }
      }
      xSemaphoreGive(s_radioMtx);
    }
    // routing ACKs we owe, outside the RX lock
    while (s_ackTail != s_ackHead) {
      AckOwed a = s_ackQ[s_ackTail];
      s_ackTail = (s_ackTail + 1) % ACKQ;
      vTaskDelay(pdMS_TO_TICKS(30 + (esp_random() % 150)));
      uint8_t pk[256]; int n = buildAck(pk, a.to, a.reqId);
      if (n <= 0) continue;                                              // no identity / counter: nothing can be sent
      if (airUsedNow() + airtimeOf(n) > mesh::airLimitMs() / 100 * 85) continue;   // keep room for SOS / own texts: no ACK (the sender retries)
      xSemaphoreTake(s_radioMtx, portMAX_DELAY);
      drainRx();
      if (s_active) { tx868(pk, n); noteAir(airtimeOf(n)); lora.startReceive(); s_rxFlag = false; }
      xSemaphoreGive(s_radioMtx);
    }
    // our ping (traceroute request) and the answers we owe
    if (s_pingState == 1) {
      s_pingId = esp_random(); s_pingT0 = millis(); s_pingN = 0;
      s_pingState = 2;
      uint8_t req[8]; Trace t{}; t.reqId = s_pingId; int n = buildTrace(req, t);   // kind 0: a request, no relays yet
      if (!txData(s_pingTo, mesh::T_TRACE, req, n, s_pingId)) s_pingState = 5;   // radio off / airtime budget
    }
    if (s_trPend) {
      vTaskDelay(pdMS_TO_TICKS(50 + (esp_random() % 150)));
      Trace t{}; t.kind = 1; t.reqId = s_trOwed.reqId; t.n = s_trOwed.n; t.sn = s_trOwed.sn;
      memcpy(t.route, s_trOwed.route, sizeof(t.route)); memcpy(t.snr, s_trOwed.snr, sizeof(t.snr));
      uint8_t pl[80]; int n = buildTrace(pl, t);
      if (mesh::airUsedMs() <= mesh::airLimitMs() / 100 * 20) txData(s_trOwed.to, mesh::T_TRACE, pl, n, esp_random());
      s_trPend = false;
    }
    // held frames whose sender's NODE checked out: handled now (under the radio lock, like a frame from the air)
    if (s_pendReady) {
      static Pend one;
      for (;;) {
        bool got = false;
        xSemaphoreTake(s_radioMtx, portMAX_DELAY);
        for (Pend& x : s_pend) if (x.used && x.ready) { one = x; x.used = false; got = true; break; }
        if (!got) s_pendReady = false;
        else handlePacket(one.f, one.n, one.rssi, one.snr, true);
        xSemaphoreGive(s_radioMtx);
        if (!got) break;
      }
    }
    {                                                         // held frames whose sender never showed its NODE in 5 min: dropped
      xSemaphoreTake(s_radioMtx, portMAX_DELAY);
      for (Pend& x : s_pend) {
        if (!x.used || x.ready) continue;
        if (millis() - x.t > 5UL * 60 * 1000) { x.used = false; unmarkSeen(x.key); }   // a later retry is held again
      }
      xSemaphoreGive(s_radioMtx);
    }
    // after a start (spec 8): the probe (a random number, no counter) asks the neighbours for the highest counter they
    // saw from us; 4 s later we go past the best proof with a margin (or far ahead with none), then our NODE (boot)
    if (s_active && !s_wasActive) {
      if (s_resumeQuiet) s_resumeQuiet = false;          // back from the EW sweep: nothing new to tell
      else { s_nextAnn = millis() + 20UL * 60 * 1000; s_annWantResp = false; s_bootDue = millis() + 2000 + esp_random() % 3000; s_bootSent = false; }
    }
    s_wasActive = s_active;
    if (s_active && mid::ready() && !mid::ctrConfirmed()) {
      if (!s_bootSent && (int32_t)(millis() - s_bootDue) >= 0) {
        s_bootSent = sendProbe();
        if (s_bootSent) { s_confirmBy = millis() + 4000; s_bootWait = true; } else s_bootDue = millis() + 10000;
      } else if (s_bootSent && (int32_t)(millis() - s_confirmBy) >= 0) {
        s_bootWait = false;
        mid::ctrConfirm(s_bootMax, s_bootGot);
        DBGP("counter confirmed: %s (best proof %u) -> %u", s_bootGot ? "proof" : "nobody", (unsigned)s_bootMax, (unsigned)mid::ctrPeek());
        sendNode(true, true);                            // ask: the others answer with theirs
      }
    }
    // who we are, every 15 min (NODE every 2 h)
    if (mid::ready() && mid::takePreGone()) { s_nodeForce = true; s_annNow = true; }   // our prekey moved on: the others need the new one
    if (s_active && !s_annStep && (s_annNow || (int32_t)(millis() - s_nextAnn) >= 0)) {
      s_annNow = false;
      s_nextAnn = millis() + ANN_EVERY;
      s_annStep = 1; s_annT = millis();
    }
    if (s_active && s_annStep && (int32_t)(millis() - s_annT) >= 0) announceStep();
    if (s_active && !s_annStep && s_nodeReplyAt && (int32_t)(millis() - s_nodeReplyAt) >= 0) {
      if (mesh::airUsedMs() <= mesh::airLimitMs() / 100 * s_nodeReplyPct) {
        s_nodeReplyAt = 0;
        if (sendNode(false)) { s_nodeReplyLast = millis(); RXLOG("NODE sent (an answer)\n"); }
      } else if (++s_nodeReplyTries > 10) s_nodeReplyAt = 0;           // the budget stays used up: given up
      else s_nodeReplyAt = millis() + 60000;                            // over the budget now: a minute later
    }
    // "who is this?" for held frames (CTRQ, signed, ~104 B), at most one every 10 s; up to 85 % of the budget
    // (relays stop at 60 %: there is room for it under normal load)
    if (s_active && millis() - s_whoLast >= 10000 && whoRoom() && mesh::airUsedMs() <= mesh::airLimitMs() / 100 * 50) {
      uint8_t q[v2::SID + 1]; bool ask = false; uint8_t hl = 1;   // (1 at least: hops_left is not authenticated)
      xSemaphoreTake(s_radioMtx, portMAX_DELAY);
      if (Pend* w = whoNext()) {
        ask = true; memcpy(q, w->sid, v2::SID); q[v2::SID] = 1;
        uint32_t now = millis(); if (!now) now = 1;
        for (Pend& x : s_pend) if (x.used && !x.open && !memcmp(x.sid, q, v2::SID)) { x.asked = now; if (x.trav > hl) hl = x.trav; }
      } else {                                                   // a DM waits for its receiver's prekey (spec 7)
        mid::Lock l;
        for (KeyWant& w : s_keyWant) {
          if (!w.on) continue;
          mid::Peer* kp = mid::peerBySid(w.sid);
          if (!kp || preFresh(kp)) { w.on = false; continue; }
          if (!w.asked || millis() - w.asked >= WHO_AGAIN) {
            ask = true; memcpy(q, w.sid, v2::SID); q[v2::SID] = 1; hl = mesh::HOPS;
            w.asked = millis() ? millis() : 1;
            break;
          }
        }
      }
      xSemaphoreGive(s_radioMtx);
      if (ask) {
        s_whoLast = millis(); s_whoT[s_whoI] = s_whoLast; s_whoI = (s_whoI + 1) % WHO_HOUR; if (s_whoN < WHO_HOUR) s_whoN++;
        DBGP("CTRQ for %02x%02x%02x%02x", q[3], q[2], q[1], q[0]);
        RXLOG("CTRQ: asking %08lx for its NODE\n", (unsigned long)mid::idOfSid(q));
        txData(mesh::BROADCAST, mesh::T_CTRQ, q, sizeof(q), 0, hl);   // as far as its frame came (one hop at least), no farther
      }
    }
    // a counter proof we owe (CTRA), at most one per 30 s
    for (CtraOwed& cs : s_ctra) {
      CtraOwed c;
      xSemaphoreTake(s_radioMtx, portMAX_DELAY);                 // (handlePacket writes these)
      const bool due = cs.used && (int32_t)(millis() - cs.due) >= 0 && millis() - s_ctraLast >= 30000;
      if (due) { c = cs; cs.used = false; }
      xSemaphoreGive(s_radioMtx);
      if (!due || !s_active || mesh::airUsedMs() > mesh::airLimitMs() / 100 * 30) continue;
      uint8_t q[v2::SID + 8 + 4 + 4 + 1 + 32 + v2::SIG]; int k = 0;
      memcpy(q, c.sid, v2::SID); k = v2::SID; memcpy(q + k, c.ch, 8); k += 8;
      put32(q + k, c.ev.ctr); k += 4; put32(q + k, c.ev.epoch); k += 4; q[k++] = c.ev.flags;
      memcpy(q + k, c.ev.h, 32); k += 32; memcpy(q + k, c.ev.sig, v2::SIG); k += v2::SIG;
      if (txData(mesh::BROADCAST, mesh::T_CTRA, q, k, 0, 0)) s_ctraLast = millis();   // no hops: for the neighbour that started
    }
    // relays that are due: not while a packet is coming in (a short wait); all relays together up to 60 % of the
    // band's budget (the rest: our own messages, ACKs, SOS), those of not-yet-checked senders up to 10 %
    for (int i = 0; i < RQ; i++) {
      static uint8_t rb[256]; int rl = 0; bool unv = false, jn = false;
      xSemaphoreTake(s_radioMtx, portMAX_DELAY);
      RelayEnt& e = s_rq[i];
      if (e.used && (int32_t)(millis() - e.due) >= 0) {
        const uint16_t irq = s_active ? lora.getIrqFlags() : 0;
        if (irq & (RADIOLIB_SX126X_IRQ_PREAMBLE_DETECTED | RADIOLIB_SX126X_IRQ_HEADER_VALID)) {
          if (++e.tries > 12) e.used = false; else e.due = millis() + 150 + esp_random() % (300 * e.tries);   // busy: later, backing off
        } else { memcpy(rb, e.f, e.n); rl = e.n; unv = e.unv; jn = e.jn; e.used = false; }
      }
      xSemaphoreGive(s_radioMtx);
      if (!rl) continue;
      const uint32_t at = airtimeOf(rl);
      if (airUsedNow() + at > mesh::airLimitMs() / 100 * RELAY_PCT) continue;
      if (unv && airUsedUnv() + at > mesh::airLimitMs() / 100 * RELAY_UNV_PCT) continue;
      if (jn) {                                                  // joining frames: their own 30 % (fixed hour)
        if (millis() - s_joinRelayAirT0 >= 3600000UL) { s_joinRelayAirT0 = millis(); s_joinRelayAir = 0; }
        if (s_joinRelayAir + at > mesh::airLimitMs() / 100 * 30) continue;
        s_joinRelayAir += at;
      }
      xSemaphoreTake(s_radioMtx, portMAX_DELAY);
      drainRx();
      if (s_active) { tx868(rb, rl); noteAir(at); if (unv) noteAirUnv(at); lora.startReceive(); s_rxFlag = false; }
      xSemaphoreGive(s_radioMtx);
    }
  }
}

// ---------------------------------------------------------------- EW: spectrum sweeps
// 433: the SX1268 is otherwise unused -> a dedicated receiver that sweeps 433.05-434.79 MHz in
// FSK mode (narrow RX filter), reading the instant RSSI on every step. 868: only when asked
// (the EW waterfall): the mesh radio is lent, mesh RX / TX pause, LoRa comes back afterwards.
volatile bool s_scan433 = false, s_sweep868 = false;
mesh::SweepFn s_sweepCb = nullptr;
uint32_t s_433Gen = 0xFFFFFFFF;                 // s_resetGen when the scanner was set up
bool     s_433Fsk = false, s_868Fsk = false;
bool     s_433Scan = false, s_868Scan = false;  // the module is set up for the LoRa scanner (scan.h)
// an EW sweep row is under way on that module (set before its checks): the scanner waits for it to stop
// before it takes the module, and the row stops at the next step once the scanner wants the module
volatile bool s_ewRow868 = false, s_ewRow433 = false;

// The single transmit gate of the 868 module (caller holds s_radioMtx, so the
// 433 scanner cannot touch its module until this returns).
int16_t tx868(const uint8_t* data, size_t len) {
  if (s_433Fsk || s_433Scan) lora433.standby();  // the 433 module out of receive while we send
  s_txSeq++;
  int16_t st = lora.transmit(const_cast<uint8_t*>(data), len);   // RXEN goes LOW for the send (RF table)
  s_txSeq++;
  return st;
}
constexpr float S433_F0 = 433.05f, S433_STEP = 0.025f; constexpr int S433_N = 70;     // 433.05 .. 434.775
constexpr float S868_F0 = 863.0f,  S868_STEP = 0.05f;  constexpr int S868_N = 140;    // 863.0 .. 869.95
const float RXBW433 = 23.4f, RXBW868 = 46.9f;

template <class R> float stepRssi(R& r, float f) {
  xSemaphoreTake(s_radioMtx, portMAX_DELAY);
  r.standby(RADIOLIB_SX126X_STANDBY_XOSC);        // XOSC: the TCXO keeps running (no 5 ms restart per step)
  r.setFrequency(f, true); r.startReceive();
  xSemaphoreGive(s_radioMtx);
  vTaskDelay(2);                                  // >= 1 ms: in RX, the RSSI settled
  xSemaphoreTake(s_radioMtx, portMAX_DELAY);
  float v = r.getRSSI(false);
  xSemaphoreGive(s_radioMtx);
  if ((void*)&r == (void*)&lora && v < -20.0f) v -= lnaDb();   // (0 / -0.5 = SPI zeros: left as they are, the caller drops them)
  return v;
}
bool setup433() {
  xSemaphoreTake(s_radioMtx, portMAX_DELAY);
  int st = lora433.beginFSK(433.9f, 4.8f, 5.0f, RXBW433, P433_MIN, 16, radio::TCXO_V, false);
  if (st == RADIOLIB_ERR_NONE) {
    lora433.setOutputPower(P433_MIN);
    lora433.setDio2AsRfSwitch(true);            // DIO2 low in RX = RX path
    lora433.setRxBoostedGainMode(true);
    lora433.setFrequency(433.9f);               // image calibration for this band, once
    s_433Gen = s_resetGen; s_433Fsk = true;
  }
  xSemaphoreGive(s_radioMtx);
  if (st != RADIOLIB_ERR_NONE) Serial.printf("EW: 433 scanner setup failed %d\n", st);
  return st == RADIOLIB_ERR_NONE;
}
void sleep433() {
  if (!s_433Fsk) return;
  xSemaphoreTake(s_radioMtx, portMAX_DELAY); lora433.sleep(); xSemaphoreGive(s_radioMtx);
  s_433Fsk = false;
}
bool setup868() {
  xSemaphoreTake(s_radioMtx, portMAX_DELAY);
  s_paused = true;
  bool wasActive = s_active; s_active = false;    // mesh off the air while we have the module
  int st = lora.beginFSK(866.5f, 4.8f, 5.0f, RXBW868, 10, 16, radio::TCXO_V, false);
  if (st == RADIOLIB_ERR_NONE) { rfSwitch868(); lora.setRxBoostedGainMode(true); lora.setFrequency(866.5f); s_868Fsk = true; }
  else { s_rxFlag = false; s_resumeQuiet = wasActive; s_active = wasActive ? radioApply() : false; if (!s_active) { radioPowerOff(); s_resumeQuiet = false; } s_paused = false; }
  xSemaphoreGive(s_radioMtx);
  if (st != RADIOLIB_ERR_NONE) Serial.printf("EW: 868 sweep setup failed %d\n", st);
  return st == RADIOLIB_ERR_NONE;
}
void restore868() {
  if (!s_868Fsk && !s_868Scan) return;
  xSemaphoreTake(s_radioMtx, portMAX_DELAY);
  s_868Fsk = false; s_868Scan = false;
  s_rxFlag = false;                               // before LoRa RX starts: a packet right after must not be lost
  s_resumeQuiet = true;
  if (s_want) s_active = radioApply();
  else { radioApply(); radioPowerOff(); s_active = false; s_resumeQuiet = false; }
  s_paused = false;
  xSemaphoreGive(s_radioMtx);
  Serial.printf("868 back to the mesh (%s)\n", s_active ? "RX" : "off");
}
void spectrumTask(void*) {
  int8_t row[S868_N];
  for (;;) {
    s_ewRow868 = true;
    if (s_sweep868 && s_868ok && !scan::on(scan::B868) && !s_868Scan) {
      if (!s_868Fsk && !setup868()) { s_sweep868 = false; s_ewRow868 = false; continue; }
      int i = 0;
      for (; i < S868_N && s_sweep868 && !scan::on(scan::B868); i++) { float v = stepRssi(lora, S868_F0 + i * S868_STEP); row[i] = (int8_t)(v < -127 ? -127 : v > 0 ? 0 : v); }
      if (i == S868_N && s_sweep868 && s_sweepCb) s_sweepCb(868, row, S868_N, S868_F0, S868_STEP);
    } else if (s_868Fsk && !scan::on(scan::B868)) restore868();
    s_ewRow868 = false;
    s_ewRow433 = true;
    if (s_scan433 && s_433ok && !scan::on(scan::B433) && !s_433Scan) {
      if (!s_433Fsk || s_433Gen != s_resetGen) { if (!setup433()) { s_ewRow433 = false; vTaskDelay(pdMS_TO_TICKS(5000)); continue; } }
      uint32_t tx0 = s_txSeq;
      int i = 0;
      for (; i < S433_N && s_scan433 && !scan::on(scan::B433); i++) { float v = stepRssi(lora433, S433_F0 + i * S433_STEP); row[i] = (int8_t)(v < -127 ? -127 : v > 0 ? 0 : v); }
      s_ewRow433 = false;
      if (i < S433_N) continue;                   // stopped part way (the scanner wants the module): not a row
      if (s_433Gen != s_resetGen) continue;       // reset in the middle of the sweep: this row is not real
      if (s_txSeq != tx0) continue;               // our own 868 sent meanwhile (433 was in standby): not a real row
      if (s_scan433 && s_sweepCb) s_sweepCb(433, row, S433_N, S433_F0, S433_STEP);
      vTaskDelay(pdMS_TO_TICKS(20));
    } else {
      s_ewRow433 = false;
      if (s_433Fsk && !s_scan433) sleep433();
      vTaskDelay(pdMS_TO_TICKS(100));
    }
  }
}

// ---------------------------------------------------------------- the LoRa scanner (scan.h)
// Each module walks its band's list of other networks' channels: a channel activity check (CAD), a
// receive when it finds LoRa, longer listening where it was busy. 868: the module leaves the mesh for
// it (like the EW waterfall) and comes back when the scanner closes. 433: never used for the mesh; the
// EW 433 watch pauses meanwhile. Nothing is ever sent: the 868 mesh TX is off while it is lent
// (s_active false), the 433 module cannot send at all (Rx1268).
constexpr int8_t P868_SCAN = -9;                 // output power while lent (never used: nothing is sent)

// LoRa airtime of a packet of len bytes on a channel (ms), explicit header, CRC, CR 4/8 (the longest)
float scanAirMs(const scan::Target& t, int len) {
  float tsym = (float)(1 << t.sf) / t.bw;        // ms (bw in kHz)
  int de = tsym > 16.0f ? 1 : 0;
  float num = 8.0f * len - 4.0f * t.sf + 28 + 16;
  int nPay = 8 + (int)fmaxf(ceilf(num / (4.0f * (t.sf - 2 * de))) * 8, 0.0f);
  return (scan::preamble(t) + 4.25f) * tsym + nPay * tsym;
}

template <class R> bool scanSetup(R& r, int band) {
  const scan::Target& t = scan::target(band, 0);
  xSemaphoreTake(s_radioMtx, portMAX_DELAY);
  bool wasActive = false;
  if (band == scan::B868) { s_paused = true; wasActive = s_active; s_active = false; }   // mesh off the air
  int st = r.begin(t.freq, t.bw, t.sf, 8, t.sync, band == scan::B868 ? P868_SCAN : P433_MIN, 16, radio::TCXO_V, false);
  if (st == RADIOLIB_ERR_NONE) {
    if (band == scan::B868) rfSwitch868(); else { r.setOutputPower(P433_MIN); r.setDio2AsRfSwitch(true); }
    r.setRxBoostedGainMode(true);
    r.setFrequency(t.freq);                      // image calibration for this band, once
    if (band == scan::B868) { s_868Scan = true; s_868Fsk = false; } else { s_433Scan = true; s_433Fsk = false; s_433Gen = s_resetGen; }
  } else if (band == scan::B868) {
    s_rxFlag = false; s_resumeQuiet = wasActive; s_active = wasActive ? radioApply() : false;
    if (!s_active) { radioPowerOff(); s_resumeQuiet = false; }
    s_paused = false;
  }
  xSemaphoreGive(s_radioMtx);
  Serial.printf("LoRa scanner %s: %s (%d)\n", band == scan::B868 ? "868" : "433", st == RADIOLIB_ERR_NONE ? "on" : "setup failed", st);
  return st == RADIOLIB_ERR_NONE;
}
void scanStop(int band) {
  if (band == scan::B868) { if (s_868Scan) restore868(); return; }
  if (!s_433Scan) return;
  xSemaphoreTake(s_radioMtx, portMAX_DELAY); lora433.sleep(); s_433Scan = false; xSemaphoreGive(s_radioMtx);
  Serial.println("LoRa scanner 433: off");
}

// one step: a channel check, or listening (also after a check that found LoRa)
// Has the radio raised this IRQ? The DIO1 pin first (cheap); every 10th look the IRQ register itself over SPI,
// so a missed or unwired pin cannot leave a packet unread.
template <class R> uint32_t irqNow(R& r) {
  xSemaphoreTake(s_radioMtx, portMAX_DELAY);
  uint32_t fl = r.getIrqFlags();
  xSemaphoreGive(s_radioMtx);
  return fl;
}
template <class R> bool irqUp(R& r, int dio1, uint32_t bit, uint32_t& look) {
  if (digitalRead(dio1)) return true;
  return ++look % 10 == 0 && (irqNow(r) & bit);
}
template <class R> void scanStep(R& r, int band, int dio1) {
  uint32_t look = 0;
  uint32_t listen = 0;
  int ti = scan::next(band, millis(), listen);
  if (ti < 0) { vTaskDelay(pdMS_TO_TICKS(50)); return; }
  const scan::Target& t = scan::target(band, ti);
  float tsym = (float)(1 << t.sf) / t.bw;
  xSemaphoreTake(s_radioMtx, portMAX_DELAY);
  r.standby(RADIOLIB_SX126X_STANDBY_XOSC);
  r.setFrequency(t.freq, true); r.setBandwidth(t.bw); r.setSpreadingFactor(t.sf); r.setSyncWord(t.sync);
  r.setPreambleLength(scan::preamble(t)); r.invertIQ(false);
  xSemaphoreGive(s_radioMtx);

  bool isCatch = false;
  if (!listen) {
    ChannelScanConfig_t cfg;
    cfg.cad.symNum = scan::cadSymbols(t) == 4 ? RADIOLIB_SX126X_CAD_ON_4_SYMB : RADIOLIB_SX126X_CAD_ON_2_SYMB;
    cfg.cad.detPeak = RADIOLIB_SX126X_CAD_PARAM_DEFAULT; cfg.cad.detMin = RADIOLIB_SX126X_CAD_PARAM_DEFAULT;
    cfg.cad.exitMode = RADIOLIB_SX126X_CAD_GOTO_STDBY; cfg.cad.timeout = 0;
    cfg.cad.irqFlags = RADIOLIB_IRQ_CAD_DEFAULT_FLAGS; cfg.cad.irqMask = RADIOLIB_IRQ_CAD_DEFAULT_MASK;
    uint32_t tx0 = s_txSeq;
    xSemaphoreTake(s_radioMtx, portMAX_DELAY);
    int st = r.startChannelScan(cfg);
    xSemaphoreGive(s_radioMtx);
    if (st != RADIOLIB_ERR_NONE) { vTaskDelay(pdMS_TO_TICKS(5)); return; }
    uint32_t t0 = millis(), lim = (uint32_t)(tsym * 6) + 5;
    while (!irqUp(r, dio1, RADIOLIB_SX126X_IRQ_CAD_DONE, look) && millis() - t0 < lim) vTaskDelay(1);
    xSemaphoreTake(s_radioMtx, portMAX_DELAY);
    int res = r.getChannelScanResult();
    r.standby(RADIOLIB_SX126X_STANDBY_XOSC);
    xSemaphoreGive(s_radioMtx);
    if (s_txSeq != tx0) return;                  // our 868 sent meanwhile (433 was in standby): no answer
    if (!scan::onCad(band, ti, res == RADIOLIB_LORA_DETECTED, millis())) return;
    listen = scan::catchMs(t);                   // LoRa there: wait for its preamble
  }
  if (listen <= scan::catchMs(t)) isCatch = true;

  // receive until the end; a packet whose preamble was found by then is kept to its end
  static uint8_t buf[256];
  const uint32_t irqFlags = RADIOLIB_IRQ_RX_DEFAULT_FLAGS | (1UL << RADIOLIB_IRQ_PREAMBLE_DETECTED);
  const uint32_t irqMask = (1UL << RADIOLIB_IRQ_RX_DONE);
  int stage = 0;                                 // 1: a preamble came, waiting for its header; 2: for its end
  int got = 0;
  uint32_t tx0 = s_txSeq;
  xSemaphoreTake(s_radioMtx, portMAX_DELAY);
  r.startReceive(RADIOLIB_SX126X_RX_TIMEOUT_INF, irqFlags, irqMask, 0);
  xSemaphoreGive(s_radioMtx);
  uint32_t end = millis() + listen;
  for (;;) {
    if (!scan::on(band)) break;
    if (s_txSeq != tx0) {                        // the 433 module was put to standby for our 868 send: listen again
      tx0 = s_txSeq;
      xSemaphoreTake(s_radioMtx, portMAX_DELAY);
      r.startReceive(RADIOLIB_SX126X_RX_TIMEOUT_INF, irqFlags, irqMask, 0);
      xSemaphoreGive(s_radioMtx);
    }
    if (irqUp(r, dio1, RADIOLIB_SX126X_IRQ_RX_DONE, look)) {
      xSemaphoreTake(s_radioMtx, portMAX_DELAY);
      uint32_t fl = r.getIrqFlags();
      int len = 0, st = RADIOLIB_ERR_UNKNOWN; float rssi = 0, snr = 0;
      if (fl & RADIOLIB_SX126X_IRQ_RX_DONE) {
        len = (int)r.getPacketLength();
        if (len > 0 && len <= 255) st = r.readData(buf, len);
        rssi = r.getRSSI() - ((void*)&r == (void*)&lora ? lnaDb() : 0.0f); snr = r.getSNR();
        r.startReceive(RADIOLIB_SX126X_RX_TIMEOUT_INF, irqFlags, irqMask, 0);
      }
      xSemaphoreGive(s_radioMtx);
      if (len > 0 && len <= 255) {
        got++;
        scan::onPacket(band, ti, buf, len, st == RADIOLIB_ERR_NONE, (int16_t)lroundf(rssi), snr, millis());
      }
      if (stage) break;                          // the packet that ran past the end is in
    }
    if ((int32_t)(millis() - end) >= 0) {
      if (stage == 2) break;
      xSemaphoreTake(s_radioMtx, portMAX_DELAY);
      uint32_t fl = r.getIrqFlags();
      if (!(fl & RADIOLIB_SX126X_IRQ_HEADER_VALID) && (fl & RADIOLIB_SX126X_IRQ_PREAMBLE_DETECTED))
        r.clearIrqFlags(RADIOLIB_SX126X_IRQ_PREAMBLE_DETECTED);
      xSemaphoreGive(s_radioMtx);
      if (fl & RADIOLIB_SX126X_IRQ_HEADER_VALID) {            // its header is in: the time to finish
        end = millis() + (uint32_t)scanAirMs(t, 255); stage = 2;
      } else if (stage == 0 && (fl & RADIOLIB_SX126X_IRQ_PREAMBLE_DETECTED)) {   // a preamble: wait for its header
        end = millis() + (uint32_t)((scan::preamble(t) + 4.25f + 10) * tsym) + 2; stage = 1;
      } else break;
    }
    vTaskDelay(1);
  }
  xSemaphoreTake(s_radioMtx, portMAX_DELAY);
  r.standby(RADIOLIB_SX126X_STANDBY_XOSC);
  xSemaphoreGive(s_radioMtx);
  if (isCatch && !got) scan::onMiss(band, ti, millis());
}

void scanTask(void* arg) {
  const int band = (int)(intptr_t)arg;
  for (;;) {
    bool want = scan::on(band) && (band == scan::B868 ? s_868ok : s_433ok);
    bool have = band == scan::B868 ? s_868Scan : s_433Scan;
    if (!want) {
      if (have) scanStop(band);
      vTaskDelay(pdMS_TO_TICKS(100));
      continue;
    }
    if (!have) {
      volatile bool& row = band == scan::B868 ? s_ewRow868 : s_ewRow433;
      while (row) vTaskDelay(1);                                 // an EW row on this module stops at its next step
      if (band == scan::B868 && s_868Fsk) restore868();          // from the EW waterfall to the scanner
      if (band == scan::B433 && s_433Fsk) sleep433();
      bool ok = band == scan::B868 ? scanSetup(lora, band) : scanSetup(lora433, band);
      if (!ok) { vTaskDelay(pdMS_TO_TICKS(3000)); continue; }
    }
    if (band == scan::B868) scanStep(lora, band, pin::LORA_DIO1);
    else scanStep(lora433, band, pin::L2_DIO1);
  }
}

}  // anonymous namespace

// ============================================================
namespace mesh {

SPIClass& spiBus() { spiUp(); return loraSPI; }

bool begin() {
  s_msgMtx   = xSemaphoreCreateMutex();
  s_radioMtx = xSemaphoreCreateMutex();
  s_txcMtx   = xSemaphoreCreateMutex();
  if (pin::LORA_PWR >= 0) { pinMode(pin::LORA_PWR, OUTPUT); digitalWrite(pin::LORA_PWR, LOW); }

  loadSettings();
  if (radio_cfg::USE_433) park433();             // each module has its own NRST on SICH-S3
  else Serial.println("LoRa 433: off in config.h (no antenna yet) - not touched");
  s_myId = mid::ready() ? mid::myId() : 0;          // our node id: the v2 sid (identityReady() sets it later on a locked boot)
  if (!s_jobQ) s_jobQ = xQueueCreate(4, sizeof(Job*));
  xTaskCreatePinnedToCore(rxTask, "loraRx", 6144, nullptr, 2, nullptr, 0);
#ifndef SICH_HELTEC_V4                            // Heltec V4: no EW monitor, no LoRa scanner (their stacks stay free for Bluetooth)
  xTaskCreatePinnedToCore(spectrumTask, "ewScan", 4096, nullptr, 1, nullptr, 0);
  xTaskCreatePinnedToCore(scanTask, "scan868", 4096, (void*)(intptr_t)scan::B868, 2, nullptr, 0);
#endif
  if (s_433ok) xTaskCreatePinnedToCore(scanTask, "scan433", 4096, (void*)(intptr_t)scan::B433, 2, nullptr, 0);

  if (s_want) {
    xSemaphoreTake(s_radioMtx, portMAX_DELAY);
    s_active = radioPowerOn();
    xSemaphoreGive(s_radioMtx);
    Serial.println(s_active ? "LoRa RX up (saved ON)" : "LoRa enable failed");
  } else {
    // mesh is off: still bring the 868 module up once and put it to sleep,
    // otherwise it idles in standby with RXEN high (RF switch in RX)
    xSemaphoreTake(s_radioMtx, portMAX_DELAY);
    if (radioPowerOn()) radioPowerOff();
    xSemaphoreGive(s_radioMtx);
    Serial.println("LoRa OFF (default), modules asleep");
  }
  return s_active;
}

bool setEnabled(bool on) {
  s_want = on;
  if (s_paused) { saveSettings(); return on; }      // the EW sweep has the module: restore868() applies it
  xSemaphoreTake(s_radioMtx, portMAX_DELAY);
  if (on) { if (!s_active) s_active = radioPowerOn(); }
  else    { if (s_active) radioPowerOff(); s_active = false; }
  xSemaphoreGive(s_radioMtx);
  saveSettings();
  return s_active;
}

bool isEnabled() { return s_want; }
bool has868()    { return s_868ok; }
bool has433()    { return s_433ok; }
bool radioOk()   { return s_active; }
const char* failReason() { return s_why; }

// ---- EW ----
void setSweepHandler(SweepFn f) { s_sweepCb = f; }
void scan433(bool on)  { s_scan433 = on; }
bool scanning433()     { return s_scan433 && s_433ok; }
void sweep868(bool on) { s_sweep868 = on; }
bool sweeping868()     { return s_sweep868 || s_868Fsk; }
bool paused()          { return s_paused; }
bool scanning868()     { return s_868Scan; }
bool ownNoise(float& dbm, uint32_t& seq) { if (!s_active || s_paused) return false; dbm = s_ownNoise; seq = s_ownNoiseSeq; return seq != 0; }

const char* statusText() {
  if (s_paused) return s_868Scan ? "SCAN" : "EW";
  if (!s_want)  return "ВИМК";
  return s_active ? "RX" : "FAIL";
}

float freqMHz() { return s_freq; }
int   sf()      { return s_sf; }
float bwKHz()   { return s_bw; }

void setFreqMHz(float f) {
  if (!freqAllowed(f, s_bw)) return;                    // outside the region: refused
  xSemaphoreTake(s_radioMtx, portMAX_DELAY);
  s_freq = f;
  if (s_active) s_active = radioApply();
  xSemaphoreGive(s_radioMtx);
  saveSettings();
}
void setSf(int s) {
  xSemaphoreTake(s_radioMtx, portMAX_DELAY);
  s_sf = (uint8_t)s;
  if (s_active) s_active = radioApply();
  xSemaphoreGive(s_radioMtx);
  saveSettings();
}
void setBwKHz(float b) {
  if (!freqAllowed(s_freq, b)) return;                  // the wider channel would leave the band: refused
  xSemaphoreTake(s_radioMtx, portMAX_DELAY);
  s_bw = b;
  if (s_active) s_active = radioApply();
  xSemaphoreGive(s_radioMtx);
  saveSettings();
}

const char* profileName() { return "SICH"; }

int  txPower()          { return txpEff(); }
void setTxPower(int dbm) {
  if (dbm < -9) dbm = -9;
  if (dbm > CHIP_MAX) dbm = CHIP_MAX;
  int c = chipCap(s_freq, s_bw); if (c != -128 && dbm > c) dbm = c;
  xSemaphoreTake(s_radioMtx, portMAX_DELAY);
  s_txp = (int8_t)dbm;
  if (s_active) s_active = radioApply();
  xSemaphoreGive(s_radioMtx);
  saveSettings();
}

int  txPowerOut()       { return outOf(txpEff()); }

// ---- the board's PA: chip power -> power at the antenna connector ----
#ifndef SICH_HELTEC_V4
int  paGain(int)         { return PA_GAIN_DB; }
const char* femName()    { return "E22 PA"; }
#else
// measured TX gain of each FEM by chip power 0..21 dBm (Meshtastic LoRaFEMInterface::powerConversion);
// below 0 dBm the gain at 0
int  paGain(int chip) {
  static const uint8_t GC[22]  = {11, 11, 11, 11, 11, 11, 11, 11, 11, 11, 11, 11, 11, 11, 11, 11, 10, 10, 9, 9, 8, 7};
  static const uint8_t KCT[22] = {13, 13, 13, 13, 13, 13, 13, 13, 13, 13, 13, 13, 13, 13, 12, 12, 11, 11, 10, 9, 8, 7};
  int i = chip < 0 ? 0 : chip > 21 ? 21 : chip;
  return s_fem == FEM_KCT8103L ? KCT[i] : GC[i];      // (before the FEM is known: the GC1109's, the lower one)
}
const char* femName()    { return s_fem == FEM_KCT8103L ? "KCT8103L" : s_fem == FEM_GC1109 ? "GC1109" : "FEM"; }
#endif
int  outOf(int chip)     { return chip + paGain(chip); }
int  chipOf(int out) {
  int best = CHIP_MIN;                                // the most chip power whose output stays at or below 'out'
  for (int c = CHIP_MIN; c <= CHIP_MAX; c++) if (outOf(c) <= out) best = c;
  return best;
}

// ---- regions ----
int  region()            { return s_region; }
int  regionCount()       { return REGION_N; }
const char* regionName(int r) { return (r >= 0 && r < REGION_N) ? REGIONS[r].name : ""; }
int  antGain10()         { return s_antG10; }
bool freqAllowed(float f, float bw) { return chipCap(f, bw) != -128; }
int  txChipMax(float f, float bw) { return chipCap(f, bw); }
int  txOutMax()          { int c = chipCap(s_freq, s_bw); return c == -128 ? -128 : outOf(c); }
void limitsChanged() {
  xSemaphoreTake(s_radioMtx, portMAX_DELAY);
  if (!freqAllowed(s_freq, s_bw)) { s_freq = net().freq; s_bw = net().bw; s_sf = net().sf; s_cr = net().cr; }
  if (s_active) s_active = radioApply();             // the power cap / channel as they are now
  xSemaphoreGive(s_radioMtx);
  saveSettings();
}
bool setRegion(int r) {
  if (r < 0 || r >= REGION_N) return false;
  xSemaphoreTake(s_radioMtx, portMAX_DELAY);
  s_region = (uint8_t)r;
  if (r != REG_FREE) { s_freq = net().freq; s_bw = net().bw; s_sf = net().sf; s_cr = net().cr; s_sync = NET_SYNC; }   // the region's SICH channel
  s_txp = 22;                                         // as strong as the region allows there (txpEff caps it)
  xSemaphoreGive(s_radioMtx);
  limitsChanged();
  return true;
}
void setAntGain10(int g) {
  if (g < 0) g = 0; if (g > 150) g = 150;           // 0..15 dBi
  s_antG10 = (int16_t)g;
  limitsChanged();
}
int  cr()               { return s_cr; }
uint8_t syncWord()      { return s_sync; }
Params params() {
  Params p; p.freq = s_freq; p.bw = s_bw; p.sf = s_sf; p.cr = s_cr; p.sync = s_sync; p.txp = txpEff(); p.relay = s_relay;
  return p;
}
Params defaults() {
  Params p; p.freq = net().freq; p.bw = net().bw; p.sf = net().sf; p.cr = net().cr; p.sync = NET_SYNC; p.txp = txpEff(); p.relay = s_relay;
  return p;
}
bool setParams(const Params& p) {
  if (!freqAllowed(p.freq, p.bw)) return false;        // outside the region: refused (the caller checks first)
  xSemaphoreTake(s_radioMtx, portMAX_DELAY);
  s_freq = p.freq; s_bw = p.bw; s_sf = p.sf; s_cr = p.cr; s_sync = p.sync;
  s_txp = p.txp < -9 ? -9 : p.txp > 22 ? 22 : p.txp;
  { int c = chipCap(s_freq, s_bw); if (s_txp > c) s_txp = (int8_t)c; }
  s_relay = p.relay;
  bool ok = true;
  if (!s_paused && s_want) {                          // during the EW sweep restore868() applies them
    s_active = s_active ? radioApply() : radioPowerOn();   // also brings back a radio that had failed
    if (!s_active) radioPowerOff();
    ok = s_active;
  }
  xSemaphoreGive(s_radioMtx);
  saveSettings();
  return ok;
}

bool relayOn()            { return s_relay; }
void setRelay(bool on)    { s_relay = on; saveSettings(); }

}  // namespace mesh
namespace {
// a finished v2 frame on the air (internal: every frame comes from encodeV2)
bool sendFrame(const uint8_t* data, int len) {
  if (!s_active || len <= 0 || len > 255) return false;
  xSemaphoreTake(s_radioMtx, portMAX_DELAY);
  drainRx();
  int st = s_active ? tx868(data, len) : RADIOLIB_ERR_UNKNOWN;
  if (s_active) { noteAir(airtimeOf(len)); lora.startReceive(); s_rxFlag = false; }
  xSemaphoreGive(s_radioMtx);
  return st == RADIOLIB_ERR_NONE;
}
}  // namespace
namespace mesh {

uint32_t airtimeMs(int len) { return airtimeOf(len); }

uint32_t airUsedMs() {
  return airUsedNow();
}
// EU 868 (ERC 70-03 / ETSI EN 300 220): 869.40-869.65 MHz 10 %, the rest of 863-870 1 %
uint32_t airLimitMs() {
  if (s_region == REG_FREE) return 3600000UL;                  // FREE: no duty-cycle limit
  // ERC 70-03 annex 1 h1.3-h1.8 (UK IR2030): the whole channel has to sit inside one sub-band
  float lo = s_freq - s_bw / 2000.0f, hi = s_freq + s_bw / 2000.0f;
  struct B { float a, b; int pm; };                            // per mille of the hour
  static const B BANDS[] = {{863.0f, 865.0f, 1}, {865.0f, 868.6f, 10}, {868.7f, 869.2f, 1}, {869.4f, 869.65f, 100}, {869.7f, 870.0f, 10}};
  int pct10 = 1;                                               // inside 863-870 but across sub-bands: the strictest
  for (const B& b : BANDS) if (lo >= b.a - 0.0005f && hi <= b.b + 0.0005f) pct10 = b.pm;
  if (hi < 863.0f || lo > 870.0f) pct10 = 1000;                // outside SRD868: no SRD limit here
  return 3600000UL / 1000UL * pct10;
}

// a SICH application packet (voice clips etc.): type APP, hop limit 3 (the voice task: sent by rxTask)
struct SichJob { uint32_t to; const uint8_t* pl; int n; };
bool sendSichNow(void* a) {
  SichJob& j = *(SichJob*)a;
  uint8_t b[256];
  int n = encodeV2(j.to, T_APP, j.pl, j.n, b, nullptr);
  return n > 0 && sendFrame(b, n);
}
bool sendSich(uint32_t to, const uint8_t* payload, int plen) {
  if (plen <= 0 || plen > MAX_SICH_PAYLOAD) return false;
  SichJob j{to, payload, plen};
  return viaRx(sendSichNow, &j);
}

void setRawHandler(RawHandler h)   { s_voiceCb = h; }
void setTextHandler(TextHandler h) { s_textCb = h; }
void setAckHandler(AckHandler h)   { s_ackCb = h; }

uint32_t newPacketId() { uint32_t id; do { id = esp_random(); } while (!id); return id; }

int textPacketLen(int tlen) { return v2::MIN_FRAME + v2::SIG + v2::SID + tlen; }   // (a direct one: + the receiver's sid)
// a retry (same id) sends the very same frame again (same counter: spec 8); a new id gets a new frame
struct TextJob { uint32_t to; const char* t; int n; uint32_t id; };
bool sendTextNow(void* a);
bool sendText(uint32_t to, const char* text, int tlen, bool wantAck, uint32_t id) {
  (void)wantAck;                                      // v2: a direct text is always ACKed by its receiver
  if (tlen <= 0 || tlen > MAX_TEXT) return false;
  TextJob j{to, text, tlen, id};
  return viaRx(sendTextNow, &j);                      // (the chat task: sent by rxTask)
}
bool sendTextNow(void* a) {
  const TextJob& j = *(const TextJob*)a;
  const uint32_t to = j.to, id = j.id; const char* text = j.t; const int tlen = j.n;
  uint8_t b[256]; int n = 0;
  // a retry is the very same frame (the receiver keeps one copy), unless it was a DM sealed to a prekey its receiver
  // has dropped since (a NODE of it two epochs on): nobody can open that one, it is sealed again
  uint32_t preNow = 0; bool preKnown = false;
  if (to != BROADCAST) { mid::Lock l; if (mid::Peer* q = mid::peerById(to)) if (q->preOk) { preNow = q->preEpoch; preKnown = true; } }
  xSemaphoreTake(s_txcMtx, portMAX_DELAY);
  for (int i = 0; i < TXC; i++)
    if (s_txc[i].n > 0 && s_txc[i].id == id && millis() - s_txc[i].t < 30UL * 60 * 1000) {
      if (to != BROADCAST && s_txc[i].to == to && preKnown && preNow > s_txc[i].pre + 1) { s_txc[i].n = 0; RXLOG("DM %08lx: its receiver's prekey changed: sealed again\n", (unsigned long)id); break; }
      n = s_txc[i].n; memcpy(b, s_txc[i].f, n); break;
    }
  xSemaphoreGive(s_txcMtx);
  if (!n) {
    uint32_t ctr = 0, pre = 0; uint8_t tag[v2::TAG];
    n = encodeV2(to, T_TEXT, (const uint8_t*)text, tlen, b, &ctr, tag, mesh::HOPS, &pre);
    if (n <= 0) return false;
    xSemaphoreTake(s_txcMtx, portMAX_DELAY);
    TxEnt& e = s_txc[s_txcPos]; s_txcPos = (s_txcPos + 1) % TXC;
    e.id = id; e.ctr = ctr; e.t = millis(); e.n = (int16_t)n; memcpy(e.f, b, n); memcpy(e.tag, tag, v2::TAG); e.to = to; e.pre = pre;
    xSemaphoreGive(s_txcMtx);
  }
  return sendFrame(b, n);
}

uint32_t nodeId() { return s_myId; }
// another network (made / joined): nothing of the old one waits to go out or be handled
void networkChanged() {
  if (s_radioMtx) xSemaphoreTake(s_radioMtx, portMAX_DELAY);
  for (RelayEnt& x : s_rq) x.used = false;
  for (Pend& x : s_pend) x.used = false;
  s_pendReady = false;
  for (CtraOwed& x : s_ctra) x.used = false;
  if (s_radioMtx) xSemaphoreGive(s_radioMtx);
  if (s_txcMtx) xSemaphoreTake(s_txcMtx, portMAX_DELAY);
  for (TxEnt& x : s_txc) { memset(x.f, 0, sizeof(x.f)); x.n = 0; }
  if (s_txcMtx) xSemaphoreGive(s_txcMtx);
}
// roles (spec 10.2): what a node is in our network (mid::Role), and certifying one (founder / admin)
uint8_t nodeRole(uint32_t id) { mid::Lock l; mid::Peer* p = mid::peerById(id); return p ? p->role : 0; }
bool nodeDmKey(uint32_t id) { mid::Lock l; mid::Peer* p = mid::peerById(id); return p && p->preOk; }
bool certifyEd(const uint8_t ed[32], uint8_t role) {
  uint8_t b[mid::CERT_MAX];
  const int n = mid::issue(ed, role, b);
  if (n <= 0) return false;
  if (txData(BROADCAST, T_CERT, b, n, 0)) return true;               // the subject and everyone else learn it
  for (CertOut& c : s_certOut) if (!c.n || !memcmp(c.b, b, 32)) { memcpy(c.b, b, n); c.n = n; c.t = millis() ? millis() : 1; return true; }   // over the budget: later
  memcpy(s_certOut[0].b, b, n); s_certOut[0].n = n; s_certOut[0].t = millis() ? millis() : 1;
  return true;
}
bool excludeEds(const uint8_t (*eds)[32], int n) {
  if (n < 1 || n > v2::REKEY_MAX_OUT) return false;
  uint8_t sids[v2::REKEY_MAX_OUT][v2::SID];
  for (int i = 0; i < n; i++) v2::sidOf(eds[i], sids[i]);
  if (!mid::rekeyNow(sids, n)) return false;
  const uint32_t e = mid::rekeyEpoch();
  // the founder's round (in the old secret): the REKEY once, then a WRAP for every certified member it knows
  if (s_radioMtx) xSemaphoreTake(s_radioMtx, portMAX_DELAY);
  for (Help& h : s_help) h.used = false;
  {
    uint8_t z[v2::SID] = {0};
    s_help[0].used = true; s_help[0].rk = true; memcpy(s_help[0].sid, z, v2::SID); s_help[0].e = e;
    mid::Lock l; int k = 1;
    for (int i = 0; i < mid::peerCount() && k < HELPN; i++) {
      mid::Peer* p = mid::peerAt(i);
      if (p && p->role >= mid::ROLE_MEMBER) { s_help[k].used = true; s_help[k].rk = false; memcpy(s_help[k].sid, p->sid, v2::SID); s_help[k].e = e; k++; }
    }
  }
  if (s_radioMtx) xSemaphoreGive(s_radioMtx);
  s_movedDue = true;
  return true;
}
bool certify(uint32_t id, uint8_t role) {
  uint8_t ed[32];
  { mid::Lock l; mid::Peer* p = mid::peerById(id); if (!p) return false; memcpy(ed, p->ed, 32); }
  return certifyEd(ed, role);
}
void identityReady() { if (mid::ready()) { s_myId = mid::myId(); s_bootDue = millis() + 2000; s_bootSent = false; } }
uint32_t attacks() { return s_rxAttacks; }
uint32_t alarms() { return mid::alarms() + s_ownCopy; }

int nodeCount() {
  xSemaphoreTake(s_msgMtx, portMAX_DELAY);
  uint32_t now = millis(); int c = 0;
  for (int i = 0; i < s_nodeN; i++) if (now - s_nodes[i].last <= NODE_TTL) c++;
  xSemaphoreGive(s_msgMtx);
  return c;
}

int nodeAll() { return s_nodeN; }

namespace {
void fill(const NodeSeen& s, NodeInfo& out) {
  uint32_t now = millis();
  out.id = s.id; out.ageMs = now - s.last; out.rssi = s.rssi; out.snr = s.snr; out.hops = s.hops;
  memcpy(out.name, s.name, sizeof(out.name)); memcpy(out.shortName, s.shortName, sizeof(out.shortName));
  out.hasPos = s.hasPos; out.lat = s.latI * 1e-7; out.lon = s.lonI * 1e-7; out.alt = s.alt; out.posAgeMs = now - s.posT;
  out.battery = s.batt; out.mv = s.mv; out.teleAgeMs = now - s.teleT;
}
}
bool nodeGet(int idx, NodeInfo& out) {
  bool ok = false;
  xSemaphoreTake(s_msgMtx, portMAX_DELAY);
  if (idx >= 0 && idx < s_nodeN) { fill(s_nodes[idx], out); ok = true; }
  xSemaphoreGive(s_msgMtx);
  return ok;
}
bool nodeFind(uint32_t id, NodeInfo& out) {
  bool ok = false;
  xSemaphoreTake(s_msgMtx, portMAX_DELAY);
  NodeSeen* s = nodeById(id);
  if (s) { fill(*s, out); ok = true; }
  xSemaphoreGive(s_msgMtx);
  return ok;
}
int rssiHistory(uint32_t id, int8_t* rssi, uint32_t* ageMs, int maxN) {
  int n = 0;
  xSemaphoreTake(s_msgMtx, portMAX_DELAY);
  NodeSeen* s = nodeById(id);
  if (s) {
    uint32_t now = millis();
    for (int k = 0; k < s->histN && n < maxN; k++) {           // oldest first
      int i = (s->histPos - s->histN + k + HIST) % HIST;
      rssi[n] = s->hist[i]; ageMs[n] = now - s->histT[i]; n++;
    }
  }
  xSemaphoreGive(s_msgMtx);
  return n;
}
void nodeName(uint32_t id, char* out, int n) {
  if (id == 0xFFFFFFFFUL || id == OPEN_CH) {         // the channels (cut on a character boundary): our network's name;
    const char* nn = id == OPEN_CH                    // the open network always marked (spec 17): "ВІДКРИТА · незахищено"
      ? "\xD0\x92\xD0\x86\xD0\x94\xD0\x9A\xD0\xA0\xD0\x98\xD0\xA2\xD0\x90 \xC2\xB7 \xD0\xBD\xD0\xB5\xD0\xB7\xD0\xB0\xD1\x85\xD0\xB8\xD1\x89\xD0\xB5\xD0\xBD\xD0\xBE"
      : mid::netName();
    if (!nn || !nn[0]) nn = "SICH";
    int l = strlen(nn); if (l > n - 1) { l = n - 1; while (l > 0 && ((uint8_t)nn[l] & 0xC0) == 0x80) l--; }
    memcpy(out, nn, l); out[l] = 0; return;
  }
  if (id == s_myId) { char ln[25], sn[5]; ownName(ln, sn); snprintf(out, n, "%s", ln); return; }
  out[0] = 0;
  xSemaphoreTake(s_msgMtx, portMAX_DELAY);
  NodeSeen* s = nodeById(id);
  if (s && s->name[0]) {
    int l = strlen(s->name); if (l > n - 1) { l = n - 1; while (l > 0 && ((uint8_t)s->name[l] & 0xC0) == 0x80) l--; }
    memcpy(out, s->name, l); out[l] = 0;
  }
  xSemaphoreGive(s_msgMtx);
  if (!out[0]) snprintf(out, n, "!%04x", (unsigned)(id & 0xFFFF));
}
const char* ownerName() { static char ln[25]; char sn[5]; ownName(ln, sn); return ln; }
void setOwnerName(const char* name) {
  int l = strlen(name); while (l > 0 && name[l - 1] == ' ') l--;
  while (*name == ' ') { name++; l--; }
  if (l < 0) l = 0; if (l > 24) { l = 24; while (l > 0 && ((uint8_t)name[l] & 0xC0) == 0x80) l--; }
  memcpy(s_name, name, l); s_name[l] = 0;
  saveSettings();
  s_nodeForce = true; s_annNow = true;                    // tell the others at once
}
bool sharePos()             { return s_sharePos; }
void setSharePos(bool on)   { s_sharePos = on; saveSettings(); if (on) s_annNow = true; }
void setBatteryFn(int (*fn)()) { s_battFn = fn; }
void announceNow()          { s_annNow = true; }
uint32_t ping(uint32_t to, uint32_t timeoutMs) {
  if (!s_active || to == 0 || to == 0xFFFFFFFFUL || s_pingState == 1 || (s_pingState == 2 && millis() - s_pingT0 < s_pingTimeout)) return 0;
  s_pingTimeout = timeoutMs < 2000 ? 2000 : timeoutMs;
  s_pingHasUp = false; s_pingTo = to;
  uint32_t q = s_pingSeq + 1; if (!q) q = 1; s_pingSeq = q;
  s_pingState = 1;
  return q;
}
uint32_t pingSeq() { return s_pingSeq; }
uint32_t pingTimeoutMs() { return s_pingTimeout; }
bool pingBusy() { return s_pingState == 1 || (s_pingState == 2 && millis() - s_pingT0 < s_pingTimeout); }
int pingState(uint32_t& to, uint32_t& rttMs, uint32_t* route, int& n) {
  int st = s_pingState;                                  // first: the answer writes route + count before the state
  to = s_pingTo; rttMs = st == 3 ? s_pingRtt : millis() - s_pingT0; n = s_pingN;
  for (int i = 0; i < n && i < 8; i++) route[i] = s_pingRoute[i];
  if (st == 2 && millis() - s_pingT0 > s_pingTimeout) return 4;   // no answer in time
  return st;
}
void pingSignal(float& rssi, float& snr, float& upSnr, bool& hasUp) { rssi = s_pingRssi; snr = s_pingSnr; upSnr = s_pingUp; hasUp = s_pingHasUp; }

uint32_t sniffTotal()     { return s_sniffTotal; }
uint32_t sniffCrcErrors() { return s_sniffCrc; }
int sniffCount() { return s_sniffN; }
bool sniffGet(int i, SniffPkt& o) {
  bool ok = false;
  xSemaphoreTake(s_msgMtx, portMAX_DELAY);
  if (i >= 0 && i < s_sniffN) { o = s_sniff[(s_sniffPos - 1 - i + 2 * SNIFF_N) % SNIFF_N]; ok = true; }
  xSemaphoreGive(s_msgMtx);
  return ok;
}

int count() {
  xSemaphoreTake(s_msgMtx, portMAX_DELAY);
  int c = s_count;
  xSemaphoreGive(s_msgMtx);
  return c;
}
bool get(int idx, Message& out) {
  bool ok = false;
  xSemaphoreTake(s_msgMtx, portMAX_DELAY);
  if (idx >= 0 && idx < s_count) { out = s_ring[(s_start + idx) % RING]; ok = true; }
  xSemaphoreGive(s_msgMtx);
  return ok;
}
int  unread()      { return s_unread; }
void markAllRead() { s_unread = 0; }
bool consumeNew()  { if (!s_new) return false; s_new = false; return true; }

}  // namespace mesh
