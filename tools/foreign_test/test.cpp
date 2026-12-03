// Host test of src/foreign.cpp against the reference packets of tools/foreign_ref/foreign_ref.py
#include "foreign.h"
#include "expected.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

static int ok = 0, bad = 0;
#define CHECK(c) do { if (c) ok++; else { bad++; printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); } } while (0)

using namespace foreign;

int main() {
  Frame f;
  CHECK(mtDefaultHash("LongFast") == MT_HASH_LONGFAST);
  CHECK(mtDefaultHash("LongFast") == 0x08);
  CHECK(mtDefaultHash("MediumFast") == MT_HASH_MEDIUMFAST);

  // Meshtastic NODEINFO on the default LongFast channel
  CHECK(decode(MT_NODEINFO, sizeof(MT_NODEINFO), P_MESHTASTIC, "LongFast", f));
  CHECK(f.proto == P_MESHTASTIC && f.decoded && f.defaultKey);
  CHECK(f.id == 0xDEADBEEF && f.to == 0xFFFFFFFF && f.hops == 0);
  CHECK(f.what == PORT_NODEINFO);
  CHECK(strcmp(f.name, MT_NODEINFO_NAME) == 0);
  CHECK(strcmp(f.shortName, "TV") == 0);
  CHECK(!f.hasPos);
  // the same packet heard on another preset: only the header
  CHECK(decode(MT_NODEINFO, sizeof(MT_NODEINFO), P_MESHTASTIC, "MediumFast", f));
  CHECK(!f.decoded && f.id == 0xDEADBEEF && f.name[0] == 0);
  // no channel name given: only the header
  CHECK(decode(MT_NODEINFO, sizeof(MT_NODEINFO), P_MESHTASTIC, nullptr, f) && !f.decoded);

  // POSITION, 2 hops
  CHECK(decode(MT_POSITION, sizeof(MT_POSITION), P_MESHTASTIC, "LongFast", f));
  CHECK(f.decoded && f.what == PORT_POSITION && f.id == 0x0A0B0C0D && f.hops == 2);
  CHECK(f.hasPos && f.latE7 == 504500000 && f.lonE7 == 305200000);

  // TEXT: decoded, but no text anywhere in the frame
  CHECK(decode(MT_TEXT, sizeof(MT_TEXT), P_MESHTASTIC, "LongFast", f));
  CHECK(f.decoded && f.what == PORT_TEXT && f.name[0] == 0 && f.shortName[0] == 0);
  CHECK(strcmp(whatName(f, true), "повідомлення") == 0);

  // a private channel: header only
  CHECK(decode(MT_PRIVATE, sizeof(MT_PRIVATE), P_MESHTASTIC, "LongFast", f));
  CHECK(!f.decoded && !f.defaultKey && f.id == 0x55AA55AA && f.chHash == 0x5A && f.hops == 2);

  // MediumFast NODEINFO with its own hash
  CHECK(decode(MT_MEDIUM, sizeof(MT_MEDIUM), P_MESHTASTIC, "MediumFast", f));
  CHECK(f.decoded && f.id == 0xCAFE0001 && strcmp(f.name, "Medium Node") == 0 && strcmp(f.shortName, "MN") == 0);

  // a direct (PKI) message: channel 0
  CHECK(decode(MT_PKI, sizeof(MT_PKI), P_MESHTASTIC, "LongFast", f));
  CHECK(!f.decoded && f.id == 0xDEADBEEF && f.to == 0x0A0B0C0D && f.chHash == 0);
  CHECK(strcmp(whatName(f, false), "direct") == 0);

  // broken Meshtastic: too short, from = 0 / broadcast
  CHECK(!decode(MT_NODEINFO, 15, P_MESHTASTIC, "LongFast", f));
  { uint8_t b[sizeof(MT_NODEINFO)]; memcpy(b, MT_NODEINFO, sizeof(b)); memset(b + 4, 0, 4);
    CHECK(!decode(b, sizeof(b), P_MESHTASTIC, "LongFast", f));
    memset(b + 4, 0xFF, 4); CHECK(!decode(b, sizeof(b), P_MESHTASTIC, "LongFast", f)); }
  // NODEINFO whose sender number differs from the User.id inside: no names
  { uint8_t b[sizeof(MT_NODEINFO)]; memcpy(b, MT_NODEINFO, sizeof(b)); b[4] ^= 1;   // from changes -> the nonce too
    CHECK(decode(b, sizeof(b), P_MESHTASTIC, "LongFast", f) && f.name[0] == 0); }
  // one bit of the ciphertext wrong: never a wrong name
  for (int k = 16; k < (int)sizeof(MT_NODEINFO); k++) {
    uint8_t b[sizeof(MT_NODEINFO)]; memcpy(b, MT_NODEINFO, sizeof(b)); b[k] ^= 0x40;
    decode(b, sizeof(b), P_MESHTASTIC, "LongFast", f);
    if (f.name[0] && strcmp(f.name, MT_NODEINFO_NAME) != 0) {
      // a changed letter inside the name is possible (CTR keeps the framing); it must still be clean UTF-8
      for (const char* c = f.name; *c; c++) CHECK((uint8_t)*c >= 0x20);
    }
  }

  // MeshCore advert: repeater, position, name, 2 hops
  CHECK(decode(MC_ADVERT, sizeof(MC_ADVERT), P_MESHCORE, nullptr, f));
  CHECK(f.proto == P_MESHCORE && f.decoded && f.what == 4 && f.kind == K_MC_REPEATER && f.hops == 2);
  CHECK(f.id == ((uint32_t)MC_ADVERT_PUB[0] << 24 | (uint32_t)MC_ADVERT_PUB[1] << 16 | (uint32_t)MC_ADVERT_PUB[2] << 8 | MC_ADVERT_PUB[3]));
  CHECK(strcmp(f.name, MC_ADVERT_NAME) == 0);
  CHECK(f.hasPos && f.latE7 == -338600000 && f.lonE7 == 1512100000);
  // a wrong signature: framing fine, no node
  CHECK(decode(MC_ADVERT_BADSIG, sizeof(MC_ADVERT_BADSIG), P_MESHCORE, nullptr, f));
  CHECK(!f.decoded && f.id == 0 && f.name[0] == 0 && !f.hasPos);
  // any byte of the signed part changed: no node
  for (int k = 4; k < (int)sizeof(MC_ADVERT); k++) {
    if (k >= 4 + 32 + 4 && k < 4 + 32 + 4 + 64) continue;   // the signature itself is covered above
    uint8_t b[sizeof(MC_ADVERT)]; memcpy(b, MC_ADVERT, sizeof(b)); b[k] ^= 0x01;
    decode(b, sizeof(b), P_MESHCORE, nullptr, f);
    CHECK(!f.decoded);
  }
  // a name longer than the advert allows arrives cut, still whole characters
  CHECK(decode(MC_LONGNAME, sizeof(MC_LONGNAME), P_MESHCORE, nullptr, f));
  CHECK(f.decoded && f.kind == K_MC_ROOM && f.hasPos && strcmp(f.name, MC_LONGNAME_NAME) == 0);
  // chat node: transport codes, 2-byte path hashes
  CHECK(decode(MC_CHAT, sizeof(MC_CHAT), P_MESHCORE, nullptr, f));
  CHECK(f.decoded && f.kind == K_MC_CHAT && f.hops == 2 && !f.hasPos && strcmp(f.name, "alex") == 0);
  CHECK(f.id == ((uint32_t)MC_CHAT_PUB[0] << 24 | (uint32_t)MC_CHAT_PUB[1] << 16 | (uint32_t)MC_CHAT_PUB[2] << 8 | MC_CHAT_PUB[3]));
  // text message: type only
  CHECK(decode(MC_TXT, sizeof(MC_TXT), P_MESHCORE, nullptr, f));
  CHECK(!f.decoded && f.what == 2 && f.id == 0 && f.hops == -1);
  // broken MeshCore framing
  { uint8_t b[] = {0x51, 0x00, 0x01}; CHECK(!decode(b, sizeof(b), P_MESHCORE, nullptr, f)); }       // version 1 (bits 6-7)
  { uint8_t b[] = {0x11, 0xC1, 0x01, 0x02}; CHECK(!decode(b, sizeof(b), P_MESHCORE, nullptr, f)); }  // hash size 4
  { uint8_t b[] = {0x11, 0x3F}; CHECK(!decode(b, sizeof(b), P_MESHCORE, nullptr, f)); }              // path longer than the packet
  { uint8_t b[] = {0x10, 0x00}; CHECK(!decode(b, sizeof(b), P_MESHCORE, nullptr, f)); }              // transport flood without codes

  // LoRaWAN
  CHECK(decode(LW_UP, sizeof(LW_UP), P_LORAWAN, nullptr, f));
  CHECK(f.proto == P_LORAWAN && f.kind == K_LW_UP && f.id == 0x260B1234 && f.fcnt == 258);
  CHECK(decode(LW_JOIN, sizeof(LW_JOIN), P_LORAWAN, nullptr, f));
  CHECK(f.kind == K_LW_JOIN && f.eui == 0x70B3D57ED0012345ULL);
  CHECK(!decode(LW_BADMAJOR, sizeof(LW_BADMAJOR), P_LORAWAN, nullptr, f));
  CHECK(!decode(LW_JOIN, 22, P_LORAWAN, nullptr, f));

  // the wrong proto for the bytes never invents a node with a name
  CHECK(!decode(MT_NODEINFO, sizeof(MT_NODEINFO), P_NONE, "LongFast", f));
  decode(MT_NODEINFO, sizeof(MT_NODEINFO), P_MESHCORE, nullptr, f); CHECK(!f.decoded && f.name[0] == 0);
  decode(MC_ADVERT, sizeof(MC_ADVERT), P_LORAWAN, nullptr, f); CHECK(f.name[0] == 0);

  // random bytes on every proto: never crashes, never a name that is not clean UTF-8, never a node from MeshCore
  srand(1);
  for (int r = 0; r < 200000; r++) {
    uint8_t b[255]; int n = 1 + rand() % 255;
    for (int k = 0; k < n; k++) b[k] = rand();
    if (r % 3 == 0) b[13] = 0x08;                    // often the default Meshtastic hash
    if (r % 5 == 0) b[0] = 0x11;                     // often a MeshCore advert header
    static const uint8_t PRS[3] = {P_MESHTASTIC, P_MESHCORE, P_LORAWAN};
    for (uint8_t pr : PRS) {
      decode(b, n, pr, "LongFast", f);
      for (const char* c = f.name; *c; c++) if ((uint8_t)*c < 0x20) { CHECK(false); break; }
      if (pr == P_MESHCORE && f.decoded) CHECK(false);
      if (f.hasPos) { if (f.latE7 < -900000000 || f.latE7 > 900000000) CHECK(false); }
    }
  }
  CHECK(!decode(MT_NODEINFO, 0, P_MESHTASTIC, "LongFast", f));
  CHECK(!decode(nullptr, 10, P_MESHTASTIC, "LongFast", f));
  CHECK(!decode(MT_NODEINFO, 256, P_MESHTASTIC, "LongFast", f));

  printf("%d checks, %d failed\n", ok + bad, bad);
  return bad ? 1 : 0;
}
