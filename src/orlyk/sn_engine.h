// ============================================================
//  sn_engine.h  -  ORLYK without the network: contacts, invites, the outbox, the relay exchange
//
//  Pure logic (no Wi-Fi, no files, no clock of its own): the device task (orlyk.cpp) and the
//  PC tests (tools/orlyk_test) drive it the same way:
//    buildRequest() -> POST to the relay -> takeResponse()        once per rhythm tick
//  and save() the state whenever dirty() before a request that carries a new frame (a message key
//  must never be used twice, so a frame is never sent before the ratchet that made it is on disk).
//  docs/orlyk-protocol.md describes the bytes.
// ============================================================
#pragma once
#include <stdint.h>
#include <stddef.h>
#ifndef ESP_PLATFORM
#include <string>
#endif
#include "sn_noise.h"
#include "sn_ratchet.h"
#include "sn_session.h"

namespace sn {

constexpr int MAX_CONTACTS = 12, MAX_OUT = 48, MAX_MSGS = 40, MAX_TEXT = 320;
constexpr int REQ_SIZE = 320, RESP_SIZE = 2188, FRAME = 272;
constexpr uint32_t REACK_FOR_MS = 10UL * 60000UL, REACK_EVERY_MS = 30000, REACK_LATE_MS = 10UL * 60000UL;
constexpr uint32_t RESEND_MS = 20000, HS_RESEND_MS = 10000, GIVE_UP_MS = 24UL * 3600000UL, INVITE_MS = 10UL * 60000UL;

enum MsgStatus : uint8_t { M_QUEUED, M_SENT, M_DELIVERED, M_FAILED };
enum PairState : uint8_t { P_NONE, P_INVITE_WAIT, P_INVITE_REPLY, P_JOIN_WAIT, P_DONE, P_FAILED };

struct Contact {
  bool used, verified, initiator;
  uint32_t id;                         // local number (never sent anywhere)
  char name[24];
  uint8_t sas[5];
  uint8_t mbOut[32], mbIn[32];         // mailbox keys of the two directions
  uint8_t ackKey[32];                  // acknowledgements (outside the ratchet)
  uint32_t reackMs;                    // the last re-acknowledgement (one per 15 s)
  uint32_t cOut, cIn, inBits;          // texts ("mb"): next counter out; lowest not yet received in; bitmap of cIn+1..
  uint32_t lastHeard;                  // unix time (0 = unknown)
  uint8_t unread;
  struct Seen { uint8_t token[16]; uint32_t msgId, ms, gotMs, ackMs; uint8_t part, type; } seen[12]; uint8_t seenN;   // recent frames: re-acknowledged (see buildRequest)
  struct Part { uint32_t msgId; uint8_t parts, have; uint16_t len[2]; char text[2][164]; } asm_;  // a text arriving in parts
  Ratchet r;
};

struct OutFrame {
  bool used, isAck;
  uint8_t contact;
  uint32_t msgId; uint8_t part; uint32_t ctr;   // ctr: the text counter (the receiver watches 3 ahead)
  uint32_t firstMs, lastMs; uint16_t tries;
  uint8_t frame[FRAME];
};

struct Msg {
  bool used, out, framed;              // framed = its frames are made (a first message may wait for the ratchet)
  uint8_t contact; uint8_t status; uint8_t parts, acked;
  uint32_t id, unixT, ord;            // id = the message id on the wire; ord = arrival order here
  char text[MAX_TEXT + 1];
};

struct ContactView { uint32_t id; char name[24]; bool verified; uint8_t sas[5]; uint8_t unread; uint32_t lastHeard; };

class Engine {
 public:
  // a new identity, or the saved state (false = not a state of ours)
  bool fresh();
  bool load(const uint8_t* p, size_t n);
  size_t stateSize() const;
  size_t save(uint8_t* out, size_t cap);           // clears dirty()
  bool dirty() const { return m_dirty; }
  uint32_t seq() const { return m_seq; }           // grows with everything a screen shows

