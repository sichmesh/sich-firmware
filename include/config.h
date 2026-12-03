#pragma once
#include <Arduino.h>
#include <RadioLib.h>
// ─── версія прошивки (одна для всіх плат цієї прошивки) ──────────────────────
// Окрема лінійка: P4 — 0.x-p4.
// Бети: 2.0.0-beta.1 < 2.0.0-beta.2 < … < 2.0.0-rc.1 < 2.0.0 (fwupd::cmpVersion).
#define FW_VERSION "2.0.0-beta.14"

#ifdef SICH_HELTEC_V4
#include "board_heltec_v4.h"     // the same firmware on a Heltec WiFi LoRa 32 V4 (env heltec-v4)
#else
// ============================================================================
//  SICH-S3 — карта пінів
//  Плата: ESP32-S3-DevKitC-1 / клон HW-678, модуль WROOM-1-N16R8
//  (16 МБ flash, 8 МБ OPI PSRAM).
//
//  Піни — РІВНО ті, що розпаяні на платі. microSD (якщо її колись
//  додадуть) — CS на вільний GPIO0, решта на спільну шину LoRa.
//
//  ПРИНЦИП РОЗПОДІЛУ
//    напряму в ESP  — усе швидке: SPI обох радіо, SPI екрана, I2S, UART GPS
//    через MCP23017 — усе повільне: енкодер, затвори живлення
//    шина I2C       — MCP 0x20, клавіатура 0x5F, компас 0x0D
// ============================================================================

namespace pin {

// ─── шина I2C ────────────────────────────────────────────────────────────────
// Фактичний монтаж: SDA на GPIO21, SCL на GPIO47 (GPIO48 зайнятий RGB клона).
constexpr int I2C_SDA      = 21;
constexpr int I2C_SCL      = 47;
constexpr int MCP_INT      = 46;   // INTA розширювача — переривання енкодера

constexpr uint8_t ADDR_MCP    = 0x20;  // A0/A1/A2 на GND
constexpr uint8_t ADDR_CARDKB = 0x5F;
constexpr uint8_t ADDR_COMPAS = 0x0D;  // QMC5883L усередині GPS-модуля M100-5883

// ─── SPI, спільна для обох радіо (і для microSD, якщо її додадуть) ───────────
constexpr int LORA_SCK     = 5;
constexpr int LORA_MOSI    = 6;
constexpr int LORA_MISO    = 7;
// RXEN обох модулів — один провід на GPIO13. TXEN кожного модуля з'єднаний
// з його ж DIO2 (перемичка на модулі) -> setDio2AsRfSwitch(true).
// 433 лише слухає (сканер РЕБ), тож RXEN тримаємо високим завжди, крім
// моменту передачі 868 (таблиця RF-switch у lora_mesh.cpp).
constexpr int LORA_RXEN    = 13;

// ─── LoRa 868 (E22-900M30S, SX1262) ──────────────────────────────────────────
constexpr int L1_NSS       = 4;
constexpr int L1_BUSY      = 16;
constexpr int L1_DIO1      = 17;
constexpr int L1_NRST      = 15;

// ─── LoRa 433 (E22-400M30S, SX1268) ──────────────────────────────────────────
constexpr int L2_NSS       = 18;
constexpr int L2_BUSY      = 8;
constexpr int L2_DIO1      = 9;
constexpr int L2_NRST      = 10;

// ─── microSD (необов'язкова) ─────────────────────────────────────────────────
// Немає карти — усе зберігається у внутрішній пам'яті (розділ ffat).
// Є карта — прошивка сама її знайде і працюватиме з нею.
// Підключення: SCK/MOSI/MISO -> 5/6/7 (спільна шина LoRa), CS -> GPIO0.
// ⚠ GPIO0 — це кнопка BOOT: натискати її під час запису на карту не можна.
constexpr int SD_CS        = 0;

// ─── екран ST7789V 240x320 (Waveshare 2") ────────────────────────────────────
// ⚠ на зібраній платі DIN і CLK переплутані відносно початкової схеми:
//   DIN припаяний до GPIO39, CLK до GPIO40. Виправлено тут, у софті.
constexpr int TFT_MOSI     = 39;   // на модулі підписаний DIN
constexpr int TFT_SCK      = 40;   // на модулі підписаний CLK
constexpr int TFT_CS       = 41;
constexpr int TFT_DC       = 42;
constexpr int TFT_RST      = 2;
constexpr int TFT_BL       = 1;

// ─── GPS (UART0 на 43/44; консоль іде через нативний USB) ───────────────────
constexpr int GPS_RX       = 44;   // приймач ESP <- TX модуля
constexpr int GPS_TX       = 43;   // передавач ESP -> RX модуля
constexpr int GPS_BAUD     = 115200;

// ─── I2S: мікрофон INMP441 і підсилювач MAX98357A на спільних BCLK/WS ──────
// Один контролер I2S у повному дуплексі: обидва бачать той самий такт.
constexpr int I2S_BCLK     = 11;
constexpr int I2S_WS       = 14;
constexpr int I2S_MIC_SD   = 45;   // дані з мікрофона
constexpr int I2S_AMP_DIN  = 12;   // дані на підсилювач

// ─── бузер (п'єзо) ───────────────────────────────────────────────────────────
constexpr int BUZZER       = 38;
constexpr int BUZZER_CH    = 6;

// ─── енкодер KY-040 — на розширювачі MCP23017 (див. mcpio нижче) ────────────
// Напряму в ESP енкодера немає: -1 вимикає старий код прямого читання.
constexpr int ENC_CLK      = -1;
constexpr int ENC_DT       = -1;
constexpr int ENC_SW       = -1;

// ─── вимір напруги акумулятора ───────────────────────────────────────────────
constexpr int VBAT_ADC     = 3;    // ADC1_CH2
constexpr float VBAT_DIV   = 2.0f; // дільник 100k/100k

}  // namespace pin

