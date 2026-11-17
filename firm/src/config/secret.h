// Wi-Fi と TOTP の秘密情報。値は git に入れない secret.cpp に書く
#pragma once

#include <stddef.h>
#include <stdint.h>

extern const char *WIFI_SSID;
extern const char *WIFI_PASS;
extern const uint8_t TOTP_KEY[];   // TOTP の秘密鍵(PlotSender のサーバーと同じものを使う)
extern const size_t TOTP_KEY_LEN;
extern const uint8_t TOTP_KEY_QR[];   // QR コード用(使い切り)の鍵。PlotSender の TOTP_KEY_QR と同じものを使う
extern const size_t TOTP_KEY_QR_LEN;
