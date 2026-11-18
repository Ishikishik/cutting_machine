// ライブ描画: PC のページ(PlotSender の文字(SVG)の欄)から Web Serial で項目を 1 つずつ受け取り、すぐに描く
//
// 流れ(1 行 = 1 メッセージ):
//   ページ → live            ライブを始める(動作のタスク。キャリブレーション → ペンぬぐい → "live ready" を返す)
//   ページ → L <番号> <base64>  BEZ3 の 1 項目(線か字。jobs/SdPlot.h)。受け取ったら待ち行列に入れる
//   機械 → ld <番号>          その項目を描き終わった(ページは描き終わりを待ちながら、少しずつ先に送る)
//   ページ → lend             ライブを終える(待ち行列を描き終えたら待機位置へ。"live end" を返す)
//   x / BTN2                   すぐ止める
// 次の項目が LIVE_PEN_IDLE_MS 来なければペンを上げる(打っている途中で止まっている間に、インクがにじまないように)
#pragma once

#include <Arduino.h>
#include <mbedtls/base64.h>
#include "SdPlot.h"
#include "PlotTest.h"   // prepareForCalibration
#include "StrokeFont.h"
#include "../comm/SerialLink.h"
#include "../motion/Park.h"
#include "../motion/PenWipe.h"

const int LIVE_QUEUE_LEN = 32;
const uint32_t LIVE_PEN_IDLE_MS = 400;
const int LIVE_MAX_ITEM = 2048;     // 1 項目の大きさの上限 [バイト](ページは線を 64 区間ごとに分けて送る)
const int LIVE_MAX_POINTS = 2000;   // 1 画を折れ線にしたときの点の上限

struct LiveItem {
  uint32_t seq;
  uint16_t len;
  uint8_t data[LIVE_MAX_ITEM];
};

inline QueueHandle_t liveQueue = nullptr;
inline volatile bool liveActive = false;
inline volatile bool liveEndRequested = false;

// 画面のタスクで、受け取った "L <番号> <base64>" を待ち行列に入れる
inline void liveReceive(const String &line) {
  if (!liveActive || !liveQueue) { sendText("live not running"); return; }
  const int sp = line.indexOf(' ', 2);
  if (sp < 0) { sendText("live bad"); return; }
  LiveItem *it = (LiveItem *)heap_caps_malloc(sizeof(LiveItem), MALLOC_CAP_SPIRAM);   // 内部 RAM は Wi-Fi と HTTPS に残す
  if (!it) { sendText("live no memory"); return; }
  it->seq = (uint32_t)line.substring(2, sp).toInt();
  size_t len = 0;
  const String b64 = line.substring(sp + 1);
  const uint32_t seq = it->seq;
  if (mbedtls_base64_decode(it->data, LIVE_MAX_ITEM, &len, (const unsigned char *)b64.c_str(), b64.length()) != 0 || len < 2) {
    free(it);
    sendText("live bad " + String(seq));
    return;
  }
  it->len = len;
  if (xQueueSend(liveQueue, &it, 0) != pdTRUE) {
    free(it);
    sendText("live full " + String(seq));
  }
}

// ---- 動作のタスク ----

struct LivePen {
  bool down = false;
  float lastX = 0, lastY = 0;
  uint32_t lastDrawMs = 0;
};

// 1 画(始点と区間)を描く。腕が届かない所は飛ばす → 止められたら false
inline bool liveDrawStroke(LivePen &pen, float x, float y, int segs, const float *c6) {
  static float xs[LIVE_MAX_POINTS], ys[LIVE_MAX_POINTS];
  static bool reach[LIVE_MAX_POINTS];
  int n = 0;
  xs[n] = x; ys[n] = y; n++;
  float cx = x, cy = y;
  for (int k = 0; k < segs; k++) {
    const float *c = c6 + 6 * k;
    const int steps = bezSteps(cx, cy, c);
    for (int i = 1; i <= steps && n < LIVE_MAX_POINTS; i++) {
      bezPoint(cx, cy, c, (float)i / steps, xs[n], ys[n]);
      n++;
    }
    cx = c[4];
    cy = c[5];
  }
  for (int i = 0; i < n; i++) reach[i] = isInMoveArea(xs[i], ys[i]) && plotterReachable(xs[i], ys[i]);
  // 届く点の続きごとに描く
  for (int i = 0; i < n;) {
    if (!reach[i]) { i++; continue; }
    int j = i;
    while (j + 1 < n && reach[j + 1]) j++;
    float len = 0;
    for (int k = i + 1; k <= j; k++) len += hypotf(xs[k] - xs[k - 1], ys[k] - ys[k - 1]);
    if (!(pen.down && hypotf(xs[i] - pen.lastX, ys[i] - pen.lastY) <= tuning.joinGap)) {
      penUp();
      pen.down = false;
      if (!sdPlotTravelTo(xs[i], ys[i])) return false;
      penDown();
      pen.down = true;
    }
    if (j > i && !plotterDrawPolyline(xs + i + 1, ys + i + 1, j - i, strokeSpeed(len, tuning.plotSpeed))) return false;
    pen.lastX = xs[j];
    pen.lastY = ys[j];
    i = j + 1;
  }
  return true;
}

