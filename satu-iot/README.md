# satu IoT: Monitor Suhu dan Kelembapan (TMP-LAB-00001)

Perangkat lab pertama untuk alur **"dari pabrik ke tangan klien"**: perangkat dikirim tanpa teknisi,
pelanggan cukup **scan QR, pilih Wi-Fi, ketik password Wi-Fi**, lalu perangkat online sendiri.

| | |
|---|---|
| Hardware | ESP32 DevKit 38 pin + DHT22 + LCD 20x4 I2C |
| Serial | `TMP-LAB-00001` (produk `TMP`) |
| Firmware | **1.2.1** (setup Wi-Fi lewat Bluetooth) |
| Kontrak | Kontrak Perangkat-Server v1, repo [iot-contract](https://github.com/Syar02/iot_commissioning) |
| Status | Setup Wi-Fi lewat BLE **lulus uji di hardware** (1.2.0: 2026-12-11; 1.2.1: 2026-12-14, 4/4); conformance 1.2.1 lulus 12/12 (2026-12-14) |

> Video demo: *(tautan menyusul, lihat [dokumentasi/daftar-shot-video.md](dokumentasi/daftar-shot-video.md))*

---

## Posisi dalam alur 5 tahap

Diagram: `diagram/alur-pabrik-ke-klien-v2.jpg` di root repo (salinan lokal saja, tidak diunggah).

| Tahap | Status di perangkat ini |
|---|---|
| 1. Produksi: serial, password MQTT, kode klaim diisi; label QR ditempel | **Sebagian.** Kredensial masih ditanam saat compile (`secrets.h`), belum diisi ke NVS di pabrik. Label QR dibuat dengan `produksi/buat_label.py`. |
| 2. Dinyalakan: belum ada Wi-Fi, masuk mode setup BLE | **Jalan** (1.2.0) |
| 3. Klaim: scan QR di aplikasi, `POST /claims` ke backend | **Belum ada.** Backend dan aplikasi sendiri belum dibuat. |
| 4. Setup Wi-Fi lewat BLE, dikunci kode klaim (PoP) | **Jalan** (1.2.0), memakai aplikasi Espressif sebagai pengganti sementara |
| 5. Online: login MQTT, kirim data | **Jalan.** Lulus conformance di 1.1.0 dan 1.2.0 (T01–T13). |

---

## Cara setup Wi-Fi (sisi pengguna)

Yang dibutuhkan: ponsel dengan aplikasi **ESP BLE Provisioning** (Espressif Systems), tersedia di
[App Store](https://apps.apple.com/app/id1473590141) dan Google Play (`com.espressif.provble`).
Bluetooth dan izin Bluetooth untuk aplikasi harus aktif (Android juga butuh Lokasi).

1. **Colok perangkat.** Jika belum ada data Wi-Fi, LCD menampilkan:
   ```
   == SETUP WIFI BLE ==
   App: ESP BLE Prov
   PROV_TMP-LAB-00001
   Suhu: 26.8 C
   ```
   <!-- ![LCD mode setup](dokumentasi/gambar/01-lcd-mode-setup.jpg) -->
2. **Buka aplikasi → Provision Device → scan QR** di label perangkat.
   <!-- ![Scan QR](dokumentasi/gambar/02-app-scan-qr.jpg) -->
3. **Pilih Wi-Fi 2,4 GHz** (ESP32 tidak mendukung 5 GHz), ketik password, lalu **Provision**.
   <!-- ![Pilih Wi-Fi](dokumentasi/gambar/03-app-pilih-wifi.jpg) -->
4. Tunggu sekitar 10 detik. LCD kembali ke tampilan suhu dengan status **`ON`** di baris 4.
   <!-- ![LCD online](dokumentasi/gambar/04-lcd-online.jpg) -->

**Ganti Wi-Fi:** tahan tombol **BOOT** sekitar 5 detik. LCD menghitung mundur `Reset WiFi dlm … s` lalu
`Data WiFi dihapus...`. Lepas tombol; perangkat restart ke mode setup.

Pengukuran tetap berjalan selama setup atau saat Wi-Fi putus. Data disimpan di buffer RAM
(maks. 1000 record) dan dikirim setelah online. Buffer hilang jika listrik dicabut.


### Kenapa masih memakai aplikasi Espressif

Untuk tahap ini, setup Wi-Fi masih memakai aplikasi **ESP BLE Provisioning** dari Espressif, bukan aplikasi milik kita. Ini disengaja dan bersifat sementara. Yang sedang divalidasi adalah sisi perangkat (mode setup BLE, PoP dari kode klaim, penyimpanan Wi-Fi di NVS, ganti Wi-Fi lewat tombol BOOT). Dengan aplikasi acuan dari pembuat protokolnya sendiri, setiap kegagalan bisa langsung dipastikan berasal dari firmware atau hardware, bukan dari aplikasi. Selain itu, aplikasi sendiri baru bermanfaat setelah tahap klaim (backend `POST /api/v1/claims` dan akun pelanggan) tersedia. Tidak ada pekerjaan yang terbuang: firmware memakai protokol provisioning resmi ESP-IDF, sehingga aplikasi kita nanti cukup memakai library resmi Espressif yang sama (`esp-idf-provisioning-android`/`-ios`, Apache 2.0) tanpa menulis ulang firmware. Aplikasi Espressif tidak akan dipakai di produk jadi karena tidak mendukung klaim perangkat ke akun, mewajibkan format QR JSON miliknya (bukan URL klaim `https://<domain>/c?s=…&k=…`), dan menampilkan merek pihak lain kepada pelanggan.

---

## Build dan upload firmware (sisi pengembang)

### Pengaturan Arduino IDE (wajib)

| Menu | Nilai | Alasan |
|---|---|---|
| Board | ESP32 Dev Module | core esp32 **3.3.7** |
| **Partition Scheme** | **Minimal SPIFFS (1.9MB APP with OTA/190KB SPIFFS)** | Firmware dengan Bluetooth sekitar 1,80 MB. Partisi default 1,2 MB menghasilkan *"Sketch too big"*. |
| **Erase All Flash Before Sketch Upload** | **Disabled** | Agar data Wi-Fi, setpoint, dan konfigurasi di NVS tidak terhapus |
| Core Debug Level | Error (disarankan saat uji) | Agar error Bluetooth/Wi-Fi dari core terlihat di Serial Monitor. Jangan pakai "Info": level itu mencetak kode klaim. |

Pengaturan Partition Scheme bisa kembali ke default setelah Arduino IDE dibuka ulang, jadi periksa sebelum upload.

### Library

- DHT sensor library (Adafruit) + Adafruit Unified Sensor
- LiquidCrystal I2C
- espMqttClient (Bert Melis) + Async TCP (ESP32Async)
- ArduinoJson 7
- IotContract: salin `firmware/arduino/IotContract` dari repo iot-contract ke `Documents/Arduino/libraries/`
- WiFiProv: bawaan core esp32

### Kredensial

Salin `secrets.example.h` menjadi `secrets.h`, lalu isi `DEVICE_SERIAL`, `MQTT_PASS`, dan `CLAIM_CODE`.
**`secrets.h` dan label QR (`produksi/label-*.png`) tidak boleh di-commit**: keduanya berisi kode klaim.
Sejak 1.2.0, SSID/password Wi-Fi tidak lagi dibaca dari `secrets.h`.

### Membuat label QR

```bash
/usr/bin/python3 produksi/buat_label.py secrets.h produksi/label-TMP-LAB-00001.png
# dua-iot (dari root repo), argumen ke-3 = judul di label:
/usr/bin/python3 satu-iot/produksi/buat_label.py dua-iot/secrets.h dua-iot/produksi/label-LUX-LAB-00002.png "Monitor Cahaya"
```

Butuh modul `qrcode` dan Pillow. Per 2026-12-16 `/usr/bin/python3` belum punya `qrcode`; label LUX dibuat dengan
venv sementara (`/usr/bin/python3 -m venv <folder>` lalu `pip install qrcode Pillow`). Isi QR tidak dicetak ke layar
karena memuat kode klaim.

Isi QR saat ini memakai format aplikasi Espressif (`{"ver":"v1","name":"PROV_<serial>","pop":"<kode klaim>","transport":"ble"}`).
Di produk jadi, isi QR diganti URL klaim `https://<domain>/c?s=<serial>&k=<kode>`.

### Wiring

| Komponen | Pin ESP32 |
|---|---|
| DHT22 DATA | GPIO 4 (pull-up 10k ke 3V3 jika modul belum punya) |
| DHT22 VCC / GND | 3V3 / GND |
| LCD SDA / SCL | GPIO 21 / GPIO 22 |
| LCD VCC / GND | VIN (5V) / GND |
| Tombol ganti Wi-Fi | GPIO 0 (tombol BOOT bawaan DevKit) |

---

## Komunikasi

Perangkat bicara **MQTT** ke broker (lab: `192.168.1.8:1884`, tanpa TLS; produksi direncanakan 8883 + TLS).
Client ID dan username = serial. Topic mengikuti kontrak v1:

| Topic | Isi |
|---|---|
| `dev/TMP-LAB-00001/tlm` | Telemetri `temp`, `hum` setiap `rec_int` detik (default 10) |
| `dev/TMP-LAB-00001/sta` | Status `online`/`offline` (retained, Last Will) |
| `dev/TMP-LAB-00001/evt` | Event: `sensor_error`, `sensor_ok`, `buffer_overflow`, `cfg_rejected` |
| `dev/TMP-LAB-00001/cmd`, `/ack` | Perintah `ping`, `set`, `reboot` dan balasannya |
| `dev/TMP-LAB-00001/cfg` | Konfigurasi retained (`sp`, `rec_int`) |

Rincian format pesan ada di repo iot-contract (`schemas/`, `registry/`).

---

## Hasil uji firmware 1.2.0 (2026-12-11)

Broker lab Mosquitto 2.1.4, Wi-Fi rumah 2,4 GHz, ponsel iPhone dan Android.

| Uji | Hasil | Bukti |
|---|---|---|
| Boot pertama memakai Wi-Fi lama dari NVS (tanpa `secrets.h`) | Lulus | `[WiFi] data tersimpan ditemukan, menghubungkan ke "…"` |
| Tahan BOOT 5 detik → data Wi-Fi terhapus → mode setup | Lulus | LCD `== SETUP WIFI BLE ==`, QR tercetak |
| Setup Wi-Fi lewat aplikasi ESP BLE Provisioning (PoP = kode klaim) | Lulus | `[Setup] berhasil: tersambung ke Wi-Fi, data disimpan di NVS` |
| Online MQTT setelah setup | Lulus | `MQTT terhubung` sekitar 7 detik setelah data Wi-Fi diterima |
| Bluetooth berhenti setelah setup selesai | Lulus | `[Setup] mode setup BLE selesai` |
| Data selama offline terkirim setelah online | Lulus | 7 record di buffer terkirim (`acked=8`), `seq` berurutan |
| Conformance T01–T14 | Lulus (2026-12-14) | Lihat bagian berikut |

Potongan log (kode klaim dihapus):

```
[Setup] data Wi-Fi diterima, SSID: <nama Wi-Fi>
[WiFi] tersambung ke AP, menunggu IP...
[WiFi] dapat IP: 192.168.1.73
[Setup] berhasil: tersambung ke Wi-Fi, data disimpan di NVS
Menghubungkan MQTT... (jika gagal, coba lagi dalam 4 detik)
MQTT terhubung sebagai TMP-LAB-00001 (buffer: 7 record)
[Setup] mode setup BLE selesai
Rec seq=8 T=26.9 H=55.5 | buf=1 antrean=0 acked=8 | wifi=3 mqtt=ON
```

### Uji lanjutan 1.2.0 (2026-12-14)

Broker lab di `192.168.1.8:1884`, Wi-Fi kantor 2,4 GHz, iPad (nRF Connect + ESP BLE Provisioning).

| Uji | Hasil | Bukti |
|---|---|---|
| Conformance T01–T12, `--test-cfg` | Lulus 12/12 | `conformance.py` kode keluar 0; T11 (`EXPIRED`) ikut lolos karena jam sudah sinkron |
| T13 LWT (daya dicabut) | Lulus | status `offline` retained, sesuai schema |
| T14 event | Dilewati | tidak ada event selama uji (wajar) |
| Tahan BOOT 5 s → mode setup → BLE terlihat → setup Wi-Fi | Lulus **2/2** | `PROV_TMP-LAB-00001` terlihat di nRF Connect (service `021A9004-…`), provisioning berhasil. Target 5 kali belum tercapai. |
| Status `online` di `dev/<serial>/sta` setelah setup BLE | **Gagal (bug)** | Boot 27–29: telemetri masuk dan LCD `ON`, tetapi tidak ada satu pun `online`; status retained tertinggal `offline`. Setelah tekan EN tanpa BLE (boot 30), `online` terkirim normal. |

**Penyebab bug status (dari kode sumber, belum dibuktikan dengan log heap):** setelah setup, MQTT tersambung
saat BLE (Bluedroid) masih aktif. espMqttClient 1.7.3 tidak membuat paket jika blok heap terbesar di bawah
16 KB (`EMC_MIN_FREE_MEMORY`, `Packets/Packet.cpp`), dan `onConnect` hanya mencoba sekali tanpa cek hasil.
Subscribe `cmd`/`cfg` di `onConnect` memakai jalur yang sama, jadi kemungkinan ikut gagal. Telemetri tetap masuk
karena dikirim ulang dari buffer. Diperbaiki di 1.2.1.

## Hasil uji firmware 1.2.1 (2026-12-14)

Lingkungan sama dengan uji lanjutan 1.2.0. Status dicatat dengan `mosquitto_sub` (topic `sta`/`evt`, dengan waktu).

| Uji | Hasil | Bukti |
|---|---|---|
| Boot normal (Wi-Fi tersimpan) setelah upload | Lulus | `online` boot 31 `fw 1.2.1` di detik yang sama dengan Last Will boot 30; telemetri sesudahnya |
| Tahan BOOT 5 s → setup BLE → status `online` | Lulus **4/4** | boot 32, 33, 34: `online` (`reset SOFTWARE`) 1–18 s setelah `offline` sebelumnya. Di 1.2.0: 0/2. |
| BOOT → mode setup → cabut-colok → setup BLE | Lulus | boot 35 (mode setup, tanpa MQTT) → boot 36 `online` (`reset POWERON`) |
| Conformance T01–T12, `--test-cfg`, tepat setelah setup BLE (boot 36) | Lulus 12/12 | kode keluar 0. T03–T12 lolos, jadi subscribe `cmd`/`cfg` juga berhasil setelah setup BLE. |
| T13 LWT | Tidak diulang | Mekanisme Last Will tidak berubah; `offline` terlihat benar di setiap percobaan |

Belum diamati karena log Serial tidak disimpan: angka heap di baris `MQTT terhubung` / `[MQTT] status online terkirim`
(bukti akhir penyebab bug 1.2.0), hilangnya `E wifi:sta is connecting`, dan coba ulang 2 s setelah `reason=208`.
Target uji BOOT 5 kali: data broker menunjukkan 4 siklus.

---

## Pemecahan masalah

| Gejala | Penyebab | Solusi |
|---|---|---|
| `Sketch too big` (sekitar 137%) | Partition Scheme kembali ke default 1,2 MB | Pilih **Minimal SPIFFS**, lalu compile ulang (sekitar 91%) |
| LCD `OFF` terus, Wi-Fi sudah dapat IP | Broker belum berjalan | Nyalakan broker. Perangkat mencoba ulang dengan jeda yang naik sampai 300 s (±20%), jadi tekan **EN** agar langsung mencoba. |
| Aplikasi: *No device found* / *Device could not be scanned*, daftar "I don't have a QR code" kosong | ESP32 tidak memancarkan Bluetooth | Pastikan LCD dalam mode setup. Set Core Debug Level = Error, upload ulang, lalu cari error `BT`/`BLE` di Serial Monitor. Cek dengan nRF Connect. |
| Log `[WiFi] terputus, reason=208` | Router dengan PMF (802.11w) masih mencatat sesi lama sebelum reset (`WIFI_REASON_ASSOC_COMEBACK_TIME_TOO_LONG`) | Tidak perlu tindakan. Sejak 1.2.1 coba ulang pertama 2 s, berikutnya tiap 10 s (1.2.0: tiap 10 s). |
| Log `E wifi:sta is connecting, cannot set config` (fw 1.2.0) | `WiFi.begin()` dipanggil dua kali saat boot | Kosmetik, tidak berdampak. Dihapus di 1.2.1. |
| LCD `OFF`, log `MQTT terputus, alasan=7` berulang | Broker mati, atau IP PC berubah sehingga tidak sama dengan `MQTT_HOST` | Nyalakan broker. Jalankan `broker/cek-ip-broker.sh` (dari WSL): skrip menunjukkan apakah broker jalan dan IP PC masih sama dengan firmware. Setup Wi-Fi ulang tidak perlu. |
| `[Setup] gagal: password Wi-Fi salah` | Password salah | Kirim ulang dari aplikasi; tidak perlu restart perangkat |
| LCD `ON` dan telemetri masuk, tetapi dashboard/status `sta` tetap `offline` (fw 1.2.0, tepat setelah setup BLE) | Status `online` gagal dikirim saat BLE masih aktif (memori) | Tekan **EN** sekali, atau upload 1.2.1 (sudah diperbaiki). |
| LCD baris 4 menampilkan ` .. ` lama (fw 1.2.1) | MQTT tersambung tetapi status `online` belum terkirim | Lihat log `[MQTT] gagal kirim: …` dan angka heap-nya. Firmware mencoba ulang tiap 1 s. |

---

## Catatan terbuka

1. **Bluetooth tidak memancar di percobaan pertama** (2026-12-11, masuk mode setup lewat tombol BOOT). Percobaan kedua,
   setelah upload ulang, berhasil. Penyebabnya belum diketahui. Sejak itu tidak muncul lagi dalam 6 percobaan
   (1.2.0: 2/2, 1.2.1: 4/4, tanpa upload ulang). Dipantau; jika muncul lagi, cek nRF Connect sebelum menekan EN.
2. **Kode klaim TMP-LAB-00001 sudah terlihat** di catatan uji dan screenshot lama, jadi harus diganti (kode baru + label baru).
   Sejak 1.2.1 kode klaim tidak lagi dicetak ke Serial; QR hanya di label fisik.
3. **Bukti penyebab bug status 1.2.0** (heap < 16 KB saat BLE aktif) belum diambil dari log Serial 1.2.1. Perbaikannya
   sudah terbukti (4/4), jadi ini hanya untuk melengkapi catatan.
4. **Alamat broker ditanam di firmware** (`MQTT_HOST` = `192.168.1.8`; pada 2026-12-14 berubah dua kali: `.25` → `.30` → `.8`).
   Tidak ada akses admin router, jadi IP PC tidak bisa direservasi dan bisa berubah setelah PC mati lama; cek dengan
   `broker/cek-ip-broker.sh` dan upload ulang bila berubah. Rencana berikutnya: cari broker lewat mDNS (nama PC) agar tidak perlu upload ulang.
   Untuk produksi, gunakan nama domain (bersama TLS 8883), bukan IP lokal.

---

## Riwayat versi

| Versi | Perubahan |
|---|---|
| 1.3.0 | Diuji 2026-12-16 di broker cloud EMQX: online, BOOT 3/3, data utuh (temuan BLE dan heap di [PROGRESS.md](../PROGRESS.md#temuan-dan-perbaikan)). Broker dipilih di `secrets.h` (`MQTT_HOST/PORT/TLS`); TLS dengan root CA `emqx_ca.h`, batas waktu sambung 10 s dan handshake 15 s; diagnostik `d` di telemetri untuk burn-in; watchdog `loop()` 60 s. Lihat [burnin/SKEMA.md](../burnin/SKEMA.md). |
| 1.2.1 | Diuji 2026-12-14: setup BLE 4/4 dengan status `online`, conformance 12/12. Perbaikan status `online` setelah setup BLE (MQTT disambung setelah BLE selesai; status dan subscribe dicoba ulang; heap dicatat di log); LCD `ON` hanya setelah status terkirim (`..` = menunggu); `WiFi.begin()` ganda dihapus; coba ulang Wi-Fi 2 s setelah putus; kode klaim/QR tidak lagi dicetak ke Serial; `WIFI_SSID/PASS` dihapus dari `secrets.example.h` |
| 1.2.0 | Setup Wi-Fi lewat BLE (WiFiProv, security 1, PoP = kode klaim, nama `PROV_<serial>`); tombol BOOT 5 detik untuk ganti Wi-Fi; wajib Partition Scheme Minimal SPIFFS |
| 1.1.0 | Mengikuti kontrak v1 lewat library IotContract (topic `dev/<serial>/…`); Wi-Fi dari `secrets.h`. Lulus conformance 12/12 dan uji LWT. |
| 1.0.0 | Versi awal (topic lama). Lihat `arsip/fw-1.0.0.ino.txt`. |

Firmware versi lama disimpan di `arsip/`.
