// 1 本の経路の速度を決める(S 字加減速)
#pragma once

#include <Arduino.h>
#include "../config/PlotterConfig.h"
#include <math.h>
#include "../config/Tuning.h"

// 経路上の 1 点
// 速さを決めるときの作業用(MAX_PATH_POINTS 個)。PSRAM に置く(main.cpp の setup で確保)。
// smoothSpeeds と erodeSpeeds は順に呼ばれ、同時には使わないので 1 つでよい
inline float *planWork = nullptr;

struct PathPoint {
  float x, y;            // ペン先の座標 [mm]
  float thetaL, thetaR;  // モーター角 [度]
  float speed;           // この点の速さ [mm/s]。planPathSpeed が書き込む
  float cap;             // この点の速さの上限 [mm/s](曲がり角で落とすため)。制限しないなら大きな値
  float ux, uy;          // この点へ来る向き(単位ベクトル)。向きのずれの補正に使う
  float lim;             // applySpeedLimits が決めた上限 [mm/s](遅くなった理由を数えるため)
  uint8_t why;           // lim を決めた理由(SLOW_*)。avoidResonanceBand で落とした点は SLOW_BAND
};

// 描く速さが落ちた理由(DrawStats で、その理由で遅くなった距離と時間を数える)
enum : uint8_t { SLOW_NONE, SLOW_STEPRATE, SLOW_CORNER, SLOW_CURVE, SLOW_REVERSE, SLOW_BAND, SLOW_ACCEL, SLOW_SHORT, SLOW_KINDS };
inline const char *const SLOW_NAMES[SLOW_KINDS] = {"full", "steprate", "corner", "curve", "reverse", "band", "accel", "short"};
struct DrawStats {
  float mm[SLOW_KINDS] = {};
  float sec[SLOW_KINDS] = {};   // 計画上の時間
  uint32_t actualUs = 0;         // 実際に動いた時間(区間の切り替えの待ちを含む)
  uint32_t paths = 0;
};
inline DrawStats drawStats;   // ペンを下ろして動いた分だけ数える(jobs/SdPlot.h が始めに消して、最後に出す)

// 2 点の間の距離を返す → 距離 [mm]
inline float pointDistance(const PathPoint &a, const PathPoint &b) {
  return hypotf(b.x - a.x, b.y - a.y);
}

// 2 点の間で、回転量の多い軸のステップ数を返す(小数のまま) → ステップ数
inline float axisSteps(const PathPoint &a, const PathPoint &b) {
  return max(fabsf(b.thetaL - a.thetaL), fabsf(b.thetaR - a.thetaR)) * STEPS_PER_DEGREE;
}

// 点 i の曲がりのきつさから決まる速さの上限: √(tuning.curveAccel × 曲率半径)
// 曲率半径は、前後 CURVE_SPAN_MM ほど離れた 2 点と点 i の 3 点を通る円の半径(点の間隔が細かいので、1 点ずつだと誤差が大きい)
const float CURVE_SPAN_MM = 1.0f;
// 曲がりで遅くするのは絵の線を描くときだけ(jobs/SdPlot.h が描く間だけ true にする)。塗りの内側や試し描きは速いまま
inline bool plannerCurveLimit = false;
inline float curveSpeedLimit(const PathPoint *points, int count, int i) {
  const int k = max(1, (int)lroundf(CURVE_SPAN_MM / SEGMENT_MM));
  if (i - k < 0 || i + k >= count) return 1e9f;
  const PathPoint &a = points[i - k], &b = points[i], &c = points[i + k];
  const float ab = pointDistance(a, b), bc = pointDistance(b, c), ca = pointDistance(c, a);
  const float cross = fabsf((b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x));   // 三角形の面積の 2 倍
  if (cross < 1e-6f) return 1e9f;   // まっすぐ
  const float radius = ab * bc * ca / (2 * cross);
  return sqrtf(tuning.curveAccel * radius);
}

// 各点の速度の上限を求める(drawing のときは、曲がりのきつい所も遅くする)
inline void applySpeedLimits(PathPoint *points, int count, float maxSpeed, float reverseSpeed,
                             float maxStepRate, bool drawing = false) {
  for (int i = 0; i < count; i++) {
    const PathPoint &a = points[max(i - 1, 0)];
    const PathPoint &b = points[min(i + 1, count - 1)];
    const float steps = max(axisSteps(a, b), 0.001f);
    const float mmPerStep = pointDistance(a, b) / steps;

    uint8_t why = SLOW_NONE;
    float limit = maxSpeed;
    if (points[i].cap < limit) { limit = points[i].cap; why = SLOW_CORNER; }
    float stepLimit = maxStepRate * mmPerStep;
    if (mmPerStep > SENSITIVE_MM_PER_STEP) stepLimit = min(stepLimit, limit * SENSITIVE_MM_PER_STEP / mmPerStep);
    if (stepLimit < limit) { limit = stepLimit; why = SLOW_STEPRATE; }
    if (drawing && plannerCurveLimit && tuning.curveAccel > 0) {
      const float c = curveSpeedLimit(points, count, i);
      if (c < limit) { limit = c; why = SLOW_CURVE; }
    }
    points[i].speed = limit;
    points[i].why = why;
  }

  // 軸の回転が逆になる場所。向きの切り替えで一瞬止まるので、速さを落としておく
  for (int i = 1; i + 1 < count; i++) {
    const float l0 = points[i].thetaL - points[i - 1].thetaL;
    const float l1 = points[i + 1].thetaL - points[i].thetaL;
    const float r0 = points[i].thetaR - points[i - 1].thetaR;
    const float r1 = points[i + 1].thetaR - points[i].thetaR;
    if ((l0 * l1 < 0 || r0 * r1 < 0) && reverseSpeed < points[i].speed) { points[i].speed = reverseSpeed; points[i].why = SLOW_REVERSE; }
  }
  for (int i = 0; i < count; i++) points[i].lim = points[i].speed;
}

