// ============================================================
//  voice.h  -  РАЦІЯ: short voice messages over LoRa (SICH-P4)
//
//  Hold MIC -> record (mic, 16 kHz) -> 8 kHz -> Codec2 (700/1300/2400 bit/s)
//  -> a few LoRa packets (SICH APP packets) to setTo()
//  -> the other devices put the packets together and decode them.
//  Every clip (sent or received) becomes a VOICE entry of the chat (chat.h);
//  a lost packet = a short silence in its place.
// ============================================================
#pragma once
#include <stdint.h>

namespace voice {

void begin();

// ---- settings (NVS "radio") ----
int  quality();            void setQuality(int q);     // 0 = 700, 1 = 1300, 2 = 2400 bit/s
int  lengthIdx();          void setLengthIdx(int i);   // 0 = 3 s, 1 = 5 s, 2 = 8 s
int  maxSeconds();
bool autoplay();           void setAutoplay(bool on);
bool roger();              void setRoger(bool on);     // short "end of message" tone
int  micSens();            void setMicSens(int s);     // 0 low, 1 mid, 2 high
uint32_t to();             void setTo(uint32_t id);    // 0xFFFFFFFF = everyone

// ---- push-to-talk ----
enum State : uint8_t { IDLE, REC, SENDING, PLAYING };
State state();
bool  pttDown();           // start recording (false = no mic / LoRa off / busy)
void  pttUp(bool cancel);  // release: encode + send in the background (cancel = drop it)
int   sendPart();          // packets sent so far / total of the clip being sent
int   sendTotal();
const char* lastError();   // "" or a short reason (e.g. airtime limit), cleared on next PTT

// ---- playing a voice message of the chat ----
void  play(uint32_t chatId);   // play (or stop, if one is playing) the chat entry with this id
void  stop();
uint32_t playingId();      // chat entry being played, 0 = none
float playProgress();      // 0..1
uint32_t received();       // grows with every new incoming clip

// airtime estimate of one clip of the current length / quality, ms
uint32_t clipAirMs();

}  // namespace voice
