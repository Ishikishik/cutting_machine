// PlotSender から届いた絵を SD に保存する
//
// ページで「プロッタの SD へ送る」を押すと、サーバーが絵(BEZ2 の .bez)を預かる(PlotSender の server/main.py の /api/plots)。
// 機械は Wi-Fi で 30 秒ごとにサーバーを確認し、待っている絵を /plots/<UUID>.bez に保存して、サーバーに受け取ったと伝える。
// 入れる前に、星のない古い絵を消す(drivers/SdCard.h の sdMakeRoomForPlot)。
// 通信は別のタスク(コア 0)で行うので、画面とボタンは止まらない。動作中は確認を始めない
#pragma once

#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <SD.h>
#include "NetLock.h"
#include "Totp.h"
#include "../drivers/SdCard.h"
#include "../config/Tuning.h"

static const char *PLOTS_URL = "https://plotsender.otterstb.com/api/plots";
static const char *PLOT_TMP_PATH = "/plots/.receiving";   // 受け取り途中(. で始まるので一覧に出ない)
const uint32_t PLOT_SYNC_INTERVAL_MS = 30000;
const int PLOT_SYNC_MAX_PER_ROUND = 5;            // 1 回の確認で受け取る数
const size_t PLOT_MAX_BYTES = 1500 * 1024;        // サーバーの上限と同じ

inline volatile bool plotSyncing = false;
inline volatile uint32_t plotSyncSeq = 0;          // 新しい絵を保存するたびに増やす(画面が一覧を読み直す)
inline uint32_t plotSyncNextMs = 5000;             // 次に確認する時刻(millis)

// base64 の文字を受け取り、元のバイトにして SD のファイルへ書く(HTTPClient::writeToStream に渡す)
class Base64SdWriter : public Stream {
  File &f_;
  uint8_t out_[512];
  size_t outLen_ = 0;
  uint32_t quad_ = 0;
  int have_ = 0, pad_ = 0;

  static int val(uint8_t c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
  }
  void put(uint8_t b) {
    out_[outLen_++] = b;
    if (outLen_ == sizeof(out_)) flushOut();
  }

 public:
  size_t written = 0;
  bool bad = false;

  explicit Base64SdWriter(File &f) : f_(f) {}

  void flushOut() {
    if (outLen_ == 0) return;
    Spi2Lock lock;
    if (f_.write(out_, outLen_) != outLen_) bad = true;
    written += outLen_;
    outLen_ = 0;
  }

  size_t write(uint8_t c) override {
    if (c == '=') { pad_++; return 1; }
    const int v = val(c);
    if (v < 0) { if (c != '\r' && c != '\n') bad = true; return 1; }
    if (pad_) bad = true;   // = のあとに文字がある
    quad_ = quad_ << 6 | v;
    if (++have_ == 4) {
      put(quad_ >> 16);
      put(quad_ >> 8);
      put(quad_);
      have_ = 0;
      quad_ = 0;
    }
    return 1;
  }
  size_t write(const uint8_t *buf, size_t size) override {
    for (size_t i = 0; i < size; i++) write(buf[i]);
    return size;
  }
  // 最後の 4 文字に満たない分(= で埋めたところ)を書く
  void finish() {
    if (have_ == 2 && pad_ == 2) put(quad_ >> 4);
    else if (have_ == 3 && pad_ == 1) { put(quad_ >> 10); put(quad_ >> 2); }
    else if (have_ != 0) bad = true;
    flushOut();
  }
  int available() override { return 0; }
  int read() override { return -1; }
  int peek() override { return -1; }
  void flush() override {}
};

inline String plotSyncToken() { return totp(TOTP_KEY, TOTP_KEY_LEN, TOTP_PERIOD_SEC); }

// HTTPS の準備(補正データの確認と同じ設定)
inline void plotHttpBegin(WiFiClientSecure &client, HTTPClient &http) {
  client.setInsecure();            // 証明書は確かめない(受け取った絵は形式と大きさを確かめる)
  client.setHandshakeTimeout(10);
  http.setConnectTimeout(8000);
  http.setTimeout(8000);
}

// 通信の関数は noinline にする。WiFiClientSecure は大きいので、1 つの関数にまとめて展開されると、
// 一覧・受け取り・受け取った通知の 3 つ分がタスクのスタックに同時に乗り、TLS の準備の分と合わせてあふれる
// (スタックがあふれると、ESP32 は再起動する)

// 1 枚受け取った結果
enum class PlotRecv { Saved, Skip, Stop };   // 保存した / この絵は飛ばして次へ / 今回はここでやめる

