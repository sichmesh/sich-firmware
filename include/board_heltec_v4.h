#pragma once
// ============================================================================
//  SICH on a Heltec WiFi LoRa 32 V4 (868 MHz): the pins
//  (included by config.h when the env heltec-v4 builds; never on its own)
//
//  ESP32-S3R2: 16 MB flash, 2 MB QSPI PSRAM. SX1262 with a 1.8 V TCXO on DIO3; its DIO2 drives the antenna path
//  of the front end (FEM). The FEM is one of two, by board revision:
//    V4.2  GC1109:   CSD (enable) GPIO2, CPS (full PA / bypass) GPIO46, CTX = DIO2 (TX / RX)
//    V4.3  KCT8103L: CSD (enable) GPIO2, CTX (RX: LNA / bypass) GPIO5, CPS = DIO2 (TX / RX)
//    both: their supply (LDO) is switched on by GPIO7. Which one: with the supply on, GPIO2 as an input reads
//    HIGH on the KCT8103L board, LOW on the GC1109 one.
//  OLED SSD1315 128x64 (SSD1306 commands) on I2C SDA 17 / SCL 18, reset GPIO21, powered (with the antenna
//  boost) through Vext: GPIO36, LOW = on. Button "PRG" on GPIO0 (to GND). LED GPIO35. Battery: divider on
//  GPIO1, switched in by GPIO37 HIGH, x 4.9 x 1.045.
//
//  Source of every value here: the Meshtastic firmware, variants/esp32s3/heltec_v4/variant.h and platformio.ini,
//  src/mesh/LoRaFEMInterface.cpp (FEM detection, control, gain tables).
// ============================================================================

namespace pin {

// ─── I2C: the OLED ───────────────────────────────────────────────────────────
constexpr int I2C_SDA      = 17;
constexpr int I2C_SCL      = 18;
constexpr int OLED_RST     = 21;
constexpr int VEXT         = 36;   // LOW = the OLED (and the antenna boost) powered
constexpr uint8_t ADDR_OLED = 0x3C;

// ─── the button, the LED, the battery ────────────────────────────────────────
constexpr int BUTTON       = 0;    // PRG, to GND
constexpr int LED          = 35;
constexpr int VBAT_ADC     = 1;    // ADC1_CH0
constexpr int VBAT_CTRL    = 37;   // HIGH = the divider connected
constexpr float VBAT_MUL   = 4.9f * 1.045f;

// ─── SX1262 ──────────────────────────────────────────────────────────────────
constexpr int LORA_SCK     = 9;
constexpr int LORA_MOSI    = 10;
constexpr int LORA_MISO    = 11;
constexpr int L1_NSS       = 8;
constexpr int L1_BUSY      = 13;
constexpr int L1_DIO1      = 14;
constexpr int L1_NRST      = 12;
constexpr int LORA_RXEN    = -1;   // the antenna path is DIO2's (and the FEM pins below)

// ─── the LoRa front end (FEM) ────────────────────────────────────────────────
constexpr int FEM_PWR      = 7;    // the FEM's LDO: HIGH = on
constexpr int FEM_CSD      = 2;    // FEM enable (HIGH); read as an input once: which FEM
constexpr int FEM_GC_CPS   = 46;   // GC1109: HIGH = full PA (TX), LOW = bypass
constexpr int FEM_KCT_CTX  = 5;    // KCT8103L: LOW = RX through the LNA, HIGH = TX / RX bypass

// ─── microSD module (optional) on the lower header, its own SPI bus (SPI2) ───
// The module's CS, MOSI, CLK, MISO go straight into 48, 47, 33, 34 (in this order on the header);
// its 3V3 and GND by wire (the holes beside them are 26 = PSRAM CS and 35 = the LED: never there).
// No card: everything in the internal flash (ffat).
constexpr int SD_CS        = 48;
constexpr int SD_MOSI      = 47;
constexpr int SD_SCK       = 33;
constexpr int SD_MISO      = 34;

// ─── not on this board ───────────────────────────────────────────────────────
constexpr int L2_NSS = -1, L2_BUSY = -1, L2_DIO1 = -1, L2_NRST = -1;   // no 433 module
constexpr int GPS_RX       = -1;   // (the V4 expansion kit has an L76K on 39 / 38: not used yet)
constexpr int GPS_TX       = -1;
constexpr int GPS_BAUD     = 9600;
constexpr int BUZZER       = -1;
constexpr int BUZZER_CH    = 6;
constexpr int I2S_BCLK = -1, I2S_WS = -1, I2S_MIC_SD = -1, I2S_AMP_DIN = -1;
constexpr int ENC_CLK = -1, ENC_DT = -1, ENC_SW = -1;

// the names the shared files use
constexpr int LORA_NSS   = L1_NSS;
constexpr int LORA_BUSY  = L1_BUSY;
constexpr int LORA_DIO1  = L1_DIO1;
constexpr int LORA_NRST  = L1_NRST;
constexpr int LORA_TXEN  = RADIOLIB_NC;
constexpr int LORA_PWR   = -1;
constexpr int GPS_PWR    = -1;
constexpr int I2S_AMP_SD = I2S_AMP_DIN;

}  // namespace pin

namespace mcpio {                  // (no MCP23017 on this board: the names only)
constexpr uint8_t PWR_L1 = 0, PWR_L2 = 1, PWR_GPS = 2, ENC_CLK = 4, ENC_DT = 5, ENC_SW = 6;
}

#define FW_BOARD       "SICH Heltec V4 (ESP32-S3)"
#define FW_BOARD_SHORT "Heltec V4"
#define FW_FEED_URL    "https://flasher.sichmesh.org/firmware/heltec-v4/latest.json"
#define FW_CHECK_HOURS 6

namespace radio_cfg {
constexpr float TCXO_V     = 1.8f;   // the SX1262's TCXO on DIO3
constexpr float FREQ_868   = 868.0f;
constexpr float FREQ_433   = 433.0f;
constexpr int   TX_POWER   = 21;     // SX1262 dBm into the FEM: 21 -> 28 dBm, the most it takes
constexpr bool  USE_433    = false;
}  // namespace radio_cfg

namespace radio {
constexpr float   FREQ_MHZ  = radio_cfg::FREQ_868;
constexpr float   BW_KHZ    = 125.0f;
constexpr uint8_t SF        = 9;
constexpr uint8_t CR        = 7;
constexpr uint8_t SYNC_WORD = RADIOLIB_SX126X_SYNC_WORD_PRIVATE;
constexpr int8_t  TX_POWER  = radio_cfg::TX_POWER;
constexpr uint16_t PREAMBLE = 8;
constexpr float   TCXO_V    = radio_cfg::TCXO_V;
}  // namespace radio
