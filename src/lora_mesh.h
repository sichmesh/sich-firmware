// ============================================================
//  lora_mesh.h  -  SICH LoRa mesh (RadioLib SX1262): the SICH packet format, relaying
//  Runtime on/off, editable params, NVS persistence,
//  background reception on core 0, thread-safe message store.
// ============================================================
#pragma once
#include <Arduino.h>
class SPIClass;

namespace mesh {

struct Message {
  char     text[160];
  uint32_t from;
  int16_t  rssi;
  int16_t  snr;
};

// bring up the subsystem: load saved settings, start RX task,
// and power the radio ONLY if it was enabled before (default: off).
bool begin();
::SPIClass& spiBus();      // SICH-S3: the radios' SPI (a microSD module shares it)

// power / state
bool isEnabled();               // user intent (persisted)
bool radioOk();                 // radio actually running now
const char* failReason();       // why the 868 did not come up ("" = it did / not tried), shown on SETTINGS > RADIO
bool has868();                  // 868 module found at boot (E22-900M30S)
bool has433();                  // 433 module found at boot (E22-400M30S)
bool setEnabled(bool on);       // turn on/off + persist; returns radioOk()
const char* statusText();       // "ВИМК" / "RX" / "FAIL"

// editable parameters (applied live if radio is on, always persisted)
float freqMHz();  void setFreqMHz(float f);
int   sf();       void setSf(int s);
float bwKHz();    void setBwKHz(float b);

const char* profileName();       // the network shown on screen: "SICH"

int   txPower();                 // SX1262 output power (dBm) as applied: never above the legal cap
void  setTxPower(int dbm);       // CHIP_MIN..CHIP_MAX, cut to the cap, applied live + persisted
#ifndef SICH_HELTEC_V4
// E22-xxxM30S: the SX126x drives an external PA (~+8 dB): 22 dBm on the chip = ~30 dBm (1 W) at the antenna
constexpr int PA_GAIN_DB = 8;
constexpr int CHIP_MIN = -9, CHIP_MAX = 22;
#else
// Heltec V4: a GC1109 or KCT8103L front end, +7..+13 dB depending on the drive; 21 dBm in = 28 dBm out, its most
constexpr int CHIP_MIN = -9, CHIP_MAX = 21;
#endif
int   paGain(int chip);          // the board's PA gain at this chip power (dB)
int   outOf(int chip);           // dBm at the antenna connector for a chip power
int   chipOf(int out);           // the highest chip power whose output is at most 'out' (CHIP_MIN if none)
const char* femName();           // the PA / front end ("E22 PA", "GC1109", "KCT8103L")
int   txPowerOut();              // dBm at the antenna connector (chip + PA)

// ---- regions: where it may transmit and how strongly (ETSI EN 300 220 / ERC 70-03 / Ofcom IR 2030 / NKEK UA) ----
// REG_868M: 868.0-868.6 MHz only, 25 mW ERP, 1 % - legal in Ukraine, the EU and the UK (the default)
// REG_EU:   EU: also 865-868 MHz (25 mW ERP, 1 %) and 869.40-869.65 MHz (500 mW ERP, 10 %)
// REG_UK:   UK: 868.0-868.6 MHz and 869.40-869.65 MHz (Ofcom IR 2030 has no general 865-868 MHz row)
// REG_FREE: the user's own choice, on the user's own responsibility: 850-930 MHz, the module's full power,
//           no duty-cycle limit (chosen only with an explicit confirmation; the hardware rules stay)
// The power cap is ERP: conducted = ERP + 2.15 - antenna gain (dBi). The E22 PA gain (PA_GAIN_DB) is Ebyte's
// 22 -> 30 dBm figure, not a measured one; the Heltec V4 FEM gains are Heltec's measured curves (paGain).
enum Region : uint8_t { REG_868M = 0, REG_EU = 1, REG_UK = 2, REG_FREE = 3 };
int   region();
int   regionCount();
const char* regionName(int r);
bool  setRegion(int r);          // persisted; settings outside the new region go back to the SICH network's
int   antGain10();               // antenna gain, 0.1 dBi (21 = a 2.15 dBi dipole)
void  setAntGain10(int g);
bool  freqAllowed(float f, float bw);   // the whole channel inside one band of the region (FREE: 850-930 MHz)
int   txChipMax(float f, float bw);     // the highest chip power allowed there (dBm); -128 = may not transmit there
int   txOutMax();                // the highest antenna-connector power allowed on the current channel
void  limitsChanged();           // the service key changed: re-check the region / power / duty limits
int   cr();                      // coding rate denominator 5..8 (4/5 .. 4/8)
uint8_t syncWord();

// all link parameters at once (one re-tune instead of five)
struct Params { float freq, bw; uint8_t sf, cr, sync; int8_t txp; bool relay; };   // txp = chip dBm
Params params();
Params defaults();               // the SICH network's own settings (power / relay = current)
bool  setParams(const Params& p);   // persisted; false = the radio did not come up with them (it stays off)

// rebroadcast / repeater: pass on others' packets (and the sender hears it went further = implicit ACK)
bool  relayOn();                 // user toggle
void  setRelay(bool on);         // enable/disable + persist

// ---- the SICH packet, version 1 (all numbers little-endian) ----
//   0  magic 'S' (0x53)
//   1  version << 4 | flags      flags: F_ACK = the receiver answers with an ACK, F_ENC = encrypted (not used yet)
//   2  hopStart << 4 | hopLimit  hops it started with / hops still allowed (0..7)
//   3  to    u32                 BROADCAST = everyone
//   7  from  u32                 the node that made it
//  11  id    u32                 the same id on retries and relayed copies
//  15  relay u8                  low byte of the node that last sent it on
//  16  type  u8                  T_*, then the payload of that type
constexpr uint8_t  PKT_MAGIC = 0x53;
constexpr uint8_t  PKT_VER   = 1;
constexpr uint8_t  F_ACK = 0x01, F_ENC = 0x02;
constexpr int      HDR_LEN   = 17;
constexpr int      HOPS      = 3;           // hop limit of our packets
constexpr uint32_t BROADCAST = 0xFFFFFFFFUL;
// payloads:  TEXT  UTF-8 text                    ACK   reqId u32, error u8 (0 = fine)
//            NODE  flags u8 (1 = answer with yours), short name 4 B (zero padded), long name UTF-8 (<= 24 B)
//            POS   lat i32, lon i32 (1e-7 deg), alt i32 (m), unix time u32 (0 = unknown)
//            TELE  battery u8 (0..100, 101 = external power, 255 = unknown), mV u16 (0 = unknown), uptime s u32
//            TRACE kind u8 (0 request, 1 answer), reqId u32 (answer), n u8, relays n x u32, m u8, SNR x4 m x i8
//            APP   SICH application data (voice clips etc.), handed to the RawHandler
enum PktType : uint8_t { T_TEXT = 1, T_ACK = 2, T_NODE = 3, T_POS = 4, T_TELE = 5, T_TRACE = 6, T_APP = 7,
                         T_CTRQ = 0x0D, T_CTRA = 0x0E, T_CERT = 0x0F, T_INVITE = 0x10 };   // the same numbers as the v2 inner types (sichv2.h)

// ---- SICH app packets (рація etc.) ----
// protocol v2: 255 - 31 - 8 (an unsigned voice part, direct: the receiver's sid first). A payload starting with
// 'M' (a voice manifest) is signed: then at most 160 - 8 bytes.
constexpr int MAX_SICH_PAYLOAD = 216;
constexpr int MAX_SICH_SIGNED = 152;
// to one node a payload goes in a DM (spec 7): at most 171 bytes, 84 bytes around it on air (frame 31, sid + eph 40,
// type 1, its own tag 12); to everyone a voice part goes unsigned (31 around it), a manifest signed (31 + 64)
constexpr int MAX_SICH_DM = 171, DM_OVER = 84;
bool  sendSich(uint32_t to, const uint8_t* payload, int plen);   // to = 0xFFFFFFFF -> everyone
// verified: the frame had a checked signature (a voice manifest); voice parts are not signed (checked by the manifest)
typedef void (*RawHandler)(uint32_t from, uint32_t to, const uint8_t* payload, int len, float rssi, float snr, bool verified);
void  setRawHandler(RawHandler h);          // called from the radio task: copy and return fast

// ---- text messages + delivery ACKs ----
// a signed text body is at most 160 bytes, a direct one carries the receiver's 8-byte sid in it (spec 5)
constexpr int MAX_TEXT = 152;
// texts from the open network (spec 17, readable by anyone) come to this "peer": always shown as not secure
constexpr uint32_t OPEN_CH = 0xFFFFFFFEUL;
uint32_t newPacketId();
// to = 0xFFFFFFFF -> everyone. wantAck: the receiver answers with a routing ACK (DMs).
// The same id is used for retries, so the receiver keeps one copy.
bool  sendText(uint32_t to, const char* text, int len, bool wantAck, uint32_t id);
int   textPacketLen(int len);               // bytes on air (for the airtime budget)
// incoming text for us / for everyone (relayed duplicates are dropped; only senders whose signature checked
// out: a frame from an unknown sender waits for its NODE); radio task: copy fast
// returns false if it could not take the message (then no ACK goes back and the sender retries)
typedef bool (*TextHandler)(uint32_t from, uint32_t to, uint32_t id, const char* text, int len, float rssi, float snr, int hops);
void  setTextHandler(TextHandler h);
// ACK for our packet `id`: from the receiver (routing ACK, ok = no error), or implicit =
// someone repeated our packet (then `from` is only the relay byte)
typedef void (*AckHandler)(uint32_t from, uint32_t id, bool ok, bool implicit);
void  setAckHandler(AckHandler h);

// ---- airtime (our transmissions) for the duty-cycle budget ----
uint32_t airtimeMs(int len);                // time on air of one packet with the current settings
uint32_t airUsedMs();                       // our airtime in the last hour
uint32_t airLimitMs();                      // what the band allows per hour (1 % / 10 %)
uint32_t nodeId();               // our node id: the protocol v2 sid (meshid.h), 0 until the identity is loaded
uint8_t  nodeRole(uint32_t id);   // mid::Role of a node in our network (0 = no certificate / unknown)
bool     nodeDmKey(uint32_t id);  // its keys for a personal (end-to-end) message are here: its checked NODE with a prekey
void     networkChanged();          // after a network was made / joined: the old network's queues go
bool     certify(uint32_t id, uint8_t role);
// founder (spec 13): exclude these devices (by the keys whose fingerprints were read): a new network secret, handed
// to every certified member in its own WRAP. false = not the founder / nothing to exclude
bool     excludeEds(const uint8_t (*eds)[32], int n);
bool     certifyEd(const uint8_t ed[32], uint8_t role);   // the same, by the key whose fingerprint the people compared   // founder / admin: certify that node (member; founder: admin too) and send it
void identityReady();            // meshid became ready (after the PIN on a locked boot): take the id, announce
uint32_t attacks();              // frames of our network that did not check out (signature, replay by time)
uint32_t alarms();               // a copy of a device exists: two keys for one id, two frames for one counter, our key not by us

int   nodeCount();               // unique nodes heard in the last 15 min

// heard-node list
struct NodeInfo {
  uint32_t id; uint32_t ageMs; int16_t rssi; int16_t snr; uint8_t hops;   // hops 0xFF = unknown
  char     name[25], shortName[5];        // from its NODE packet ("" = not received)
  bool     hasPos; double lat, lon; int32_t alt; uint32_t posAgeMs;
  int8_t   battery; uint16_t mv; uint32_t teleAgeMs;   // battery -1 = unknown, 101 = on external power
};
int   nodeAll();                 // total nodes in the table
bool  nodeGet(int idx, NodeInfo& out);

bool  nodeFind(uint32_t id, NodeInfo& out);
// RSSI of the last packets heard from a node (oldest first) with their age; returns the count
int   rssiHistory(uint32_t id, int8_t* rssi, uint32_t* ageMs, int maxN);
// display name: its long name, else "!a3f2"; "# ALL" for broadcast
void  nodeName(uint32_t id, char* out, int n);

// ---- who we are (NODE every 2 h, POS when moved 50 m / hourly, TELE hourly) ----
const char* ownerName();                 // "SICH-04A7" unless set
void  setOwnerName(const char* name);    // "" = default; persisted, announced at once
bool  sharePos();       void setSharePos(bool on);    // our GPS position in the announcements
void  setBatteryFn(int (*fn)());          // battery % for TELE (-1 = unknown)
void  announceNow();

// ---- PING = traceroute: round trip + the relays on the way ----
// a ping number (0 = not started: radio off / one already running); pingSeq() says whose result pingState() holds
uint32_t ping(uint32_t to, uint32_t timeoutMs = 30000);
uint32_t pingSeq();
uint32_t pingTimeoutMs();
bool  pingBusy();
// 0 none, 1 sending, 2 waiting, 3 answered (rttMs, route[n] = relays), 4 no answer in time, 5 not sent (airtime / radio)
int   pingState(uint32_t& to, uint32_t& rttMs, uint32_t* route, int& n);
// the last answer: how we heard it (rssi, snr) and how the far end heard our request (snr_towards; hasUp = it said so)
void  pingSignal(float& rssi, float& snr, float& upSnr, bool& hasUp);

// ---- SNIFFER: the last 64 packets the radio received (RX only) ----
struct SniffPkt {
  uint32_t seq, ms, utc;          // running number, millis(), unix time (0 = clock not set)
  int16_t  rssi; float snr;
  uint8_t  len; bool crcOk;
  bool     hdr;                   // a SICH header was there (else: a foreign / damaged packet)
  uint32_t from, to, id;
  uint8_t  hops, hopLimit, relay; // hops 0xFF = unknown
  int16_t  type;                  // T_*; -1 = not readable (encrypted / foreign)
  bool     voice;                 // SICH voice (APP 'V')
  uint8_t  raw[48]; uint8_t rawN;
};
uint32_t sniffTotal();
uint32_t sniffCrcErrors();
int   sniffCount();
bool  sniffGet(int i, SniffPkt& out);    // 0 = newest

// message store (thread-safe)
int  count();
bool get(int idx, Message& out);
int  unread();
void markAllRead();
bool consumeNew();

// ---- EW (jamming monitor) ----
// a sweep row: RSSI dBm per step from f0 by step MHz (band 433 or 868), from the spectrum task
typedef void (*SweepFn)(int band, const int8_t* dbm, int n, float f0MHz, float stepMHz);
void setSweepHandler(SweepFn f);
void scan433(bool on);          // the 433 module sweeps 433.05-434.79 MHz all the time (it is not used for the mesh)
bool scanning433();
void sweep868(bool on);         // lend the 868 module to a 863-870 MHz sweep: mesh RX / TX pause until off
bool sweeping868();
bool paused();                  // the 868 module is sweeping or scanning (mesh paused)
bool scanning868();             // the 868 module is with the LoRa scanner (scan.h)
bool ownNoise(float& dbm, uint32_t& seq);   // instant RSSI on our own channel between packets (seq grows per sample)

}  // namespace mesh
