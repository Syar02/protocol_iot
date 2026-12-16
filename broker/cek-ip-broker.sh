#!/usr/bin/env bash
# Cek setelah PC dinyalakan ulang: apakah IP Wi-Fi PC masih sama dengan IP broker lab di dashboard,
# dan apakah broker lab (port 1884) sedang jalan. IP PC bisa berubah karena tidak ada reservasi DHCP.
# Sejak fw 1.3.0 alamat broker firmware ada di secrets.h (MQTT_HOST). Mode cloud (EMQX) tidak
# terpengaruh IP PC; mode lab: ubah MQTT_HOST di secrets.h sendiri (skrip ini tidak menyentuh secrets.h).
#
# Pakai (dari WSL):
#   broker/cek-ip-broker.sh             hanya cek, tidak mengubah apa pun
#   broker/cek-ip-broker.sh --perbarui  ganti IP di firmware, dashboard, README, salinan Arduino dan C:\mosquitto\www
#
# Setelah --perbarui, firmware tetap harus di-upload ulang dari Arduino IDE.
set -euo pipefail

REPO="$(cd "$(dirname "$0")/.." && pwd)"
ARDUINO="${ARDUINO:-/mnt/c/Users/User/Documents/Arduino}"
WWW="${WWW:-/mnt/c/mosquitto/www}"

ps() { powershell.exe -NoProfile -Command "$1" | tr -d '\r'; }

IP_PC=$(ps "(Get-NetIPAddress -InterfaceAlias 'Wi-Fi' -AddressFamily IPv4 -ErrorAction SilentlyContinue).IPAddress")
IP_FW=$(grep -oP 'ws://\K[0-9.]+(?=:9002)' "$REPO/satu-iot/dashboard/index.html" | head -1)
BROKER=$(ps "if (Get-NetTCPConnection -State Listen -LocalPort 1884 -ErrorAction SilentlyContinue) {'jalan'} else {'MATI'}")

echo "IP Wi-Fi PC sekarang : ${IP_PC:-tidak ditemukan (Wi-Fi PC belum tersambung?)}"
echo "IP broker di dashboard: $IP_FW"
echo "Broker lab port 1884 : $BROKER"
echo

if [ -z "$IP_PC" ]; then
  echo "Sambungkan Wi-Fi PC dulu, lalu jalankan lagi."; exit 1
fi

if [ "$BROKER" = "MATI" ]; then
  echo "-> Nyalakan broker dulu (biarkan jendelanya terbuka):"
  echo "   \"/mnt/c/Program Files/mosquitto/mosquitto.exe\" -c 'C:\\mosquitto\\config\\mosquitto.conf' -v"
  echo
fi

if [ "$IP_PC" = "$IP_FW" ]; then
  echo "IP sama. Tidak perlu upload ulang: tekan EN di ESP32 (atau tunggu sampai 5 menit)."
  exit 0
fi

echo "IP BERBEDA. Dashboard lab masih menuju $IP_FW, PC sekarang $IP_PC."
if [ "${1:-}" != "--perbarui" ]; then
  echo "-> Jalankan: broker/cek-ip-broker.sh --perbarui   lalu upload ulang firmware."
  exit 2
fi

# Simpan salinan versi yang sedang dipakai ke arsip/ jika versi itu belum diarsipkan.
for d in satu-iot dua-iot; do
  ver=$(grep -oP 'FW_VERSION = "\K[^"]+' "$REPO/$d/$d.ino")
  [ -f "$REPO/$d/arsip/fw-$ver.ino.txt" ] || cp "$REPO/$d/$d.ino" "$REPO/$d/arsip/fw-$ver.ino.txt"
done

LAMA="${IP_FW//./\\.}"
sed -i "s/$LAMA/$IP_PC/g" \
  "$REPO/satu-iot/satu-iot.ino" "$REPO/dua-iot/dua-iot.ino" \
  "$REPO/satu-iot/dashboard/index.html" "$REPO/dua-iot/dashboard/cahaya.html" \
  "$REPO/satu-iot/README.md"
echo "Repo diperbarui ke $IP_PC."

# Salin ke folder kerja Arduino dan dashboard live, hanya jika isinya memang salinan repo (beda di IP saja).
salin() {  # $1 = file repo, $2 = tujuan
  if [ ! -f "$2" ]; then echo "  lewati $2 (tidak ada)"; return; fi
  # --strip-trailing-cr: Arduino IDE (Windows) menyimpan .ino dengan CRLF; itu bukan perbedaan isi.
  if diff -q --strip-trailing-cr <(sed "s/$LAMA/$IP_PC/g" "$2") "$1" >/dev/null; then
    cp "$1" "$2"; echo "  disalin -> $2"
  else
    echo "  LEWATI $2: isinya berbeda dari repo selain IP, salin manual setelah dicek."
  fi
}
salin "$REPO/satu-iot/satu-iot.ino"           "$ARDUINO/projet_IoT1/projet_IoT1.ino"
salin "$REPO/dua-iot/dua-iot.ino"             "$ARDUINO/projet_IoT2/projet_IoT2.ino"
salin "$REPO/satu-iot/dashboard/index.html"   "$WWW/index.html"
salin "$REPO/dua-iot/dashboard/cahaya.html"   "$WWW/cahaya.html"

echo
echo "-> Buka ulang sketch di Arduino IDE (Minimal SPIFFS, Erase All Flash: Disabled), upload, lalu cek log 'MQTT terhubung'."
