// ============================================================
//  join.h  -  joining a network with an invite code (docs/sich-packet-v2.md section 10.1)
//
//  A member presses INVITE: its screen shows 8 digits for 10 minutes. The new device presses JOIN and types them
//  (read next to it, said over a phone - from anywhere). The two radios run CPace (a PAKE on X25519): a listener
//  learns nothing about the code, and an active attacker gets one guess per try, 3 tries per code. Then the new
//  device proves its key, and the member hands over the network (its epoch secret) and, when it may (founder /
//  admin), a member certificate.
//  Frames: "SJ" 0x03 | kind | hops | session 8 | ..., outside the mesh frames (the new device has no network key),
//  at the normal power, passed on by members that heard the inviter's INVITE (up to 3 hops).
//  No radio here: lora_mesh feeds frames in (onRx) and sends what txDue gives.
// ============================================================
#pragma once
#include <stdint.h>

namespace join {

enum State : uint8_t {
  J_IDLE = 0,
  J_WAIT,        // invite: the code is on screen, waiting for a new device / join: looking for the inviter
  J_LINK,        // the code checked out on both sides: the network is being handed over
  J_DONE,        // joined (new device) / handed over (member)
  J_FAILED,
};
enum Why : uint8_t { W_NONE = 0, W_TIMEOUT, W_CODE, W_TRIES, W_BAD, W_CANCEL };
constexpr int CODE_LEN = 8;
constexpr int HDR = 13;                         // "SJ" 0x03 | kind | hops | session 8

bool invite();                 // certified member: a new code (false = no identity / network / certificate)
const char* code();            // the 8 digits while the invite waits ("" otherwise)
uint32_t secondsLeft();        // of the invite (member) / of this step (new device)
int triesLeft();               // member: wrong tries the code still takes
bool start(const char* name, const char* code);   // new device: name = ours (shown to the member), code = 8 digits
void cancel();
State state();
Why why();
bool inviter();
uint8_t grantedRole();         // after J_DONE: the role we were given (new device) / gave (member): mid::Role
const char* peerName();        // the other device's name (member side, after the new device proved its key)
const uint8_t* peerEd();       // ... and its key (32 bytes; the fingerprint on the member's screen)

// radio side (the radio task)
bool isJoinFrame(const uint8_t* f, int n);
bool onRx(const uint8_t* f, int n);   // true = a frame of our own session (not to be passed on)
int  txDue(uint8_t* out);      // a frame to send now (0 = nothing); out: 255 B. Changes nothing:
void txSent(uint32_t airMs);   // ... only this does, once that frame really went out (airMs: its airtime)
bool takeJoined();             // once, after the new device took the network: announce ourselves
bool announceDue(uint16_t& secs);   // member: an INVITE frame (seconds left) is due; call announced() once it went
void announced();

void idle();                   // back to nothing (after a done / failed session was shown); a new device that joined
                               // still answers the member's late NET parts with "ok" for a minute
void testReset();
}  // namespace join