// 各点の速さを、前後 tuning.smoothRadius 点の中の最小値にする あとで平均をとっても、元の上限を超えないようにするため
inline void erodeSpeeds(PathPoint *points, int count) {
  float *work = planWork;
  for (int i = 0; i < count; i++) {
    float lowest = points[i].speed;
    for (int j = max(i - tuning.smoothRadius, 0); j <= min(i + tuning.smoothRadius, count - 1); j++) {
      lowest = min(lowest, points[j].speed);
    }
    work[i] = lowest;
  }
  for (int i = 0; i < count; i++) points[i].speed = work[i];
}

// 加速度の上限に収まるように速さを下げる(前向きと後ろ向きに 1 回ずつ)
inline void limitAcceleration(PathPoint *points, int count, float accel) {
  for (int i = 1; i < count; i++) {
    const float d = pointDistance(points[i - 1], points[i]);
    points[i].speed = min(points[i].speed, sqrtf(sq(points[i - 1].speed) + 2 * accel * d));
  }
  for (int i = count - 2; i >= 0; i--) {
    const float d = pointDistance(points[i], points[i + 1]);
    points[i].speed = min(points[i].speed, sqrtf(sq(points[i + 1].speed) + 2 * accel * d));
  }
}

// 共振する速さの帯(tuning.bandLo 〜 bandHi)に長く留まらないようにする(加速度の上限をかけたあとに呼ぶ)
// 腕は B のモーターの 3.6° ごとの揺れで 13〜18 Hz ほどで共振し、90〜150 mm/s で描くと線が大きく波打つ。
// 帯の中で速さが山になる区間(前後とも帯より遅い。短い直線やカーブ)は、帯の下(bandLo)まで落とす。
// 帯の上(bandHi 以上)へ上がる途中・下がる途中は、加速度の上限で素早く通り抜けるのでそのままにする
// drawing のとき(ペンを下ろして描くとき)で tuning.slowHump なら、帯より上まで加速しきれない区間(短い線、カーブ)は
// 帯の下限ではなく短い線の速さ(tuning.shortSpeed)まで落として、時間をかけて丁寧に描く
inline void avoidResonanceBand(PathPoint *points, int count, float accel, bool drawing) {
  const float hi = tuning.bandHi;
  const float lo = drawing && tuning.slowHump ? min(tuning.bandLo, tuning.shortSpeed) : tuning.bandLo;
  if (hi <= lo) return;
  for (int pass = 0; pass < 4; pass++) {
    bool changed = false;
    for (int i = 0; i < count;) {
      if (!(points[i].speed > lo && points[i].speed < hi)) { i++; continue; }
      int j = i;
      while (j + 1 < count && points[j + 1].speed > lo && points[j + 1].speed < hi) j++;
      const float before = i > 0 ? points[i - 1].speed : 0, after = j + 1 < count ? points[j + 1].speed : 0;
      if (before < hi && after < hi) {   // 帯の上へ抜けない山(加速しきれない)
        for (int k = i; k <= j; k++) { points[k].speed = lo; points[k].why = SLOW_BAND; }
        changed = true;
      }
      i = j + 1;
    }
    if (!changed) break;
    limitAcceleration(points, count, accel);
  }
}

// 速さを移動平均でならす。台形の角が丸まって S 字になる
inline void smoothSpeeds(PathPoint *points, int count) {
  float *work = planWork;
  for (int i = 0; i < count; i++) {
    float sum = 0;
    int samples = 0;
    for (int j = max(i - tuning.smoothRadius, 0); j <= min(i + tuning.smoothRadius, count - 1); j++) {
      sum += points[j].speed;
      samples++;
    }
    work[i] = sum / samples;
  }
  for (int i = 0; i < count; i++) points[i].speed = max(work[i], tuning.minSpeed);
}

// 経路の速さを決める。端で遅く、途中は滑らかに変化させる 1 ステップでペンが大きく動く場所(y が小さい場所)と、モーターの回転が 逆になる場所では速さを落とす
inline void planPathSpeed(PathPoint *points, int count, float maxSpeed, float reverseSpeed,
                   float accel, float maxStepRate, bool drawing = true) {
  applySpeedLimits(points, count, maxSpeed, reverseSpeed, maxStepRate, drawing);
  erodeSpeeds(points, count);
  // 両端は erode のあとで決める(先に入れると、端から tuning.smoothRadius 点が最低速度に張り付き、
  // 短い移動ほど遅くなる)。端からの立ち上がりは limitAcceleration で決まる
  points[0].speed = tuning.minSpeed;
  points[count - 1].speed = tuning.minSpeed;
  limitAcceleration(points, count, accel);
  avoidResonanceBand(points, count, accel, drawing);
  smoothSpeeds(points, count);
  points[0].speed = tuning.minSpeed;
  points[count - 1].speed = tuning.minSpeed;
}
