// ペン先を XY 座標で動かす層
#pragma once

#include <Arduino.h>
#include <math.h>
#include "Kinematics.h"
#include "Correction.h"
#include "MotionPlanner.h"
#include "../comm/SerialLink.h"
#include "../drivers/Motors.h"
#include "../drivers/Pen.h"
#include "../config/PlotterConfig.h"
#include "../config/Tuning.h"

inline bool calibrated = false;
static const char *lastError = "none";
inline bool stopRequested = false;
inline PathPoint *path = nullptr;   // MAX_PATH_POINTS 点(48KB)。PSRAM に置く(main.cpp の setup で確保)
// 最後にペンを下ろして動いた向き(単位ベクトル)。向きのずれの補正の分を、今の位置から戻すのに使う
// ペンを上げて動いたあとは 0
inline float lastUx = 0, lastUy = 0;

// モーター角 [度] とステップ数を変換する(モーターの角度のむらを打ち消す) 実際の角度 = 指令 + むら(指令) なので、θ にしたいときは θ - むら(θ) を指令する
inline int32_t thetaToSteps(float theta, bool axisA) {
  return lroundf((theta - correctionWave(theta, axisA)) * STEPS_PER_DEGREE);
}

inline float stepsToTheta(int32_t steps, bool axisA) {
  const float command = steps / STEPS_PER_DEGREE;
  return command + correctionWave(command, axisA);
}

// 描きたい位置から、IK に渡す位置を求める(補正テーブル + ペンを下ろしているなら向きのずれ)
inline void commandPoint(float x, float y, float ux, float uy, float &cx, float &cy) {
  correctionApply(x, y, cx, cy);
  if (penIsDown()) {
    float ox, oy;
    correctionDirection(x, y, ux, uy, ox, oy);
    cx += ox;
    cy += oy;
  }
}

// 今から (x, y) までの直線を点列にする → 点の数。途中で解けない点があれば 0
inline int buildPath(float startX, float startY, float x, float y, bool checkArea) {
  const float length = hypotf(x - startX, y - startY);
  const int segments = max(1, (int)ceilf(length / SEGMENT_MM));
  if (segments + 1 > MAX_PATH_POINTS) return 0;
  const float ux = length > 1e-6f ? (x - startX) / length : 0;
  const float uy = length > 1e-6f ? (y - startY) / length : 0;
  for (int i = 0; i <= segments; i++) {
    const float t = (float)i / segments;
    PathPoint &point = path[i];
    point.x = startX + (x - startX) * t;
    point.y = startY + (y - startY) * t;
    point.cap = 1e9f;
    if (i == 0) {
      // 始点は今いる場所。丸めで範囲の外に見えても、動かす必要はない
      int32_t stepsA, stepsB;
      stepper.getPosition(stepsA, stepsB);
      point.thetaL = stepsToTheta(stepsA, true);
      point.thetaR = stepsToTheta(stepsB, false);
      point.ux = lastUx;
      point.uy = lastUy;
    } else {
      float cx, cy;   // 補正テーブルと向きのずれを打ち消した位置で IK を解く
      commandPoint(point.x, point.y, ux, uy, cx, cy);
      point.ux = ux;
      point.uy = uy;
      if ((checkArea && !isInMoveArea(point.x, point.y)) ||
          !inverseKinematics(cx, cy, point.thetaL, point.thetaR)) {
        return 0;
      }
    }
  }
  return segments + 1;
}

// 停止の操作(BTN2、シリアルの x)を確認する → 止める必要があれば true
inline bool checkStop() {
  if (digitalRead(PIN_BTN2) == LOW || serialStopRequested) stopRequested = true;
  return stopRequested;
}

// キャリブレーション済みかどうかを記録する
inline void plotterSetCalibrated(bool done) {
  calibrated = done;
  lastUx = lastUy = 0;
}

