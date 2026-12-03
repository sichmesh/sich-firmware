// ============================================================
//  sniftype.inc  -  the kind of a packet in the sniffer list (pure function)
//  Included inside namespace os::dv::snif by ui_dev.inc (SICH-S3) and main_heltec.cpp (Heltec V4).
// ============================================================
const char* typeOf(const mesh::SniffPkt& k) {
  if (!k.crcOk) return "CRC";
  if (!k.hdr) return "FOREIGN";
  if (k.type < 0) return "ENC";
  switch (k.type) {
    case mesh::T_TEXT: return "TEXT"; case mesh::T_POS: return "POS"; case mesh::T_NODE: return "INFO"; case mesh::T_ACK: return "ACK";
    case mesh::T_TELE: return "TELE"; case mesh::T_TRACE: return "TRACE";
    case mesh::T_APP: return k.voice ? "VOICE" : "SICH";
  }
  static char b[8]; snprintf(b, sizeof(b), "T%d", k.type); return b;
}
