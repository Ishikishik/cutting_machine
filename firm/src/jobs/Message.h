// 文字(MessageData.h の線)を描く
#pragma once

#include <Arduino.h>
#include "../data/MessageData.h"
#include "../motion/Park.h"
#include "../motion/Plotter.h"
#include "../comm/SerialLink.h"
#include "../config/Tuning.h"
#include "../config/PlotterConfig.h"
#include "../drivers/Pen.h"

static const float VIA_X = 0.0f;     // 直線で移動できないときに経由する点
static const float VIA_Y = 110.0f;

// k 番目の点の座標を返す
inline void pointAt(int k, float &x, float &y) {
  x = MSG_POINTS[k][0] / 10.0f;
  y = MSG_POINTS[k][1] / 10.0f;
}

// ペンを上げたまま移動する。直線で通れないときは経由点を通る → 移動できたら true
inline bool messageTravelTo(float x, float y) {
  if (plotterCanMoveTo(x, y)) return plotterMoveTo(x, y, tuning.travelSpeed);
  return plotterMoveTo(VIA_X, VIA_Y, tuning.travelSpeed) && plotterMoveTo(x, y, tuning.travelSpeed);
}

// 「ありがとうございました! 工学研究部」を紙に描き、最後に待機位置へ戻る キャリブレーション済みの状態で呼ぶ。止めるには x を送るか BTN2 を押す → 最後まで描けたら true
inline bool drawMessage(float speed) {
  float x, y;
  if (!plotterGetPosition(x, y)) {
    sendText("msg: not calibrated (send c first)");
    return false;
  }
  plotterClearStop();
  Serial.printf("msg start: %d strokes, %.0f mm/s (x to stop)\n", MSG_STROKE_COUNT, speed);

  bool ok = true;
  const uint32_t startMs = millis();
  uint32_t penMs = 0, travelMs = 0, drawMs = 0, t0;
  for (int s = 0; s < MSG_STROKE_COUNT && ok; s++) {
    const int first = MSG_STROKE_START[s], last = MSG_STROKE_START[s + 1] - 1;
    t0 = millis();
    penUp();
    penMs += millis() - t0;
    pointAt(first, x, y);
    t0 = millis();
    const bool moved = messageTravelTo(x, y);
    travelMs += millis() - t0;
    if (!moved) {
      Serial.printf("msg: stroke %d move NG: %s\n", s, plotterError());
      ok = false;
      break;
    }
    t0 = millis();
    penDown();
    penMs += millis() - t0;
    t0 = millis();
    // 1 本の線を止まらずに描く(曲がり角だけ速さを落とす)
    static float xs[64], ys[64];
    int n = 0;
    for (int k = first + 1; k <= last; k++) {
      pointAt(k, xs[n], ys[n]);
      n++;
      if (n == 64 || k == last) {
        if (!plotterDrawPolyline(xs, ys, n, speed)) {
          Serial.printf("msg: stroke %d draw NG: %s\n", s, plotterError());
          ok = false;
          break;
        }
        n = 0;
      }
    }
    drawMs += millis() - t0;
    if ((s + 1) % 10 == 0) Serial.printf("  %d / %d\n", s + 1, MSG_STROKE_COUNT);
  }
  penUp();
  Serial.printf("msg time: total %.1f s  (pen %.1f s, travel %.1f s, draw %.1f s)\n",
                (millis() - startMs) / 1000.0f, penMs / 1000.0f, travelMs / 1000.0f, drawMs / 1000.0f);
  sendText(ok ? "msg done" : "msg stopped");
  parkNow();
  return ok;
}
