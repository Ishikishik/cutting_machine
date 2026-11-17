// 波打ちの調整用: set の値を変えながら、同じ図形を 1 行ずつ描く(コマンド wt)
//
//   wt 名前 値1 値2 …   … 値ごとに set 名前 値 にして 1 行描く(6 行まで)。終わったら設定を全部元に戻す
//   例: wt kvslope 0 0.05 0.1 0.2     wt bandlo 30 40 55 70     wt accel 1000 2000 3000
// 1 行の図形(前から見て左から): 何行目かの短い線(1 本 = 1 行目)、横の直線 50 mm、丸(半径 5 mm)、斜めの線 15 mm、
//   短い線(長さ 3 mm の縦線 3 本と、半径 1.5 mm の小さな丸 2 つ。tuning.shortLen 未満なら短い線の速さで描く)
// 行は紙の奥から手前へ。どの行がどの値かはシリアルにも出す。前にキャリブレーションをする(ft と同じ)
#pragma once

#include <Arduino.h>
#include <math.h>
#include "FillTest.h"
#include "../config/Tuning.h"

const int WAVE_TEST_MAX_ROWS = 6;

// 今の位置から折れ線を描く(ペンは下ろしてから呼ぶ)
inline bool waveTestPolyline(const float *xs, const float *ys, int n) {
  float x, y, len = 0;
  plotterGetPosition(x, y);
  for (int i = 0; i < n; i++) { len += hypotf(xs[i] - x, ys[i] - y); x = xs[i]; y = ys[i]; }
  return plotterDrawPolyline(xs, ys, n, strokeSpeed(len, tuning.plotSpeed));
}

// 1 行(y を中心)を描く → 止めたら false
inline bool waveTestRow(float y, int index) {
  // 何行目か: 短い縦線を index + 1 本(前から見て左端。機械の x が大きい方)
  for (int k = 0; k <= index; k++) {
    const float x = 64 - k * 1.5f;
    penUp();
    if (!fillTestTravel(x, y + 1.5f)) return false;
    penDown();
    if (!plotterMoveTo(x, y - 1.5f, tuning.plotSpeed)) return false;
  }
  // 横の直線(前から見て左から右へ)
  penUp();
  if (!fillTestTravel(52, y)) return false;
  penDown();
  {
    const float xs[1] = {2}, ys[1] = {y};
    if (!waveTestPolyline(xs, ys, 1)) return false;
  }
  // 丸
  penUp();
  const float cx = -12, r = 5;
  if (!fillTestTravel(cx + r, y)) return false;
  penDown();
  {
    static float xs[73], ys[73];
    for (int k = 1; k <= 72; k++) {
      const float a = 2 * (float)M_PI * k / 72;
      xs[k - 1] = cx + r * cosf(a);
      ys[k - 1] = y + r * sinf(a);
    }
    if (!waveTestPolyline(xs, ys, 72)) return false;
  }
  // 斜めの線
  penUp();
  if (!fillTestTravel(-24, y - 4)) return false;
  penDown();
  {
    const float xs[1] = {-36}, ys[1] = {y + 4};
    if (!waveTestPolyline(xs, ys, 1)) return false;
  }
  // 短い線: 縦線 3 本
  for (int k = 0; k < 3; k++) {
    const float x = -42 - k * 2.5f;
    penUp();
    if (!fillTestTravel(x, y - 1.5f)) return false;
    penDown();
    const float xs[1] = {x}, ys[1] = {y + 1.5f};
    if (!waveTestPolyline(xs, ys, 1)) return false;
  }
  // 短い線: 小さな丸 2 つ(半径 1.5 mm、1 周 9.4 mm。shortLen が 10 以上なら短い線の速さになる)
  for (int k = 0; k < 2; k++) {
    const float cx = -54 - k * 5.0f, r = 1.5f;
    penUp();
    if (!fillTestTravel(cx + r, y)) return false;
    penDown();
    float xs[24], ys[24];
    for (int i = 1; i <= 24; i++) {
      const float a = 2 * (float)M_PI * i / 24;
      xs[i - 1] = cx + r * cosf(a);
      ys[i - 1] = y + r * sinf(a);
    }
    if (!waveTestPolyline(xs, ys, 24)) return false;
  }
  penUp();
  return true;
}

// command は "wt 名前 値1 値2 …"
inline void runWaveTest(const String &command) {
  char name[16] = {0};
  float values[WAVE_TEST_MAX_ROWS];
  int count = 0;
  {
    const char *p = command.c_str() + 2;
    int used = 0;
    if (sscanf(p, " %15s%n", name, &used) != 1) {
      sendText("usage: wt name value1 value2 ...  (e.g. wt kvslope 0 0.05 0.1)");
      return;
    }
    p += used;
    while (count < WAVE_TEST_MAX_ROWS && sscanf(p, " %f%n", &values[count], &used) == 1) {
      p += used;
      count++;
    }
  }
  if (count == 0) { sendText("wave test: no values"); return; }
  if (!prepareForCalibration("wave test")) return;
  if (!runCalibration(true)) return;
  plotterClearStop();
  const Tuning saved = tuning;
  bool ok = true;
  for (int i = 0; i < count && ok; i++) {
    tuning = saved;
    char setLine[48];
    snprintf(setLine, sizeof(setLine), "set %s %.3f", name, values[i]);
    tuningCommand(setLine);
    const float y = 140 - i * 12.0f;
    Serial.printf("wave test: row %d (marks %d, y = %.0f): %s %.3f\n", i + 1, i + 1, y, name, values[i]);
    ok = waveTestRow(y, i);
  }
  tuning = saved;
  penUp();
  Serial.printf(ok ? "wave test OK (settings restored)\n" : "wave test stopped: %s (settings restored)\n", plotterError());
  parkNow();
}
