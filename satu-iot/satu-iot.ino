/*
  Project 1 - Monitor suhu dan kelembapan (ESP32 DevKit 38 pin)
  Firmware 1.3.0, mengikuti Kontrak Perangkat-Server v1 (repository iot-contract).

  Baru di 1.3.0 (persiapan burn-in 72 jam, lihat burnin/SKEMA.md):
    - Broker dipilih di secrets.h (MQTT_HOST, MQTT_PORT, MQTT_TLS):
        lab   : Mosquitto di PC, port 1884, tanpa TLS (MQTT_TLS 0)
        cloud : EMQX Serverless, port 8883, TLS (MQTT_TLS 1). Sertifikat server
                diverifikasi ke root CA di emqx_ca.h; host dipakai juga untuk SNI.
    - Field diagnostik "d" di setiap telemetri. Kontrak mengizinkan field tambahan
      (penerima wajib mengabaikannya). Angka dihitung sejak boot:
        n    record dibuat            ack  record telemetri di-ACK broker
        ov   record terbuang (penuh)   q    record menunggu (buffer + antrean kirim)
        sr   pembacaan sensor         se   gagal baca sensor
        wd   Wi-Fi putus              mr   MQTT tersambung ulang
        hf   heap bebas sekarang      hm   heap bebas terendah
        hbm  blok heap terbesar, nilai terendah
        rssi sinyal Wi-Fi sekarang    ltx  durasi loop() terlama (ms)
      Data utuh bila n = ack + ov + q dan ov = 0.
    - Watchdog loop(): bila loop() macet lebih dari LOOP_WDT_TIMEOUT_MS, perangkat
      restart dengan alasan TASK_WDT (tercatat di status online berikutnya).

  Setup Wi-Fi lewat Bluetooth (BLE) - sejak 1.2.0:
    - SSID/password Wi-Fi tidak lagi ditulis di kode. Jika belum ada data Wi-Fi
      tersimpan, perangkat masuk mode setup BLE dengan nama PROV_<serial>,
      dikunci kode klaim (CLAIM_CODE di secrets.h) sebagai PoP, security 1.
    - Data Wi-Fi dikirim dari aplikasi "ESP BLE Provisioning" (Espressif),
      lalu disimpan oleh driver Wi-Fi di NVS (tetap ada walau listrik mati).
    - QR hanya ada di label fisik (produksi/buat_label.py); kode klaim tidak
      dicetak ke Serial. Jangan pakai Core Debug Level "Info": core mencetak PoP.
    - Ganti Wi-Fi: tahan tombol BOOT (GPIO 0) 5 detik -> data Wi-Fi dihapus,
      perangkat restart ke mode setup.
    - Arduino IDE: Tools > Partition Scheme > "Minimal SPIFFS (1.9MB APP with OTA)"
      karena firmware dengan Bluetooth tidak muat di partisi default 1.2 MB.
      Letak NVS sama, jadi setpoint dan konfigurasi tidak hilang.

  Perubahan 1.2.1:
    - MQTT baru disambung setelah mode setup BLE selesai (memori Bluetooth sudah
      dilepas). Status online dan subscribe cmd/cfg dicoba ulang sampai berhasil;
      telemetri menunggu status online terkirim. (Di 1.2.0 status online hilang
      setelah setup BLE karena espMqttClient menolak paket saat heap < 16 KB.)
    - LCD menampilkan ON hanya setelah status online benar-benar terkirim.
    - WiFi.begin() ganda dihapus (beginProvision sudah memanggilnya).
    - Setelah Wi-Fi putus (mis. reason=208), coba ulang pertama 2 s, lalu tiap 10 s.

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
    - espMqttClient (Bert Melis, ZIP GitHub) + Async TCP (ESP32Async);
      kelas espMqttClientSecure dipakai saat MQTT_TLS 1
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
#include <esp_task_wdt.h>
#include <espMqttClient.h>
#include <ArduinoJson.h>
#include <LiquidCrystal_I2C.h>
#include <DHT.h>
#include <IotContract.h>
#include "secrets.h"   // DEVICE_SERIAL, MQTT_PASS, CLAIM_CODE, MQTT_HOST, MQTT_PORT, MQTT_TLS

#if !defined(MQTT_HOST) || !defined(MQTT_PORT) || !defined(MQTT_TLS)
#error "secrets.h belum memuat MQTT_HOST, MQTT_PORT dan MQTT_TLS (lihat secrets.example.h, fw 1.3.0)"
#endif
#if MQTT_TLS
#include "emqx_ca.h"   // EMQX_ROOT_CA
#endif

// ---------- Identitas ----------
const char* FW_VERSION = "1.3.0";
const char* HW_ID      = "esp32-wifi";

// ---------- Konfigurasi MQTT (nilai dari secrets.h) ----------
// TLS: batas waktu dibuat jauh di bawah LOOP_WDT_TIMEOUT_MS karena koneksi berjalan di loop()
const uint32_t TLS_CONNECT_TIMEOUT_MS = 10000;   // sambungan TCP
const uint32_t TLS_HANDSHAKE_TIMEOUT_S = 15;     // jabat tangan TLS (bawaan core 120 s)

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
const unsigned long WIFI_QUICK_RETRY_MS = 2000; // coba ulang pertama setelah Wi-Fi putus (mis. reason=208)
const unsigned long PROV_END_WAIT_MS = 15000;   // batas tunggu mode setup selesai sebelum MQTT tetap disambung
const unsigned long SESSION_RETRY_MS = 1000;    // jeda coba ulang status online / subscribe yang gagal
const unsigned long REBOOT_WAIT_MS   = 3000;    // waktu agar ack reboot sempat terkirim
const unsigned long WIFI_RESET_HOLD_MS = 5000;  // tahan BOOT selama ini untuk hapus data Wi-Fi
const size_t        BUFFER_CAPACITY  = CONTRACT_BUFFER_MIN_RECORDS;   // 1000 record
const size_t        MAX_INFLIGHT     = 5;       // pesan di antrean library sekaligus
// Watchdog loop(): lebih lama dari kasus terburuk koneksi (DNS + TCP 10 s + TLS 15 s)
const uint32_t      LOOP_WDT_TIMEOUT_MS = 60000;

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
#if MQTT_TLS
// espMqttClientSecure dengan batas waktu TLS yang bisa diatur dan pesan error TLS
class MqttClientTls : public espMqttClientSecure {
 public:
  explicit MqttClientTls(espMqttClientTypes::UseInternalTask t) : espMqttClientSecure(t) {}
  void setTlsTimeouts(uint32_t connectMs, uint32_t handshakeS) {
    _client.client.setConnectionTimeout(connectMs);
    _client.client.setHandshakeTimeout(handshakeS);
  }
  int tlsLastError(char* buf, size_t len) { return _client.client.lastError(buf, len); }
};
MqttClientTls mqtt(espMqttClientTypes::UseInternalTask::NO);
#else
espMqttClient mqtt(espMqttClientTypes::UseInternalTask::NO);
#endif
DHT dht(DHT_PIN, DHT_TYPE);
LiquidCrystal_I2C lcd(LCD_ADDR, LCD_COLS, LCD_ROWS);
Preferences prefs;

uint32_t uptimeSeconds() {
  return (uint32_t)(esp_timer_get_time() / 1000000ULL);
}

void saveConfigToNvs();

// ---------- Diagnostik burn-in (semua sejak boot, dikirim sebagai "d" di telemetri) ----------
uint32_t diagRecords   = 0;         // n: record dibuat
uint32_t diagTlmAcked  = 0;         // ack: record telemetri yang sudah di-ACK broker
uint32_t diagSensorReads = 0;       // sr
uint32_t diagSensorErrors = 0;      // se
volatile uint32_t diagWifiDrops = 0;   // wd: diisi dari task event Wi-Fi
volatile bool wifiHadIp = false;       // Wi-Fi sempat dapat IP (untuk menghitung putus)
uint32_t diagMqttConnects = 0;      // mr = jumlah tersambung - 1
uint32_t diagMinMaxBlock = UINT32_MAX;   // hbm
uint32_t diagLoopMaxMs = 0;         // ltx

// Packet ID telemetri yang belum di-ACK (antrean library dibatasi MAX_INFLIGHT)
const size_t TLM_TRACK = 8;
uint16_t tlmPending[TLM_TRACK] = {0};
size_t tlmPendingCount() {
  size_t c = 0;
  for (size_t i = 0; i < TLM_TRACK; i++) if (tlmPending[i]) c++;
  return c;
}

void tlmTrack(uint16_t id) {
  for (size_t i = 0; i < TLM_TRACK; i++) {
    if (tlmPending[i] == id) return;              // kirim ulang dengan ID yang sama
  }
  for (size_t i = 0; i < TLM_TRACK; i++) {
    if (tlmPending[i] == 0) { tlmPending[i] = id; return; }
  }
}

bool tlmAck(uint16_t id) {
  for (size_t i = 0; i < TLM_TRACK; i++) {
    if (tlmPending[i] == id) { tlmPending[i] = 0; return true; }
  }
  return false;
}

bool endsWith(const char* s, const char* suffix) {
  size_t a = strlen(s), b = strlen(suffix);
  return a >= b && strcmp(s + a - b, suffix) == 0;
}

// Tambahkan "d":{...} sebelum '}' penutup payload telemetri. Hasil di out, 0 bila tidak muat.
size_t addDiagnostics(const char* payload, size_t len, char* out, size_t outSize) {
  if (len < 2 || payload[len - 1] != '}') return 0;
  int rssi = WiFi.status() == WL_CONNECTED ? WiFi.RSSI() : 0;
  // Record yang sedang dikirim masih ada di ring (dibuang setelah publish berhasil)
  uint32_t q = (uint32_t)(ringCount + tlmPendingCount());
  int n = snprintf(out, outSize,
      "%.*s,\"d\":{\"n\":%u,\"ack\":%u,\"ov\":%u,\"q\":%u,\"sr\":%u,\"se\":%u,"
      "\"wd\":%u,\"mr\":%u,\"hf\":%u,\"hm\":%u,\"hbm\":%u,\"rssi\":%d,\"ltx\":%u}}",
      (int)(len - 1), payload,
      (unsigned)diagRecords, (unsigned)diagTlmAcked, (unsigned)droppedCount, (unsigned)q,
      (unsigned)diagSensorReads, (unsigned)diagSensorErrors, (unsigned)diagWifiDrops,
      (unsigned)(diagMqttConnects ? diagMqttConnects - 1 : 0),
      (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getMinFreeHeap(),
      (unsigned)(diagMinMaxBlock == UINT32_MAX ? ESP.getMaxAllocHeap() : diagMinMaxBlock),
      rssi, (unsigned)diagLoopMaxMs);
  return (n > 0 && (size_t)n < outSize && (size_t)n <= CONTRACT_PAYLOAD_MAX_BYTES) ? (size_t)n : 0;
}

// Lapisan platform untuk library IotContract
class EspPlatform : public iotc::Platform {
 public:
  bool lastPublishOk = false;   // hasil publish terakhir (dipakai untuk status online)

  bool publish(const char* topic, const char* payload, size_t len,
               uint8_t qos, bool retain) override {
    if (!mqtt.connected()) return lastPublishOk = false;
    bool isTlm = endsWith(topic, "/tlm");
    static char withDiag[CONTRACT_PAYLOAD_MAX_BYTES + 1];
    if (isTlm) {
      size_t n = addDiagnostics(payload, len, withDiag, sizeof(withDiag));
      if (n) { payload = withDiag; len = n; }      // tidak muat: kirim tanpa "d"
    }
    uint16_t id = mqtt.publish(topic, qos, retain, (const uint8_t*)payload, len);
    if (isTlm && id != 0) tlmTrack(id);
    lastPublishOk = id != 0;
    return lastPublishOk;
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

// Langkah sesi MQTT yang wajib berhasil setelah tersambung (dicoba ulang bila gagal)
bool statusPending = false;          // status online belum terkirim
bool subCmdPending = false;          // subscribe cmd belum terkirim
bool subCfgPending = false;          // subscribe cfg belum terkirim
unsigned long lastSessionTry = 0;

// Coba ulang cepat setelah Wi-Fi putus (diisi dari task event Wi-Fi)
volatile unsigned long wifiDroppedAt = 0;   // 0 = tidak ada coba ulang cepat yang tertunda
volatile bool quickRetryUsed = false;       // coba ulang cepat hanya sekali per sambungan

// ---------- Setup Wi-Fi lewat BLE ----------
char provName[32];                   // nama BLE: PROV_<serial>
volatile bool provActive = false;    // true selama mode setup BLE berjalan
volatile unsigned long provSuccessAt = 0;   // kapan data Wi-Fi dari aplikasi terbukti benar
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
  // Contoh: "SP:24.5 ON  Buf:0". ON hanya setelah status online terkirim ke broker;
  // " .. " = MQTT tersambung tetapi status online belum terkirim.
  const char* net = !mqtt.connected() ? " OFF" : (statusPending ? " .. " : " ON ");
  printLine(3, "SP:" + String(device.value(P_SP), 1) + net +
               " Buf:" + String(ringCount));
}

// ---------- MQTT ----------
// Kirim status online dan subscribe cmd/cfg; yang gagal (mis. heap sedang kurang)
// dicoba lagi tiap SESSION_RETRY_MS dari loop().
void sessionUpkeep(unsigned long now, bool force) {
  if (!mqtt.connected()) return;
  if (!statusPending && !subCmdPending && !subCfgPending) return;
  if (!force && now - lastSessionTry < SESSION_RETRY_MS) return;
  lastSessionTry = now;

  if (statusPending) {
    device.onConnected();                        // status online (retained)
    statusPending = !platform.lastPublishOk;
  }
  if (subCmdPending) subCmdPending = mqtt.subscribe(device.topic(iotc::CMD), TOPIC_CMD_QOS) == 0;
  if (subCfgPending) subCfgPending = mqtt.subscribe(device.topic(iotc::CFG), TOPIC_CFG_QOS) == 0;

  if (statusPending || subCmdPending || subCfgPending) {
    Serial.printf("[MQTT] gagal kirim:%s%s%s, coba lagi (heap blok terbesar %u B)\n",
                  statusPending ? " status" : "", subCmdPending ? " sub-cmd" : "",
                  subCfgPending ? " sub-cfg" : "", (unsigned)ESP.getMaxAllocHeap());
  } else {
    Serial.printf("[MQTT] status online terkirim, subscribe cmd/cfg OK (heap blok terbesar %u B)\n",
                  (unsigned)ESP.getMaxAllocHeap());
  }
}

void onMqttConnect(bool sessionPresent) {
  Serial.printf("MQTT terhubung sebagai %s (buffer: %u record, heap blok terbesar %u B)\n",
                DEVICE_SERIAL, (unsigned)ringCount, (unsigned)ESP.getMaxAllocHeap());
  mqttRetryDelay = CONTRACT_RECONNECT_MIN_MS;
  diagMqttConnects++;
  statusPending = subCmdPending = subCfgPending = true;
  sessionUpkeep(millis(), true);
}

void onMqttDisconnect(espMqttClientTypes::DisconnectReason reason) {
  Serial.printf("MQTT terputus, alasan=%u (heap blok terbesar %u B)\n",
                static_cast<unsigned>(reason), (unsigned)ESP.getMaxAllocHeap());
#if MQTT_TLS
  char err[96];
  if (mqtt.tlsLastError(err, sizeof(err)) != 0) {
    Serial.printf("[TLS] error terakhir: %s\n", err);
  }
#endif
}

void onMqttPublish(uint16_t packetId) {
  ackedCount++;   // broker sudah membalas PUBACK
  if (tlmAck(packetId)) diagTlmAcked++;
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
// Menunggu status online terkirim agar urutan di broker: online dulu, baru telemetri.
void flushBuffer() {
  if (!mqtt.connected() || statusPending) return;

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
  if (!mqtt.connected() || statusPending) return;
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
      quickRetryUsed = false;
      wifiDroppedAt = 0;
      wifiHadIp = true;
      break;
    case ARDUINO_EVENT_WIFI_STA_DISCONNECTED:
      Serial.printf("[WiFi] terputus, reason=%u\n",
                    (unsigned)info.wifi_sta_disconnected.reason);
      if (wifiHadIp) {   // hitung sambungan yang putus, bukan tiap percobaan gagal
        wifiHadIp = false;
        diagWifiDrops = diagWifiDrops + 1;   // volatile: hindari ++ (deprecated)
      }
      // Mis. reason=208 (WIFI_REASON_ASSOC_COMEBACK_TIME_TOO_LONG, router PMF):
      // jadwalkan satu coba ulang cepat, jangan tunggu 10 s.
      if (!provActive && !quickRetryUsed && wifiDroppedAt == 0) {
        unsigned long t = millis();
        wifiDroppedAt = t ? t : 1;
      }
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
    case ARDUINO_EVENT_PROV_CRED_SUCCESS: {
      unsigned long t = millis();
      provSuccessAt = t ? t : 1;
      Serial.println("[Setup] berhasil: tersambung ke Wi-Fi, data disimpan di NVS");
      Serial.println("[Setup] MQTT disambung setelah mode setup BLE selesai");
      break;
    }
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
  unsigned long dropped = wifiDroppedAt;
  bool quick = dropped != 0 && now - dropped >= WIFI_QUICK_RETRY_MS;
  if (!quick && now - lastWifiAttempt < WIFI_RETRY_MS) return;
  if (quick) {
    quickRetryUsed = true;   // berikutnya kembali tiap WIFI_RETRY_MS sampai dapat IP
    wifiDroppedAt = 0;
  }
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
  // Selama mode setup BLE, memori dipakai Bluetooth: tunggu sampai setup selesai
  // (PROV_END). Batas PROV_END_WAIT_MS sejak data Wi-Fi terbukti benar, untuk jaga-jaga.
  if (provActive) {
    unsigned long ok = provSuccessAt;
    if (ok == 0 || now - ok < PROV_END_WAIT_MS) return;
  }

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
void loopBody(unsigned long now);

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
  // WiFi.begin() tidak dipanggil di sini: beginProvision() menyalakan STA dan, bila sudah
  // ada data Wi-Fi, memanggil WiFi.begin() sendiri (core 3.3.7, WiFiProv.cpp).
  WiFi.onEvent(onWifiEvent);
  WiFi.setAutoReconnect(true);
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
    // Kode klaim sengaja tidak dicetak: QR hanya ada di label fisik perangkat.
    Serial.printf("[Setup] belum ada data Wi-Fi. Scan QR di label perangkat dengan aplikasi "
                  "ESP BLE Provisioning (nama BLE %s).\n", provName);
  }
  lastWifiAttempt = millis();

  // Kontrak: client ID dan username = serial; Last Will = status offline (retained)
#if MQTT_TLS
  mqtt.setCACert(EMQX_ROOT_CA);   // verifikasi sertifikat server; SNI = MQTT_HOST
  mqtt.setTlsTimeouts(TLS_CONNECT_TIMEOUT_MS, TLS_HANDSHAKE_TIMEOUT_S);
#endif
  Serial.printf("Broker: %s:%u (%s)\n", MQTT_HOST, (unsigned)MQTT_PORT,
                MQTT_TLS ? "TLS" : "tanpa TLS");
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

  // Watchdog loop(): timeout dipanjangkan dari bawaan 5 s ke LOOP_WDT_TIMEOUT_MS.
  // Idle task CPU0 tetap diawasi seperti bawaan core (sdkconfig: CHECK_IDLE_TASK_CPU0).
  esp_task_wdt_config_t wdtCfg = {};
  wdtCfg.timeout_ms = LOOP_WDT_TIMEOUT_MS;
  wdtCfg.idle_core_mask = (1 << 0);
  wdtCfg.trigger_panic = true;          // macet -> restart, alasan TASK_WDT
  esp_err_t wdtErr = esp_task_wdt_reconfigure(&wdtCfg);
  enableLoopWDT();
  Serial.printf("Watchdog loop(): %u s (%s)\n", (unsigned)(LOOP_WDT_TIMEOUT_MS / 1000),
                wdtErr == ESP_OK ? "OK" : esp_err_to_name(wdtErr));
}

void loop() {
  unsigned long now = millis();
  loopBody(now);
  // ltx: durasi loop() terlama sejak boot (koneksi TLS yang lambat ikut terukur di sini)
  uint32_t took = (uint32_t)(millis() - now);
  if (took > diagLoopMaxMs) diagLoopMaxMs = took;
}

void loopBody(unsigned long now) {
  checkWifiResetButton(now);
  maintainWifi(now);
  maintainMqtt(now);
  mqtt.loop();
  sessionUpkeep(now, false);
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
    diagSensorReads++;
    if (!sensorOk) diagSensorErrors++;
    uint32_t block = ESP.getMaxAllocHeap();
    if (block < diagMinMaxBlock) diagMinMaxBlock = block;   // hbm, dicek tiap pembacaan (2 s)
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
      diagRecords++;
      if (!ringPush(r)) {
        Serial.printf("Buffer penuh, record tertua dibuang (total drop: %u)\n",
                      (unsigned)droppedCount);
      }
      Serial.printf("Rec seq=%u T=%.1f H=%.1f | buf=%u antrean=%u tlm-ack=%u/%u | heap min=%u blok-min=%u | wifi=%d mqtt=%s\n",
                    (unsigned)r.seq, r.temp, r.hum, (unsigned)ringCount,
                    (unsigned)mqtt.queueSize(), (unsigned)diagTlmAcked, (unsigned)diagRecords,
                    (unsigned)ESP.getMinFreeHeap(), (unsigned)diagMinMaxBlock,
                    (int)WiFi.status(),
                    mqtt.connected() ? "ON" : (mqtt.disconnected() ? "OFF" : "CONNECTING"));
    }
  }
}