// 現在のペン先の座標を求める → キャリブレーション済みで、座標を求められたら true
inline bool plotterGetPosition(float &x, float &y) {
  if (!calibrated) return false;
  int32_t stepsA, stepsB;
  stepper.getPosition(stepsA, stepsB);
  float cx, cy;
  if (!forwardKinematics(stepsToTheta(stepsA, true), stepsToTheta(stepsB, false), cx, cy)) return false;
  correctionRemove(cx, cy, x, y);   // 補正の分を戻して、実際にペンがある位置にする
  if (lastUx != 0 || lastUy != 0) {  // 最後の線で足した向きのずれの分も戻す
    float ox, oy;
    correctionDirection(x, y, lastUx, lastUy, ox, oy);
    x -= ox;
    y -= oy;
  }
  return true;
}

inline bool runPath(int count, float speed, float reverseSpeed = -1);   // -1 なら tuning.lineReverse

// plotterMoveTo と plotterTravelTo の共通部分 → 移動できたら true
inline bool moveLine(float x, float y, float speed, bool anywhere) {
  float startX, startY;
  if (!calibrated) {
    lastError = "not calibrated";
    return false;
  }
  if (speed <= 0 || !plotterGetPosition(startX, startY)) {
    lastError = "invalid start";
    return false;
  }

  penRefresh();   // ペンを上げて移動するとき、保持が長く続いていたら引き込み直す(下げて描くときは何もしない)

  // 動かす前に経路全体を確認し、速度を決める
  // 可動領域の外(待機位置など)から戻るときは、途中の点の領域は確認しない
  if (!anywhere && !isInMoveArea(x, y)) {
    lastError = "out of area";
    return false;
  }
  const bool checkArea = !anywhere && isInMoveArea(startX, startY);
  const int count = buildPath(startX, startY, x, y, checkArea);
  if (count == 0) {
    lastError = "out of area";
    return false;
  }
  return runPath(count, speed);
}

// path[0]〜path[count - 1] の速さを決めて、止まらずに動かす → 最後まで動けたら true
inline void applyKval(L6470 &driver, float fullStepRate, uint8_t &current) {
  const float wanted = tuning.kvalBase + tuning.kvalPerFullStep * fullStepRate;
  const uint8_t value = (uint8_t)constrain(lroundf(wanted), (long)tuning.kvalBase, (long)tuning.kvalMax);
  if (value == current) return;
  driver.setParam(L6470::REG_KVAL_HOLD, value);
  current = value;
}

inline bool runPath(int count, float speed, float reverseSpeed) {
  if (reverseSpeed < 0) reverseSpeed = tuning.lineReverse;
  // ペンを上げて動くときは、線の質を気にしなくてよいので加速度を変えられる
  const float accel = penIsDown() ? tuning.drawAccel : tuning.travelAccel;
  const float maxStepRate = tuning.maxFullStepRate * MICROSTEPS;
  planPathSpeed(path, count, speed, reverseSpeed, accel, maxStepRate, penIsDown());
  uint8_t kvalA = tuning.kvalBase, kvalB = tuning.kvalBase;
  const bool dynamicKval = tuning.kvalPerFullStep > 0;

  // 点の間を止まらずにつなぐ。次の区間はパルスの間隔が空かないようにすぐ始める
  // 描くとき: 区間ごとに、速さが落ちた理由で距離と計画上の時間を数える
  const bool stats = penIsDown();
  if (stats) {
    drawStats.paths++;
    for (int i = 1; i < count; i++) {
      const float d = hypotf(path[i].x - path[i - 1].x, path[i].y - path[i - 1].y);
      const float v = (path[i - 1].speed + path[i].speed) / 2;
      if (d <= 0 || v <= 0) continue;
      const PathPoint &p = path[i];
      uint8_t why;
      if (p.why == SLOW_BAND) why = SLOW_BAND;
      else if (p.speed < 0.9f * p.lim) why = SLOW_ACCEL;
      else if (p.why != SLOW_NONE) why = p.why;
      else if (speed < tuning.plotSpeed * 0.99f) why = SLOW_SHORT;
      else why = SLOW_NONE;
      drawStats.mm[why] += d;
      drawStats.sec[why] += d / v;
    }
  }
  const uint32_t runStartUs = micros();
  motorsWake();
  stepper.beginPath();
  for (int i = 1; i < count; i++) {
    if (checkStop()) {
      if (dynamicKval) { applyKval(motorA, 0, kvalA); applyKval(motorB, 0, kvalB); }
      lastError = "stopped";
      return false;
    }
    const int32_t targetA = thetaToSteps(path[i].thetaL, true);
    const int32_t targetB = thetaToSteps(path[i].thetaR, false);
    int32_t currentA, currentB;
    stepper.getPosition(currentA, currentB);
    const int32_t maxSteps = max(abs(targetA - currentA), abs(targetB - currentB));
    if (maxSteps == 0) continue;

    const float seconds = hypotf(path[i].x - path[i - 1].x, path[i].y - path[i - 1].y) /
                          ((path[i - 1].speed + path[i].speed) / 2);
    const float rate = constrain(maxSteps / seconds, MIN_STEP_RATE, maxStepRate);
    if (dynamicKval) {
      // 区間の時間 = maxSteps / rate。各軸の速さ = その軸のステップ数 / 時間
      const float perStep = rate / maxSteps / MICROSTEPS;
      applyKval(motorA, abs(targetA - currentA) * perStep, kvalA);
      applyKval(motorB, abs(targetB - currentB) * perStep, kvalB);
    }
    if (!stepper.startSegment(targetA, targetB, rate)) {
      if (dynamicKval) { applyKval(motorA, 0, kvalA); applyKval(motorB, 0, kvalB); }
      lastError = "move failed";
      return false;
    }
    while (stepper.isBusy()) yield();
    // 今いる点の指令に入っている向きのずれ(ペンを上げて動いたなら 0)
    lastUx = penIsDown() ? path[i].ux : 0;
    lastUy = penIsDown() ? path[i].uy : 0;
  }
  if (dynamicKval) { applyKval(motorA, 0, kvalA); applyKval(motorB, 0, kvalB); }   // 止まったら元の値
  if (stats) drawStats.actualUs += micros() - runStartUs;
  return true;
}

