// ============================================================
//  audio.h  -  voice memo: record from the mic, play it back
//
//  SICH-P4: the onboard ES8311 codec (mic + speaker, full-duplex I2S
//  owned by buzzer.cpp). Up to 10 s, 16 kHz mono, buffer in PSRAM.
// ============================================================
#pragma once
#include <stdint.h>

namespace audio {

void begin();                                    // allocate PSRAM buffer

// Record `seconds` from the mic. `onChunk(peak, progress)` is called
// once per DMA chunk so the UI can draw a live level meter.
//   peak     : 0..32767  (absolute level of the last 16 ms)
//   progress : 0.0..1.0
void record(int seconds, void (*onChunk)(int peak, float progress));

void playLast();                                 // play the last recording
void beep(int freqHz, int ms);                   // generated tone
bool hasRecording();

// ---- push-to-talk: start when the button goes down, stop when it is released ----
bool recStart(int maxSeconds);                   // false = no mic / busy
void recStop();                                  // finish; cleans the audio (DC, gain)
bool recording();                                // still listening (stops by itself at maxSeconds)
float recSeconds();                              // recorded so far
int  recPeak();                                  // level of the last 16 ms, 0..32767
const int16_t* lastPcm(uint32_t& samples);       // the last finished recording, 16 kHz mono

}  // namespace audio
