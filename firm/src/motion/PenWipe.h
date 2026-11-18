// ペン先をぬぐう(絵を描く前、キャリブレーションのあと)
// 天板の右の 2 つのマーカー(機械の座標で x -81、y 90 と y 136)の間に画用紙を貼ってある。
// その中央で、ペンを下ろして WIPE_LEN_MM の長さを WIPE_STROKES 往復する(乾いたインクやほこりを落とし、描き始めのかすれを減らす)
// 紙(可動領域)の外なので、領域の外も通れる移動(plotterTravelTo)を使う。set wipe 0 で切れる。コマンド wipe で試せる
#pragma once

#include <Arduino.h>
#include "Plotter.h"
#include "../config/PlotterConfig.h"
#include "../config/Tuning.h"
#include "../drivers/Pen.h"

// ぬぐう → 最後までできたら true(止められたら false。ペンは上げて返す)
inline bool penWipe() {
  if (!tuning.wipe) return true;
  float x, y;
  if (!plotterGetPosition(x, y)) return false;
  plotterClearStop();
  const float y0 = WIPE_Y - WIPE_LEN_MM / 2, y1 = WIPE_Y + WIPE_LEN_MM / 2;
  penUp();
  bool ok = plotterCanTravelTo(WIPE_X, y0)
                ? plotterTravelTo(WIPE_X, y0, tuning.travelSpeed)
                : plotterTravelTo(PARK_VIA_X, PARK_VIA_Y, tuning.travelSpeed) &&
                      plotterTravelTo(WIPE_X, y0, tuning.travelSpeed);
  if (!ok) {
    Serial.printf("wipe NG: %s\n", plotterError());
    return false;
  }
  penDown();
  for (int i = 0; i < WIPE_STROKES && ok; i++) {
    ok = plotterTravelTo(WIPE_X, y1, WIPE_SPEED_MM_S) && plotterTravelTo(WIPE_X, y0, WIPE_SPEED_MM_S);
  }
  penUpStrong(WIPE_PULL_V, WIPE_PULL_MS);   // 普段より強く長く引き込む(普段の引き込みでは上がりきらなかった)
  delay(WIPE_LIFT_MS);
  penUpStrong(WIPE_PULL_V, WIPE_PULL_MS);   // もう一度引き込んでから動く
  delay(WIPE_LIFT_MS / 2);
  if (ok) Serial.printf("wipe: %d strokes at (%.1f, %.1f)\n", WIPE_STROKES, WIPE_X, WIPE_Y);
  else Serial.printf("wipe stopped: %s\n", plotterError());
  return ok;
}
