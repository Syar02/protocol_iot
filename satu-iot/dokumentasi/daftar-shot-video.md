# Daftar shot video: Setup Wi-Fi lewat Bluetooth (TMP-LAB-00001)

**Tujuan:** menunjukkan bahwa perangkat bisa online **tanpa teknisi**: colok, scan QR, pilih Wi-Fi, dan data masuk.
**Penonton:** atasan, calon pembeli, dan tim non-teknis.
**Durasi target:** 90–120 detik. Tanpa suara pun harus tetap bisa dipahami (pakai teks di layar).
**Publikasi:** YouTube *unlisted* atau Google Drive. Tautan ditaruh di README; file video tidak masuk repo.

---

## Sebelum merekam (wajib)

- [ ] **Kode klaim**: buat kode klaim baru untuk perangkat demo, atau rencanakan mengganti kode setelah rekaman. QR, URL `rainmaker…`, dan label semuanya berisi kode klaim.
- [ ] **Hapus data Wi-Fi** dengan menahan BOOT 5 detik, agar rekaman dimulai dari kondisi "baru keluar dari kotak".
- [ ] **Broker dan dashboard menyala** (port 1884 dan 8080). Dashboard sudah terbuka di browser PC.
- [ ] Uji coba sekali tanpa rekaman. Pastikan aplikasi menemukan `PROV_TMP-LAB-00001`.
- [ ] Notifikasi ponsel dimatikan (mode Jangan Ganggu). Nama dan foto akun tidak terlihat.
- [ ] Password Wi-Fi: siapkan cara menutupinya (layar diburamkan saat edit, atau ketik di luar frame).
- [ ] Label QR yang terlihat di video: tempel stiker penutup di atas QR, atau rencanakan blur saat edit.

## Peralatan

- Kamera 1 (atau ponsel kedua): menyorot **perangkat** (LCD terbaca jelas, tanpa pantulan cahaya).
- **Rekam layar ponsel** yang menjalankan aplikasi (fitur bawaan iOS/Android).
- Rekam layar PC untuk dashboard (OBS, atau Xbox Game Bar di Windows: `Win+Alt+R`).
- Saat edit: tampilan terbagi kiri-kanan (perangkat | ponsel).

---

## Daftar shot

| # | Detik | Gambar | Teks di layar | Catatan |
|---|---|---|---|---|
| 1 | 0–8 | Perangkat di meja, kabel belum dicolok | **"Perangkat baru: belum pernah tersambung ke Wi-Fi"** | Tampilkan label serial (QR ditutup) |
| 2 | 8–18 | Kabel dicolok. LCD menyala, lalu `== SETUP WIFI BLE ==` dan `PROV_TMP-LAB-00001` | **"Tahap 2: perangkat otomatis masuk mode setup Bluetooth"** | Zoom ke LCD sampai teks terbaca |
| 3 | 18–30 | Layar ponsel: buka ESP BLE Provisioning → *Provision Device* | **"Tahap 4: pelanggan membuka aplikasi"** | |
| 4 | 30–42 | Kamera ponsel mengarah ke label QR, lalu aplikasi tersambung | **"Scan QR di label. Kode QR mengunci akses Bluetooth."** | **Blur QR** di kedua sudut kamera |
| 5 | 42–60 | Daftar Wi-Fi → pilih jaringan → ketik password → *Provision* | **"Pilih Wi-Fi, ketik password"** | **Blur password.** Nama Wi-Fi boleh diblur. |
| 6 | 60–75 | Aplikasi menampilkan sukses. LCD berubah ke `== SUHU RUANGAN ==`, baris 4 `ON` | **"Tahap 5: perangkat online sendiri (±10 detik)"** | Momen utama: tampilkan kedua layar bersamaan |
| 7 | 75–95 | Dashboard di PC: grafik/nilai suhu mulai masuk | **"Data langsung masuk ke dashboard"** | Kalau sempat, tunjukkan data yang terkumpul selama setup ikut terkirim |
| 8 | 95–110 | Tangan menahan tombol BOOT, LCD hitung mundur, lalu mode setup lagi | **"Pindah rumah atau ganti router? Tahan tombol 5 detik."** | Opsional, tetapi menjawab pertanyaan umum pembeli |
| 9 | 110–120 | Diagram alur 5 tahap, tahap 2, 4, dan 5 ditandai ✓ | **"Tanpa teknisi. Tahap klaim akun (3) menyusul."** | Diagram: `diagram/alur-pabrik-ke-klien-v2.jpg` (di root repo) |

---

## Narasi (opsional, jika memakai suara)

> "Ini perangkat monitor suhu yang baru keluar dari kotak. Begitu dicolok, perangkat langsung masuk mode setup
> Bluetooth. Pelanggan cukup membuka aplikasi, scan QR di badan perangkat, lalu memilih Wi-Fi rumahnya.
> QR ini juga berfungsi sebagai kunci, jadi hanya pemegang perangkat yang bisa mengatur Wi-Fi-nya. Sekitar sepuluh detik
> kemudian perangkat online dan data suhu langsung masuk ke dashboard. Kalau pindah rumah, tahan tombol lima detik
> dan ulangi langkah yang sama. Tidak perlu teknisi datang."

## Periksa sebelum diunggah

- [ ] Tidak ada frame yang menampilkan QR, URL `rainmaker…`, kode klaim, atau password Wi-Fi.
- [ ] Teks LCD terbaca di layar ponsel (uji tonton di ponsel, bukan hanya di PC).
- [ ] Video menyebut bahwa aplikasi yang dipakai adalah **aplikasi uji dari Espressif**; aplikasi sendiri menyusul.
- [ ] Tautan video ditambahkan ke README (baris "Video demo").
