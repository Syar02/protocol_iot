# Skema Burn-in 72 Jam: ESP32 (Pre-shipment QA)

Status: **draf skema, belum dijalankan** (disusun 2026-12-16). Angka kriteria
masih usulan. Keputusan yang masih terbuka ada di bagian 12.

## 1. Tujuan dan lingkup

Menjalankan unit ESP32 terus-menerus selama **minimal 72 jam** sebelum dikirim,
untuk mendeteksi kegagalan dini: reboot tak terduga, hang, masalah panas, dan
penurunan kualitas komunikasi atau sensor. Burn-in dilakukan **setelah** pre-flash
firmware dan pelabelan QR, dan **memakai firmware yang akan dikirim**. Unit yang
lulus langsung siap kirim tanpa flash ulang.

Unit uji coba alur (tahap pertama):

| Serial (= ID di QR) | Perangkat | Antarmuka yang ikut teruji |
|---|---|---|
| `TMP-LAB-00001` | ESP32 + DHT22 + LCD 20x4 | I2C (LCD), single-wire DHT22 |
| `LUX-LAB-00002` | ESP32 + BH1750 + LCD 16x2 | I2C (BH1750, LCD) |

- DHT22 memakai protokol satu kabel miliknya sendiri, **bukan** 1-Wire Dallas.
- 1-Wire ikut teruji kalau suhu board diukur dengan DS18B20 (bagian 12, keputusan 3).
- SPI dan UART tidak ada di unit lab, jadi ditandai **N/A** di laporan.
- Aranus Core menyusul setelah daftar periferalnya tersedia.

## 2. Prinsip: perangkat mencatat dirinya sendiri

Selama 72 jam, yang wajib bekerja terus hanya **unit ESP32** dan **broker EMQX di
cloud**.

- Setiap unit menghitung sendiri angka diagnostiknya secara **kumulatif sejak boot**
  (bagian 4) dan mengirimnya di setiap telemetri. Satu pesan terakhir sudah
  merangkum seluruh periode uji.
- Pass/Fail ditentukan dari angka perangkat itu. Peran PC lab hanya memotret angka
  di **jam 0, sekitar jam 24, dan jam ≥ 72**. Di luar itu PC boleh mati atau sleep.
- Reboot tetap ketahuan walau PC mati saat kejadian: `boot` naik dan alasan reset
  dikirim di status `online` berikutnya.

## 3. Arsitektur dan akun

```
 Rak burn-in: N unit, USB hub berdaya, label QR terlihat
   │ Wi-Fi + internet
   │ MQTT over TLS :8883 (akun per unit)
   ▼
 EMQX Cloud Serverless ◄── wss :8084 ── Dashboard statis di GitHub Pages
   ▲                                    (dibuka dari HP/laptop mana saja)
   │ TLS :8883, QoS 1, hanya saat pemotretan
 Logger + pengirim ping (PC lab, Windows)
   │ file log
   ▼
 Skrip analisis ──► laporan per unit (serial/QR) + ringkasan CSV Pass/Fail
```

- **Broker:** EMQX Cloud Serverless, paket gratis dengan spend limit 0.
  - Hanya menerima koneksi terenkripsi: MQTT/TLS di port 8883 dan WebSocket/TLS di port 8084.
  - Tidak ada login anonim.
  - CA server diunduh dari halaman *Overview* deployment.
- **Broker lab lokal** (Mosquitto Windows :1884) tetap dipakai untuk pengembangan
  sehari-hari. Cloud dipakai untuk burn-in dan demo.
- **Dashboard yang langsung tersambung ke MQTT hanya untuk lab.** Menurut kontrak,
  aplikasi dan web produksi tetap lewat HTTPS ke backend.

| Akun | Dipakai oleh | Boleh publish | Boleh subscribe |
|---|---|---|---|
| `<serial>` (satu per unit) | Firmware | `dev/${username}/tlm`, `sta`, `evt`, `ack` | `dev/${username}/cmd`, `cfg` |
| `dashboard` | Dashboard GitHub Pages | `dev/+/cmd`, `dev/+/cfg` | `dev/#` |
| `burnin-logger` | Logger PC | `dev/+/cmd` (`ping`, `set rec_int`) | `dev/#` |

