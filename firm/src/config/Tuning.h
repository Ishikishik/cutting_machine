// 速さなどの調整値。起動時は PlotterConfig.h の値で、set コマンドで書き換えて試せる(再起動で元に戻る)
// 良い値が見つかったら PlotterConfig.h に書き写す
#pragma once

#include <Arduino.h>
#include "PlotterConfig.h"

struct Tuning {
  float maxFullStepRate;   // 軸の速さの上限 [フルステップ/秒]
  float drawAccel;         // ペンを下ろして描くときの加速度 [mm/s^2]
  float travelSpeed;       // ペンを上げて移動するときの速さ [mm/s]
  float travelAccel;       // ペンを上げて移動するときの加速度 [mm/s^2]
  uint32_t penPullMs;      // ペンを上げるとき、強い電圧で引き込む時間 [ms]
  uint32_t penUpMs;        // ペンを上げたあとに待つ時間 [ms](引き込む時間 PEN_PULL_MS の後)
  uint32_t penDownMs;      // ペンを下ろしたあとに待つ時間 [ms]
  float minSpeed;          // 動き始めと止まる直前の速さ [mm/s]
  int smoothRadius;        // 速さをならす範囲(前後の点の数)。小さいほど加減速が急
  float junctionDeviation; // 折れ線の曲がり角の速さを決める量 [mm](大きいほど角を速く回る)
  float polylineReverse;   // 折れ線でモーターの回転が逆になる場所の速さ [mm/s]
  float lineReverse;       // 直線でモーターの回転が逆になる場所の速さ [mm/s]
  uint8_t kvalBase;        // 止まっているときの KVAL
  float kvalPerFullStep;   // 速さ 1 フルステップ/秒あたり KVAL に足す量(逆起電力の分を補う)
  uint8_t kvalMax;         // 速いときの KVAL の上限(発熱を抑える)
  float gridSpeed;         // 格子(Cal grid など)を描く速さ [mm/s](補正データを、ふだん描く速さで作るため)
  float plotSpeed;         // SD の絵を描く速さ [mm/s]
  bool autoCal;            // SD の絵を描く前にキャリブレーションをする
  bool plotSync;           // PlotSender から届いた絵を 30 秒ごとに受け取る(comm/PlotSync.h)
  float fillPitch;         // 塗りつぶしの輪の間隔 [mm](jobs/Fill.h)
  bool fillCross;          // 塗りつぶしの仕上げに、斜めの平行線でもう一度塗る
  float fillEdgeSpeed;     // 塗りつぶしの輪郭(いちばん外の輪)を描く速さ [mm/s]
  float fillSpeed;         // 塗りつぶしの内側を塗る速さ [mm/s]
  float bandLo, bandHi;    // 共振する速さの帯 [mm/s]。この帯に長く留まらない(MotionPlanner.h。bandhi 0 で切る)
  float joinGap;           // SD の絵で、次の線の始まりがこの距離以内ならペンを上げずにつなぐ [mm]
  uint32_t settleMs;       // 移動のあと、腕の揺れが収まるまで待つ時間の上限 [ms](移動の最高速度に比例)
  float shortLen;          // これより短い線は shortSpeed で描く [mm]
  float shortSpeed;        // 短い線を描く速さ [mm/s]
  bool slowHump;           // 描くとき、加速しきれない区間も shortSpeed で描く(MotionPlanner.h)
  bool wipe;               // 絵を描く前に、天板の右の画用紙でペン先をぬぐう(motion/PenWipe.h)
  float curveAccel;        // 描くとき、曲がりのきつい所の速さを √(curveAccel × 曲率半径) までにする [mm/s²]。0 で切る
  float strongX;           // ペンが x < strongX にあるときは、強く長く引き込んでペンを上げる [mm](drivers/Pen.h)
  float strongV;           // そのときの引き込む電圧 [V]
  uint32_t strongMs;       // そのときの引き込む時間 [ms]
};

