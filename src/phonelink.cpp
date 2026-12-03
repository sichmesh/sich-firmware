// ============================================================
//  phonelink.cpp  -  the phone app over Bluetooth LE (see phonelink.h, docs/phone-link.md)
//
//  Tasks: the NimBLE host task runs the callbacks (connect, pairing, writes): it only reassembles
//  chunks and queues whole messages. loop() answers HELLO and API calls (the API lives there) and
//  sends events. A sender task cuts messages into notifications and waits when the stack is full.
// ============================================================
#include "phonelink.h"
#include "phonelink_core.h"
#include <BLEDevice.h>
#include <BLEServer.h>
#include <BLEUtils.h>
#include <BLESecurity.h>
#include <Preferences.h>
#include <ArduinoJson.h>
#include "host/ble_hs.h"
#include "host/ble_store.h"
#include "services/gap/ble_svc_gap.h"
#include "esp_heap_caps.h"
#include "psstack.h"

namespace phonelink {
namespace {

const char* UUID_SVC  = "925dff37-0a2f-4bd5-aea5-3212459a14ee";
const char* UUID_TO   = "925d0001-0a2f-4bd5-aea5-3212459a14ee";
const char* UUID_FROM = "925d0002-0a2f-4bd5-aea5-3212459a14ee";
constexpr uint32_t IDLE_OFF_MS = 10UL * 60000UL;     // no phone paired yet and none for this long: Bluetooth off
constexpr uint32_t EVENT_MS = 2000;                  // a status event this often while READY
constexpr uint16_t NO_CONN = 0xFFFF;

ApiFn  s_api = nullptr;
PushFn s_push = nullptr;
char   s_name[32] = "SICH";
bool   s_on = false, s_started = false, s_failed = false;
uint32_t s_failFree = 0, s_failBlock = 0;            // internal RAM when Bluetooth last failed to start
// The Bluetooth controller does not survive running out of internal RAM while it starts: it crashes in its
// own ROM code (seen on the device at 39 KB free). So it is started only with this much free, else refused.
constexpr uint32_t NEED_FREE = 64 * 1024, NEED_BLOCK = 24 * 1024;
volatile uint16_t s_conn = NO_CONN;
volatile uint16_t s_mtu = 23;
volatile bool  s_secure = false, s_hello = false;
volatile uint32_t s_passkey = 0;
char   s_phone[40] = "";
char   s_lang[4] = "";                                // the app's language from HELLO ("uk" / "en")
uint32_t s_idleT = 0, s_evT = 0, s_evRevO = 0, s_evRevC = 0;
uint32_t s_connAt = 0;                                // when the current phone connected
constexpr uint32_t UNSECURED_MS = 45000;             // a link that is neither encrypted nor pairing for this long: dropped
                                                     // (a stranger's idle connection would hold the device, advertising stopped)
volatile uint32_t s_seq = 1;
BLECharacteristic* s_from = nullptr;                   // FROM_DEVICE. Its handle exists only once the GATT server has
                                                     // started (NimBLE fills it in when advertising first starts), so it
                                                     // is read when sending - never stored at set-up (it was 0xFFFF then)
uint16_t fromHandle() { uint16_t h = s_from ? s_from->getHandle() : 0; return h == 0xFFFF ? 0 : h; }
BLEServer* s_srv = nullptr;
plink::Assembler s_in;                               // used only in the host task

// whole messages from the phone, for loop()
struct InMsg { uint8_t type, id; size_t len; uint8_t* data; };
QueueHandle_t s_inbox = nullptr;
// messages to the phone, for the sender task
struct OutMsg { uint8_t type, id; size_t len; uint8_t data[1]; };
QueueHandle_t s_outbox = nullptr;
// the ORLYK exchange through the phone
SemaphoreHandle_t s_netMx = nullptr, s_netDone = nullptr;
volatile uint8_t s_netId = 0; volatile bool s_netWait = false;
volatile int s_netStatus = 0;
uint8_t s_netBuf[2400]; volatile size_t s_netLen = 0;            // the answer lands here (ours: a late one cannot write into the caller's buffer)

void touch() { s_seq++; }
// a phone this device is bonded with (its keys are in the store): the link is encrypted at once with them
bool bondedPeer(const ble_gap_conn_desc* d) {
  ble_store_key_sec k{}; ble_store_value_sec v{};
  k.peer_addr = d->peer_id_addr;
  return ble_store_read_peer_sec(&k, &v) == 0;
}
bool secureNow(uint16_t h) {
  ble_gap_conn_desc d;
  return h != NO_CONN && ble_gap_conn_find(h, &d) == 0 && d.sec_state.encrypted && d.sec_state.authenticated;
}
bool send(uint8_t type, uint8_t id, const uint8_t* data, size_t len) {   // any task
  if (!s_outbox || s_conn == NO_CONN || len > plink::MAX_MSG) return false;
  OutMsg* m = (OutMsg*)malloc(sizeof(OutMsg) + len);
  if (!m) return false;
  m->type = type; m->id = id; m->len = len; if (len) memcpy(m->data, data, len);
  if (xQueueSend(s_outbox, &m, pdMS_TO_TICKS(200)) != pdTRUE) { free(m); return false; }
  return true;
}
void sendStr(uint8_t type, uint8_t id, const String& s) { send(type, id, (const uint8_t*)s.c_str(), s.length()); }

void senderTask(void*) {
  for (;;) {
    OutMsg* m = nullptr;
    if (xQueueReceive(s_outbox, &m, portMAX_DELAY) != pdTRUE || !m) continue;
    uint16_t conn = s_conn, h = fromHandle();
    if (conn != NO_CONN && s_secure && h) {
      plink::split(m->type, m->id, m->data, m->len, s_mtu, [&](const uint8_t* c, size_t n) {
        for (int tries = 0; tries < 200; tries++) {                 // the stack's buffers are full: wait a little (2 s at most)
          if (s_conn != conn) return false;
          os_mbuf* om = ble_hs_mbuf_from_flat(c, n);
          if (!om) { vTaskDelay(pdMS_TO_TICKS(10)); continue; }
          int rc = ble_gatts_notify_custom(conn, h, om);   // takes om in every case
          if (rc == 0) return true;
          if (rc != BLE_HS_ENOMEM && rc != BLE_HS_EBUSY) return false;
          vTaskDelay(pdMS_TO_TICKS(10));
        }
        return false;
      });
    }
    free(m);
  }
}

// ---- callbacks (NimBLE host task)
class SrvCb : public BLEServerCallbacks {
  void onConnect(BLEServer*, ble_gap_conn_desc* d) override {
    s_conn = d->conn_handle; s_mtu = 23; s_secure = secureNow(d->conn_handle); s_hello = false; s_phone[0] = 0; s_connAt = millis();
    Serial.printf("PHONE LINK: phone connected (h%u, %s, bonded %d)\n", d->conn_handle,
                  d->sec_state.encrypted ? "encrypted" : "open", (int)d->sec_state.bonded);
    s_in.reset(); touch();
    // Pairing is the app's to start (it bonds first, then connects): a device that started it on every
    // connection raced the app's own steps, and the app took the pairing in progress for a stale bond.
    // A bonded phone: encryption with the stored keys at once (no code, nothing on its screen).
    if (!d->sec_state.encrypted && bondedPeer(d)) {
      const int rc = ble_gap_security_initiate(d->conn_handle);
      Serial.printf("PHONE LINK: bonded phone, encrypting (%d)\n", rc);
    }
  }
  void onDisconnect(BLEServer*, ble_gap_conn_desc* d) override {
    Serial.printf("PHONE LINK: phone gone (h%u, was %s)\n", d ? d->conn_handle : 0, s_hello ? "ready" : s_secure ? "paired, no HELLO" : "not paired");
    s_conn = NO_CONN; s_secure = false; s_hello = false; s_passkey = 0; s_idleT = millis();
    if (s_netWait) { s_netStatus = 0; s_netWait = false; xSemaphoreGive(s_netDone); }
    if (s_on) BLEDevice::startAdvertising();
    touch();
  }
  void onMtuChanged(BLEServer*, ble_gap_conn_desc*, uint16_t mtu) override { s_mtu = mtu; }
};
class SecCb : public BLESecurityCallbacks {
  uint32_t onPassKeyRequest() override { return 0; }                // we display, never type
  void onPassKeyNotify(uint32_t pk) override { s_passkey = pk ? pk : 1000000; Serial.println("PHONE LINK: pairing, code on the screen"); touch(); }   // 000000 is a valid code too
  bool onSecurityRequest() override { return true; }
  bool onConfirmPIN(uint32_t) override { return false; }            // numeric comparison is not offered
  // the stack calls this one for every outcome; the one-argument version only follows a success. A failed or
  // cancelled pairing (a wrong code, the phone's old keys for this address) must drop the link and the code too,
  // or the device would sit "pairing" / "connected" for ever.
  void onAuthenticationComplete(ble_gap_conn_desc* d, int status) override {
    if (status != 0) {
      if (!d || d->conn_handle != s_conn) return;                    // another (second) link: ours stays as it is
      if (!s_passkey) {
        // encryption with keys we do not have (the phone's old pairing, after FORGET PHONES): the link stays;
        // the phone is refused every protected step and pairs anew (the app sees the refusals); 45 s at most
        Serial.printf("PHONE LINK: the phone's keys are not ours (%d): it must pair anew\n", status);
        s_secure = false; touch();
        return;
      }
      Serial.printf("PHONE LINK: pairing failed (%d)\n", status);
      s_passkey = 0; s_secure = false;
      if (s_srv && d) s_srv->disconnect(d->conn_handle);
      touch();
      return;
    }
    onAuthenticationComplete(d);
  }
  void onAuthenticationComplete(ble_gap_conn_desc* d) override {
    s_passkey = 0;
    s_secure = d && d->sec_state.encrypted && d->sec_state.authenticated;
    Serial.printf("PHONE LINK: link secured: encrypted %d, authenticated %d, bonded %d, key %u\n", d ? (int)d->sec_state.encrypted : -1,
                  d ? (int)d->sec_state.authenticated : -1, d ? (int)d->sec_state.bonded : -1, d ? (unsigned)d->sec_state.key_size : 0);
    if (!s_secure && s_srv && d) s_srv->disconnect(d->conn_handle);  // a failed or unauthenticated pairing: no link
    touch();
  }
};
class ToCb : public BLECharacteristicCallbacks {
  void onWrite(BLECharacteristic* c, ble_gap_conn_desc* d) override {
    if (!d || d->conn_handle != s_conn || !secureNow(d->conn_handle)) {        // the stack asks for pairing first; this is a second lock
      Serial.printf("PHONE LINK: a write on an unsecured link dropped (h%u)\n", d ? d->conn_handle : 0);
      return;
    }
    s_secure = true;
    plink::Assembler::Msg m;
    if (!s_in.feed(c->getData(), c->getLength(), m)) return;
    if (m.type == plink::T_NET_ANSWER) {                             // the ORLYK task waits for it
      if (s_netWait && m.id == s_netId && m.len >= 2) {
        s_netStatus = m.data[0] << 8 | m.data[1];
        size_t n = m.len - 2; if (n > sizeof(s_netBuf)) n = sizeof(s_netBuf);
        if (n) memcpy(s_netBuf, m.data + 2, n);
        s_netLen = n; s_netWait = false; xSemaphoreGive(s_netDone);
      }
      return;
    }
    if (m.type != plink::T_HELLO && m.type != plink::T_API) return;
    InMsg in{m.type, m.id, m.len, (uint8_t*)malloc(m.len + 1)};
    if (!in.data) return;
    memcpy(in.data, m.data, m.len); in.data[m.len] = 0;
    if (xQueueSend(s_inbox, &in, 0) != pdTRUE) free(in.data);       // more than 4 waiting: the phone is too fast
  }
};
SrvCb s_srvCb; SecCb s_secCb; ToCb s_toCb;

void loadPrefs() { Preferences p; p.begin("plink", true); s_on = p.getBool("on", false); p.end(); }
void savePrefs() { Preferences p; p.begin("plink", false); p.putBool("on", s_on); p.end(); }

void heapLine(const char* what) {
  Serial.printf("PHONE LINK: %s - internal RAM %u B free, largest block %u B\n", what,
                (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL), (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
}
// false = Bluetooth did not start (the stack could not get its memory): the caller turns the link off
bool start() {
  if (!s_started) {
    heapLine("starting Bluetooth");
    uint32_t before = heap_caps_get_free_size(MALLOC_CAP_INTERNAL), block = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL);
    s_failFree = before; s_failBlock = block;
    if (!BLEDevice::getInitialized() && (before < NEED_FREE || block < NEED_BLOCK)) {
      heapLine("Bluetooth NOT started: too little internal RAM");
      s_failed = true;
      return false;
    }
    if (!BLEDevice::getInitialized() && !BLEDevice::init(s_name)) {
      heapLine("Bluetooth did NOT start");
      s_failed = true;
      return false;
    }
    s_srv = BLEDevice::createServer();
    if (!s_srv) { heapLine("Bluetooth server did NOT start"); s_failed = true; return false; }
    s_failed = false;
    ble_svc_gap_device_name_set(s_name);                             // also when the scanner started Bluetooth first
    BLEDevice::setMTU(256);
    BLESecurity* sec = new BLESecurity();
    sec->setCapability(ESP_IO_CAP_OUT);                              // we show the code, the phone types it
    sec->setAuthenticationMode(true, true, true);                    // bonding, MITM protection, Secure Connections
    sec->setPassKey(false);                                          // a random code ...
    sec->regenPassKeyOnConnect(true);                                // ... new for every connection
    sec->setForceAuthentication(false);                              // never started by us on connect (see onConnect)
    BLEDevice::setSecurityCallbacks(&s_secCb);
    s_srv->setCallbacks(&s_srvCb);
    BLEService* svc = s_srv->createService(UUID_SVC);
    BLECharacteristic* to = svc->createCharacteristic(UUID_TO, BLECharacteristic::PROPERTY_WRITE | BLECharacteristic::PROPERTY_WRITE_NR |
                                                               BLECharacteristic::PROPERTY_WRITE_ENC | BLECharacteristic::PROPERTY_WRITE_AUTHEN);
    to->setCallbacks(&s_toCb);
    BLECharacteristic* from = svc->createCharacteristic(UUID_FROM, BLECharacteristic::PROPERTY_NOTIFY | BLECharacteristic::PROPERTY_READ |
                                                                   BLECharacteristic::PROPERTY_READ_ENC | BLECharacteristic::PROPERTY_READ_AUTHEN);
    svc->start();
    s_from = from;
    BLEAdvertising* adv = BLEDevice::getAdvertising();
    adv->addServiceUUID(UUID_SVC);
    adv->setScanResponse(true);                                      // the name goes in the scan response (the UUID fills the advert)
    s_started = true;
    heapLine("Bluetooth on");
  }
  BLEDevice::startAdvertising();
  s_idleT = millis();
  return true;
}
void stop() {
  if (!s_started) return;
  BLEDevice::stopAdvertising();
  if (s_conn != NO_CONN && s_srv) s_srv->disconnect(s_conn);
}

void answerApi(uint8_t id, char* req) {
  char* nl = strchr(req, '\n');
  const char* body = "";
  if (nl) { *nl = 0; body = nl + 1; }
  String out; int code;
  if (!plink::opOk(req)) { out = "{\"error\":\"unknown\"}"; code = 404; }
  else code = s_api ? s_api(req, body, out) : 500;
  if (out.length() + 2 > plink::MAX_MSG) {                          // never dropped in silence; "done": the change itself was made
    out = String("{\"error\":\"the answer is too big for Bluetooth\",\"done\":") + (code < 300 ? "true}" : "false}"); code = 413;
  }
  String a; a.reserve(out.length() + 2);
  a += (char)(code >> 8); a += (char)(code & 0xFF); a += out;
  send(plink::T_API_ANSWER, id, (const uint8_t*)a.c_str(), a.length());
}
void answerHello(uint8_t id, const char* json) {
  JsonDocument in; deserializeJson(in, json);
  snprintf(s_phone, sizeof(s_phone), "%s", (const char*)(in["device"] | ""));
  snprintf(s_lang, sizeof(s_lang), "%s", (const char*)(in["lang"] | ""));
  JsonDocument d;
#ifdef SICH_HELTEC_V4
  d["proto"] = 1; d["board"] = "Heltec V4"; d["name"] = s_name;
#else
  d["proto"] = 1; d["board"] = "S3"; d["name"] = s_name;
#endif
  String w; serializeJson(d, w);
  send(plink::T_WELCOME, id, (const uint8_t*)w.c_str(), w.length());
  Serial.printf("PHONE LINK: HELLO from \"%s\": WELCOME sent, ready\n", s_phone);
  s_hello = true; s_evT = 0; touch();
}

}  // namespace

void begin(ApiFn api, PushFn push, const char* name) {
  s_api = api; s_push = push;
  snprintf(s_name, sizeof(s_name), "%s", name && name[0] ? name : "SICH");
  s_inbox = xQueueCreate(4, sizeof(InMsg));
  s_outbox = xQueueCreate(16, sizeof(OutMsg*));
  s_netMx = xSemaphoreCreateMutex(); s_netDone = xSemaphoreCreateBinary();
  taskInPsram(senderTask, "plink_tx", 4096, nullptr, 2, nullptr, 0);   // notifications only, no flash
  loadPrefs();
  if (s_on && !start()) { s_on = false; savePrefs(); }               // never a restart loop: it stays off until turned on again
  Serial.printf("PHONE LINK: Bluetooth %s\n", s_on ? "on (waiting for a phone)" : "off");
}

void tick() {
  if (!s_inbox) return;
  InMsg m;
  if (xQueueReceive(s_inbox, &m, 0) == pdTRUE) {                    // one message per loop pass
    if (m.type == plink::T_HELLO) answerHello(m.id, (const char*)m.data);
    else if (s_hello) answerApi(m.id, (char*)m.data);               // the API after HELLO only
    free(m.data);
  }
  if (!s_on) return;
  if (s_conn == NO_CONN) {
    // a paired phone that went away (its screen off, out of range) comes back by itself: wait for it, however long
#ifndef SICH_HELTEC_V4                                               // Heltec V4: the app is its only control, Bluetooth stays on
    if (millis() - s_idleT > IDLE_OFF_MS && !hasBond()) { setOn(false); Serial.println("PHONE LINK: no phone for 10 min, Bluetooth off"); }
#endif
    return;
  }
  s_idleT = millis();
  if (!s_secure && !s_passkey && millis() - s_connAt > UNSECURED_MS && s_srv) {   // nobody pairs, nothing encrypted
    Serial.println("PHONE LINK: no pairing and no encryption for 45 s: link dropped");
    s_srv->disconnect(s_conn); s_connAt = millis();
  }
  if (s_hello && s_secure && s_push) {                              // the status event: every 2 s, at once on a new revision
    if (!s_evT || millis() - s_evT >= EVENT_MS) {
      s_evT = millis();
      String ev; s_push(ev); sendStr(plink::T_EVENT, 0, ev);
    }
  }
}

bool isOn() { return s_on; }
bool failed() { return s_failed; }
uint32_t failedFreeKb() { return s_failFree >> 10; }
uint32_t failedBlockKb() { return s_failBlock >> 10; }
uint32_t needFreeKb() { return NEED_FREE >> 10; }
void setOn(bool on) {
  if (on == s_on) return;
  s_on = on;
  if (on && !start()) s_on = false;                                  // did not start: still off (failed() says why)
  else if (!on) stop();
  savePrefs();
  touch();
}
State state() {
  if (!s_on) return OFF;
  if (s_conn == NO_CONN) return WAITING;
  if (s_passkey) return PAIRING;
  if (s_secure && s_hello) return READY;
  return CONNECTED;
}
uint32_t passkey() { return s_passkey == 1000000 ? 0 : s_passkey; }   // 0 shown as 000000 (passkey() != 0 checks use state())
const char* phoneName() { return s_phone; }
const char* phoneLang() { return s_lang; }
bool hasBond() {
  if (!s_started && !BLEDevice::getInitialized()) return false;
  int n = 0;
  return ble_store_util_count(BLE_STORE_OBJ_TYPE_PEER_SEC, &n) == 0 && n > 0;
}
#ifdef SICH_HELTEC_V4
uint32_t offInMs() { return 0; }
#else
uint32_t offInMs() { uint32_t e = millis() - s_idleT; return s_on && s_conn == NO_CONN && e < IDLE_OFF_MS && !hasBond() ? IDLE_OFF_MS - e : 0; }
#endif
void forgetAll() {
  if (s_conn != NO_CONN && s_srv) s_srv->disconnect(s_conn);
  if (s_started || BLEDevice::getInitialized()) ble_store_clear();
  touch();
}
uint32_t seq() { return s_seq; }

bool netReady() { return s_on && s_conn != NO_CONN && s_secure && s_hello; }
int netExchange(const char* url, const uint8_t* req, size_t reqLen, uint8_t* resp, size_t respLen, uint32_t timeoutMs) {
  if (!netReady() || !url) return 0;
  size_t ul = strlen(url); if (ul > 255) return 0;
  xSemaphoreTake(s_netMx, portMAX_DELAY);
  uint8_t* msg = (uint8_t*)malloc(1 + ul + reqLen);
  int st = 0;
  if (msg) {
    msg[0] = (uint8_t)ul; memcpy(msg + 1, url, ul); memcpy(msg + 1 + ul, req, reqLen);
    xSemaphoreTake(s_netDone, 0);
    s_netLen = 0; s_netStatus = 0;
    s_netId = (uint8_t)(s_netId + 1); s_netWait = true;
    if (send(plink::T_NET, s_netId, msg, 1 + ul + reqLen) && xSemaphoreTake(s_netDone, pdMS_TO_TICKS(timeoutMs)) == pdTRUE)
      st = (s_netStatus == 200 && s_netLen != respLen) ? 0 : s_netStatus;   // a short answer is no answer
    s_netWait = false;
    if (st == 200) memcpy(resp, s_netBuf, respLen);
    free(msg);
  }
  xSemaphoreGive(s_netMx);
  return st;
}

}  // namespace phonelink