// ─── порти MCP23017 ──────────────────────────────────────────────────────────
// namespace навмисно НЕ "mcp" — це ім'я займає об'єкт розширювача.
namespace mcpio {
constexpr uint8_t PWR_L1   = 0;   // PA0 — затвор Q1, живлення LoRa 868 (0 = увімкнено)
constexpr uint8_t PWR_L2   = 1;   // PA1 — затвор Q2, живлення LoRa 433
constexpr uint8_t PWR_GPS  = 2;   // PA2 — затвор Q3, живлення GPS
constexpr uint8_t ENC_CLK  = 4;   // PA4
constexpr uint8_t ENC_DT   = 5;   // PA5
constexpr uint8_t ENC_SW   = 6;   // PA6
}  // namespace mcpio

#define FW_BOARD   "SICH-S3 (ESP32-S3)"
#define FW_BOARD_SHORT "S3"      // the device name in the web panel and its recovery page

// ─── онлайн-оновлення (через Wi-Fi) ─────────────────────────────────────────
// Звідки пристрій дізнається про нову прошивку: поруч із прошивкою для веб-флешера
// (репозиторій sichmesh/web-flasher, public/firmware/sich-s3/latest.json + latest.json.sig).
// Один реліз = один push у web-flasher.
#define FW_FEED_URL    "https://flasher.sichmesh.org/firmware/sich-s3/latest.json"
#define FW_CHECK_HOURS 6        // як часто питати, поки пристрій у Wi-Fi

// ─── параметри радіо ─────────────────────────────────────────────────────────
namespace radio_cfg {
constexpr float TCXO_V     = 1.8f;   // E22 живить TCXO з DIO3 — інакше не стартує
constexpr float FREQ_868   = 868.0f;
constexpr float FREQ_433   = 433.0f;
constexpr int   TX_POWER   = 22;     // dBm на SX126x; E22-xxxM30S підсилює до ~30 dBm
// LoRa 433 (E22-400M30S): поки немає антени — модуль не чіпаємо взагалі: прошивка його
// не будить, не перевіряє і не слухає (приймач РЕБ 433 недоступний). Є антена -> true.
constexpr bool  USE_433    = false;
}  // namespace radio_cfg