inline Tuning tuning = {
  MAX_FULL_STEP_RATE, MOVE_ACCEL_MM_S2, TRAVEL_SPEED_MM_S, TRAVEL_ACCEL_MM_S2,
  PEN_PULL_MS, PEN_UP_SETTLE_MS, PEN_DOWN_SETTLE_MS,
  MIN_SPEED_MM_S, SMOOTH_RADIUS, JUNCTION_DEVIATION_MM, POLYLINE_REVERSE_SPEED_MM_S, REVERSE_SPEED_MM_S,
  KVAL_BASE, KVAL_PER_FULL_STEP, KVAL_MAX, GRID_SPEED_MM_S, PLOT_SPEED_MM_S,
  AUTO_CALIBRATE_BEFORE_PLOT, true, FILL_PITCH_MM, true, FILL_EDGE_SPEED_MM_S, FILL_SPEED_MM_S,
  RESONANCE_BAND_LO_MM_S, RESONANCE_BAND_HI_MM_S, JOIN_GAP_MM, SETTLE_MS, SHORT_STROKE_MM, SHORT_STROKE_SPEED_MM_S, SLOW_HUMP,
  WIPE_BEFORE_PLOT, CURVE_ACCEL_MM_S2,
  STRONG_PULL_X, STRONG_PULL_V, STRONG_PULL_MS,
};

inline void report() {
  Serial.printf("rate %.0f fullstep/s (max %.0f)  accel %.0f  travel %.0f  taccel %.0f\n",
                tuning.maxFullStepRate, 20000.0f / MICROSTEPS, tuning.drawAccel,
                tuning.travelSpeed, tuning.travelAccel);
  Serial.printf("pull %lu ms  penup %lu ms  pendown %lu ms  kv 0x%02X  kvslope %.3f /(fullstep/s)  kvmax 0x%02X\n",
                (unsigned long)tuning.penPullMs, (unsigned long)tuning.penUpMs, (unsigned long)tuning.penDownMs, tuning.kvalBase,
                tuning.kvalPerFullStep, tuning.kvalMax);
  Serial.printf("minspeed %.1f  smooth %d  jd %.2f  prev %.1f  lrev %.1f  gridspeed %.0f  plotspeed %.0f mm/s\n", tuning.minSpeed,
                tuning.smoothRadius, tuning.junctionDeviation, tuning.polylineReverse, tuning.lineReverse, tuning.gridSpeed,
                tuning.plotSpeed);
  Serial.printf("autocal %d  plotsync %d  fillpitch %.2f mm  fillcross %d  filledge %.0f  fillspeed %.0f mm/s  band %.0f-%.0f mm/s  joingap %.2f mm  settle %lu ms  short %.1f mm @ %.0f mm/s  slowhump %d  wipe %d  curveaccel %.0f\n", tuning.autoCal ? 1 : 0,
                tuning.plotSync ? 1 : 0, tuning.fillPitch, tuning.fillCross ? 1 : 0, tuning.fillEdgeSpeed, tuning.fillSpeed,
                tuning.bandLo, tuning.bandHi, tuning.joinGap, (unsigned long)tuning.settleMs, tuning.shortLen, tuning.shortSpeed, tuning.slowHump ? 1 : 0, tuning.wipe ? 1 : 0, tuning.curveAccel);
  Serial.printf("strong pull: x < %.0f mm -> %.1f V %lu ms (strongx / strongv / strongms)\n", tuning.strongX, tuning.strongV,
                (unsigned long)tuning.strongMs);
}

// 線を描く速さ: 長さ lengthMm の線が短ければ、短い線の速さにする(SdPlot と試し描きで使う)
inline float strokeSpeed(float lengthMm, float speed) {
  return lengthMm < tuning.shortLen ? min(speed, tuning.shortSpeed) : speed;
}

