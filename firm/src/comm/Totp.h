// Wi-Fi 接続、NTP の時刻合わせ、TOTP トークンの作成と送信
// トークンの計算は PlotSender の server/auth.py と同じ
#pragma once

#include <Arduino.h>
#include <WiFi.h>
#include <mbedtls/md.h>
#include <time.h>
#include <esp_sntp.h>
#include "SerialLink.h"
#include "../config/secret.h"
#include "../motion/Correction.h"

static const uint32_t TOTP_PERIOD_SEC = 60;
static const uint32_t QR_TOTP_PERIOD_SEC = 30;   // QR の鍵は 30 秒ごとに変わる
// QR を小さく(25 マス)するため、英大文字・数字・/ . : だけの URL にする(QR の英数字モード)
static const char *QR_URL_BASE = "HTTPS://PLOTSENDER.OTTERSTB.COM/T/";
inline bool timeSynced = false;
inline uint32_t lastSentMinute = 0;

// Wi-Fi に接続する。最大 waitMs 待つ → 接続できたら true
inline bool wifiConnect(const char *ssid, const char *pass, uint32_t waitMs = 15000) {
  WiFi.persistent(false);  // 描画中にフラッシュへ書き込まないようにする
  WiFi.disconnect();
  WiFi.begin(ssid, pass);
  for (uint32_t i = 0; i < waitMs / 100 && WiFi.status() != WL_CONNECTED; i++) delay(100);
  return WiFi.status() == WL_CONNECTED;
}

// secret.cpp の WIFI_NETWORKS のうち、見えているもので電波の一番強いものの番号を返す → 番号(見えなければ -1)
inline int wifiStrongestKnown() {
  WiFi.mode(WIFI_STA);
  const int found = WiFi.scanNetworks();
  int best = -1;
  int32_t bestRssi = -1000;
  for (int i = 0; i < found; i++) {
    for (size_t k = 0; k < WIFI_NETWORK_COUNT; k++) {
      if (WiFi.SSID(i) == WIFI_NETWORKS[k].ssid && WiFi.RSSI(i) > bestRssi) {
        best = (int)k;
        bestRssi = WiFi.RSSI(i);
      }
    }
  }
  WiFi.scanDelete();
  return best;
}

// 起動時に Wi-Fi を試す時間 [ms](探す時間を含む)。つながらなくても、そのまま使い始める
// (Wi-Fi なしでも描ける。あとから wifiService が 20 秒ごとに繋ぎ直す)
static const uint32_t WIFI_BOOT_MS = 5000;

// 一覧の Wi-Fi のどれかにつなぐ(起動時)。電波の一番強いものから試し、だめなら残りを順に試す。
// 全部で WIFI_BOOT_MS まで → 接続できたら true
inline bool wifiConnectAny() {
  if (WIFI_NETWORK_COUNT == 0) return false;
  const uint32_t start = millis();
  const int first = wifiStrongestKnown();
  for (size_t n = 0; n < WIFI_NETWORK_COUNT; n++) {
    const uint32_t used = millis() - start;
    if (used >= WIFI_BOOT_MS) break;
    const size_t k = first < 0 ? n : (first + n) % WIFI_NETWORK_COUNT;
    Serial.printf("wifi: trying %s\n", WIFI_NETWORKS[k].ssid);
    if (wifiConnect(WIFI_NETWORKS[k].ssid, WIFI_NETWORKS[k].pass, WIFI_BOOT_MS - used)) {
      Serial.printf("wifi: connected to %s\n", WIFI_NETWORKS[k].ssid);
      return true;
    }
  }
  return false;
}

// NTP サーバーから現在時刻を取得して時計を合わせる。最大 3 秒待つ → 成功したら true
// (間に合わなくても、wifiService があとで合わせる)
inline bool syncTime() {
  configTzTime("JST-9", "ntp.nict.jp", "pool.ntp.org");
  struct tm t;
  return getLocalTime(&t, 3000);
}

