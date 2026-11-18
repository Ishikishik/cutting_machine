// カーブの途中の段を調べる試し描き(コマンド bt)
//
//   bt        … 丸(半径 15 mm)を 2 つ描く。左は反時計回り、右は時計回り。速さは tuning.shortSpeed
//   bt 40     … 速さ 40 mm/s で描く
//   bt 40 1   … 描き始めに助走を付ける(始点の 2 mm 手前からペンを上げたまま描く向きに入る)
//   bt 40 0 90 … 描き始めの角度を 90 度ずらす(機械の座標の角度。0 は前から見て 9 時、90 は 6 時)
// 丸を描くあいだにモーター A・B の回る向きが変わる位置に、丸の外へ短い印を付ける
//   A の向きが変わる所: 印 1 本、B の向きが変わる所: 印 2 本(シリアルにも角度を出す)
// 丸の歪な所(段、平らな所)が印の位置と重なれば、関節やモーターのガタ(向きが変わるときの遊び)が原因と分かる
// 前に Calibrate と同じくキャリブレーションをする(ft と同じ)
#pragma once

#include <Arduino.h>
#include <math.h>
#include "FillTest.h"
#include "../motion/Kinematics.h"

const int BT_POINTS = 360;
const int BT_GAP = 30;   // 描かずに残す角度(度)。描き始めと描き終わりを離す

// 丸を 1 つ描き、向きが変わる位置に印を付ける。ccw: 反時計回り → 止めたら false
inline bool btCircle(float cx, float cy, float r, bool ccw, float speed, bool leadIn, float startDeg, const char *name) {
  static float xs[BT_POINTS + 1], ys[BT_POINTS + 1];
  static float ta[BT_POINTS + 1], tb[BT_POINTS + 1];
  for (int k = 0; k <= BT_POINTS; k++) {
    const float a = startDeg * (float)M_PI / 180 + (ccw ? 1 : -1) * 2 * (float)M_PI * k / BT_POINTS;
    xs[k] = cx + r * cosf(a);
    ys[k] = cy + r * sinf(a);
    float mx, my;
    correctionApply(xs[k], ys[k], mx, my);   // 実際にモーターへ指令する位置(補正込み)の角度で調べる
    if (!inverseKinematics(mx, my, ta[k], tb[k])) { sendText("backlash test: out of reach"); return false; }
  }
  // 丸を描く(始点は角度 0 = 前から見て 9 時)。描き始めと描き終わりを見分けるため、最後の 30 度は描かない
  penUp();
  if (leadIn) {
    // 助走: 描き始めの 2 mm 手前(接線の逆向き)へ移動してから、ペンを上げたまま描く向きに始点へ入る
    // → 両モーターが描く向きに回った状態(ガタが描く向きに寄った状態)で描き始める
    float tx = xs[1] - xs[0], ty = ys[1] - ys[0];
    const float tl = sqrtf(tx * tx + ty * ty);
    tx /= tl; ty /= tl;
    if (!fillTestTravel(xs[0] - tx * 2.0f, ys[0] - ty * 2.0f)) return false;
    if (!plotterMoveTo(xs[0], ys[0], speed)) return false;
  } else {
    if (!fillTestTravel(xs[0], ys[0])) return false;
  }
  penDown();
  if (!plotterDrawPolyline(xs + 1, ys + 1, BT_POINTS - BT_GAP, speed)) return false;
  penUp();
  // 向きが変わる位置(角度の増え方の符号が変わる点)に印
  for (int motor = 0; motor < 2; motor++) {
    const float *t = motor == 0 ? ta : tb;
    for (int k = 1; k < BT_POINTS; k++) {
      const float d0 = t[k] - t[k - 1], d1 = t[k + 1] - t[k];
      if (d0 * d1 >= 0) continue;
      const float a = atan2f(ys[k] - cy, xs[k] - cx);
      Serial.printf("backlash test: %s circle, motor %c reverses at %.0f deg\n", name, motor == 0 ? 'A' : 'B', a * 180 / (float)M_PI);
      const float ux = cosf(a), uy = sinf(a), nx = -uy, ny = ux;
      for (int m = 0; m <= motor; m++) {   // A: 1 本、B: 2 本(0.8 mm 離して並べる)
        const float off = (m - motor * 0.5f) * 0.8f;
        const float x0 = cx + ux * (r + 1.0f) + nx * off, y0 = cy + uy * (r + 1.0f) + ny * off;
        const float x1 = cx + ux * (r + 4.0f) + nx * off, y1 = cy + uy * (r + 4.0f) + ny * off;
        if (!fillTestTravel(x0, y0)) return false;
        penDown();
        if (!plotterMoveTo(x1, y1, speed)) return false;
        penUp();
      }
    }
  }
  return true;
}

inline void runBacklashTest(float speedArg, bool leadIn = false, float startDeg = 0) {
  const float speed = speedArg > 0 ? speedArg : tuning.shortSpeed;
  if (!prepareForCalibration("backlash test")) return;
  if (!runCalibration(true)) return;
  plotterClearStop();
  Serial.printf("backlash test: radius 15 mm, %.0f mm/s%s, start %.0f deg (left: counterclockwise, right: clockwise)\n", speed, leadIn ? ", lead-in" : "", startDeg);
  // 機械の x が大きい方が前から見て左
  bool ok = btCircle(25, 112, 15, true, speed, leadIn, startDeg, "left(ccw)");
  if (ok) ok = btCircle(-25, 112, 15, false, speed, leadIn, startDeg, "right(cw)");
  penUp();
  Serial.printf(ok ? "backlash test OK\n" : "backlash test stopped: %s\n", plotterError());
  parkNow();
}