- Aturan di EMQX ditulis dengan placeholder `${username}`, setara dengan `%u` di
  [`broker/acl`](../broker/acl).
- Serverless tidak punya sakelar mode whitelist, jadi tambahkan aturan **deny all**
  di akhir secara manual.
- Password semua akun hanya disimpan di konsol EMQX, di `secrets.h`, dan di file
  lokal logger di luar repo. Password tidak pernah ditulis di halaman dashboard: dashboard
  memintanya lewat kolom input.

## 4. Firmware 1.3.0 (satu-iot dan dua-iot)

Firmware lama di-backup ke `arsip/` dulu.

1. **Koneksi cloud**
   - Ganti `espMqttClient` dengan `espMqttClientSecure` (sudah ada di library) dan `setCACert()` berisi CA dari konsol EMQX.
   - Host, port, dan mode TLS dipindah ke `secrets.h`, supaya satu `.ino` bisa dipakai di lab (1884, tanpa TLS) maupun di cloud (8883, TLS).
   - Firmware sudah sinkron NTP. Perlu dicek apakah verifikasi sertifikat butuh jam yang sudah sinkron sebelum koneksi.
2. **Diagnostik:** field tambahan `d` di `tlm`. Kontrak mengizinkan field tambahan, dan
   penerima wajib mengabaikannya. Semua angka dihitung **sejak boot**, jadi nilai
   terakhir mewakili seluruh periode.

   | Kunci | Isi | Jenis |
   |---|---|---|
   | `n` | total record yang dibuat | jumlah |
   | `ack` | total record yang sudah di-ACK broker | jumlah |
   | `ov` | total record terbuang karena buffer penuh | jumlah |
   | `q` | record yang masih menunggu (buffer + antrean kirim) | sesaat |
   | `sr` / `se` | total pembacaan sensor / total gagal baca | jumlah |
   | `wd` / `mr` | total putus Wi-Fi / total reconnect MQTT | jumlah |
   | `hf` | heap bebas saat ini | sesaat |
   | `hm` | heap bebas terendah | minimum |
   | `hbm` | blok heap terbesar, nilai terendahnya | minimum |
   | `rssi` | kekuatan sinyal Wi-Fi saat ini | sesaat |
   | `ltx` | waktu `loop()` terlama (ms) | maksimum |
   | `tb` / `tbx` | suhu board saat ini / tertinggi (hanya kalau DS18B20 dipasang) | sesaat / maksimum |

   ESP32 klasik tidak punya sensor suhu internal yang didukung (`soc_caps.h` core 3.3.7
   tidak memuat `SOC_TEMP_SENSOR_SUPPORTED`), jadi suhu board butuh sensor luar.
   Status: dua-iot 1.3.0 sudah mengirim semua kunci di atas kecuali `tb`/`tbx`.

3. **Watchdog `loop()`**
   - Supaya hang tercatat sebagai reset `TASK_WDT` dan tidak diam-diam membeku.
   - Batas waktunya harus lebih panjang dari handshake TLS terlama, karena koneksi MQTT berjalan di `loop()`. Kalau tidak, bisa muncul reset palsu.
4. **Uji ulang sebelum burn-in**
   - Uji BOOT dan setup BLE minimal 3 kali, ditambah `conformance.py` 12/12.
   - Risiko utama: TLS butuh heap besar, dan bug 1.2.0 justru soal heap yang tipis setelah setup BLE.

## 5. Dashboard, logger, dan analisis

**Dashboard (GitHub Pages)**
- `ws://<IP PC>:9002` diganti `wss://<host EMQX>:8084/mqtt`. Halaman HTTPS wajib memakai `wss`.
- GitHub Pages gratis butuh repo publik. Isi `secrets.h` dan label QR tidak boleh ikut ke repo itu (bagian 12, keputusan 2).
- Cache GitHub Pages sekitar 10 menit. Naikkan nomor versi file setiap kali halaman diubah.
- Dipakai untuk memantau dari HP selama uji dan untuk mengirim `set rec_int` kalau PC sedang mati.

