/*
  Project 2 - Monitor intensitas cahaya (ESP32 DevKit 38 pin)
  Firmware 1.1.0, mengikuti Kontrak Perangkat-Server v1 (repository iot-contract).

  Wiring (BH1750 dan LCD berbagi bus I2C yang sama):
    BH1750 VCC  -> 3V3
    BH1750 GND  -> GND
    BH1750 SDA  -> GPIO 21
    BH1750 SCL  -> GPIO 22
    BH1750 ADDR -> GND atau dibiarkan (alamat 0x23). Jika ke 3V3, alamat 0x5C.
    LCD 16x2 I2C VCC -> VIN (5V)
    LCD 16x2 I2C GND -> GND
    LCD 16x2 I2C SDA -> GPIO 21
    LCD 16x2 I2C SCL -> GPIO 22

  Setpoint sp = target intensitas cahaya (lux). Saat ini hanya disimpan dan
  ditampilkan; belum ada aktuator (lampu/PWM).

  Library:
    - BH1750 (Christopher Laws)
    - LiquidCrystal I2C
    - espMqttClient (Bert Melis, ZIP GitHub) + Async TCP (ESP32Async)
    - ArduinoJson 7
    - IotContract (folder firmware/arduino/IotContract di repository iot-contract,
      disalin ke Documents/Arduino/libraries/IotContract)

  Topic (serial = DEVICE_SERIAL di secrets.h):
    dev/<serial>/tlm  telemetri   {"v","boot","seq","ts","up","m":{"lux"},"c":{"sp","rec_int"}}
    dev/<serial>/sta  status      retained + Last Will
    dev/<serial>/evt  event       sensor_error, sensor_ok, buffer_overflow, cfg_rejected
    dev/<serial>/cmd  perintah    ping, set, reboot
    dev/<serial>/ack  balasan perintah
    dev/<serial>/cfg  konfigurasi retained {"v","rev","sp","rec_int"}

  Buffer store-and-forward:
    Setiap rec_int detik satu record disimpan ke ring buffer di RAM, terhubung atau
    tidak. Saat MQTT terhubung, record dikirim dari yang tertua, maksimal MAX_INFLIGHT
    sekaligus. Jika buffer penuh, record tertua dibuang dan dilaporkan lewat event
    buffer_overflow. Buffer RAM hilang saat ESP32 mati atau restart.
*/

#include <Wire.h>
#include <WiFi.h>
#include <time.h>
#include <Preferences.h>
#include <esp_system.h>
#include <esp_timer.h>
#include <espMqttClient.h>
#include <ArduinoJson.h>
#include <LiquidCrystal_I2C.h>
#include <BH1750.h>
#include <IotContract.h>
#include "secrets.h"   // WIFI_SSID, WIFI_PASS, DEVICE_SERIAL, MQTT_PASS

// ---------- Identitas ----------
const char* FW_VERSION = "1.1.0";
const char* HW_ID      = "esp32-wifi";

// ---------- Konfigurasi MQTT ----------
const char* MQTT_HOST = "192.168.1.25";   // IP PC yang menjalankan Mosquitto
const uint16_t MQTT_PORT = 1884;          // lab: tanpa TLS. Produksi: 8883 + TLS

// ---------- Konfigurasi waktu (NTP, UTC) ----------
const char* NTP_SERVER_1 = "pool.ntp.org";
const char* NTP_SERVER_2 = "time.google.com";
const time_t TIME_VALID_AFTER = 1700000000;  // epoch < ini berarti jam belum sinkron

// ---------- Konfigurasi hardware ----------
// Alamat BH1750 dideteksi otomatis: 0x23 (ADDR ke GND/dibiarkan) atau 0x5C (ADDR ke 3V3)
#define BH1750_ADDR_LOW  0x23
#define BH1750_ADDR_HIGH 0x5C
#define LCD_ADDR    0x27       // coba 0x3F jika layar kosong
#define LCD_COLS    16
#define LCD_ROWS    2
#define I2C_SDA     21
#define I2C_SCL     22

// ---------- Interval dan kapasitas ----------
const unsigned long READ_INTERVAL_MS = 1000;    // baca sensor + update LCD
const unsigned long SENSOR_RETRY_MS  = 5000;    // jeda inisialisasi ulang BH1750 bila error
const unsigned long WIFI_RETRY_MS    = 10000;   // jeda coba ulang Wi-Fi bila belum tersambung
const unsigned long REBOOT_WAIT_MS   = 3000;    // waktu agar ack reboot sempat terkirim
const size_t        BUFFER_CAPACITY  = CONTRACT_BUFFER_MIN_RECORDS;   // 1000 record
const size_t        MAX_INFLIGHT     = 5;       // pesan di antrean library sekaligus

