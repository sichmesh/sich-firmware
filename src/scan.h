// ============================================================
//  scan.h  -  the LoRa scanner: who else is on the air (Meshtastic, MeshCore, LoRaWAN, unknown LoRa)
//
//  Not tied to our network. While the scanner is open the 868 module leaves the mesh and walks a list of
//  the other networks' channels (frequency, bandwidth, SF, sync word): short channel activity checks (CAD),
//  the main channels again and again so that a preamble is rarely missed, a receive when something is there. The
//  433 module does the same on 433 MHz (it is never used for the mesh). Nothing is ever sent.
//  The radio side (lora_mesh.cpp) asks next() what to do and reports onCad / onPacket; the screens read
//  the found nodes, the last packets and each channel's activity.
// ============================================================
#pragma once
#include <stdint.h>
#include "foreign.h"

namespace scan {

enum Band : uint8_t { B868 = 0, B433 = 1, BAND_N = 2 };

// one channel of another network
struct Target {
  float    freq;        // MHz
  float    bw;          // kHz
  uint8_t  sf;
  uint8_t  sync;        // SX126x short form: 0x2B Meshtastic, 0x12 private (MeshCore), 0x34 LoRaWAN
  uint8_t  proto;       // foreign::Proto it is expected to carry
  const char* mtCh;     // Meshtastic: the preset's channel name (its default-key hash); else nullptr
  const char* label;    // short name for the screen: "MT LongFast", "MC SF8", "LW 868.1 SF9"
};
int targetCount(int band);
const Target& target(int band, int i);
// the preamble its network sends (symbols): Meshtastic 16, MeshCore 32 up to SF8 (16 above), LoRaWAN 8
inline int preamble(const Target& t) {
  if (t.proto == foreign::P_MESHTASTIC) return 16;
  if (t.proto == foreign::P_MESHCORE) return t.sf <= 8 ? 32 : 16;
  return 8;
}
inline int cadSymbols(const Target& t) { return t.sf <= 8 ? 4 : 2; }   // a channel activity check
// the receiver needs this much of a preamble left to receive the packet; setting the channel and starting
// a check or a receive take about STEP_MS
constexpr int LOCK_SYMBOLS = 6, STEP_MS = 4;
// after a check that found LoRa the module receives this long; a preamble found by then gets its packet
constexpr int CATCH_SYMBOLS = 8;
inline uint32_t catchMs(const Target& t) { return (uint32_t)(CATCH_SYMBOLS * (float)(1 << t.sf) / t.bw) + 2; }

// how busy a channel was
struct Activity {
  uint32_t cad = 0;          // channel activity checks that found LoRa
  uint32_t pkts = 0;         // packets received (any)
  uint32_t lastMs = 0;       // millis() of the last activity (0 = none yet)
  int16_t  rssi = 0;         // of the last packet
  float    snr = 0;
};
Activity activity(int band, int t);

// a node of another network
struct Node {
  uint8_t  proto = foreign::P_NONE;
  uint32_t id = 0;
  uint64_t eui = 0;
  char     name[40] = "";
  char     shortName[5] = "";
  uint8_t  kind = 0;
  bool     hasPos = false;
  int32_t  latE7 = 0, lonE7 = 0;
  int16_t  rssi = 0;
  float    snr = 0;
  int8_t   hops = -1;
  uint16_t lastWhat = 0;
  bool     lastDecoded = false;
  bool     defaultKey = false;   // Meshtastic: seen on a channel with the public key
  uint8_t  chHash = 0;           // Meshtastic: the channel hash of its last packet (0 + to a node = a direct message)
  bool     direct = false;       // Meshtastic: its last packet was a direct message (PKI, channel 0)
  uint8_t  band = 0, target = 0; // where it was heard last
  uint32_t firstMs = 0, lastMs = 0, count = 0;
};
constexpr int MAX_NODES = 64;
int  nodeCount();
int  posCount();                 // how many of them sent a position
bool node(int i, Node& out);     // newest first
bool nodeById(uint8_t proto, uint32_t id, Node& out);
int  nodes(Node* out, int max);  // all of them at once, newest first (one consistent copy: the radio may add one meanwhile)

// the last packets heard (any network, also unreadable ones)
struct Heard {
  uint32_t ms = 0;
  uint8_t  band = 0, target = 0;
  uint8_t  len = 0;
  int16_t  rssi = 0;
  float    snr = 0;
  foreign::Frame f;              // f.proto == P_LORA: a packet nobody here could read
};
constexpr int MAX_HEARD = 24;
int  heardCount();
bool heard(int i, Heard& out);   // newest first

// on / off per band (the scanner screen turns them on; 868 = the mesh pauses), and listening on one channel
void setOn(int band, bool on);
bool on(int band);
void setFocus(int band, int t);  // -1 = walk all channels
int  focus(int band);
uint32_t sweeps(int band);       // full rounds over the band's channels
uint32_t onSinceMs(int band);    // millis() when it was turned on (0 = off)
void clear();                    // forget nodes, packets and activity

// ---- the radio side (lora_mesh.cpp)
// What to do next on this band: the channel, and how long to listen (0 = a channel activity check first).
// A listening keeps a packet whose preamble came before its end until that packet is over.
int  next(int band, uint32_t now, uint32_t& listenMs);
// the check's answer; true = receive there now for catchMs() (wait for a preamble), false = not now (likely
// the echo of a very loud node on a watched channel: that one is checked first)
bool onCad(int band, int t, bool found, uint32_t now);
// after a check that found LoRa no preamble came: the middle of a packet (or an echo), skip it a moment
void onMiss(int band, int t, uint32_t now);
// a packet arrived on channel t (crcOk false = damaged: counted, not read)
void onPacket(int band, int t, const uint8_t* p, int n, bool crcOk, int16_t rssi, float snr, uint32_t now);

}  // namespace scan
