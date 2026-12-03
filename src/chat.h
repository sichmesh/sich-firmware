// ============================================================
//  chat.h  -  SICH-P4 conversations: texts + voice messages
//
//  One store for everything the CHAT screens show:
//   • the open network (receive only), our network's channel (broadcast) + one conversation per node we talk to
//   • texts (SICH TEXT packets) and voice clips (рація, SICH APP packets)
//   • our messages: QUEUED -> SENT (on air) -> DELIVERED (ACK) / FAILED
//       DM: want_ack, up to 3 transmissions, DELIVERED on the receiver's ACK
//       channel: one transmission, DELIVERED when someone repeats it (implicit ACK)
//       radio off / airtime budget used up: stays QUEUED and goes out later
//   • history on the SD card (/sdcard/sich/chat.log, append-only, compacted at boot)
//
//  Sending, retries and SD writes run in a background task, never in the UI loop.
// ============================================================
#pragma once
#include <stdint.h>
#include "lora_mesh.h"

namespace chat {

constexpr uint32_t ALL = 0xFFFFFFFFUL;
constexpr int ENV_N = 22;                      // waveform bars of a voice message

enum Kind : uint8_t { TEXT = 0, VOICE = 1 };
enum Status : uint8_t { QUEUED = 0, SENDING = 1, SENT = 2, DELIVERED = 3, FAILED = 4, RX = 5 };

struct Entry {
  uint32_t id;                // packet id (text) / clip id (voice)
  uint32_t from, to, peer;    // peer = conversation: ALL or the other node
  uint32_t ts;                // unix time (UTC), 0 = clock was not set
  uint8_t  kind, status, hops, q;
  int16_t  rssi, snr;
  uint16_t frames;            // voice: Codec2 frames
  uint8_t  pkts, pktsDone;    // voice: packets in the clip / sent or received
  uint8_t  env[ENV_N];        // voice: waveform 0..15
  uint16_t durMs;             // voice length
  bool     mine;
  char     text[mesh::MAX_TEXT + 1];
};

struct Conv {
  uint32_t peer;
  uint32_t lastTs;
  int      unread, count;
  bool     lastMine;
  uint8_t  lastKind;
  uint16_t lastDurMs;
  char     preview[64];
};

void begin();                                // after sdcard::begin(): loads the history
void tick();                                 // main loop: writes the history to the card / internal flash
uint32_t changed();                          // grows on every change (UI redraws when it moves)

int  convCount();                            // open network (when on), our channel, then by last activity
bool conv(int i, Conv& out);
int  convIndex(uint32_t peer);               // -1 = no such conversation yet

int  count(uint32_t peer);
bool get(uint32_t peer, int i, Entry& out);  // oldest first

int  unread();
int  unread(uint32_t peer);
void markRead(uint32_t peer);
int  clearConv(uint32_t peer);                // delete a conversation (memory + card); returns the messages removed

// queue a text (UTF-8, cut to MAX_TEXT bytes on a character boundary)
bool sendText(uint32_t peer, const char* text);

// newest incoming message not yet shown in the shade
bool takeIncoming(Entry& out);

// ---- voice (voice task) ----
uint32_t addVoiceTx(uint32_t peer, uint8_t q, uint16_t frames, uint16_t durMs, uint8_t pkts,
                    const uint8_t* data, int bytes, const uint8_t* env);
void voiceTxProgress(uint32_t id, uint8_t sent, Status st);
uint32_t addVoiceRx(uint32_t from, uint32_t to, uint8_t q, uint16_t frames, uint16_t durMs, uint8_t pkts,
                uint32_t gotMask, const uint8_t* data, int bytes, const uint8_t* env, int16_t rssi, int16_t snr);
// copy of a voice message for playing (malloc'd, the caller frees it)
bool voiceData(uint32_t id, uint8_t*& data, int& bytes, uint8_t& q, uint16_t& frames, uint32_t& gotMask, uint8_t& pkts);

// texts heard (chat task, before storing): return true to drop it (e.g. a repeated SOS)
typedef bool (*TextFilter)(uint32_t from, uint32_t to, const char* text);
void setTextFilter(TextFilter f);

// a node's name ("!a3f2" when unknown); the channel: our network's name; the open network: marked unprotected
void peerName(uint32_t peer, char* out, int n);

}  // namespace chat
