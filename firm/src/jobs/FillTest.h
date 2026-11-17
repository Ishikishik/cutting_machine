// 塗りつぶしの調整用: 同じ図形を、輪の間隔(fillpitch)を変えて並べて塗る(コマンド ft)
//
//   ft        … 間隔 FILL_TEST_PITCHES の 5 列を塗る(どの列がどの間隔かはシリアルに出す)
//   ft 0.3    … 間隔 0.3 mm の 1 列だけを塗る
// 1 列の図形(紙の奥から手前へ): 小さな点(直径 1 mm)、丸(直径 2 mm)、穴あきの丸(直径 6 mm、穴 2 mm)、
//   四角(7 mm)、輪(外径 7 mm、内径 4 mm)。列の手前に、何列目かを短い線の本数で描く(1 本 = 1 列目)
// 前に Calibrate と同じくキャリブレーションをする(位置が分からなければ、右の腕 B を手で真上に向けておく)
#pragma once

#include <Arduino.h>
#include <math.h>
#include "Fill.h"
#include "PlotTest.h"
#include "../motion/Park.h"

static const float FILL_TEST_PITCHES[] = {0.25f, 0.30f, 0.35f, 0.40f, 0.50f};
const int FILL_TEST_COLUMNS = sizeof(FILL_TEST_PITCHES) / sizeof(FILL_TEST_PITCHES[0]);

// ペンを上げたまま移動する(直線で通れないときは (0, 110) を通る。SdPlot と同じ)
inline bool fillTestTravel(float x, float y) {
  float fx = x, fy = y;
  plotterGetPosition(fx, fy);
  const bool ok = plotterCanMoveTo(x, y)
      ? plotterMoveTo(x, y, tuning.travelSpeed)
      : plotterMoveTo(0.0f, 110.0f, tuning.travelSpeed) && plotterMoveTo(x, y, tuning.travelSpeed);
  if (ok) travelSettle(fx, fy, x, y);
  return ok;
}

// 円の輪を s に足す(ccw = false なら逆回り。穴にする)
inline void fillTestCircle(FillShape &s, float cx, float cy, float r, bool ccw = true) {
  const int n = max(24, (int)(2 * (float)M_PI * r / 0.2f));
  const int start = s.ringStart[s.rings];
  for (int k = 0; k < n; k++) {
    const float a = (ccw ? 1 : -1) * 2 * (float)M_PI * k / n;
    s.xs[start + k] = cx + r * cosf(a);
    s.ys[start + k] = cy + r * sinf(a);
  }
  s.rings++;
  s.ringStart[s.rings] = start + n;
}

inline void fillTestSquare(FillShape &s, float cx, float cy, float half) {
  const int start = s.ringStart[s.rings];
  const float xs[4] = {cx - half, cx + half, cx + half, cx - half}, ys[4] = {cy - half, cy - half, cy + half, cy + half};
  for (int k = 0; k < 4; k++) { s.xs[start + k] = xs[k]; s.ys[start + k] = ys[k]; }
  s.rings++;
  s.ringStart[s.rings] = start + 4;
}

// 1 列(x を中心)の図形を、間隔 pitch で塗る → 止めたら false
inline bool fillTestColumn(float x, float pitch, int index) {
  tuning.fillPitch = pitch;
  FillShape s;
  s.xs = fillShapeX;
  s.ys = fillShapeY;
  auto shape = [&](void (*build)(FillShape &, float), float y) {
    s.rings = 0;
    s.ringStart[0] = 0;
    build(s, y);
    return fillShape(s, fillTestTravel);
  };
  static float cx;
  cx = x;
  // 紙の奥(y が大きい)から手前へ
  if (!shape([](FillShape &t, float y) { fillTestCircle(t, cx, y, 0.5f); }, 140)) return false;
  if (!shape([](FillShape &t, float y) { fillTestCircle(t, cx, y, 1.0f); }, 134)) return false;
  if (!shape([](FillShape &t, float y) { fillTestCircle(t, cx, y, 3.0f); fillTestCircle(t, cx + 0.8f, y + 0.8f, 1.0f, false); }, 125)) return false;
  if (!shape([](FillShape &t, float y) { fillTestSquare(t, cx, y, 3.5f); }, 113)) return false;
  if (!shape([](FillShape &t, float y) { fillTestCircle(t, cx, y, 3.5f); fillTestCircle(t, cx, y, 2.0f, false); }, 101)) return false;
  // 何列目か: 短い線を index + 1 本(紙の手前、y = 90 〜 93)
  for (int k = 0; k <= index; k++) {
    const float lx = x - index * 0.75f + k * 1.5f;
    penUp();
    if (!fillTestTravel(lx, 93)) return false;
    penDown();
    if (!plotterMoveTo(lx, 90, tuning.plotSpeed)) return false;
  }
  penUp();
  return true;
}

inline void runFillTest(float onlyPitch) {
  if (!fillBuffersReady()) { sendText("fill test: no memory"); return; }
  if (!prepareForCalibration("fill test")) return;
  if (!runCalibration(true)) return;
  plotterClearStop();
  const float saved = tuning.fillPitch;
  bool ok = true;
  if (onlyPitch > 0) {
    Serial.printf("fill test: pitch %.2f mm (x = 0)\n", onlyPitch);
    ok = fillTestColumn(0, onlyPitch, 0);
  } else {
    for (int c = 0; c < FILL_TEST_COLUMNS && ok; c++) {
      // 機械の x が大きい方から描く。前(紙の側)から見ると左の列から 1 列目、2 列目…になる
      const float x = 50 - c * 25.0f;
      Serial.printf("fill test: column %d (marks %d, x = %.0f): pitch %.2f mm\n", c + 1, c + 1, x, FILL_TEST_PITCHES[c]);
      ok = fillTestColumn(x, FILL_TEST_PITCHES[c], c);
    }
  }
  tuning.fillPitch = saved;
  penUp();
  Serial.printf(ok ? "fill test OK\n" : "fill test stopped: %s\n", plotterError());
  parkNow();
}
