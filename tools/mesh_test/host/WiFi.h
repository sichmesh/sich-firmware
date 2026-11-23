#pragma once
#include "Arduino.h"
typedef enum { WIFI_OFF = 0, WIFI_STA = 1, WIFI_AP = 2, WIFI_AP_STA = 3, WIFI_MODE_NULL = 0, WIFI_MODE_STA = 1, WIFI_MODE_AP = 2, WIFI_MODE_APSTA = 3 } wifi_mode_t;
typedef enum { WIFI_AUTH_OPEN = 0, WIFI_AUTH_WEP, WIFI_AUTH_WPA_PSK, WIFI_AUTH_WPA2_PSK } wifi_auth_mode_t;
#define WIFI_SCAN_RUNNING (-1)
#define WIFI_SCAN_FAILED (-2)
typedef enum { WL_IDLE_STATUS = 0, WL_NO_SSID_AVAIL, WL_SCAN_COMPLETED, WL_CONNECTED, WL_CONNECT_FAILED, WL_CONNECTION_LOST, WL_DISCONNECTED } wl_status_t;
class WiFiClass { public:
  wifi_mode_t getMode() { return WIFI_STA; } bool mode(wifi_mode_t) { return true; }
  int16_t scanNetworks(bool = false, bool = false) { return 3; } int16_t scanComplete() { return 3; } void scanDelete() {}
  String SSID(int i = -1) { static const char* n[] = {"HomeNet", "BFU-Warehouse", "TP-Link_7A2C"}; return i < 0 ? String("HomeNet") : String(n[i % 3]); }
  int32_t RSSI(int i = -1) { return -48 - (i < 0 ? 0 : i) * 11; }
  wifi_auth_mode_t encryptionType(int i) { return i == 2 ? WIFI_AUTH_OPEN : WIFI_AUTH_WPA2_PSK; }
  wl_status_t status() { return WL_CONNECTED; }
};
extern WiFiClass WiFi;