// set コマンドを処理する。"set" なら一覧を表示、"set 名前 値" なら書き換える → set コマンドだったら true
inline bool tuningCommand(const String &command) {
  if (command == "set") {
    report();
    return true;
  }
  if (!command.startsWith("set ")) return false;
  char name[16] = {0};
  float value = 0;
  if (sscanf(command.c_str(), "set %15s %f", name, &value) != 2) {
    Serial.println("usage: set name value  (rate accel travel taccel pull penup pendown minspeed smooth jd prev lrev kvslope kvmax)");
    return true;
  }
  const String n(name);
  if (n == "rate") tuning.maxFullStepRate = constrain(value, 10.0f, 20000.0f / MICROSTEPS);
  else if (n == "accel") tuning.drawAccel = constrain(value, 50.0f, 5000.0f);
  else if (n == "travel") tuning.travelSpeed = constrain(value, 5.0f, 500.0f);
  else if (n == "taccel") tuning.travelAccel = constrain(value, 50.0f, 5000.0f);
  else if (n == "pull") tuning.penPullMs = (uint32_t)constrain(value, 10.0f, 500.0f);
  else if (n == "penup") tuning.penUpMs = (uint32_t)constrain(value, 0.0f, 1000.0f);
  else if (n == "pendown") tuning.penDownMs = (uint32_t)constrain(value, 0.0f, 1000.0f);
  else if (n == "minspeed") tuning.minSpeed = constrain(value, 1.0f, 50.0f);
  else if (n == "smooth") tuning.smoothRadius = (int)constrain(value, 0.0f, 20.0f);
  else if (n == "jd") tuning.junctionDeviation = constrain(value, 0.01f, 2.0f);
  else if (n == "prev") tuning.polylineReverse = constrain(value, 1.0f, 100.0f);
  else if (n == "lrev") tuning.lineReverse = constrain(value, 1.0f, 100.0f);
  else if (n == "kvslope") tuning.kvalPerFullStep = constrain(value, 0.0f, 2.0f);
  else if (n == "kvmax") tuning.kvalMax = (uint8_t)constrain(value, (float)tuning.kvalBase, 200.0f);
  else if (n == "gridspeed") tuning.gridSpeed = constrain(value, 5.0f, 400.0f);
  else if (n == "plotspeed") tuning.plotSpeed = constrain(value, 5.0f, 400.0f);
  else if (n == "autocal") tuning.autoCal = value != 0;
  else if (n == "plotsync") tuning.plotSync = value != 0;
  else if (n == "fillpitch") tuning.fillPitch = constrain(value, 0.1f, 2.0f);
  else if (n == "fillcross") tuning.fillCross = value != 0;
  else if (n == "filledge") tuning.fillEdgeSpeed = constrain(value, 5.0f, 400.0f);
  else if (n == "fillspeed") tuning.fillSpeed = constrain(value, 5.0f, 400.0f);
  else if (n == "bandlo") tuning.bandLo = constrain(value, 0.0f, 400.0f);
  else if (n == "bandhi") tuning.bandHi = constrain(value, 0.0f, 400.0f);
  else if (n == "joingap") tuning.joinGap = constrain(value, 0.0f, 2.0f);
  else if (n == "settle") tuning.settleMs = (uint32_t)constrain(value, 0.0f, 1000.0f);
  else if (n == "shortlen") tuning.shortLen = constrain(value, 0.0f, 50.0f);
  else if (n == "shortspeed") tuning.shortSpeed = constrain(value, 5.0f, 400.0f);
  else if (n == "slowhump") tuning.slowHump = value != 0;
  else if (n == "wipe") tuning.wipe = value != 0;
  else if (n == "curveaccel") tuning.curveAccel = constrain(value, 0.0f, 20000.0f);
  else if (n == "strongx") tuning.strongX = constrain(value, -999.0f, 999.0f);
  else if (n == "strongv") tuning.strongV = constrain(value, 0.0f, PEN_MAX_V);
  else if (n == "strongms") tuning.strongMs = (uint32_t)constrain(value, 0.0f, 500.0f);
  else {
    Serial.printf("unknown: %s\n", name);
    return true;
  }
  report();
  return true;
}
