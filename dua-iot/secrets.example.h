// Template kredensial. Salin menjadi secrets.h lalu isi nilainya.
// Wi-Fi tidak diisi di sini: sejak fw 1.2.0 SSID/password Wi-Fi dikirim lewat setup Bluetooth.
#pragma once

// Kontrak v1: serial = client ID = username MQTT (pola ^[A-Z0-9-]{1,23}$)
#define DEVICE_SERIAL  "LUX-LAB-00002"

// Kode klaim = PoP setup Bluetooth; dicetak juga di QR label. 8 karakter tanpa 0/O/1/I.
#define CLAIM_CODE     "KODEKLAIM"

// Broker MQTT (fw 1.3.0). Pilih SATU blok; MQTT_PASS = password akun DEVICE_SERIAL di broker itu.
// Cloud: EMQX Serverless (burn-in, demo). Wajib TLS; host = Address di halaman Overview EMQX.
#define MQTT_HOST      "xxxxxxxx.ala.asia-southeast1.emqxsl.com"
#define MQTT_PORT      8883
#define MQTT_TLS       1
#define MQTT_PASS      "PASSWORD_MQTT_EMQX"

// Lab: Mosquitto di PC (IP PC bisa berubah, cek dengan broker/cek-ip-broker.sh)
// #define MQTT_HOST      "192.168.1.8"
// #define MQTT_PORT      1884
// #define MQTT_TLS       0
// #define MQTT_PASS      "PASSWORD_MQTT_LAB"
