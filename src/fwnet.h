// ============================================================
//  fwnet.h  -  online firmware updates over Wi-Fi (SICH-S3)
//
//  While the device is joined to a Wi-Fi network it asks the release feed
//  (config.h FW_FEED_URL) whether there is a newer firmware: 20 s after the
//  network came up, then every FW_CHECK_HOURS. A newer one shows a window
//  on the screen (UPDATE / LATER); "update" downloads the signed .sfw file
//  straight into the second slot through fwupd (signature, hash, chip,
//  rollback after a failed start - all the checks of the browser upload).
//  Without Wi-Fi nothing is asked: the device stays fully off-line.
//
//  The feed (a small JSON file on the site):
//    { "variant": "s3",
//      "version": "2.1.0",
//      "url":     "https://flasher.sichmesh.org/firmware/sich-s3/2.1.0/sich-s3-2.1.0.sfw",
//      "size":    2845472,
//      "notes":   { "en": ["line", "line"], "uk": ["рядок", "рядок"] } }
//  Next to it, latest.json.sig: the ECDSA P-256 signature of the exact bytes of latest.json
//  (SHA-256, raw r|s as 128 hex characters), made with the release key. A feed without a valid
//  signature is ignored, so a fake site / network cannot show a made-up "what is new".
//  Only a file signed with the release key is ever written, and only when its
//  signed header carries exactly the offered version and that version is newer
//  than the running one: a fake feed cannot push an old signed firmware back.
// ============================================================
#pragma once
#include <stdint.h>

namespace fwnet {

enum State : uint8_t {
  IDLE,         // not asked yet (no Wi-Fi since the start)
  CHECKING,     // asking the feed
  UPTODATE,     // the feed has nothing newer
  AVAILABLE,    // a newer firmware: newVersion(), note(i)
  NOFEED,       // the feed did not answer / is not there yet
  DOWNLOADING,  // writing it: percent()
  DONE,         // written: the device restarts into it
  FAILED,       // the download or a check failed: error()
};

void begin();                  // setup()
void tick();                   // loop(): schedules the checks, restarts after DONE
State state();
bool busy();                   // CHECKING / DOWNLOADING / DONE (the screen shows the progress)

bool checkNow();               // ask now (SETTINGS > UPDATES); false = no Wi-Fi or already busy
const char* newVersion();      // "2.1.0-s3" when AVAILABLE
int  noteCount();
const char* note(int i, bool ua);   // what is new, one short line each (max 4)

bool offer();                  // the window should be shown now (AVAILABLE and not put off)
void later();                  // LATER: ask again in a day (or after a restart)
void dismiss();                // CLOSE on a failed download: back to AVAILABLE, put off for a day

int  install();                // UPDATE: 0 = started, else the reason it cannot (see why())
const char* why(int r, bool ua);
enum Refuse : int { RF_OK = 0, RF_STATE, RF_SOS, RF_BATTERY, RF_WIFI, RF_CHECKING, RF_BUSY };

void cancel();                 // stop the download (hold on the progress screen): back to AVAILABLE, nothing written
int  percent();                // download progress 0..100
const char* error();           // FAILED: what went wrong (English, for the log / panel)
uint32_t restartInMs();        // DONE: time left before the restart
bool waitingSos();             // DONE, but an SOS is on: the restart waits for it (the screen stays usable)

}  // namespace fwnet