// 1 項目(BEZ3 の線か字)を描く → 止められたら false
inline bool liveDrawItem(LivePen &pen, const LiveItem &it) {
  static float seg[GLYPH_MAX_SEGS * 6 > 6 * 200 ? GLYPH_MAX_SEGS * 6 : 6 * 200];
  static Glyph glyph;
  const uint8_t *p = it.data;
  uint16_t segs;
  memcpy(&segs, p, 2);
  if (segs == BEZ_GLYPH) {
    if (it.len < 31) return true;
    GlyphRef r;
    r.font = p[2];
    memcpy(&r.cp, p + 3, 4);
    memcpy(r.m, p + 7, 24);
    if (!strokeFontLoad(r.font, r.cp, glyph)) { Serial.printf("live: no glyph U+%04lX\n", (unsigned long)r.cp); return true; }
    for (int j = 0; j < glyph.strokes; j++) {
      const float *g = glyph.pts + glyph.first[j];
      float sx, sy;
      glyphToMachine(r, g[0], g[1], sx, sy);
      for (int k = 0; k < glyph.segs[j] * 6; k += 2) glyphToMachine(r, g[2 + k], g[3 + k], seg[k], seg[k + 1]);
      if (!liveDrawStroke(pen, sx, sy, glyph.segs[j], seg)) return false;
    }
    return true;
  }
  if (segs > 200 || it.len < 6 + 12 * segs) return true;   // 大きすぎる・壊れている項目は飛ばす
  int16_t v[2];
  memcpy(v, p + 2, 4);
  for (int k = 0; k < segs * 6; k++) {
    int16_t q;
    memcpy(&q, p + 6 + 2 * k, 2);
    seg[k] = q * BEZ_UNIT_MM;
  }
  return liveDrawStroke(pen, v[0] * BEZ_UNIT_MM, v[1] * BEZ_UNIT_MM, segs, seg);
}

// 待ち行列を空にする
inline void liveDrain() {
  LiveItem *it;
  while (liveQueue && xQueueReceive(liveQueue, &it, 0) == pdTRUE) free(it);
}

// ライブ描画(動作のタスク)。lend か止める操作まで続ける
inline void liveRun() {
  if (!liveQueue) liveQueue = xQueueCreate(LIVE_QUEUE_LEN, sizeof(LiveItem *));
  liveDrain();
  liveEndRequested = false;
  plotterClearStop();
  bool ok = true;
  if (tuning.autoCal) ok = prepareForCalibration("live") && runCalibration(true);
  float x, y;
  if (ok && !plotterGetPosition(x, y)) ok = false;
  if (!ok) { sendText("live NG: calibration"); parkNow(); return; }
  penWipe();
  liveActive = true;
  sendText("live ready");
  LivePen pen;
  while (true) {
    if (checkStop()) break;
    LiveItem *it = nullptr;
    if (xQueueReceive(liveQueue, &it, pdMS_TO_TICKS(30)) == pdTRUE) {
      const bool drawn = liveDrawItem(pen, *it);
      const uint32_t seq = it->seq;
      free(it);
      if (!drawn) break;   // 止められた
      sendText("ld " + String(seq));
      pen.lastDrawMs = millis();
    } else {
      if (pen.down && millis() - pen.lastDrawMs > LIVE_PEN_IDLE_MS) { penUp(); pen.down = false; }
      if (liveEndRequested) break;
    }
  }
  liveActive = false;
  liveDrain();
  penUp();
  parkNow();
  sendText("live end");
}