**Logger dan pengirim ping (folder `burnin/`)**
- Berjalan di Windows (bukan WSL, yang bisa berhenti sendiri).
- Subscribe `dev/#` dengan QoS 1. Setiap baris dicatat dengan waktu terima.
- Dijalankan ±15 menit di setiap titik pemotretan (bagian 6). Boleh juga dibiarkan hidup lebih lama: grafik riwayat makin lengkap, tapi itu tidak wajib.
- Selama hidup, mengirim `ping` ke setiap unit tiap 5 menit. Ack-nya ikut tercatat.

**Jurnal manual:** `burnin/jurnal.md` berisi jam mulai, gangguan (terjadwal maupun
tidak), suhu ruang, dan cek suhu manual.

**Analisis:** dijalankan setelah selesai dengan `/usr/bin/python3`, hanya pustaka
standar. Keluarannya `burnin/hasil/<serial>-<tanggal>.md` dan
`burnin/hasil/ringkasan.csv`. Log mentah disimpan di `burnin/log/` dan sebaiknya
di-gitignore.

## 6. Alur pelaksanaan

```
 SEBELUM            SELAMA 72 JAM                               SESUDAH
 ───────  ─────────────────────────────────────────────────  ─────────
 Persiapan  Fase A (normal)  Fase B (beban)  Fase C (pemulihan)  Analisis
 ± 1 jam    jam 0–24         jam 24–60       jam 60–72          + laporan
    │          │                │               │                  │
  PC ON     PC ON di awal    PC ON ±jam 24   (PC bebas)        PC ON di akhir
```

### 6.1 Sebelum mulai (± 1 jam)

1. **Rak disiapkan.** Unit dipasang dengan USB hub berdaya, label QR terlihat, lalu
   serial tiap unit dicatat di jurnal. Jenis adaptor daya juga dicatat.
2. **Cek tiap unit:**
   - Fisik dan catu daya.
   - Serial di layar cocok dengan QR.
   - `conformance.py` lulus 12/12.
3. **Semua unit dinyalakan bersamaan** dengan mencabut lalu memasang daya. Ini jam 0.
   Setiap unit mengirim status `online` dengan alasan reset `POWERON` dan nomor `boot`-nya.
   Wi-Fi harus sudah tersimpan, supaya Bluetooth tidak aktif di boot ini. Selama setup BLE,
   blok heap terbesar turun sampai ±12 KB (uji dua-iot 1.3.0, 2026-12-16), dan `hbm`
   mencatat nilai terendah sejak boot. Unit yang baru selesai setup BLE wajib dinyalakan ulang
   dulu, kalau tidak kriteria memori langsung gagal.
4. **Pemotretan 1:** logger mencatat angka awal tiap unit (`boot`, `up`, `d`).

### 6.2 Selama 72 jam

**Yang dilakukan tiap unit (otomatis):**
- Membaca sensor tiap `rec_int`, menyimpan hasilnya ke buffer, mengirim ke EMQX, dan menunggu ACK dari broker.
- Kalau internet putus, data menumpuk di buffer (1000 record ≈ 2,8 jam pada 10 detik, ≈ 1,4 jam pada 5 detik), lalu dikirim setelah tersambung lagi.
- Memperbarui angka kumulatif di `d`.
- Kalau `loop()` macet, watchdog me-restart unit. Restart itu tercatat lewat `boot` yang naik dan alasan reset `TASK_WDT`.

**Yang dilakukan orang:**

| Jam | Kegiatan | PC |
|---|---|---|
| 0 | Mulai, pemotretan 1 | ON ±15 menit |
| 0–24 | **Fase A**, interval 10 detik (default kontrak). Sesekali cek dashboard dari HP. | Bebas |
| ±24 | **Pemotretan 2** (titik pembanding heap). Kirim `set rec_int=5` untuk mulai fase B. Cek kuota EMQX di konsol. | ON ±15 menit |
| 24–60 | **Fase B**, interval 5 detik (batas minimum kontrak). Wi-Fi, TLS, dan buffer bekerja 2 kali lebih sibuk. | Bebas |
| ±48 | Cek dashboard dan kuota EMQX dari HP | Tidak perlu |
| 60 | Kirim `set rec_int=10` lewat dashboard untuk mulai **fase C** | Tidak perlu |
| 62 | Cabut kabel internet router 5 menit. Catat jamnya di jurnal. | Tidak perlu |
| 66 | Matikan AP 5 menit. Catat jamnya. | Tidak perlu |
| 66–72 | Pastikan lewat dashboard bahwa semua unit kembali `online` dan data yang tertunda tersusul | Bebas |

