# Progres IoT Lab

Catatan progres sejak commit pertama (2026-12-11). Status per tahap ada di [README.md](README.md#status).
Rencana uji ketahanan 72 jam ada di [burnin/SKEMA.md](burnin/SKEMA.md).

## Ringkasan

| Aspek | Saat commit pertama (2026-12-11) | Sekarang (2026-12-16) |
|---|---|---|
| Firmware `satu-iot` (TMP) | 1.2.0 | **1.3.0** |
| Firmware `dua-iot` (LUX) | 1.1.0, Wi-Fi ditanam di `secrets.h` | **1.3.0**, setup Wi-Fi lewat BLE |
| Broker | Mosquitto di PC lab, tanpa TLS, IP lokal | **EMQX Cloud Serverless**, TLS (8883 dan WSS 8084) |
| Dashboard | HTML di PC lab, hanya di jaringan lokal | **Online**: <https://syar02.github.io/dashboard/> |
| Ketergantungan pada PC lab | Broker dan dashboard mati bila PC mati | PC hanya untuk upload firmware dan uji |
| Uji ketahanan (burn-in) | Belum ada | Rencana 72 jam siap, firmware diagnostik siap, belum dijalankan |

## Linimasa

| Tanggal | Pekerjaan |
|---|---|
| 2026-12-11 | Commit pertama. `satu-iot` 1.2.0: setup Wi-Fi lewat BLE lulus uji hardware. |
| 2026-12-14 | `satu-iot` 1.2.1: perbaikan status `online` setelah setup BLE. Setup BLE 4/4, conformance 12/12. |
| 2026-12-16 | `dua-iot` 1.2.0: setup Wi-Fi lewat BLE (pola sama dengan satu-iot). Kode klaim dan label QR dibuat. Setup BLE 3/3, conformance 12/12. |
| 2026-12-16 | Rencana burn-in 72 jam disusun ([burnin/SKEMA.md](burnin/SKEMA.md)). |
| 2026-12-16 | Broker cloud EMQX Serverless dibuat: akun per perangkat, ACL, blacklist. Uji ACL lulus. |
| 2026-12-16 | Firmware 1.3.0 untuk kedua perangkat: TLS ke cloud, diagnostik burn-in, watchdog. Keduanya online di cloud. |
| 2026-12-16 | Dashboard baru dipublikasikan di GitHub Pages (repo [Syar02/dashboard](https://github.com/Syar02/dashboard)). |

## Rincian

### 1. Broker pindah ke cloud (EMQX Serverless)

Alasan: perangkat, broker, dan dashboard harus tetap berjalan walau PC lab tidur atau mati, terutama untuk burn-in 72 jam.

- Paket Serverless gratis, batas biaya 0. Kuota bulanan 1 juta menit sesi dan 1 GB trafik; pemakaian lab jauh di bawahnya.
- Koneksi wajib TLS. Port 8883 untuk perangkat (MQTT) dan 8084 untuk dashboard (WebSocket, path `/mqtt`).
  Sertifikat server diverifikasi ke root CA DigiCert Global Root G2 ([broker/emqxsl-ca.crt](broker/emqxsl-ca.crt), berlaku sampai 2038).
- Empat akun: `TMP-LAB-00001`, `LUX-LAB-00002`, `dashboard`, `burnin-logger`. Password tidak disimpan di repo.
- ACL mengikuti kontrak: perangkat hanya boleh publish `tlm/sta/evt/ack` dan subscribe `cmd/cfg` di topic miliknya sendiri,
  aturan terakhir menolak semua yang lain. `dashboard` boleh membaca `dev/#` dan mengirim `cfg`/`cmd`.
  `burnin-logger` boleh membaca `dev/#` dan mengirim `cmd` saja.
- Blacklist untuk client ID dan username `+`, `#`, `+/#`. Masa berlaku dari console: sampai 2027-12-16, harus diperpanjang.
- Uji ACL (2026-12-16): semua hasil sesuai harapan. Lihat temuan no. 1 di bawah.

### 2. Firmware 1.3.0 (`satu-iot` dan `dua-iot`)

Versi lama disimpan di `arsip/` masing-masing perangkat (`fw-1.2.1.ino.txt` dan `fw-1.2.0.ino.txt`).

| Perubahan | Keterangan |
|---|---|
| Pilihan broker di `secrets.h` | `MQTT_HOST`, `MQTT_PORT`, `MQTT_TLS`. Mode lab (Mosquitto, tanpa TLS) tetap bisa dipakai. |
| TLS | Verifikasi sertifikat ke `emqx_ca.h`, SNI dari nama host. Batas waktu sambung 10 s dan handshake 15 s (bawaan core 120 s). |
| Diagnostik `d` di telemetri | Penghitung sejak boot: `n` record dibuat, `ack` diterima broker, `ov` terbuang, `q` menunggu, `sr`/`se` baca sensor/gagal, `wd` Wi-Fi putus, `mr` MQTT sambung ulang, `hf`/`hm`/`hbm` heap, `rssi`, `ltx` loop terlama. Kontrak mengizinkan field tambahan. |
| Watchdog `loop()` 60 s | Perangkat reset sendiri bila program macet lebih dari 60 detik. |
| Log | Serial menampilkan `tlm-ack`, heap terendah, dan alasan putus TLS. |

Ukuran program 95 % dari partisi (Minimal SPIFFS), RAM 28–29 %.

### 3. Hasil uji firmware 1.3.0 (broker cloud)

| Uji | `dua-iot` (LUX) | `satu-iot` (TMP) |
|---|---|---|
| Online setelah power on | Lulus, TLS tersambung ±0,7 s | Lulus |
| BOOT (restart lewat tombol) 3 kali | Lulus 3/3 | Lulus 3/3, dengan catatan (temuan no. 4) |
| Data utuh (`n = ack + ov + q`, `ov = 0`) | Lulus di semua pesan | Lulus di semua pesan |
| Conformance kontrak di cloud | Lulus 12/12 (T13 dan T14 dilewati) | Belum dijalankan |

### 4. Dashboard online

- Alamat: <https://syar02.github.io/dashboard/>; mode demo tanpa password: `?demo=1`.
- Halaman: Beranda (status dan nilai sensor), Grafik (1/6/24 jam), Burn-in (progres 72 jam dan kriteria lulus),
  Kontrol (setpoint, interval rekam, ping, reboot), Pengaturan.
- Halaman publik tidak berisi password; masuk memakai akun `dashboard`, hak akses dibatasi ACL broker.
- GitHub Pages hanya menyajikan tampilan. Data mengalir langsung perangkat → EMQX → browser.

### 5. Rencana burn-in 72 jam

[burnin/SKEMA.md](burnin/SKEMA.md) memuat tujuan, arsitektur, jadwal per jam (termasuk uji internet putus dan router mati),
kriteria lulus, perkiraan kuota, risiko, dan keputusan yang masih terbuka. **Belum dijalankan.**

### 6. Alat pendukung

- `produksi/buat_label.py`: argumen ke-3 untuk judul label (mis. "Monitor Cahaya"), isi QR tidak lagi dicetak ke layar.
- `broker/cek-ip-broker.sh`: cek IP PC untuk mode lab. Sejak 1.3.0 tidak lagi mengubah `secrets.h`.

## Temuan dan perbaikan

| No | Temuan | Tindakan | Status |
|---|---|---|---|
| 1 | Akun `burnin-logger` bisa publish ke `dev/burnin-logger/tlm`, karena aturan perangkat `dev/${username}/…` berlaku untuk semua akun | Ditambah aturan tolak `dev/dashboard/#` dan `dev/burnin-logger/#` | Selesai, uji ulang lulus |
| 2 | Kesalahan input di console EMQX: aturan terakhir "Allow" (harus "Deny"), blacklist `*/#` (harus `+/#`) | Diperbaiki | Selesai |
| 3 | Status `offline` baru muncul ±30 s setelah tombol BOOT, karena koneksi TLS tidak ditutup sebelum restart | Sesuai kontrak (broker menunggu keepalive). Dibiarkan. | Diterima |
| 4 | Selama mode BLE setelah BOOT, blok heap terbesar turun ke ±11 KB. Pada 1 dari 3 uji `satu-iot` koneksi MQTT macet ±95 s, broker menandai offline, lalu perangkat tersambung lagi sendiri tanpa reboot. Loop tertahan maks. 26 s (di bawah watchdog 60 s). Tidak ada data hilang. | Burn-in tidak terdampak karena dimulai dari power on tanpa BLE. Usulan: tunda MQTT TLS sampai BLE selesai. | Terbuka |
| 5 | Peringatan compiler `++` pada variabel `volatile` | Ditulis ulang tanpa `++` | Selesai |

## Berikutnya

1. Conformance cloud untuk `satu-iot` (TMP-LAB-00001).
2. Uji login dashboard online dari HP.
3. Putuskan hal terbuka di [burnin/SKEMA.md](burnin/SKEMA.md) bagian 12, lalu jalankan burn-in 72 jam.
4. Logger dan skrip analisis burn-in.
5. Tahap 3 (klaim ke backend) masih belum ada backend.