// ペン先を今の位置から指定の座標まで直線で動かし、終わるまで待つ 先に経路全体を確認し、途中で可動領域を出るなら動かさない 移動中に x を受信するか BTN2 が押されたら止まる → 移動できたら true。失敗の理由は plotterError で読める
inline bool plotterMoveTo(float x, float y, float speed) {
  return moveLine(x, y, speed, false);
}

// plotterMoveTo と同じだが、可動領域(紙)の外も通れる。待機位置への移動に使う IK が解けない場所と、機構が干渉する姿勢は通らない → 移動できたら true
inline bool plotterTravelTo(float x, float y, float speed) {
  return moveLine(x, y, speed, true);
}

// 今の位置から指定の座標まで、直線で移動できるかを調べる(動かない) → 移動できるなら true
inline bool plotterCanMoveTo(float x, float y) {
  float startX, startY;
  if (!plotterGetPosition(startX, startY) || !isInMoveArea(x, y)) return false;
  return buildPath(startX, startY, x, y, isInMoveArea(startX, startY)) > 0;
}

// plotterTravelTo で直線で移動できるかを調べる(動かない) → 移動できるなら true
inline bool plotterCanTravelTo(float x, float y) {
  float startX, startY;
  return plotterGetPosition(startX, startY) && buildPath(startX, startY, x, y, false) > 0;
}

// 停止の要求を取り消す。一連の描画を始める前に呼ぶ
inline void plotterClearStop() {
  stopRequested = false;
  serialStopRequested = false;
}

// plotterMoveTo が失敗した理由を返す → 理由の文字列
inline const char *plotterError() {
  return lastError;
}

// 曲がり角で出してよい速さを求める(GRBL の junction deviation と同じ考え方) → 速さの上限 [mm/s]
inline float cornerSpeed(float ux0, float uy0, float ux1, float uy1) {
  const float cosTheta = -(ux0 * ux1 + uy0 * uy1);   // まっすぐなら -1、折り返しなら 1
  const float sinHalf = sqrtf(max(0.0f, 0.5f * (1 - cosTheta)));   // まっすぐなら 1、折り返しなら 0
  // ほぼまっすぐ(曲がりが約 5 度未満)なら落とさない。折り返しに近ければ最低の速さ
  // (前は sinHalf > 0.999 で最低の速さにしていて、曲がりが 2.6〜5.1 度の頂点が 5mm/s になっていた。
  //  0.8mm ごとの頂点で描く半径 16mm 前後の円が、1 周すべて 5mm/s になった)
  if (sinHalf > 0.999f) return 1e9f;
  if (sinHalf < 0.001f) return tuning.minSpeed;
  return max(tuning.minSpeed, sqrtf(tuning.drawAccel * tuning.junctionDeviation * sinHalf / (1 - sinHalf)));
}