// ---------- Parameter konfigurasi produk LUX (dari contract.h) ----------
const iotc::Param PARAMS[] = {
  { LUX_PARAM_SP_KEY,      false, LUX_PARAM_SP_MIN,      LUX_PARAM_SP_MAX,      LUX_PARAM_SP_DEFAULT },
  { LUX_PARAM_REC_INT_KEY, true,  LUX_PARAM_REC_INT_MIN, LUX_PARAM_REC_INT_MAX, LUX_PARAM_REC_INT_DEFAULT },
};
enum { P_SP = 0, P_REC_INT = 1, P_COUNT = 2 };

// ---------- Ring buffer ----------
struct Record {
  uint32_t up;            // uptime (detik) saat diukur; ts dihitung saat dikirim
  uint32_t seq;
  float lux;
  float cfg[P_COUNT];     // konfigurasi aktif saat diukur
};

Record ring[BUFFER_CAPACITY];
size_t ringHead  = 0;   // indeks record tertua
size_t ringCount = 0;
uint32_t droppedCount = 0;

bool ringPush(const Record &r) {
  bool dropped = false;
  if (ringCount == BUFFER_CAPACITY) {
    ringHead = (ringHead + 1) % BUFFER_CAPACITY;   // buang yang tertua
    ringCount--;
    droppedCount++;
    dropped = true;
  }
  ring[(ringHead + ringCount) % BUFFER_CAPACITY] = r;
  ringCount++;
  return !dropped;
}

const Record& ringFront() { return ring[ringHead]; }

void ringPop() {
  if (ringCount == 0) return;
  ringHead = (ringHead + 1) % BUFFER_CAPACITY;
  ringCount--;
}

// ---------- Objek ----------
espMqttClient mqtt(espMqttClientTypes::UseInternalTask::NO);
BH1750 lightMeter;
uint8_t bh1750Addr = 0;   // 0 = belum ditemukan
LiquidCrystal_I2C lcd(LCD_ADDR, LCD_COLS, LCD_ROWS);
Preferences prefs;

uint32_t uptimeSeconds() {
  return (uint32_t)(esp_timer_get_time() / 1000000ULL);
}

void saveConfigToNvs();

// Lapisan platform untuk library IotContract
class EspPlatform : public iotc::Platform {
 public:
  bool publish(const char* topic, const char* payload, size_t len,
               uint8_t qos, bool retain) override {
    if (!mqtt.connected()) return false;
    return mqtt.publish(topic, qos, retain, (const uint8_t*)payload, len) != 0;
  }
  uint32_t epochNow() override {
    time_t t = time(nullptr);
    return t > TIME_VALID_AFTER ? (uint32_t)t : 0;
  }
  uint32_t uptimeS() override { return uptimeSeconds(); }
  int rssi() override { return WiFi.status() == WL_CONNECTED ? WiFi.RSSI() : 0; }
  void saveConfig() override { saveConfigToNvs(); }
  void log(const char* msg) override {
    Serial.print("[kontrak] ");
    Serial.println(msg);
  }
};

EspPlatform platform;
iotc::Device device(platform, DEVICE_SERIAL, HW_ID, FW_VERSION, NET_WIFI, PARAMS, P_COUNT);

float lastLux  = NAN;
bool  sensorOk = false;
bool  sensorReady = false;
unsigned long lastSensorInit = 0;
bool  reportedSensorOk = true;     // status sensor terakhir yang sudah dilaporkan lewat event
uint32_t reportedDropped = 0;      // jumlah drop terakhir yang sudah dilaporkan

uint32_t bootCount = 0;
uint32_t nextSeq   = 0;
const char* resetReason = RESET_UNKNOWN;

bool ntpStarted = false;
unsigned long lastRead = 0;
unsigned long lastRecord = 0;
unsigned long lastWifiAttempt = 0;
unsigned long nextMqttAttempt = 0;
unsigned long mqttRetryDelay = CONTRACT_RECONNECT_MIN_MS;
unsigned long rebootAt = 0;
uint32_t ackedCount = 0;

// ---------- Utilitas ----------
const char* resetReasonText(esp_reset_reason_t r) {
  switch (r) {
    case ESP_RST_POWERON:   return RESET_POWERON;
    case ESP_RST_EXT:       return RESET_EXTERNAL;
    case ESP_RST_SW:        return RESET_SOFTWARE;
    case ESP_RST_PANIC:     return RESET_PANIC;
    case ESP_RST_INT_WDT:   return RESET_INT_WDT;
    case ESP_RST_TASK_WDT:  return RESET_TASK_WDT;
    case ESP_RST_WDT:       return RESET_WDT;
    case ESP_RST_DEEPSLEEP: return RESET_DEEPSLEEP;
    case ESP_RST_BROWNOUT:  return RESET_BROWNOUT;
    default:                return RESET_UNKNOWN;   // termasuk SDIO: tidak ada di kontrak
  }
}

