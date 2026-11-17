// 待機位置への移動
// キャリブレーションや描画が終わったら、腕を紙の外の待機位置へ移動してペンを下ろす
// (ソレノイドを OFF にして、発熱を止める)
#pragma once

#include <Arduino.h>
#include "Plotter.h"
#include "../comm/SerialLink.h"
#include "../config/Tuning.h"
#include "../config/PlotterConfig.h"
#include "../drivers/Pen.h"

inline bool parked = false;

// ペンを上げたまま待機位置へ移動し、着いたらペンを下ろす キャリブレーション前で移動できないときは、その場でペンを下ろす
inline void parkNow() {
  penUp();
  float x, y;
  if (!plotterGetPosition(x, y)) {
    sendText("park: not calibrated, pen down here");
  } else {
    plotterClearStop();
    // 待機位置は紙の外にあってよいので、可動領域の外も通れる移動を使う
    bool ok = plotterCanTravelTo(PARK_X, PARK_Y)
                  ? plotterTravelTo(PARK_X, PARK_Y, tuning.travelSpeed)
                  : plotterTravelTo(PARK_VIA_X, PARK_VIA_Y, tuning.travelSpeed) &&
                        plotterTravelTo(PARK_X, PARK_Y, tuning.travelSpeed);
    if (ok) sendText("parked");
    else Serial.printf("park NG: %s, pen down here\n", plotterError());
  }
  penDown();   // ソレノイドを OFF にして、ペンを自重で下ろす
  parked = true;
}

// 待機位置でペンを下ろしているかを返す(g で動く前にペンを上げるかの判断に使う) → 待機中なら true
inline bool parkIsParked() {
  return parked && penIsDown();
}

// 待機中の記録を消す。d で手動でペンを下げたときに呼ぶ(g で線を引けるようにする)
inline void parkForget() {
  parked = false;
}