// 1 枚受け取って /plots/<id>.bez に保存する
__attribute__((noinline)) inline PlotRecv plotReceiveOne(const char *id, size_t size) {
  if (size < BEZ2_HEAD || size > PLOT_MAX_BYTES) { Serial.printf("plots: %s bad size %u\n", id, (unsigned)size); return PlotRecv::Skip; }
  if (!sdMakeRoomForPlot(size)) { Serial.println("plots: SD full (starred plots are kept)"); return PlotRecv::Stop; }

  WiFiClientSecure client;
  HTTPClient http;
  plotHttpBegin(client, http);
  if (!http.begin(client, String(PLOTS_URL) + "/file?id=" + id + "&token=" + plotSyncToken())) return PlotRecv::Stop;
  const int code = http.GET();
  if (code != 200) {
    // 404: 送った直後でサーバーにまだ見えていない(次の確認でやり直す)。410: もうない(サーバーが一覧から消した)
    // どちらも、この絵は飛ばして次の絵へ進む(前は止めていたので、1 枚が取れないと後ろの絵が全部届かなかった)
    Serial.printf("plots: %s HTTP %d%s\n", id, code, code == 410 ? " (gone, skipped)" : code == 404 ? " (not yet, retry later)" : "");
    http.end();
    return code == 404 || code == 410 ? PlotRecv::Skip : PlotRecv::Stop;
  }
  File f;
  {
    Spi2Lock lock;
    SD.remove(PLOT_TMP_PATH);
    f = SD.open(PLOT_TMP_PATH, FILE_WRITE);
  }
  if (!f) { http.end(); Serial.println("plots: cannot write SD"); return PlotRecv::Stop; }
  Base64SdWriter out(f);
  const int got = http.writeToStream(&out);   // チャンク転送でも中身だけが届く
  http.end();
  out.finish();
  {
    Spi2Lock lock;
    f.close();
  }
  if (got < 0 || out.bad || out.written != size) {
    Serial.printf("plots: %s receive NG (%d, %u / %u bytes)\n", id, got, (unsigned)out.written, (unsigned)size);
    return PlotRecv::Stop;
  }

  // 頭を確かめてから名前を付け替える(UUID はファイル名と同じはず)
  Spi2Lock lock;
  f = SD.open(PLOT_TMP_PATH, FILE_READ);
  PlotInfo info;
  uint16_t strokes = 0;
  const bool ok = bezReadHeader(f, strokes, &info) && info.managed;
  if (f) f.close();
  if (!ok) { Serial.printf("plots: %s bad file\n", id); return PlotRecv::Skip; }
  const String path = String(PLOT_DIR) + "/" + id + ".bez";
  SD.remove(path);
  if (!SD.rename(PLOT_TMP_PATH, path)) { Serial.printf("plots: rename NG %s\n", path.c_str()); return PlotRecv::Stop; }
  Serial.printf("plots: saved %s \"%s\"%s, %u strokes, %u bytes\n", path.c_str(), info.name.c_str(),
                info.starred ? " *" : "", strokes, (unsigned)size);
  return PlotRecv::Saved;
}

// サーバーに受け取ったと伝える(サーバーは預かった絵を消す)
__attribute__((noinline)) inline bool plotAck(const char *id) {
  WiFiClientSecure client;
  HTTPClient http;
  plotHttpBegin(client, http);
  if (!http.begin(client, String(PLOTS_URL) + "/ack?id=" + id + "&token=" + plotSyncToken())) return false;
  const int code = http.POST("");
  http.end();
  return code == 200;
}

// 待っている絵の一覧(JSON)を body に入れる → 取れたら true
__attribute__((noinline)) inline bool plotFetchPending(String &body) {
  WiFiClientSecure client;
  HTTPClient http;
  plotHttpBegin(client, http);
  if (!http.begin(client, String(PLOTS_URL) + "/pending?token=" + plotSyncToken())) return false;
  const int code = http.GET();
  if (code != 200) {
    Serial.printf("plots: pending HTTP %d\n", code);
    http.end();
    return false;
  }
  body = http.getString();
  http.end();
  return true;
}

// 待っている絵の一覧を聞いて、順に受け取る
__attribute__((noinline)) inline void plotSyncOnce() {
  if (WiFi.status() != WL_CONNECTED || !timeSynced || !sdReady) return;
  String body;
  if (!plotFetchPending(body)) return;
  JsonDocument doc;
  if (deserializeJson(doc, body)) { Serial.println("plots: bad JSON"); return; }
  JsonArrayConst list = doc["plots"];
  int done = 0;
  for (JsonObjectConst p : list) {
    if (done >= PLOT_SYNC_MAX_PER_ROUND) break;
    const char *id = p["id"] | "";
    const size_t size = p["size"] | 0;
    if (strlen(id) != 32 || strspn(id, "0123456789abcdef") != 32) continue;   // ファイル名にするので確かめる
    const PlotRecv r = plotReceiveOne(id, size);
    if (r == PlotRecv::Stop) break;       // 通信や SD の失敗。次の確認でやり直す(サーバーにはまだ残っている)
    if (r == PlotRecv::Skip) continue;
    plotSyncSeq = plotSyncSeq + 1;
    if (!plotAck(id)) Serial.printf("plots: ack NG %s (next time it is saved again)\n", id);
    done++;
  }
}

// 通信のタスク(NetTask.h)から呼ぶ。補正データの確認のあとに毎回呼ばれる
inline void plotSyncRun() {
  if (tuning.plotSync) {
    plotSyncOnce();
  }
  plotSyncNextMs = millis() + PLOT_SYNC_INTERVAL_MS;
  plotSyncing = false;
}

// 次の画面のループで確認する(Plot のタブを開いたときなど)
inline void plotSyncSoon() { plotSyncNextMs = millis(); }

// 画面のタスクから、動作していないときに呼ぶ。PLOT_SYNC_INTERVAL_MS ごとに通信のタスクを起こす
inline void plotSyncService() {
  if (!tuning.plotSync || plotSyncing || !timeSynced || WiFi.status() != WL_CONNECTED) return;
  if ((int32_t)(millis() - plotSyncNextMs) < 0) return;
  plotSyncing = true;
  netRequest();
}
