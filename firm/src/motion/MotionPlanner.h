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
};

// 2 点の間の距離を返す → 距離 [mm]
inline float pointDistance(const PathPoint &a, const PathPoint &b) {
  return hypotf(b.x - a.x, b.y - a.y);
}

// 2 点の間で、回転量の多い軸のステップ数を返す(小数のまま) → ステップ数
inline float axisSteps(const PathPoint &a, const PathPoint &b) {
  return max(fabsf(b.thetaL - a.thetaL), fabsf(b.thetaR - a.thetaR)) * STEPS_PER_DEGREE;
}

// 各点の速度の上限を求める
inline void applySpeedLimits(PathPoint *points, int count, float maxSpeed, float reverseSpeed,
                             float maxStepRate) {
  for (int i = 0; i < count; i++) {
    const PathPoint &a = points[max(i - 1, 0)];
    const PathPoint &b = points[min(i + 1, count - 1)];
    const float steps = max(axisSteps(a, b), 0.001f);
    const float mmPerStep = pointDistance(a, b) / steps;

    float limit = min(min(maxSpeed, points[i].cap), maxStepRate * mmPerStep);
    if (mmPerStep > SENSITIVE_MM_PER_STEP) limit *= SENSITIVE_MM_PER_STEP / mmPerStep;
    points[i].speed = limit;
  }

  // 軸の回転が逆になる場所。向きの切り替えで一瞬止まるので、速さを落としておく
  for (int i = 1; i + 1 < count; i++) {
    const float l0 = points[i].thetaL - points[i - 1].thetaL;
    const float l1 = points[i + 1].thetaL - points[i].thetaL;
    const float r0 = points[i].thetaR - points[i - 1].thetaR;
    const float r1 = points[i + 1].thetaR - points[i].thetaR;
    if (l0 * l1 < 0 || r0 * r1 < 0) points[i].speed = min(points[i].speed, reverseSpeed);
  }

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
        for (int k = i; k <= j; k++) points[k].speed = lo;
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
  applySpeedLimits(points, count, maxSpeed, reverseSpeed, maxStepRate);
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