// Kunci NVS untuk parameter, mis. "c_sp", "c_rec_int"
void nvsKey(char* out, size_t n, size_t i) {
  snprintf(out, n, "c_%s", PARAMS[i].key);
}

void saveConfigToNvs() {
  char key[16];
  for (size_t i = 0; i < P_COUNT; i++) {
    nvsKey(key, sizeof(key), i);
    prefs.putDouble(key, device.value(i));
  }
  prefs.putUInt("cfg_rev", device.cfgRev());
}

void loadConfigFromNvs() {
  char key[16];
  for (size_t i = 0; i < P_COUNT; i++) {
    nvsKey(key, sizeof(key), i);
    if (prefs.isKey(key)) {
      device.setValue(i, prefs.getDouble(key, PARAMS[i].def));
    }
  }
  // Migrasi dari firmware 1.0 (setpoint disimpan sebagai float "sp")
  if (!prefs.isKey("c_sp") && prefs.isKey("sp")) {
    device.setValue(P_SP, prefs.getFloat("sp", LUX_PARAM_SP_DEFAULT));
  }
  device.setCfgRev(prefs.getUInt("cfg_rev", 0));
}

// Tulis satu baris, dipadatkan ke 16 karakter agar sisa teks lama terhapus
void printLine(uint8_t row, const String &text) {
  String line = text;
  if (line.length() > LCD_COLS) {
    line = line.substring(0, LCD_COLS);
  }
  while (line.length() < LCD_COLS) {
    line += ' ';
  }
  lcd.setCursor(0, row);
  lcd.print(line);
}

void updateLcd() {
  // Baris 1, contoh: "Cahaya: 1234 lx"
  if (sensorOk) {
    printLine(0, "Cahaya: " + String((long)lroundf(lastLux)) + " lx");
  } else {
    printLine(0, "Cahaya: --");
  }
  // Baris 2, contoh: "SP:300 ON" atau "SP:300 OFF B12"
  String line2 = "SP:" + String((long)lround(device.value(P_SP))) +
                 (mqtt.connected() ? " ON" : " OFF");
  if (ringCount > 0) {
    line2 += " B" + String(ringCount);
  }
  printLine(1, line2);
}

// ---------- Sensor ----------
bool i2cPresent(uint8_t addr) {
  Wire.beginTransmission(addr);
  return Wire.endTransmission() == 0;
}

// Cetak semua perangkat di bus I2C, untuk diagnosa wiring
void scanI2C() {
  String found;
  for (uint8_t addr = 0x08; addr < 0x78; addr++) {
    if (i2cPresent(addr)) {
      char buf[8];
      snprintf(buf, sizeof(buf), " 0x%02X", addr);
      found += buf;
    }
  }
  Serial.print("[I2C] perangkat ditemukan:");
  Serial.println(found.length() ? found : " (tidak ada)");
}

bool initSensor() {
  scanI2C();
  if (i2cPresent(BH1750_ADDR_LOW)) {
    bh1750Addr = BH1750_ADDR_LOW;
  } else if (i2cPresent(BH1750_ADDR_HIGH)) {
    bh1750Addr = BH1750_ADDR_HIGH;
  } else {
    bh1750Addr = 0;
    sensorReady = false;
    Serial.println("BH1750 tidak menjawab di 0x23 maupun 0x5C. Cek VCC/GND, SDA=21, SCL=22.");
    return false;
  }

  sensorReady = lightMeter.begin(BH1750::CONTINUOUS_HIGH_RES_MODE, bh1750Addr, &Wire);
  Serial.printf("BH1750 di 0x%02X: %s\n", bh1750Addr, sensorReady ? "OK" : "gagal inisialisasi");
  return sensorReady;
}

// ---------- MQTT ----------
void onMqttConnect(bool sessionPresent) {
  Serial.printf("MQTT terhubung sebagai %s (buffer: %u record)\n",
                DEVICE_SERIAL, (unsigned)ringCount);
  mqttRetryDelay = CONTRACT_RECONNECT_MIN_MS;
  device.onConnected();                          // status online (retained)
  mqtt.subscribe(device.topic(iotc::CMD), TOPIC_CMD_QOS);
  mqtt.subscribe(device.topic(iotc::CFG), TOPIC_CFG_QOS);
}

