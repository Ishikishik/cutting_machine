// PlotSender のサーバーから、最新の補正データを受け取る(起動時と、Setting のタブを開いたときだけ)
// サーバーの補正データは、PlotSender のパンタグラフのタブの一番下で、格子の写真から作られる
// 受け取ったものは NVS と SD(/correction.bin)の両方に保存する。フラッシュを消しても SD から戻せる
#pragma once

#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <esp_heap_caps.h>
#include <SD.h>
#include "../motion/Correction.h"
#include "../drivers/SdCard.h"
#include "NetLock.h"

static const char *CORRECTION_URL = "https://plotsender.otterstb.com/api/correction";

static const char *CORRECTION_SD_PATH = "/correction.bin";   // SD のバックアップ(CorrectionMeta、dx、dy の順)

inline bool correctionEverChecked = false;
// 最後に確認した結果(Setting のタブに出す)。確認のタスクからも書くので String ではなく固定の配列にする
inline char correctionCheckResult[40] = "not checked";
inline volatile uint32_t correctionResultSeq = 0;   // 結果が変わるたびに増やす(画面の描き直しに使う)
inline volatile bool correctionFetching = false;    // 確認のタスクが動いている
inline volatile bool correctionPending = false;     // 取ってきた新しい表を、まだ使い始めていない
inline CorrectionData *correctionNew = nullptr;     // 取ってきた新しい表(PSRAM に置く。内部 RAM は HTTPS に残す)

// 今の補正データを SD に保存する
inline void correctionSaveSd() {
  if (!sdReady) return;
  float *buf[2] = {correctionScratch, correctionScratch + CORR_MAX_N * CORR_MAX_N};
  CorrectionMeta m;
  correctionToMeta(m, buf[0], buf[1]);
  const size_t bytes = sizeof(float) * m.nx * m.ny;
  Spi2Lock lock;
  File f = SD.open(CORRECTION_SD_PATH, FILE_WRITE);
  if (!f) return;
  f.write((const uint8_t *)&m, sizeof(m));
  f.write((const uint8_t *)buf[0], bytes);
  f.write((const uint8_t *)buf[1], bytes);
  f.close();
}

// sdBegin のあとに 1 回呼ぶ。SD の補正データが今のもの(NVS かファームの表)より新しければ使う。
// 書き込みでフラッシュが消えたときも、SD から戻せる。逆に NVS の方が新しければ SD を書き直す
inline void correctionLoadSd() {
  if (!sdReady) return;
  float *buf[2] = {correctionScratch, correctionScratch + CORR_MAX_N * CORR_MAX_N};
  CorrectionMeta m;
  bool ok = false;
  {
    Spi2Lock lock;
    File f = SD.open(CORRECTION_SD_PATH, FILE_READ);
    if (f) {
      if (f.read((uint8_t *)&m, sizeof(m)) == sizeof(m) && correctionMetaValid(m)) {
        const size_t bytes = sizeof(float) * m.nx * m.ny;
        ok = f.read((uint8_t *)buf[0], bytes) == bytes && f.read((uint8_t *)buf[1], bytes) == bytes;
      }
      f.close();
    }
  }
  const bool builtIn = strcmp(corr.version, "built-in") == 0;
  if (ok && (builtIn || strcmp(m.version, corr.version) > 0)) {   // 日時は "YYYY-MM-DD HH:MM" なので文字列で比べられる
    correctionFromMeta(m, buf[0], buf[1]);
    correctionSave(corr);   // NVS にも戻す
    Serial.printf("correction: restored from SD (%s)\n", corr.version);
  } else if (!builtIn && (!ok || strcmp(m.version, corr.version) < 0)) {
    correctionSaveSd();     // SD の方が古い(か無い)ので書き直す
  }
}

// 確認した時刻と結果を記録する
inline void correctionSetResult(const char *text) {
  struct tm t;
  char hhmm[8] = "--:--";
  if (getLocalTime(&t, 0)) strftime(hhmm, sizeof(hhmm), "%H:%M", &t);
  snprintf(correctionCheckResult, sizeof(correctionCheckResult), "%s %s", hhmm, text);
  correctionResultSeq = correctionResultSeq + 1;
}

inline void correctionSetStatus(const char *text) {
  strlcpy(correctionCheckResult, text, sizeof(correctionCheckResult));
  correctionResultSeq = correctionResultSeq + 1;
}

