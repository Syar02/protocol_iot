"""
Prototipe "stasiun produksi" Tahap 1: membuat label QR perangkat.

Membaca DEVICE_SERIAL dan CLAIM_CODE dari secrets.h, lalu membuat label PNG
berisi QR untuk aplikasi ESP BLE Provisioning (Espressif):
    {"ver":"v1","name":"PROV_<serial>","pop":"<kode klaim>","transport":"ble"}

Di produk jadi, isi QR diganti URL klaim milik kita:
    https://<domain>/c?s=<serial>&k=<kode klaim>
dan aplikasi kita sendiri yang membacanya (klaim ke backend, lalu setup BLE).

Butuh: Pillow, qrcode.   Pakai: python buat_label.py ../secrets.h label.png ["Monitor Suhu"]
Argumen ke-3 (opsional) = judul produk di label, mis. "Monitor Cahaya" untuk dua-iot.
Isi QR berisi kode klaim, jadi tidak dicetak ke layar.
"""
import json
import re
import sys

import qrcode
from PIL import Image, ImageDraw, ImageFont

FONT_DIR = "/mnt/c/Windows/Fonts/"


def baca_define(path, nama):
    teks = open(path, encoding="utf-8").read()
    m = re.search(r'#define\s+%s\s+"([^"]*)"' % nama, teks)
    if not m:
        sys.exit("%s tidak ditemukan di %s" % (nama, path))
    return m.group(1)


def font(nama, ukuran):
    try:
        return ImageFont.truetype(FONT_DIR + nama, ukuran)
    except OSError:
        return ImageFont.load_default()


def main():
    secrets_h = sys.argv[1] if len(sys.argv) > 1 else "../secrets.h"
    keluar = sys.argv[2] if len(sys.argv) > 2 else "label.png"
    judul = sys.argv[3] if len(sys.argv) > 3 else "Monitor Suhu"
    serial = baca_define(secrets_h, "DEVICE_SERIAL")
    kode = baca_define(secrets_h, "CLAIM_CODE")

    payload = json.dumps({"ver": "v1", "name": "PROV_" + serial, "pop": kode,
                          "transport": "ble"}, separators=(",", ":"))
    qr = qrcode.QRCode(error_correction=qrcode.constants.ERROR_CORRECT_M,
                       box_size=10, border=2)
    qr.add_data(payload)
    qr.make(fit=True)
    gambar_qr = qr.make_image(fill_color="black", back_color="white").convert("RGB")
    gambar_qr = gambar_qr.resize((520, 520), Image.NEAREST)

    # Label 1000 x 600 px (kira-kira 85 x 50 mm pada 300 dpi)
    label = Image.new("RGB", (1000, 600), "white")
    d = ImageDraw.Draw(label)
    d.rounded_rectangle((6, 6, 993, 593), radius=28, outline="#1f2937", width=4)
    label.paste(gambar_qr, (30, 40))

    x = 580
    d.text((x, 60), judul, font=font("segoeuib.ttf", 44), fill="#111827")
    d.text((x, 130), "Serial", font=font("segoeui.ttf", 28), fill="#6b7280")
    d.text((x, 165), serial, font=font("segoeuib.ttf", 38), fill="#111827")
    d.text((x, 240), "Kode klaim", font=font("segoeui.ttf", 28), fill="#6b7280")
    d.text((x, 275), kode, font=font("consolab.ttf", 46), fill="#111827")
    petunjuk = ["1. Colok listrik", "2. Scan QR dengan aplikasi", "    ESP BLE Provisioning",
                "3. Pilih Wi-Fi, ketik password"]
    for i, baris in enumerate(petunjuk):
        d.text((x, 370 + i * 42), baris, font=font("segoeui.ttf", 30), fill="#374151")

    label.save(keluar)
    print("Label dibuat:", keluar)


if __name__ == "__main__":
    main()