void onMqttDisconnect(espMqttClientTypes::DisconnectReason reason) {
  Serial.printf("MQTT terputus, alasan=%u\n", static_cast<unsigned>(reason));
}

void onMqttPublish(uint16_t packetId) {
  ackedCount++;   // broker sudah membalas PUBACK
}

void onMqttMessage(const espMqttClientTypes::MessageProperties& properties,
                   const char* topic, const uint8_t* payload,
                   size_t len, size_t index, size_t total) {
  // Payload perintah kecil; abaikan pesan yang datang terpotong-potong.
  if (index != 0 || len != total) {
    return;
  }
  device.onMessage(topic, payload, len);
}

// Serahkan record dari buffer ke library, tertua lebih dulu.
void flushBuffer() {
  if (!mqtt.connected()) return;

  uint32_t nowEpoch = platform.epochNow();
  uint32_t nowUp = uptimeSeconds();

  while (ringCount > 0 && mqtt.queueSize() < MAX_INFLIGHT) {
    const Record &r = ringFront();
    // Waktu pengukuran = sekarang dikurangi umur record
    uint32_t ts = nowEpoch ? nowEpoch - (nowUp - r.up) : 0;
    iotc::Reading readings[] = {
      { MEAS_LUX_KEY, r.lux, MEAS_LUX_PRECISION },
    };
    if (!device.sendTelemetry(r.seq, ts, r.up, readings, 1, r.cfg)) {
      break;   // gagal masuk antrean (mis. memori), coba lagi di putaran berikutnya
    }
    ringPop();
  }
}

// Laporkan perubahan status sensor dan record yang terbuang, saat terhubung
void reportEvents() {
  if (!mqtt.connected()) return;
  if (sensorOk != reportedSensorOk) {
    bool sent = sensorOk ? device.sendEvent(EVT_SENSOR_OK, "BH1750")
                         : device.sendEvent(EVT_SENSOR_ERROR, "BH1750 tidak menjawab");
    if (sent) reportedSensorOk = sensorOk;
  }
  if (droppedCount != reportedDropped) {
    if (device.sendEvent(EVT_BUFFER_OVERFLOW, (double)droppedCount)) {
      reportedDropped = droppedCount;
    }
  }
}

// Log kejadian Wi-Fi agar penyebab gagal tersambung terlihat di Serial Monitor
void onWifiEvent(WiFiEvent_t event, WiFiEventInfo_t info) {
  switch (event) {
    case ARDUINO_EVENT_WIFI_STA_CONNECTED:
      Serial.println("[WiFi] tersambung ke AP, menunggu IP...");
      break;
    case ARDUINO_EVENT_WIFI_STA_GOT_IP:
      Serial.print("[WiFi] dapat IP: ");
      Serial.println(WiFi.localIP());
      break;
    case ARDUINO_EVENT_WIFI_STA_DISCONNECTED:
      Serial.printf("[WiFi] terputus, reason=%u\n",
                    (unsigned)info.wifi_sta_disconnected.reason);
      break;
    default:
      break;
  }
}

// Auto-reconnect bawaan tidak mencoba lagi untuk beberapa kode error, misalnya
// reason=208 (router menolak sementara karena sesi lama sebelum restart masih
// tercatat, umum pada router dengan PMF/802.11w). Jadi kita coba ulang sendiri.
void maintainWifi(unsigned long now) {
  if (WiFi.status() == WL_CONNECTED) return;
  if (now - lastWifiAttempt < WIFI_RETRY_MS) return;
  lastWifiAttempt = now;

  Serial.printf("[WiFi] belum tersambung (status=%d), coba ulang...\n", (int)WiFi.status());
  WiFi.disconnect();
  WiFi.begin(WIFI_SSID, WIFI_PASS);
}

// Coba ulang MQTT dengan jeda naik bertahap (5 s, 10 s, ... maks. 300 s) dan acak ±20%
void maintainMqtt(unsigned long now) {
  if (WiFi.status() != WL_CONNECTED) return;

  if (!ntpStarted) {
    configTime(0, 0, NTP_SERVER_1, NTP_SERVER_2);   // UTC
    ntpStarted = true;
    Serial.print("WiFi OK, IP: ");
    Serial.println(WiFi.localIP());
  }

  if (mqtt.disconnected() && (long)(now - nextMqttAttempt) >= 0) {
    unsigned long jitter = mqttRetryDelay * CONTRACT_RECONNECT_JITTER_PCT / 100;
    unsigned long wait = mqttRetryDelay - jitter + (esp_random() % (2 * jitter + 1));
    nextMqttAttempt = now + wait;
    Serial.printf("Menghubungkan MQTT... (jika gagal, coba lagi dalam %lu detik)\n", wait / 1000);
    mqtt.connect();
    mqttRetryDelay = min(mqttRetryDelay * 2, (unsigned long)CONTRACT_RECONNECT_MAX_MS);
  }
}