// 今の位置から、頂点 (xs[0], ys[0]) 〜 (xs[n-1], ys[n-1]) を順に結ぶ折れ線を 止まらずに動く。頂点では曲がる角度に応じて速さを落とす(まっすぐなら落とさない) 可動領域の外を通るなら動かない。移動中に x を受信するか BTN2 が押されたら止まる → 動けたら true。失敗の理由は plotterError で読める
inline bool plotterDrawPolyline(const float *xs, const float *ys, int n, float speed) {
  float startX, startY;
  if (!calibrated || n < 1 || speed <= 0 || !plotterGetPosition(startX, startY)) {
    lastError = "invalid start";
    return false;
  }
  // 始点は今の位置。そこから各頂点を SEGMENT_MM ごとの点でつなぐ
  int count = 0;
  {
    int32_t stepsA, stepsB;
    stepper.getPosition(stepsA, stepsB);
    PathPoint &p = path[count++];
    p.x = startX;
    p.y = startY;
    p.thetaL = stepsToTheta(stepsA, true);
    p.thetaR = stepsToTheta(stepsB, false);
    p.cap = 1e9f;
    p.ux = lastUx;
    p.uy = lastUy;
  }
  float prevX = startX, prevY = startY;
  for (int v = 0; v < n; v++) {
    const float length = hypotf(xs[v] - prevX, ys[v] - prevY);
    if (length < 0.01f) continue;
    const int segments = max(1, (int)ceilf(length / SEGMENT_MM));
    if (count + segments > MAX_PATH_POINTS) {
      lastError = "path too long";
      return false;
    }
    for (int i = 1; i <= segments; i++) {
      const float t = (float)i / segments;
      PathPoint &p = path[count];
      p.x = prevX + (xs[v] - prevX) * t;
      p.y = prevY + (ys[v] - prevY) * t;
      p.cap = 1e9f;
      p.ux = (xs[v] - prevX) / length;
      p.uy = (ys[v] - prevY) / length;
      float cx, cy;
      commandPoint(p.x, p.y, p.ux, p.uy, cx, cy);
      if (!isInMoveArea(p.x, p.y) || !inverseKinematics(cx, cy, p.thetaL, p.thetaR)) {
        // どこで止まったかをシリアルに出す(領域の外か、腕が届かない(IK が解けない)か)
        Serial.printf("out of area at (%.2f, %.2f)%s\n", p.x, p.y, isInMoveArea(p.x, p.y) ? " (unreachable)" : "");
        lastError = "out of area";
        return false;
      }
      count++;
    }
    // 頂点(次の線があるとき)の曲がり角で速さを落とす
    if (v + 1 < n) {
      const float nx = xs[v + 1] - xs[v], ny = ys[v + 1] - ys[v];
      const float nl = hypotf(nx, ny);
      if (nl >= 0.01f) {
        path[count - 1].cap = cornerSpeed((xs[v] - prevX) / length, (ys[v] - prevY) / length,
                                          nx / nl, ny / nl);
      }
    }
    prevX = xs[v];
    prevY = ys[v];
  }
  if (count < 2) return true;
  // 文字などの曲線では、回転が逆になる場所も速度が自然に 0 付近を通るので、直線ほど落とさない
  return runPath(count, speed, tuning.polylineReverse);
}

// 補正テーブルを考えたうえで、(x, y) の IK が解けるかを調べる(動かない) → 解けるなら true
// ペンが上がりにくい所(紙の右側。drivers/Pen.h の penStrongHere)にいるか
inline bool plotterPenStrongHere() {
  float x, y;
  return plotterGetPosition(x, y) && x < tuning.strongX;
}

inline bool plotterReachable(float x, float y) {
  float cx, cy, thetaL, thetaR;
  correctionApply(x, y, cx, cy);
  return inverseKinematics(cx, cy, thetaL, thetaR);
}
