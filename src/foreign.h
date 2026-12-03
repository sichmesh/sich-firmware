// ============================================================
//  foreign.h  -  what the LoRa scanner can read in packets of other networks
//
//  Only what these networks send in the open; nothing is sent back and no message text is kept.
//    Meshtastic (firmware 2.7): the 16-byte header (to, from, id, hops) is never encrypted. A channel
//      whose key is the public default one (every preset's primary channel out of the box) also gives
//      the packet type, the node's names (NODEINFO) and its position (POSITION).
//    MeshCore: the node advert is signed but not encrypted: name, type, position. The signature is
//      checked (Ed25519), so noise does not become a node. Other MeshCore packets: only their type.
//    LoRaWAN 1.0: the device address and frame counter of an uplink, the DevEUI of a join request.
// ============================================================
#pragma once
#include <stdint.h>

namespace foreign {

enum Proto : uint8_t { P_NONE = 0, P_MESHTASTIC = 1, P_MESHCORE = 2, P_LORAWAN = 3, P_LORA = 4 };

// LoRa sync words (SX126x short form) that tell the networks apart on the air
constexpr uint8_t SYNC_MESHTASTIC = 0x2B, SYNC_PRIVATE = 0x12, SYNC_LORAWAN = 0x34;

// Node kinds (Frame.kind)
enum Kind : uint8_t {
  K_NONE = 0,
  K_MC_CHAT = 1, K_MC_REPEATER = 2, K_MC_ROOM = 3, K_MC_SENSOR = 4,   // MeshCore advert types
  K_LW_UP = 10, K_LW_JOIN = 11, K_LW_DOWN = 12,                        // LoRaWAN frame kinds
};

// Meshtastic port numbers (portnums.proto) the scanner names
enum MtPort : uint16_t { PORT_TEXT = 1, PORT_POSITION = 3, PORT_NODEINFO = 4, PORT_ROUTING = 5, PORT_TELEMETRY = 67,
                         PORT_TRACEROUTE = 70, PORT_NEIGHBORINFO = 71, PORT_MAPREPORT = 73 };

struct Frame {
  uint8_t  proto = P_NONE;
  bool     decoded = false;       // the payload was readable (default key / signed advert)
  uint32_t id = 0;                // Meshtastic node number, MeshCore key prefix (4 B, big end first), LoRaWAN DevAddr
  uint64_t eui = 0;               // LoRaWAN join: DevEUI
  uint32_t to = 0;                // Meshtastic: the destination (0xFFFFFFFF = everyone)
  int8_t   hops = -1;             // hops already made; -1 unknown
  uint16_t what = 0;              // Meshtastic port, MeshCore payload type, LoRaWAN MType
  uint8_t  kind = K_NONE;
  uint8_t  chHash = 0;            // Meshtastic channel hash
  bool     defaultKey = false;    // Meshtastic: the channel hash is that of the public default key
  bool     hasPos = false;
  int32_t  latE7 = 0, lonE7 = 0;  // degrees x 1e7
  uint16_t fcnt = 0;              // LoRaWAN frame counter
  char     name[40] = "";         // long name (UTF-8, cleaned)
  char     shortName[5] = "";     // Meshtastic short name
};

// Meshtastic channel hash of a channel name with the public default key (e.g. "LongFast" -> 0x08)
uint8_t mtDefaultHash(const char* channelName);

// Read one received packet. proto: what the sync word it came on says (P_MESHTASTIC for 0x2B,
// P_MESHCORE for 0x12 on a MeshCore channel, P_LORAWAN for 0x34). mtChannel: for Meshtastic, the
// preset's channel name ("LongFast", ...), whose default-key hash is tried. false = not a packet of
// that network (too short, broken framing); the caller then counts it as unknown LoRa.
bool decode(const uint8_t* p, int n, uint8_t proto, const char* mtChannel, Frame& f);

// Short names for the screen
const char* protoName(uint8_t proto);     // "Meshtastic", "MeshCore", "LoRaWAN", "LoRa"
const char* protoTag(uint8_t proto);      // "MT", "MC", "LW", "?"
const char* whatName(const Frame& f, bool ua);   // "NODEINFO" / "position" ... (nullptr = nothing to say)

}  // namespace foreign