// ---------- Setup & loop ----------
void setup() {
  Serial.begin(115200);

  Wire.begin(I2C_SDA, I2C_SCL);
  lcd.init();
  lcd.backlight();
  initSensor();
  lastSensorInit = millis();

  // NVS: hitung boot dan pulihkan konfigurasi (namespace terpisah dari project 1)
  prefs.begin("duaiot", false);
  bootCount = prefs.getUInt("boot", 0) + 1;
  prefs.putUInt("boot", bootCount);
  resetReason = resetReasonText(esp_reset_reason());
  loadConfigFromNvs();
  device.begin(bootCount, resetReason);
  Serial.printf("%s fw %s | boot #%u, reset: %s | sp=%.0f lx rec_int=%.0f cfg_rev=%u\n",
                DEVICE_SERIAL, FW_VERSION, (unsigned)bootCount, resetReason,
                device.value(P_SP), device.value(P_REC_INT), (unsigned)device.cfgRev());

  printLine(0, DEVICE_SERIAL);
  printLine(1, "Boot #" + String(bootCount) + " " + resetReason);

  // WiFi tidak ditunggu: pengukuran dan buffer tetap jalan walau WiFi mati
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.onEvent(onWifiEvent);
  Serial.printf("[WiFi] menghubungkan ke \"%s\"\n", WIFI_SSID);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  lastWifiAttempt = millis();

  // Kontrak: client ID dan username = serial; Last Will = status offline (retained)
  mqtt.setServer(MQTT_HOST, MQTT_PORT)
      .setCredentials(DEVICE_SERIAL, MQTT_PASS)
      .setClientId(DEVICE_SERIAL)
      .setCleanSession(true)
      .setKeepAlive(CONTRACT_KEEPALIVE_WIFI_S)
      .setWill(device.topic(iotc::STA), TOPIC_STA_QOS, TOPIC_STA_RETAIN, device.willPayload())
      .onConnect(onMqttConnect)
      .onDisconnect(onMqttDisconnect)
      .onMessage(onMqttMessage)
      .onPublish(onMqttPublish);

  delay(1500);
}

void loop() {
  unsigned long now = millis();

  maintainWifi(now);
  maintainMqtt(now);
  mqtt.loop();
  flushBuffer();
  reportEvents();

  // Perintah reboot: tunggu sebentar agar ack terkirim, lalu restart
  if (device.rebootRequested()) {
    if (rebootAt == 0) {
      rebootAt = now;
      Serial.println("Reboot diminta server...");
    } else if (now - rebootAt >= REBOOT_WAIT_MS) {
      ESP.restart();
    }
  }

  if (now - lastRead >= READ_INTERVAL_MS) {
    lastRead = now;

    if (!sensorReady && now - lastSensorInit >= SENSOR_RETRY_MS) {
      lastSensorInit = now;
      initSensor();
    }

    float lux = sensorReady ? lightMeter.readLightLevel() : -1;
    sensorOk = (lux >= 0);   // library mengembalikan nilai negatif saat error
    if (sensorOk) {
      lastLux = lux;
    } else if (sensorReady) {
      Serial.println("Gagal membaca BH1750. Cek wiring I2C.");
      sensorReady = false;   // inisialisasi ulang di putaran berikutnya
      lastSensorInit = now;
    }
    updateLcd();
  }

  unsigned long recordIntervalMs = (unsigned long)device.value(P_REC_INT) * 1000UL;
  if (now - lastRecord >= recordIntervalMs) {
    lastRecord = now;
    if (sensorOk) {
      Record r = { uptimeSeconds(), nextSeq++, lastLux,
                   { (float)device.value(P_SP), (float)device.value(P_REC_INT) } };
      if (!ringPush(r)) {
        Serial.printf("Buffer penuh, record tertua dibuang (total drop: %u)\n",
                      (unsigned)droppedCount);
      }
      Serial.printf("Rec seq=%u L=%.1f lx | buf=%u antrean=%u acked=%u | wifi=%d mqtt=%s\n",
                    (unsigned)r.seq, r.lux, (unsigned)ringCount,
                    (unsigned)mqtt.queueSize(), (unsigned)ackedCount,
                    (int)WiFi.status(),
                    mqtt.connected() ? "ON" : (mqtt.disconnected() ? "OFF" : "CONNECTING"));
    }
  }
}