// ============================================================================
//  Сумісність зі спільними файлами (lora_mesh.cpp, gps.cpp, splash.cpp ...)
// ============================================================================
namespace pin {

constexpr int LORA_NSS   = L1_NSS;
constexpr int LORA_BUSY  = L1_BUSY;
constexpr int LORA_DIO1  = L1_DIO1;
constexpr int LORA_NRST  = L1_NRST;
constexpr int LORA_TXEN  = RADIOLIB_NC;

// Ключі живлення керуються через MCP23017 (mcpio::PWR_*), не прямими GPIO.
constexpr int LORA_PWR   = -1;
constexpr int GPS_PWR    = -1;

constexpr int I2S_AMP_SD = I2S_AMP_DIN;

constexpr int DISP_SCK  = TFT_SCK;
constexpr int DISP_MOSI = TFT_MOSI;
constexpr int DISP_CS   = TFT_CS;
constexpr int DISP_DC   = TFT_DC;
constexpr int DISP_RST  = TFT_RST;
constexpr int DISP_BL   = TFT_BL;

}  // namespace pin

// Starting values only: lora_mesh.cpp loadSettings() always replaces frequency / BW / SF / CR with the region's
// SICH network channel (NET_CH; default 868.2 MHz, BW 250, SF 11, CR 4/5) or the user's saved setting.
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

// ─── геометрія панелі (LGFX) ────────────────────────────────────────────────
// Waveshare 2" ST7789V — 240 x 320, зсувів немає. Інтерфейс альбомний 320 x 240.
namespace disp {
constexpr int PANEL_W  = 240;
constexpr int PANEL_H  = 320;
constexpr int OFFSET_X = 0;
constexpr int OFFSET_Y = 0;
// ROTATION 1 — альбомна, перевернута на 180°:
// так зображення стоїть правильно в зібраному пристрої.
constexpr int ROTATION = 1;
constexpr int W = (ROTATION % 2) ? PANEL_H : PANEL_W;   // 320
constexpr int H = (ROTATION % 2) ? PANEL_W : PANEL_H;   // 240
}  // namespace disp

// ─── керування (енкодер + CardKB) ───────────────────────────────────────────
namespace tcfg {
constexpr int TAP_SLOP   = 18;     // (лишилось від тач-версії: спільний код)
constexpr int SWIPE_STEP = 46;
constexpr int LONG_MS    = 600;    // довгий натиск енкодера = НАЗАД
constexpr int ENC_DETENT = 4;      // переходів квадратури на одне клацання KY-040
constexpr bool ENC_REVERSE = false; // true — якщо меню крутиться не в той бік (переставлені CLK/DT)
}  // namespace tcfg

// ─── палітра RGB565 — SICH OS (зелений фосфор, як на P4) ─────────────────────
//   bg #081008  panel #0f1d0f  fg #8fe388  dim #3f6e3b  accent #d2ffb0
namespace col {
constexpr uint16_t BLACK  = 0x0000;
constexpr uint16_t BG     = 0x0881;   // #081008 тло екрана
constexpr uint16_t BAR    = 0x08E1;   // #0f1d0f шапка / панелі
constexpr uint16_t PANEL  = 0x1963;   // #1a2e19 виділена картка
constexpr uint16_t LINE   = 0x3B67;   // #3f6e3b тьмяні лінії
constexpr uint16_t GOLD   = 0xD7F6;   // #d2ffb0 акцент
constexpr uint16_t WHITE  = 0xD7F6;
constexpr uint16_t WWHITE = 0x8F11;   // #8fe388 основний текст
constexpr uint16_t GREY   = 0x5C6B;   // #5f8f5a другорядний текст
constexpr uint16_t DIM    = 0x3B67;
constexpr uint16_t DIMTX  = 0x4BE9;   // #4f7d4b тьмяний текст
constexpr uint16_t STEEL  = 0x8F11;
constexpr uint16_t CHIP   = 0x1103;   // #13231a
constexpr uint16_t INFO   = 0xD7F6;
constexpr uint16_t GREEN  = 0x8F11;
constexpr uint16_t RED    = 0xBA49;   // #b84a4a лише помилки
constexpr uint16_t BLUE   = 0x8F11;
constexpr uint16_t CYAN   = 0xD7F6;
constexpr uint16_t SOSC   = 0xD7F6;
constexpr uint16_t AMBER  = 0xD7F6;
}  // namespace col
#endif  // SICH_HELTEC_V4