Kalau suhu dicek manual dengan termometer IR, lakukan 3 kali sehari dan tulis di jurnal.

**Kalau ada kejadian di luar jadwal:**

| Kejadian | Tindakan |
|---|---|
| Satu unit reboot sendiri | Jangan hentikan uji; unit lain tetap berjalan. Unit itu dicatat **Fail** (`boot` naik, alasan reset tercatat). |
| Internet lab terganggu | Catat di jurnal. Unit yang tidak reboot dan tidak kehilangan data tetap dinilai normal. |
| Listrik lab padam | Semua unit reboot. **Burn-in diulang dari jam 0.** |
| Kuota EMQX mendekati habis | Kembalikan interval ke 10 detik lebih awal |

### 6.3 Sesudah 72 jam

1. **Pemotretan 3:** PC dinyalakan, logger mencatat angka akhir tiap unit.
2. **`conformance.py` dijalankan lagi** untuk memastikan perintah dan konfigurasi masih berfungsi.
3. **Skrip analisis** membandingkan pemotretan 1, 2, dan 3 per unit, memakai kriteria di bagian 7.
4. **Laporan per serial/QR** dibuat: periode, durasi aktual, Pass/Fail, catatan anomali.
   Isinya mengikuti bagian "Hasil & Catatan" di task.
5. **Unit Pass** langsung siap kirim. **Unit Fail** dipisahkan untuk diperiksa lewat log serial.

## 7. Kriteria lulus per unit (usulan)

Semua kriteria dihitung dari angka perangkat di pemotretan 1, 2, dan 3.

| Kriteria task | Ukuran |
|---|---|
| Stabil ≥ 72 jam tanpa crash/reboot | `boot` sama di ketiga pemotretan, `up` ≥ 259 200 detik di pemotretan 3, alasan reset tetap `POWERON` |
| Tidak hang | Tidak ada reset `TASK_WDT`/`INT_WDT` (sudah tercakup oleh `boot` yang tetap). `ltx` di bawah batas watchdog. |
| Komunikasi | `ov` = 0 dan `n` = `ack` + `ov` + `q` (tidak ada record yang hilang tanpa jejak). Semua `ping` sampel dibalas `OK` ≤ 30 detik. |
| Memori | `hbm` ≥ 16 KB. `hm` di pemotretan 3 sama dengan pemotretan 2 (tidak turun lagi setelah jam 24, tanda tidak ada kebocoran). |
| Sensor responsif | `se` / `sr` ≤ 0,1 % dan nilai sensor terakhir dalam rentang wajar |
| Suhu aman | `tbx` (atau catatan IR tertinggi) ≤ 70 °C. Batas operasi modul ±85 °C. |
| Terdokumentasi | Laporan per serial/QR: periode, durasi aktual, Pass/Fail, anomali |

## 8. Perkiraan pemakaian kuota EMQX (gratis: 1 juta menit sesi, 1 GB trafik per bulan)

| | Burn-in 72 jam (2 unit) | Sebulan kalau dibiarkan menyala |
|---|---|---|
| Menit sesi (2 unit, logger hanya saat pemotretan, dashboard sesekali) | ± 9 ribu | ± 90 ribu (9 %) |
| Trafik (fase B dua kali lipat) | ± 30–50 MB | ± 200–400 MB |

- Dengan spend limit 0, broker berhenti kalau salah satu kuota habis.
- Pemakaian dicek di konsol pada jam 24 dan jam 48.
- Kalau jumlah unit bertambah, hitung ulang: trafik naik sebanding jumlah unit.

## 9. Risiko dan antisipasi