// サーバーの最新を取りに行き、今のものと違えば correctionNew に入れる(使い始めるのは correctionApplyPending)→ 確認できたら true
// 通信に数秒〜十数秒かかるので、画面のタスクでは呼ばない(correctionFetchStart で別のタスクから呼ぶ)
inline bool correctionDownload() {
  const uint32_t t0 = millis();
  Serial.printf("correction check: start (Wi-Fi %d, PSRAM free %u, internal free %u, largest block %u)\n", (int)WiFi.status(),
                (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
                (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
                (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
  if (WiFi.status() != WL_CONNECTED) { correctionSetResult("no Wi-Fi"); return false; }
  WiFiClientSecure client;
  client.setInsecure();          // 証明書は確かめない(受け取るのは補正の表だけ。値は下で範囲を確かめる)
  client.setHandshakeTimeout(10);  // TLS の準備の待ち時間 [s](何もしないと 120 秒待つ)
  HTTPClient http;
  http.setConnectTimeout(8000);
  http.setTimeout(8000);
  if (!http.begin(client, CORRECTION_URL)) { correctionSetResult("connect NG"); return false; }
  const int code = http.GET();
  Serial.printf("correction check: HTTP %d after %lu ms\n", code, (unsigned long)(millis() - t0));
  if (code != 200) {   // 404 はまだサーバーに補正データがないとき
    // 失敗したときは内部 RAM の空きも出す(HTTPS の準備には、まとまった内部 RAM が要る)
    Serial.printf("correction check: HTTP %d (internal free %u, largest block %u)\n", code,
                  (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
                  (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
    http.end();
    correctionSetResult(code == 404 ? "none on server" : ("HTTP " + String(code)).c_str());
    return code == 404;
  }
  const String body = http.getString();
  http.end();
  Serial.printf("correction check: %u bytes after %lu ms\n", (unsigned)body.length(), (unsigned long)(millis() - t0));

  JsonDocument doc;
  if (deserializeJson(doc, body)) {
    Serial.println("correction check: bad JSON");
    correctionSetResult("bad data");
    return false;
  }
  const char *version = doc["version"] | "";
  if (strcmp(version, corr.version) == 0) { correctionSetResult("up to date"); return true; }   // 同じものを使っている

  CorrectionData &d = *correctionNew;
  d.nx = doc["nx"] | 0;
  d.ny = doc["ny"] | 0;
  JsonArrayConst dx = doc["dx"], dy = doc["dy"];
  JsonObjectConst dir = doc["dir"];
  if (d.nx < 2 || d.nx > CORR_MAX_N || d.ny < 2 || d.ny > CORR_MAX_N ||
      dx.size() != (size_t)(d.nx * d.ny) || dy.size() != (size_t)(d.nx * d.ny) || dir.isNull()) {
    Serial.println("correction check: bad table");
    correctionSetResult("bad data");
    return false;
  }
  d.x0 = doc["x0"] | 0.0f;
  d.y0 = doc["y0"] | 0.0f;
  d.step = doc["step"] | 0.0f;
  if (d.step <= 0) return false;
  for (int i = 0; i < d.nx; i++) for (int j = 0; j < d.ny; j++) {
    d.dx[i][j] = dx[i * d.ny + j] | 0.0f;
    d.dy[i][j] = dy[i * d.ny + j] | 0.0f;
  }
  d.dirCx = dir["cx"] | 0.0f;
  d.dirSx = dir["sx"] | 1.0f;
  d.dirCy = dir["cy"] | 0.0f;
  d.dirSy = dir["sy"] | 1.0f;
  for (int k = 0; k < 3; k++) {
    d.dirXY[k] = dir["xy"][k] | 0.0f;
    d.dirYX[k] = dir["yx"][k] | 0.0f;
  }
  // 機構の寸法(写真から逆算したもの)。無ければ設計値
  JsonObjectConst gj = doc["geom"];
  const Geometry def = geometryDefault();
  if (gj.isNull()) {
    d.geom = def;
    d.geomFitted = false;
  } else {
    d.geom = {gj["d"] | def.d, gj["l1a"] | def.l1a, gj["l1b"] | def.l1b, gj["l2a"] | def.l2a, gj["l2b"] | def.l2b,
              gj["e"] | def.e, gj["offA"] | 0.0f, gj["offB"] | 0.0f, gj["tx"] | 0.0f, gj["ty"] | 0.0f, gj["rot"] | 0.0f};
    d.geomFitted = true;
    // 設計値から大きく離れた値は使わない(PlotSender の geometry.js の LIMIT と同じくらい)
    const float lengths[] = {d.geom.d - def.d, d.geom.l1a - def.l1a, d.geom.l1b - def.l1b, d.geom.l2a - def.l2a,
                             d.geom.l2b - def.l2b, d.geom.e - def.e};
    bool ok = fabsf(d.geom.offA) <= 10 && fabsf(d.geom.offB) <= 10 && fabsf(d.geom.tx) <= 15 &&
              fabsf(d.geom.ty) <= 15 && fabsf(d.geom.rot) <= 5;
    for (float v : lengths) ok = ok && fabsf(v) <= 8;
    if (!ok) {
      Serial.println("correction check: geometry out of range");
      correctionSetResult("bad geometry");
      return false;
    }
  }
  // 角度のむらの係数(写真から当てはめたもの)。無ければファームの値
  JsonObjectConst wj = doc["wave"];
  d.wave = waveDefault();
  d.waveFitted = false;
  if (!wj.isNull()) {
    JsonArrayConst h = wj["h"], ac = wj["a"]["cos"], as = wj["a"]["sin"], bc = wj["b"]["cos"], bs = wj["b"]["sin"];
    const int n = h.size();
    if (n < 1 || n > WAVE_MAX_TERMS || ac.size() != (size_t)n || as.size() != (size_t)n || bc.size() != (size_t)n || bs.size() != (size_t)n) {
      Serial.println("correction check: bad wave");
      correctionSetResult("bad wave");
      return false;
    }
    d.wave.n = n;
    bool ok = true;
    for (int k = 0; k < n; k++) {
      d.wave.h[k] = h[k] | 0.0f;
      d.wave.aCos[k] = ac[k] | 0.0f; d.wave.aSin[k] = as[k] | 0.0f;
      d.wave.bCos[k] = bc[k] | 0.0f; d.wave.bSin[k] = bs[k] | 0.0f;
      ok = ok && d.wave.h[k] > 0 && d.wave.h[k] <= 16 && fabsf(d.wave.aCos[k]) < 0.5f && fabsf(d.wave.aSin[k]) < 0.5f &&
           fabsf(d.wave.bCos[k]) < 0.5f && fabsf(d.wave.bSin[k]) < 0.5f;   // むらは 0.5 度より十分小さい
    }
    if (!ok) {
      Serial.println("correction check: wave out of range");
      correctionSetResult("bad wave");
      return false;
    }
    d.waveFitted = true;
  }
  strlcpy(d.version, version, sizeof(d.version));
  strlcpy(d.id, doc["id"] | "", sizeof(d.id));   // 古い補正データには番号がない(QR では U になる)
  correctionPending = true;
  correctionSetResult("downloaded");
  return true;
}

// 通信のタスク(NetTask.h)から呼ぶ。頼まれていれば確認する
inline void correctionFetchRun() {
  if (!correctionFetching) return;
  correctionDownload();
  Serial.printf("correction check: done (%s)\n", correctionCheckResult);
  correctionFetching = false;
}

// 確認を通信のタスク(コア 0)に頼む。画面とボタンは止まらない → 頼んだら true(確認中なら false)
inline bool correctionFetchStart() {
  if (correctionFetching || correctionPending) return false;
  correctionEverChecked = true;
  if (!correctionNew) {
    correctionNew = (CorrectionData *)heap_caps_malloc(sizeof(CorrectionData), MALLOC_CAP_SPIRAM);
    if (!correctionNew) correctionNew = (CorrectionData *)malloc(sizeof(CorrectionData));
    if (!correctionNew) { correctionSetStatus("no memory"); return false; }
  }
  correctionFetching = true;
  correctionSetStatus("checking...");
  netRequest();
  return true;
}

// 取ってきた表を使い始める。画面のタスクから、動作していないときだけ呼ぶ(描いている途中に表を変えないため)
inline void correctionApplyPending() {
  if (!correctionPending || correctionFetching) return;
  correctionSave(*correctionNew);
  correctionSaveSd();
  correctionPending = false;
  correctionSetResult("updated");
}

// 画面のタスクで毎回呼ぶ(動作していないとき)。起動して最初の 1 回だけ確認を始め、取ってきた表を使い始める
inline void correctionSyncService() {
  if (!correctionEverChecked) correctionFetchStart();
  correctionApplyPending();
}
