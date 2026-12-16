# iot-lab: Perangkat Lab dan Hasil Uji Commissioning

Repo ini berisi **perangkat lab** yang dipakai untuk menguji alur commissioning
*"dari pabrik ke tangan klien"*: perangkat IoT dikirim tanpa teknisi, pelanggan cukup scan QR,
memilih Wi-Fi, dan perangkat online sendiri lewat MQTT.

Aturan komunikasi perangkat dan server (topic, format pesan, schema, alat uji conformance) **tidak**
ada di sini, melainkan di repo kontrak:
**[Syar02/iot_commissioning](https://github.com/Syar02/iot_commissioning)** (netral hardware: ESP32 sekarang,
STM32 + LTE nanti). Repo ini adalah satu implementasi kontrak tersebut, beserta bukti ujinya.

Diagram alur 5 tahap ada di folder `diagram/` salinan lokal (file `.jpg` tidak diunggah ke GitHub).

Progres terbaru: **[PROGRESS.md](PROGRESS.md)**. Dashboard online: **<https://syar02.github.io/dashboard/>**.

## Isi

| Folder | Isi |
|---|---|
| [`satu-iot/`](satu-iot/) | Monitor suhu dan kelembapan `TMP-LAB-00001` (ESP32 + DHT22 + LCD 20x4), firmware **1.3.0** (setup Wi-Fi lewat Bluetooth, broker cloud TLS, diagnostik burn-in). Lihat [README-nya](satu-iot/README.md). |
| [`dua-iot/`](dua-iot/) | Monitor cahaya `LUX-LAB-00002` (ESP32 + BH1750 + LCD 16x2), firmware **1.3.0**, pola sama dengan satu-iot 1.3.0. QR di `dua-iot/produksi/label-*.png` (lokal saja). |
| [`broker/`](broker/) | Root CA broker cloud (`emqxsl-ca.crt`), config Mosquitto lab (`mosquitto.conf`, `acl` per perangkat dengan pola `dev/%u/...`), dan `cek-ip-broker.sh` untuk mode lab. File `passwd` tidak disertakan. |
| [`burnin/`](burnin/) | Rencana uji ketahanan 72 jam sebelum kirim ([SKEMA.md](burnin/SKEMA.md)). Belum dijalankan. |
| `diagram/` (lokal saja) | Diagram alur 5 tahap, tidak diunggah: versi sederhana, pabrik-ke-klien, dan teknis rinci (v1 dan v2 netral hardware) |

## Status

| Tahap | `satu-iot` (TMP) | `dua-iot` (LUX) |
|---|---|---|
| 1. Produksi (kredensial, label QR) | Sebagian: kredensial masih di `secrets.h`; label QR dibuat oleh `produksi/buat_label.py` | Sebagian: sama dengan satu-iot; kode klaim dan label `label-LUX-LAB-00002.png` dibuat 2026-12-16 |
| 2. Mode setup BLE saat belum ada Wi-Fi | Lulus uji hardware (2026-12-11) | Lulus uji hardware (fw 1.2.0, 2026-12-16) |
| 3. Klaim ke akun (`POST /claims`) | Belum ada backend | Belum ada backend |
| 4. Setup Wi-Fi lewat BLE (PoP = kode klaim) | Lulus uji hardware (2026-12-11) | Lulus 3/3 dengan status `online` (fw 1.2.0, 2026-12-16); Wi-Fi lama dari fw 1.1.0 ikut terpakai setelah upgrade |
| 5. Online MQTT | Lulus conformance T01–T13 (fw 1.2.0) dan T01–T12 (fw 1.2.1), 2026-12-14. Bug status `online` setelah setup BLE di 1.2.0 sudah diperbaiki di 1.2.1. | Lulus conformance 12/12 (fw 1.1.0 dan fw 1.2.0, 2026-12-16, dijalankan tepat setelah setup BLE) |
| 5b. Online MQTT di broker cloud (fw 1.3.0, TLS) | Online, BOOT 3/3, data utuh (2026-12-16). Conformance cloud belum. | Online, BOOT 3/3, conformance cloud 12/12 (2026-12-16) |

Untuk sementara, setup Wi-Fi memakai aplikasi **ESP BLE Provisioning** dari Espressif. Aplikasi ini adalah
alat uji sisi perangkat dan akan diganti aplikasi sendiri setelah backend klaim siap. Alasannya ada di
[`satu-iot/README.md`](satu-iot/README.md).

## Lingkungan lab

| Komponen | Nilai |
|---|---|
| Broker (utama, sejak fw 1.3.0) | **EMQX Cloud Serverless**, port **8883** MQTT TLS dan **8084** WebSocket TLS (`/mqtt`). Alamat dan password di `secrets.h`. Tidak bergantung pada PC lab. |
| Dashboard (utama) | <https://syar02.github.io/dashboard/> (repo [Syar02/dashboard](https://github.com/Syar02/dashboard)), masuk dengan akun `dashboard` |
| Broker lab (cadangan) | Mosquitto 2.1.4 (Windows), port **1884** MQTT dan **9002** WebSocket, tanpa TLS. Dipakai bila `secrets.h` diisi blok lab (`MQTT_TLS 0`). |
| Dashboard lab | HTML statis di `C:\mosquitto\www`, disajikan di port 8080 (`satu-iot/dashboard/start-dashboard.bat`) |
| Build firmware | Arduino IDE, core esp32 **3.3.7**, board ESP32 Dev Module. `satu-iot` wajib Partition Scheme **Minimal SPIFFS**. |

Menjalankan broker lab (hanya untuk mode lab, dari WSL):

```bash
"/mnt/c/Program Files/mosquitto/mosquitto.exe" -c 'C:\mosquitto\config\mosquitto.conf' -v
```

### Setelah PC dinyalakan ulang (mode lab saja)

Dengan broker cloud, langkah ini tidak diperlukan. Untuk mode lab: broker tidak menyala otomatis, dan IP PC bisa berubah (tidak ada reservasi DHCP). Jalankan dari WSL:

```bash
broker/cek-ip-broker.sh
```

- **IP sama:** cukup nyalakan broker (perintah di atas), lalu tekan EN di ESP32.
- **IP berbeda:** jalankan `broker/cek-ip-broker.sh --perbarui` (memperbarui dashboard lab dan README), lalu ubah
  `MQTT_HOST` di blok lab `secrets.h` sendiri (sejak 1.3.0 skrip tidak menyentuh `secrets.h`), buka ulang sketch, dan upload ulang. Wi-Fi tersimpan di NVS, jadi setup Bluetooth tidak perlu diulang.

## Aturan repo

- **Jangan commit `secrets.h`**: isinya password MQTT dan kode klaim. Salin dari `secrets.example.h`.
  Hal yang sama berlaku untuk `produksi/label-*.png` (QR berisi kode klaim) dan `broker/passwd`.
  Semuanya sudah ada di `.gitignore`. `emqx_ca.h` dan `broker/emqxsl-ca.crt` boleh di-commit (sertifikat publik).
- Sebelum mengubah firmware, simpan versi lama di `arsip/` perangkat tersebut (`fw-<versi>.ino.txt`).
- Nama folder perangkat harus sama dengan nama file `.ino` (aturan Arduino IDE), mis. `satu-iot/satu-iot.ino`.