| Risiko | Antisipasi |
|---|---|
| Internet lab putus di luar jadwal | Buffer unit menampung 1,4–2,8 jam data. Catat di jurnal. Data perangkat tetap membedakannya dari kegagalan unit. |
| PC mati di titik pemotretan | Pemotretan bisa digeser beberapa jam. Angkanya kumulatif, jadi tidak ada yang hilang. Pemotretan 2 boleh di jam 24–30. |
| Listrik lab padam | Ulang dari jam 0. Pertimbangkan UPS untuk router dan USB hub. |
| Kuota EMQX habis | Pantau di jam 24 dan 48, dan jangan mempercepat `rec_int` di bawah 5 detik |
| Heap tipis karena TLS | Wajib lulus uji ulang di bagian 4 butir 4 sebelum mulai |
| Daya USB kurang (reset `BROWNOUT` palsu) | USB hub berdaya. Catat jenis adaptor per unit. |

## 10. Yang tidak terukur kalau PC tidak hidup terus

Ketiga hal ini membantu diagnosis kalau ada unit yang gagal, tapi **tidak
menentukan Pass/Fail**:

- Ping hanya terukur saat logger hidup, jadi menjadi sampel, bukan angka 72 jam penuh.
- Grafik riwayat (heap, RSSI, nilai sensor) bolong di antara pemotretan.
- Kejadian offline sesaat tidak tercatat jamnya, karena status `sta` hanya menyimpan nilai terakhir.

Kalau riwayat lengkap dibutuhkan, logger bisa dipindah ke perangkat kecil yang hidup
terus, misalnya Raspberry Pi, laptop bekas, atau VM cloud gratis.

## 11. Urutan pengerjaan

| # | Langkah | Checklist task yang terpenuhi |
|---|---|---|
| 1 | Setujui skema dan angka kriteria | n/a |
| 2 | Buat deployment EMQX Serverless, akun, dan ACL (bagian 3) | n/a |
| 3 | Firmware 1.3.0 dan uji ulang (bagian 4) | *Flash firmware burn-in/logging* |
| 4 | Dashboard ke GitHub Pages (bagian 5) | n/a |
| 5 | Logger, pengirim ping, analisis, templat laporan dan jurnal (bagian 5) | n/a |
| 6 | Siapkan rak, catat daftar serial/QR, uji coba 1–2 jam | *Siapkan test jig/rack, catat ID/QR* |
| 7 | Jalankan 72 jam sesuai bagian 6 | *Uji kontinu ≥ 72 jam*, *Pantau log berkala* |
| 8 | Analisis dan isi laporan | Semua kriteria lulus, *Hasil & Catatan* |

## 12. Keputusan yang masih terbuka

1. Jumlah unit, dan daftar periferal Aranus Core.
2. Dashboard: repo `protocol_iot` dibuat publik, atau repo kecil terpisah yang hanya berisi dashboard?
3. Suhu board: DS18B20 ditempel ke modul (otomatis tercatat di `tbx`, sekaligus menguji 1-Wire) atau termometer IR manual 3 kali sehari?
4. Apakah produk punya casing? Kalau ya, burn-in dilakukan di dalam casing.
5. Apakah angka kriteria di bagian 7 disetujui?

## Sumber

- EMQX Cloud: [Serverless connection guide (port, TLS, CA)](https://docs.emqx.com/en/cloud/latest/deployments/port_guide_serverless.html),
  [Pricing and Billing](https://docs.emqx.com/en/cloud/latest/price/pricing.html),
  [Quotas and Limits](https://docs.emqx.com/en/cloud/latest/create/restriction.html),
  [Default Authorization](https://docs.emqx.com/en/cloud/latest/deployments/default_authz.html),
  [Serverless ACL](https://docs.emqx.com/en/cloud/v4/deployments/acl_serverless.html),
  [Koneksi ESP32](https://docs.emqx.com/en/cloud/latest/connect_to_deployments/esp32.html)
- ESP-IDF: [Heap Memory Debugging](https://docs.espressif.com/projects/esp-idf/en/v5.4/esp32/api-reference/system/heap_debug.html)
- GitHub: [Actions limits](https://docs.github.com/en/actions/reference/limits) (job maks. 6 jam, jadi tidak bisa dipakai sebagai logger 72 jam)
- Kontrak: `iot-contract/registry/protocol.json`, `iot-contract/schemas/telemetry.json`, `iot-contract/schemas/status.json`
