// Template kredensial. Salin menjadi secrets.h lalu isi nilainya.
// Sejak fw 1.2.0, WIFI_SSID/WIFI_PASS tidak dipakai lagi: Wi-Fi diisi lewat setup Bluetooth.
#pragma once

#define WIFI_SSID      "NAMA_WIFI"
#define WIFI_PASS      "PASSWORD_WIFI"

// Kontrak v1: serial = client ID = username MQTT (pola ^[A-Z0-9-]{1,23}$)
#define DEVICE_SERIAL  "TMP-LAB-00001"
#define MQTT_PASS      "PASSWORD_MQTT"

// Kode klaim = PoP setup Bluetooth; dicetak juga di QR label. 8 karakter tanpa 0/O/1/I.
#define CLAIM_CODE     "KODEKLAIM"
