# iot-lab: Perangkat Lab dan Hasil Uji Commissioning

Repo ini berisi **perangkat lab** yang dipakai untuk menguji alur commissioning
*"dari pabrik ke tangan klien"*: perangkat IoT dikirim tanpa teknisi, pelanggan cukup scan QR,
memilih Wi-Fi, dan perangkat online sendiri lewat MQTT.

Aturan komunikasi perangkat dan server (topic, format pesan, schema, alat uji conformance) **tidak**
ada di sini, melainkan di repo kontrak:
**[Syar02/iot_commissioning](https://github.com/Syar02/iot_commissioning)** (netral hardware: ESP32 sekarang,
STM32 + LTE nanti). Repo ini adalah satu implementasi kontrak tersebut, beserta bukti ujinya.

Diagram alur 5 tahap ada di folder `diagram/` salinan lokal (file `.jpg` tidak diunggah ke GitHub).

## Isi

| Folder | Isi |
|---|---|
| [`satu-iot/`](satu-iot/) | Monitor suhu dan kelembapan `TMP-LAB-00001` (ESP32 + DHT22 + LCD 20x4), firmware **1.2.0** dengan setup Wi-Fi lewat Bluetooth. Lihat [README-nya](satu-iot/README.md). |
| [`dua-iot/`](dua-iot/) | Monitor cahaya `LUX-LAB-00002` (ESP32 + BH1750 + LCD 16x2), firmware **1.1.0** (Wi-Fi masih dari `secrets.h`) |
| [`broker/`](broker/) | Config Mosquitto lab (`mosquitto.conf`, `acl` per perangkat dengan pola `dev/%u/...`). File `passwd` tidak disertakan. |
| `diagram/` (lokal saja) | Diagram alur 5 tahap, tidak diunggah: versi sederhana, pabrik-ke-klien, dan teknis rinci (v1 dan v2 netral hardware) |

## Status

| Tahap | `satu-iot` (TMP) | `dua-iot` (LUX) |
|---|---|---|
| 1. Produksi (kredensial, label QR) | Sebagian: kredensial masih di `secrets.h`; label QR dibuat oleh `produksi/buat_label.py` | Belum |
| 2. Mode setup BLE saat belum ada Wi-Fi | Lulus uji hardware (2026-12-11) | Belum (rencana) |
| 3. Klaim ke akun (`POST /claims`) | Belum ada backend | Belum ada backend |
| 4. Setup Wi-Fi lewat BLE (PoP = kode klaim) | Lulus uji hardware (2026-12-11) | Belum (rencana) |
| 5. Online MQTT | Lulus conformance 12/12 (fw 1.1.0); conformance 1.2.0 belum | Lulus conformance 12/12 (fw 1.1.0) |

Untuk sementara, setup Wi-Fi memakai aplikasi **ESP BLE Provisioning** dari Espressif. Aplikasi ini adalah
alat uji sisi perangkat dan akan diganti aplikasi sendiri setelah backend klaim siap. Alasannya ada di
[`satu-iot/README.md`](satu-iot/README.md).

## Lingkungan lab

| Komponen | Nilai |
|---|---|
| Broker | Mosquitto 2.1.4 (Windows), port **1884** MQTT dan **9002** WebSocket, tanpa TLS (produksi: 8883 + TLS) |
| Dashboard | HTML statis di `C:\mosquitto\www`, disajikan di port 8080 (`satu-iot/dashboard/start-dashboard.bat`) |
| Build firmware | Arduino IDE, core esp32 **3.3.7**, board ESP32 Dev Module. `satu-iot` wajib Partition Scheme **Minimal SPIFFS**. |

Menjalankan broker (dari WSL):

```bash
"/mnt/c/Program Files/mosquitto/mosquitto.exe" -c 'C:\mosquitto\config\mosquitto.conf' -v
```

## Aturan repo

- **Jangan commit `secrets.h`**: isinya password MQTT dan kode klaim. Salin dari `secrets.example.h`.
  Hal yang sama berlaku untuk `produksi/label-*.png` (QR berisi kode klaim) dan `broker/passwd`.
  Semuanya sudah ada di `.gitignore`.
- Sebelum mengubah firmware, simpan versi lama di `arsip/` perangkat tersebut (`fw-<versi>.ino.txt`).
- Nama folder perangkat harus sama dengan nama file `.ino` (aturan Arduino IDE), mis. `satu-iot/satu-iot.ino`.
