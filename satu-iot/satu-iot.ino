/*
  Project 1 - Monitor suhu dan kelembapan (ESP32 DevKit 38 pin)
  Firmware 1.2.0, mengikuti Kontrak Perangkat-Server v1 (repository iot-contract).

  Setup Wi-Fi lewat Bluetooth (BLE) - baru di 1.2.0:
    - SSID/password Wi-Fi tidak lagi ditulis di kode. Jika belum ada data Wi-Fi
      tersimpan, perangkat masuk mode setup BLE dengan nama PROV_<serial>,
      dikunci kode klaim (CLAIM_CODE di secrets.h) sebagai PoP, security 1.
    - Data Wi-Fi dikirim dari aplikasi "ESP BLE Provisioning" (Espressif),
      lalu disimpan oleh driver Wi-Fi di NVS (tetap ada walau listrik mati).
    - QR untuk aplikasi tercetak di Serial Monitor saat mode setup dimulai.
    - Ganti Wi-Fi: tahan tombol BOOT (GPIO 0) 5 detik -> data Wi-Fi dihapus,
      perangkat restart ke mode setup.
    - Arduino IDE: Tools > Partition Scheme > "Minimal SPIFFS (1.9MB APP with OTA)"
      karena firmware dengan Bluetooth tidak muat di partisi default 1.2 MB.
      Letak NVS sama, jadi setpoint dan konfigurasi tidak hilang.

  Wiring:
    DHT22 VCC  -> 3V3
    DHT22 DATA -> GPIO 4 (pull-up 10k ke 3V3 jika modul belum punya)
    DHT22 GND  -> GND
    LCD 20x4 I2C VCC -> VIN (5V)
    LCD 20x4 I2C GND -> GND
    LCD 20x4 I2C SDA -> GPIO 21
    LCD 20x4 I2C SCL -> GPIO 22

  Library:
    - DHT sensor library (Adafruit) + Adafruit Unified Sensor
    - LiquidCrystal I2C
    - espMqttClient (Bert Melis, ZIP GitHub) + Async TCP (ESP32Async)
    - ArduinoJson 7
    - IotContract (folder firmware/arduino/IotContract di repository iot-contract,
      disalin ke Documents/Arduino/libraries/IotContract)

  Topic (serial = DEVICE_SERIAL di secrets.h):
    dev/<serial>/tlm  telemetri   {"v","boot","seq","ts","up","m":{"temp","hum"},"c":{"sp","rec_int"}}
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
#include <WiFiProv.h>
#include <esp_wifi.h>
#include <time.h>
#include <Preferences.h>
#include <esp_system.h>
#include <esp_timer.h>
#include <espMqttClient.h>
#include <ArduinoJson.h>
#include <LiquidCrystal_I2C.h>
#include <DHT.h>
#include <IotContract.h>
#include "secrets.h"   // DEVICE_SERIAL, MQTT_PASS, CLAIM_CODE

// ---------- Identitas ----------
const char* FW_VERSION = "1.2.0";
const char* HW_ID      = "esp32-wifi";

// ---------- Konfigurasi MQTT ----------
const char* MQTT_HOST = "192.168.1.25";   // IP PC yang menjalankan Mosquitto
const uint16_t MQTT_PORT = 1884;          // lab: tanpa TLS. Produksi: 8883 + TLS

// ---------- Konfigurasi waktu (NTP, UTC) ----------
const char* NTP_SERVER_1 = "pool.ntp.org";
const char* NTP_SERVER_2 = "time.google.com";
const time_t TIME_VALID_AFTER = 1700000000;  // epoch < ini berarti jam belum sinkron

// ---------- Konfigurasi hardware ----------
#define DHT_PIN     4
#define DHT_TYPE    DHT22      // ganti ke DHT11 jika modul Anda DHT11
#define LCD_ADDR    0x27       // coba 0x3F jika layar kosong
#define LCD_COLS    20
#define LCD_ROWS    4
#define I2C_SDA     21
#define I2C_SCL     22
#define BTN_PIN     0          // tombol BOOT di DevKit (aktif LOW)

// ---------- Interval dan kapasitas ----------
const unsigned long READ_INTERVAL_MS = 2000;    // baca sensor + update LCD
const unsigned long WIFI_RETRY_MS    = 10000;   // jeda coba ulang Wi-Fi bila belum tersambung
const unsigned long REBOOT_WAIT_MS   = 3000;    // waktu agar ack reboot sempat terkirim
const unsigned long WIFI_RESET_HOLD_MS = 5000;  // tahan BOOT selama ini untuk hapus data Wi-Fi
const size_t        BUFFER_CAPACITY  = CONTRACT_BUFFER_MIN_RECORDS;   // 1000 record
const size_t        MAX_INFLIGHT     = 5;       // pesan di antrean library sekaligus

// ---------- Parameter konfigurasi produk TMP (dari contract.h) ----------
const iotc::Param PARAMS[] = {
  { TMP_PARAM_SP_KEY,      false, TMP_PARAM_SP_MIN,      TMP_PARAM_SP_MAX,      TMP_PARAM_SP_DEFAULT },
  { TMP_PARAM_REC_INT_KEY, true,  TMP_PARAM_REC_INT_MIN, TMP_PARAM_REC_INT_MAX, TMP_PARAM_REC_INT_DEFAULT },
};
enum { P_SP = 0, P_REC_INT = 1, P_COUNT = 2 };

// ---------- Ring buffer ----------
struct Record {
  uint32_t up;            // uptime (detik) saat diukur; ts dihitung saat dikirim
  uint32_t seq;
  float temp;
  float hum;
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
DHT dht(DHT_PIN, DHT_TYPE);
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

float lastTemp = NAN;
float lastHum  = NAN;
bool  sensorOk = false;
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

// ---------- Setup Wi-Fi lewat BLE ----------
char provName[32];                   // nama BLE: PROV_<serial>
volatile bool provActive = false;    // true selama mode setup BLE berjalan
unsigned long btnDownAt = 0;         // kapan tombol BOOT mulai ditekan (0 = dilepas)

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
    device.setValue(P_SP, prefs.getFloat("sp", TMP_PARAM_SP_DEFAULT));
  }
  device.setCfgRev(prefs.getUInt("cfg_rev", 0));
}

// Tulis satu baris, dipadatkan ke 20 karakter agar sisa teks lama terhapus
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
  if (provActive) {
    printLine(0, "== SETUP WIFI BLE ==");
    printLine(1, "App: ESP BLE Prov");
    printLine(2, provName);
    printLine(3, sensorOk ? "Suhu: " + String(lastTemp, 1) + " C" : "Suhu: --");
    return;
  }
  printLine(0, "== SUHU RUANGAN ==");
  if (sensorOk) {
    printLine(1, "Suhu  : " + String(lastTemp, 1) + " C");
    printLine(2, "Lembab: " + String(lastHum, 1) + " %");
  } else {
    printLine(1, "Suhu  : --");
    printLine(2, "Lembab: --");
  }
  // Contoh: "SP:24.5 ON  Buf:0"
  printLine(3, "SP:" + String(device.value(P_SP), 1) +
               (mqtt.connected() ? " ON " : " OFF") +
               " Buf:" + String(ringCount));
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
      { MEAS_TEMP_KEY, r.temp, MEAS_TEMP_PRECISION },
      { MEAS_HUM_KEY,  r.hum,  MEAS_HUM_PRECISION },
    };
    if (!device.sendTelemetry(r.seq, ts, r.up, readings, 2, r.cfg)) {
      break;   // gagal masuk antrean (mis. memori), coba lagi di putaran berikutnya
    }
    ringPop();
  }
}

// Laporkan perubahan status sensor dan record yang terbuang, saat terhubung
void reportEvents() {
  if (!mqtt.connected()) return;
  if (sensorOk != reportedSensorOk) {
    bool sent = sensorOk ? device.sendEvent(EVT_SENSOR_OK, "DHT22")
                         : device.sendEvent(EVT_SENSOR_ERROR, "DHT22 tidak terbaca");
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
    case ARDUINO_EVENT_PROV_START:
      provActive = true;
      Serial.printf("[Setup] mode setup BLE aktif, nama: %s\n", provName);
      break;
    case ARDUINO_EVENT_PROV_CRED_RECV:
      // Password Wi-Fi sengaja tidak dicetak
      Serial.printf("[Setup] data Wi-Fi diterima, SSID: %s\n",
                    (const char*)info.prov_cred_recv.ssid);
      break;
    case ARDUINO_EVENT_PROV_CRED_FAIL:
      Serial.println(info.prov_fail_reason == NETWORK_PROV_WIFI_STA_AUTH_ERROR
                       ? "[Setup] gagal: password Wi-Fi salah. Kirim ulang dari aplikasi."
                       : "[Setup] gagal: jaringan tidak ditemukan. Kirim ulang dari aplikasi.");
      // Izinkan aplikasi mengirim data Wi-Fi baru tanpa restart perangkat
      network_prov_mgr_reset_wifi_sm_state_on_failure();
      break;
    case ARDUINO_EVENT_PROV_CRED_SUCCESS:
      Serial.println("[Setup] berhasil: tersambung ke Wi-Fi, data disimpan di NVS");
      break;
    case ARDUINO_EVENT_PROV_END:
      provActive = false;
      Serial.println("[Setup] mode setup BLE selesai");
      break;
    default:
      break;
  }
}

// Auto-reconnect bawaan tidak mencoba lagi untuk beberapa kode error, misalnya
// reason=208 (router menolak sementara karena sesi lama sebelum restart masih
// tercatat, umum pada router dengan PMF/802.11w). Jadi kita coba ulang sendiri.
// Selama mode setup BLE, manajer provisioning yang mengatur sambungan Wi-Fi.
bool hasStoredWifi() {
  wifi_config_t conf;
  if (esp_wifi_get_config(WIFI_IF_STA, &conf) != ESP_OK) return false;
  return conf.sta.ssid[0] != 0;
}

void maintainWifi(unsigned long now) {
  if (provActive || WiFi.status() == WL_CONNECTED) return;
  if (now - lastWifiAttempt < WIFI_RETRY_MS) return;
  lastWifiAttempt = now;
  if (!hasStoredWifi()) return;

  Serial.printf("[WiFi] belum tersambung (status=%d), coba ulang...\n", (int)WiFi.status());
  WiFi.disconnect();
  WiFi.begin();   // tanpa argumen: pakai SSID/password tersimpan di NVS
}

// Tahan tombol BOOT 5 detik: hapus data Wi-Fi lalu restart ke mode setup BLE
void checkWifiResetButton(unsigned long now) {
  if (digitalRead(BTN_PIN) == HIGH) {
    btnDownAt = 0;
    return;
  }
  if (btnDownAt == 0) {
    btnDownAt = now ? now : 1;
    return;
  }
  unsigned long held = now - btnDownAt;
  if (held < 1000) return;
  if (held < WIFI_RESET_HOLD_MS) {
    static unsigned long shown = 0;   // tulis LCD hanya saat angka detik berubah
    unsigned long left = (WIFI_RESET_HOLD_MS - held) / 1000 + 1;
    if (left != shown) {
      shown = left;
      printLine(3, "Reset WiFi dlm " + String(left) + " s");
    }
    return;
  }
  Serial.println("[Setup] tombol BOOT ditahan 5 detik: hapus data Wi-Fi, restart");
  printLine(3, "Data WiFi dihapus...");
  if (mqtt.connected()) mqtt.disconnect();
  WiFi.disconnect(false, true);   // eraseap: kosongkan SSID/password di NVS
  delay(500);
  ESP.restart();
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
  dht.begin();

  // NVS: hitung boot dan pulihkan konfigurasi
  prefs.begin("satuiot", false);
  bootCount = prefs.getUInt("boot", 0) + 1;
  prefs.putUInt("boot", bootCount);
  resetReason = resetReasonText(esp_reset_reason());
  loadConfigFromNvs();
  device.begin(bootCount, resetReason);
  Serial.printf("%s fw %s | boot #%u, reset: %s | sp=%.1f rec_int=%.0f cfg_rev=%u\n",
                DEVICE_SERIAL, FW_VERSION, (unsigned)bootCount, resetReason,
                device.value(P_SP), device.value(P_REC_INT), (unsigned)device.cfgRev());

  printLine(0, "Monitor Suhu ESP32");
  printLine(1, DEVICE_SERIAL);
  printLine(2, "Boot #" + String(bootCount) + " " + resetReason);
  printLine(3, "Menghubungkan WiFi");
  pinMode(BTN_PIN, INPUT_PULLUP);

  // WiFi tidak ditunggu: pengukuran dan buffer tetap jalan walau WiFi mati.
  // Ada data Wi-Fi di NVS -> langsung sambung. Belum ada -> mode setup BLE.
  WiFi.onEvent(onWifiEvent);
  WiFi.setAutoReconnect(true);
  WiFi.begin();
  snprintf(provName, sizeof(provName), "PROV_%s", DEVICE_SERIAL);
  WiFiProv.beginProvision(NETWORK_PROV_SCHEME_BLE, NETWORK_PROV_SCHEME_HANDLER_FREE_BTDM,
                          NETWORK_PROV_SECURITY_1, CLAIM_CODE, provName, NULL, NULL, false);
  if (hasStoredWifi()) {
    wifi_config_t conf;
    esp_wifi_get_config(WIFI_IF_STA, &conf);
    Serial.printf("[WiFi] data tersimpan ditemukan, menghubungkan ke \"%s\"\n",
                  (const char*)conf.sta.ssid);
  } else {
    provActive = true;
    Serial.println("[Setup] belum ada data Wi-Fi. Scan QR di bawah dengan aplikasi ESP BLE Provisioning.");
    WiFiProv.printQR(provName, CLAIM_CODE, "ble");
  }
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

  checkWifiResetButton(now);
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

    float t = dht.readTemperature();
    float h = dht.readHumidity();
    sensorOk = !(isnan(t) || isnan(h));
    if (sensorOk) {
      lastTemp = t;
      lastHum  = h;
    } else {
      Serial.println("Gagal membaca DHT. Cek wiring dan pull-up.");
    }
    updateLcd();
  }

  unsigned long recordIntervalMs = (unsigned long)device.value(P_REC_INT) * 1000UL;
  if (now - lastRecord >= recordIntervalMs) {
    lastRecord = now;
    if (sensorOk) {
      Record r = { uptimeSeconds(), nextSeq++, lastTemp, lastHum,
                   { (float)device.value(P_SP), (float)device.value(P_REC_INT) } };
      if (!ringPush(r)) {
        Serial.printf("Buffer penuh, record tertua dibuang (total drop: %u)\n",
                      (unsigned)droppedCount);
      }
      Serial.printf("Rec seq=%u T=%.1f H=%.1f | buf=%u antrean=%u acked=%u | wifi=%d mqtt=%s\n",
                    (unsigned)r.seq, r.temp, r.hum, (unsigned)ringCount,
                    (unsigned)mqtt.queueSize(), (unsigned)ackedCount,
                    (int)WiFi.status(),
                    mqtt.connected() ? "ON" : (mqtt.disconnected() ? "OFF" : "CONNECTING"));
    }
  }
}