  // making a contact (one at a time)
  bool inviteStart(char code[15]);                 // show this code; valid 10 min
  bool joinStart(const char* code);                // typed code; false = see joinErr()
  enum JoinErr : uint8_t { J_OK = 0, J_CODE, J_FULL, J_INIT, J_WRITE };
  int joinErr() const { return m_joinErr; }        // why the last joinStart() said no
  void pairCancel();
  PairState pairState() const { return m_pair; }
  uint32_t pairLeftMs() const;
  int pairContact() const { return m_pairContact; }  // after P_DONE: the new contact's slot (unverified)
  uint32_t pairContactId() const { return m_pairContact >= 0 && m_c[m_pairContact].used ? m_c[m_pairContact].id : 0; }
  const char* inviteCode() const { return m_code; }

  int contactCount() const;                        // used contacts, in order
  bool contactView(int i, ContactView& v) const;
  int contactIndex(uint32_t id) const;             // -1 = none
  bool verify(uint32_t id, const char* name);      // the safety numbers matched
  bool remove(uint32_t id);                        // forget the contact and its messages
  bool rename(uint32_t id, const char* name);
  void markRead(uint32_t id);
  static void sasText(const uint8_t sas[5], char out[16]);   // "1234 5678 9012"

  bool send(uint32_t contactId, const char* text); // false = unverified / too long / outbox full
  int msgCount(uint32_t contactId) const;
  bool msgGet(uint32_t contactId, int i, Msg& m) const;   // 0 = oldest
  int queued() const;                              // frames waiting for the relay / an acknowledgement

  // the relay exchange
  void buildRequest(uint8_t req[REQ_SIZE]);
  bool takeResponse(const uint8_t* resp, size_t n);   // false = not a relay answer

#ifndef ESP_PLATFORM
  std::string debug() const;                       // PC tests only
#endif
  // the time: set by the caller before each call that may need it
  uint32_t nowMs = 0, unixNow = 0;
  uint32_t lastOkMs = 0;                            // the relay answered at this time (0 = never)
  uint32_t statDecFail = 0, statMatched = 0;       // frames that matched a mailbox / of those, refused by the ratchet

 private:
  uint8_t m_idPriv[32], m_idPub[32];
  Contact m_c[MAX_CONTACTS];
  OutFrame m_o[MAX_OUT];
  Msg m_m[MAX_MSGS];
  uint32_t m_nextId = 1, m_seq = 1;
  bool m_dirty = false;
  // pairing (not saved: a restart cancels it)
  PairState m_pair = P_NONE; uint32_t m_pairT0 = 0; int m_pairContact = -1;
  uint8_t m_joinErr = 0;
  char m_code[15] = ""; InviteKeys m_ik; NoiseXXpsk3 m_hs;
  uint8_t m_rPriv[32], m_rPub[32];
  uint8_t m_hsFrame[FRAME]; bool m_hsHave = false; uint32_t m_hsLast = 0; int m_hsTries = 0, m_hsMax = 0;
  // relay
  uint16_t m_mask = 0x00ff;
  uint16_t m_lastReal[8]; int m_lastRealN = 0;
  struct BucketCur { uint16_t b; uint32_t cur, use; bool used; } m_cur[64];
  uint32_t m_globalCur = 0, m_curUse = 0;   // the newest relay position seen; a bucket we start watching starts there
  int m_rot = 0;

  void touch() { m_seq++; }
  int freeContact() const;
  bool queueRecord(int ci, uint8_t type, uint32_t msgId, uint8_t part, uint8_t parts, const uint8_t* data, size_t len, bool isAck);
  void onFrame(const uint8_t* f);
  void onContactFrame(int ci, uint32_t counter, const uint8_t* body, const uint8_t* token, bool ack);
  void onRecord(int ci, const uint8_t* pt);
  void ackPart(int ci, uint32_t msgId, uint8_t part);
  void onAckFrame(int ci, const uint8_t* body);
  void finishPair(bool initiator, const uint8_t* bobPub);
  int  addMsg(const Msg& m);
  void flush(int ci);                  // make the frames of texts that wait
  void wantedTokens(uint8_t (*tok)[16], int& n, int cap);
  uint32_t cursorOf(uint16_t b) const;
  void setCursor(uint16_t b, uint32_t c);
};

}  // namespace sn
