# satu IoT: Monitor Suhu dan Kelembapan (TMP-LAB-00001)

Perangkat lab pertama untuk alur **"dari pabrik ke tangan klien"**: perangkat dikirim tanpa teknisi,
pelanggan cukup **scan QR, pilih Wi-Fi, ketik password Wi-Fi**, lalu perangkat online sendiri.

| | |
|---|---|
| Hardware | ESP32 DevKit 38 pin + DHT22 + LCD 20x4 I2C |
| Serial | `TMP-LAB-00001` (produk `TMP`) |
| Firmware | **1.2.0** (setup Wi-Fi lewat Bluetooth) |
| Kontrak | Kontrak Perangkat-Server v1, repo [iot-contract](https://github.com/Syar02/iot_commissioning) |
| Status | Setup Wi-Fi lewat BLE **lulus uji di hardware** (2026-12-11); conformance 1.2.0 belum dijalankan |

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
| 5. Online: login MQTT, kirim data | **Jalan.** Lulus conformance 12/12 di 1.1.0. |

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
```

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

Perangkat bicara **MQTT** ke broker (lab: `192.168.1.25:1884`, tanpa TLS; produksi direncanakan 8883 + TLS).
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
| Conformance T01–T14 | **Belum** | |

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

---

## Pemecahan masalah

| Gejala | Penyebab | Solusi |
|---|---|---|
| `Sketch too big` (sekitar 137%) | Partition Scheme kembali ke default 1,2 MB | Pilih **Minimal SPIFFS**, lalu compile ulang (sekitar 91%) |
| LCD `OFF` terus, Wi-Fi sudah dapat IP | Broker belum berjalan | Nyalakan broker. Perangkat mencoba ulang dengan jeda yang naik sampai 300 s (±20%), jadi tekan **EN** agar langsung mencoba. |
| Aplikasi: *No device found* / *Device could not be scanned*, daftar "I don't have a QR code" kosong | ESP32 tidak memancarkan Bluetooth | Pastikan LCD dalam mode setup. Set Core Debug Level = Error, upload ulang, lalu cari error `BT`/`BLE` di Serial Monitor. Cek dengan nRF Connect. |
| Log `[WiFi] terputus, reason=208` | Router dengan PMF (802.11w) masih mencatat sesi lama sebelum reset | Tidak perlu tindakan. Firmware mencoba ulang tiap 10 s dan tersambung. |
| Log `E wifi:sta is connecting, cannot set config` | `WiFi.begin()` dipanggil dua kali saat boot | Kosmetik, tidak berdampak. Akan dirapikan di 1.2.1. |
| `[Setup] gagal: password Wi-Fi salah` | Password salah | Kirim ulang dari aplikasi; tidak perlu restart perangkat |

---

## Catatan terbuka

1. **Bluetooth tidak memancar di percobaan pertama** (masuk mode setup lewat tombol BOOT). Percobaan kedua,
   setelah upload ulang, berhasil. Penyebabnya belum diketahui. Uji ulang lewat tombol BOOT beberapa kali sebelum dianggap stabil.
2. **Kode klaim tercetak di Serial Monitor** (QR dan URL). Untuk produksi, jangan cetak PoP; QR hanya ada di label fisik.
   Kode klaim TMP-LAB-00001 sudah terlihat di catatan uji, jadi ganti saat pindah ke pengisian NVS.
3. **Kandidat 1.2.1:** hapus `WiFi.begin()` ganda; coba ulang lebih cepat (sekitar 2 s) setelah `reason=208`;
   sembunyikan PoP dari log.
4. **Conformance** 1.2.0 untuk `TMP-LAB-00001` belum dijalankan.
5. `secrets.example.h` masih memuat `WIFI_SSID`/`WIFI_PASS` (sudah diberi keterangan tidak dipakai sejak 1.2.0); bisa dihapus di 1.2.1.

---

## Riwayat versi

| Versi | Perubahan |
|---|---|
| 1.2.0 | Setup Wi-Fi lewat BLE (WiFiProv, security 1, PoP = kode klaim, nama `PROV_<serial>`); tombol BOOT 5 detik untuk ganti Wi-Fi; wajib Partition Scheme Minimal SPIFFS |
| 1.1.0 | Mengikuti kontrak v1 lewat library IotContract (topic `dev/<serial>/…`); Wi-Fi dari `secrets.h`. Lulus conformance 12/12 dan uji LWT. |
| 1.0.0 | Versi awal (topic lama). Lihat `arsip/fw-1.0.0.ino.txt`. |

Firmware versi lama disimpan di `arsip/`.