// 起動時に Wi-Fi か時刻合わせに失敗したときに、後から繋ぎ直す。画面のタスクで毎回呼ぶ(待たずにすぐ戻る)
// 前は起動時に失敗するとそれっきりで、電源を入れ直すまで QR も補正データの確認も動かなかった
// → このあと初めて時刻が合ったら true(補正データの確認を始めるのに使う)
inline bool wifiService() {
  static uint32_t lastTry = 0;
  static bool timeRequested = false;
  if (timeSynced) return false;
  const uint32_t now = millis();
  if (WiFi.status() != WL_CONNECTED) {
    timeRequested = false;
    if (now - lastTry < 20000) return false;   // 20 秒ごとに繋ぎ直す
    lastTry = now;
    // 一覧の Wi-Fi を 1 つずつ順に試す(待たずに戻る。つながるまで 20 秒ごとに次へ)
    static size_t next = 0;
    if (WIFI_NETWORK_COUNT == 0) return false;
    const WifiNetwork &w = WIFI_NETWORKS[next % WIFI_NETWORK_COUNT];
    next++;
    Serial.printf("wifi: retry (%s)\n", w.ssid);
    WiFi.disconnect();
    WiFi.begin(w.ssid, w.pass);
    return false;
  }
  if (!timeRequested) {
    sendText("wifi ok");
    configTzTime("JST-9", "ntp.nict.jp", "pool.ntp.org");
    timeRequested = true;
    lastTry = now;
    return false;
  }
  struct tm t;
  // 起動しただけのときも、前の時刻が残っていることがあるので、時刻合わせが終わったかは SNTP の状態で見る
  if (sntp_get_sync_status() != SNTP_SYNC_STATUS_COMPLETED || !getLocalTime(&t, 0)) {
    if (now - lastTry > 30000) timeRequested = false;   // 30 秒たっても合わなければ、もう一度頼む
    return false;
  }
  timeSynced = true;
  sendText("time ok");
  return true;
}

// 現在時刻を stepSec 秒単位に四捨五入した番号を返す → 時刻の番号
inline uint32_t timeStep(uint32_t stepSec) {
  return (time(nullptr) + stepSec / 2) / stepSec;
}

// 秘密鍵と現在時刻から 6 桁の TOTP トークンを作る → 6 桁のトークン
inline String totp(const uint8_t *key, size_t keyLen, uint32_t stepSec) {
  uint64_t t = timeStep(stepSec);
  uint8_t msg[8], h[20];
  for (int i = 7; i >= 0; i--) {
    msg[i] = t & 0xFF;
    t >>= 8;
  }
  mbedtls_md_hmac(mbedtls_md_info_from_type(MBEDTLS_MD_SHA1), key, keyLen, msg, 8, h);
  int o = h[19] & 0x0F;
  uint32_t code = (((uint32_t)h[o] & 0x7F) << 24 | (uint32_t)h[o + 1] << 16 |
                   (uint32_t)h[o + 2] << 8 | h[o + 3]) % 1000000;
  char buf[7];
  snprintf(buf, sizeof(buf), "%06lu", (unsigned long)code);
  return buf;
}

// Wi-Fi 接続と時刻合わせを行い、結果を送る
inline void totpBegin() {
  bool wifiOk = wifiConnectAny();
  sendText(wifiOk ? "wifi ok" : "wifi failed");
  timeSynced = wifiOk && syncTime();
  sendText(timeSynced ? "time ok" : "time failed");
}

// 今のトークンを "TOTP 123456" の形で送る 時刻が未設定なら "time not synced" を送る
inline void sendTotp() {
  if (!timeSynced) {
    sendText("time not synced");
    return;
  }
  sendText("TOTP " + totp(TOTP_KEY, TOTP_KEY_LEN, TOTP_PERIOD_SEC));
}

// 毎分 0 秒を過ぎたらトークンを送る。loop から呼び続ける
inline void serviceTotp() {
  if (!timeSynced) return;
  uint32_t minute = time(nullptr) / 60;
  if (minute == lastSentMinute) return;
  lastSentMinute = minute;
  sendTotp();
}

// QR コードに入れる URL(QR 用の鍵の TOTP をクエリに付ける) → 時刻が未設定なら空
inline String qrUrl() {
  if (!timeSynced) return "";
  // 最後に、今使っている補正データの番号を付ける(PlotSender が「補正ありで描いた」の元にする表を探すため)
  String id = corr.id;
  id.toUpperCase();
  if (id.length() == 0) id = "U";   // 番号のない古い補正データ
  return String(QR_URL_BASE) + totp(TOTP_KEY_QR, TOTP_KEY_QR_LEN, QR_TOTP_PERIOD_SEC) + "/" + id;
}

// QR の番号(30 秒ごとに変わる)。変わったら QR を描き直す
inline uint32_t qrStep() {
  return timeSynced ? timeStep(QR_TOTP_PERIOD_SEC) : 0;
}
