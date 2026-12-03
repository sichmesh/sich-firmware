// mesh_test: a stand-in for RadioLib - every call succeeds; transmit() hands the bytes to the test's "air"
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#define RADIOLIB_ERR_NONE 0
#define RADIOLIB_ERR_UNKNOWN (-1)
#define RADIOLIB_ERR_CHIP_NOT_FOUND (-2)
#define RADIOLIB_ERR_CRC_MISMATCH (-7)
#define RADIOLIB_ERR_INVALID_BANDWIDTH (-8)
#define RADIOLIB_ERR_INVALID_SPREADING_FACTOR (-9)
#define RADIOLIB_ERR_INVALID_CODING_RATE (-10)
#define RADIOLIB_ERR_INVALID_FREQUENCY (-12)
#define RADIOLIB_ERR_INVALID_OUTPUT_POWER (-13)
#define RADIOLIB_ERR_INVALID_CURRENT_LIMIT (-17)
#define RADIOLIB_ERR_INVALID_GAIN (-20)
#define RADIOLIB_ERR_UNSUPPORTED (-25)
#define RADIOLIB_ERR_INVALID_TCXO_VOLTAGE (-703)
#define RADIOLIB_ERR_SPI_CMD_TIMEOUT (-705)
#define RADIOLIB_ERR_SPI_CMD_INVALID (-706)
#define RADIOLIB_ERR_SPI_CMD_FAILED (-707)
#define RADIOLIB_NC 0xFFFFFFFF
#define RADIOLIB_SX126X_IRQ_RX_DONE 0x0002
#define RADIOLIB_SX126X_IRQ_PREAMBLE_DETECTED 0x0004
#define RADIOLIB_SX126X_IRQ_HEADER_VALID 0x0010
#define RADIOLIB_SX126X_IRQ_CAD_DONE 0x0080
#define RADIOLIB_SX126X_STANDBY_XOSC 1
#define RADIOLIB_SX126X_SYNC_WORD_PRIVATE 0x12
#define RADIOLIB_SX126X_RC64K_CALIB_ERR 1
#define RADIOLIB_SX126X_RC13M_CALIB_ERR 2
#define RADIOLIB_SX126X_PLL_CALIB_ERR 4
#define RADIOLIB_SX126X_ADC_CALIB_ERR 8
#define RADIOLIB_SX126X_IMG_CALIB_ERR 16
#define RADIOLIB_SX126X_XOSC_START_ERR 32
#define RADIOLIB_SX126X_PLL_LOCK_ERR 64
#define RADIOLIB_SX126X_PA_RAMP_ERR 256
// the channel activity check (the LoRa scanner)
#define RADIOLIB_LORA_DETECTED (-702)
#define RADIOLIB_CHANNEL_FREE (-703)
#define RADIOLIB_SX126X_CAD_ON_2_SYMB 0x01
#define RADIOLIB_SX126X_CAD_ON_4_SYMB 0x02
#define RADIOLIB_SX126X_CAD_GOTO_STDBY 0x00
#define RADIOLIB_SX126X_CAD_PARAM_DEFAULT 0xFF
#define RADIOLIB_SX126X_RX_TIMEOUT_INF 0xFFFFFF
enum { RADIOLIB_IRQ_TX_DONE = 0, RADIOLIB_IRQ_RX_DONE = 1, RADIOLIB_IRQ_PREAMBLE_DETECTED = 2 };
#define RADIOLIB_IRQ_RX_DEFAULT_FLAGS 0x3E
#define RADIOLIB_IRQ_CAD_DEFAULT_FLAGS 0x180
#define RADIOLIB_IRQ_CAD_DEFAULT_MASK 0x180
typedef uint32_t RadioLibIrqFlags_t;
struct CADScanConfig_t { uint8_t symNum, detPeak, detMin, exitMode; uint32_t timeout; RadioLibIrqFlags_t irqFlags, irqMask; };
union ChannelScanConfig_t { CADScanConfig_t cad; };
enum RadioModeType_t { RADIOLIB_RADIO_MODE_NONE, RADIOLIB_RADIO_MODE_STANDBY, RADIOLIB_RADIO_MODE_RX, RADIOLIB_RADIO_MODE_TX };
struct RadioModeConfig_t {};
class SPIClass;
struct Module {
  static constexpr int RFSWITCH_MAX_PINS = 5;
  enum OpMode { MODE_END_OF_TABLE = -1, MODE_IDLE = 0, MODE_RX = 1, MODE_TX = 2 };
  struct RfSwitchMode_t { int mode; uint32_t values[5]; };
  template <class... A> Module(A...) {}
};
#define END_OF_MODE_TABLE {Module::MODE_END_OF_TABLE, {}}
// the test's air: what the 868 radio sends / the frame waiting to be read
extern void airSend(const uint8_t* d, size_t n);
extern uint8_t g_airRx[256]; extern int g_airRxN; extern float g_airRssi, g_airSnr;
class SX126x {
 public:
  template <class... A> SX126x(A...) {}
  virtual ~SX126x() {}
  virtual int16_t transmit(const uint8_t* d, size_t n, uint8_t = 0) { airSend(d, n); return 0; }
  virtual int16_t startTransmit(const uint8_t*, size_t, uint8_t = 0) { return 0; }
  virtual int16_t transmitDirect(uint32_t = 0) { return 0; }
  virtual int16_t stageMode(RadioModeType_t, RadioModeConfig_t*) { return 0; }
  int16_t readData(uint8_t* b, size_t n) { memcpy(b, g_airRx, n); return 0; }
  size_t getPacketLength(bool = true) { return (size_t)g_airRxN; }
  uint16_t getIrqFlags() { return g_airRxN > 0 ? RADIOLIB_SX126X_IRQ_RX_DONE : 0; }
  float getRSSI(bool = true) { return g_airRssi; }
  float getSNR() { return g_airSnr; }
  int16_t startReceive() { return 0; }
  template <class... A> int16_t startReceive(A...) { return 0; }
  int16_t startChannelScan(const ChannelScanConfig_t&) { return 0; }
  int16_t getChannelScanResult() { return RADIOLIB_CHANNEL_FREE; }
  template <class... A> int16_t invertIQ(A...) { return 0; }
  template <class... A> int16_t begin(A...) { return 0; }
  template <class... A> int16_t beginFSK(A...) { return 0; }
  template <class... A> int16_t setFrequency(A...) { return 0; }
  template <class... A> int16_t setOutputPower(A...) { return 0; }
  template <class... A> int16_t setRxBoostedGainMode(A...) { return 0; }
  template <class... A> int16_t setDio2AsRfSwitch(A...) { return 0; }
  template <class... A> void setRfSwitchTable(A...) {}
  template <class... A> void setPacketReceivedAction(A...) {}
  template <class... A> int16_t sleep(A...) { return 0; }
  template <class... A> int16_t standby(A...) { return 0; }
  int16_t clearIrqFlags(uint32_t) { return 0; }
  template <class... A> int16_t setBandwidth(A...) { return 0; }
  template <class... A> int16_t setSpreadingFactor(A...) { return 0; }
  template <class... A> int16_t setCodingRate(A...) { return 0; }
  template <class... A> int16_t setSyncWord(A...) { return 0; }
  template <class... A> int16_t setPreambleLength(A...) { return 0; }
  template <class... A> int16_t setCurrentLimit(A...) { return 0; }
  template <class... A> int16_t setCRC(A...) { return 0; }
  template <class... A> int16_t setRxBandwidth(A...) { return 0; }
  template <class... A> int16_t setBitRate(A...) { return 0; }
  template <class... A> int16_t setFrequencyDeviation(A...) { return 0; }
  template <class... A> int16_t setTCXO(A...) { return 0; }
  template <class... A> int16_t explicitHeader(A...) { return 0; }
  template <class... A> int16_t forceLDRO(A...) { return 0; }
  template <class... A> int16_t autoLDRO(A...) { return 0; }
  template <class... A> int16_t setDataShaping(A...) { return 0; }
  template <class... A> int16_t setEncoding(A...) { return 0; }
  template <class... A> int16_t fixedPacketLengthMode(A...) { return 0; }
  template <class... A> int16_t setOOK(A...) { return 0; }
  template <class... A> int16_t setRegulatorDCDC(A...) { return 0; }
  template <class... A> int16_t calibrateImage(A...) { return 0; }
  template <class... A> uint16_t getDeviceErrors(A...) { return 0; }
  template <class... A> int16_t clearDeviceErrors(A...) { return 0; }
  template <class... A> float getRSSIInst(A...) { return -120; }
};
class SX1262 : public SX126x { public: template <class... A> SX1262(A... a) : SX126x(a...) {} };
class SX1268 : public SX126x { public: template <class... A> SX1268(A... a) : SX126x(a...) {} };
