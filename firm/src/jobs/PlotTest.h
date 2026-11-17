// 描画の動作確認
#pragma once

#include <Arduino.h>
#include <math.h>
#include "../motion/Kinematics.h"
#include "../motion/Plotter.h"
#include "../motion/Park.h"
#include "../comm/SerialLink.h"
#include "../config/Tuning.h"
#include "../config/PlotterConfig.h"
#include "../drivers/Motors.h"
#include "../drivers/Pen.h"

static const float SCAN_STEP_MM = 0.5f;     // 届く範囲を調べる間隔
static const float EDGE_INSET_MM = 1.0f;    // IK の限界付近を避けるため、端を縮める量
static const float HUB_X = 0.0f;            // 直線で移動できないときに経由する点
static const float HUB_Y = 100.0f;

// ペンを上げたまま移動する。直線で通れないときは経由点を通る → 移動できたら true
inline bool gridTravelTo(float x, float y) {
  if (plotterCanMoveTo(x, y)) return plotterMoveTo(x, y, tuning.travelSpeed);
  return plotterMoveTo(HUB_X, HUB_Y, tuning.travelSpeed) && plotterMoveTo(x, y, tuning.travelSpeed);
}

// 届く線分を 1 本描く(ペンを下げている間はソレノイドが OFF なので、分けずに描く) → 描けたら true
inline uint32_t penMs = 0, travelMs = 0, drawMs = 0;   // 時間の内訳(grid の最後に表示)

inline bool gridDryRun = false;   // true なら、ペンを下ろさずに格子と同じ動きだけをする(繰り返しのテスト用)

inline bool drawSegment(float x0, float y0, float x1, float y1) {
  uint32_t t0 = millis();
  const bool moved = gridTravelTo(x0, y0);
  travelMs += millis() - t0;
  if (!moved) return false;
  if (gridDryRun) return plotterMoveTo(x1, y1, tuning.gridSpeed);
  t0 = millis();
  penDown();
  penMs += millis() - t0;
  t0 = millis();
  const bool ok = plotterMoveTo(x1, y1, tuning.gridSpeed);
  drawMs += millis() - t0;
  t0 = millis();
  penUp();
  penMs += millis() - t0;
  return ok;
}

// 紙の上の線のうち、届く部分だけを描く → 描けたら true
inline bool drawClippedLine(float x0, float y0, float x1, float y1) {
  const float length = hypotf(x1 - x0, y1 - y0);
  const int steps = (int)ceilf(length / SCAN_STEP_MM);
  int first = -1;

  for (int i = 0; i <= steps + 1; i++) {
    const float t = (float)i / steps;
    const bool reachable = i <= steps &&
        plotterReachable(x0 + (x1 - x0) * t, y0 + (y1 - y0) * t);
    if (reachable && first < 0) first = i;
    if (reachable || first < 0) continue;

    // first から i - 1 までが届く範囲
    float start = (float)first / steps;
    float end = (float)(i - 1) / steps;
    const float inset = EDGE_INSET_MM / length;
    if (first > 0) start += inset;
    if (i - 1 < steps) end -= inset;
    first = -1;
    if (end <= start) continue;
    const float sx = x0 + (x1 - x0) * start, sy = y0 + (y1 - y0) * start;
    const float ex = x0 + (x1 - x0) * end, ey = y0 + (y1 - y0) * end;
    if (!drawSegment(sx, sy, ex, ey)) {
      // 止める操作(BTN2、x)なら格子ごとやめる。それ以外(届かない、領域の外)はこの線だけ飛ばして続ける
      // (前は 1 本失敗すると格子全体をやめていたので、横線のあと縦線の最初で失敗すると縦線が 1 本も描かれなかった)
      if (strcmp(plotterError(), "stopped") == 0) return false;
      Serial.printf("grid: skipped (%.1f, %.1f)-(%.1f, %.1f): %s\n", sx, sy, ex, ey, plotterError());
      penUp();
    }
  }
  return true;
}

// 格子の次の線の位置。GRID_PITCH_MM ごとに進め、範囲が割り切れないときは最後に端(stop)の線を足す。
// 端まで交点があると、補正テーブルの端も実測で作れる。終わりなら NAN。
// calibration/make_correction.py の grid_values と同じ並びにすること。
inline float nextGridValue(float value, float stop) {
  if (value >= stop - 0.01f) return NAN;
  const float next = value + GRID_PITCH_MM;
  if (next <= stop + 0.01f) return next;
  return (stop - value > 0.5f) ? stop : NAN;
}

inline bool drawGridLines();

// 格子の番号を写真で決めるための丸。マスの真ん中に描く(PlotSender の calibrate.js の MARKS と同じ値にすること)
// 3 つは十分離して置く(写真の丸を、どの丸か取り違えないため)
static const float GRID_MARKS[][2] = {{-45.0f, 90.0f}, {15.0f, 130.0f}, {55.0f, 100.0f}};
static const float GRID_MARK_R_MM = 2.0f;
static const int GRID_MARK_SIDES = 24;

// 丸を 1 つ描く → 止める操作なら false
inline bool drawMark(float cx, float cy) {
  for (int k = 0; k < GRID_MARK_SIDES; k++) {
    const float a = 2.0f * (float)M_PI * k / GRID_MARK_SIDES;
    if (!plotterReachable(cx + GRID_MARK_R_MM * cosf(a), cy + GRID_MARK_R_MM * sinf(a))) {
      Serial.printf("grid: mark (%.0f, %.0f) skipped: out of reach\n", cx, cy);
      return true;
    }
  }
  bool ok = gridTravelTo(cx + GRID_MARK_R_MM, cy);
  if (ok) {
    penDown();
    for (int k = 1; ok && k <= GRID_MARK_SIDES; k++) {
      const float a = 2.0f * (float)M_PI * k / GRID_MARK_SIDES;
      ok = plotterMoveTo(cx + GRID_MARK_R_MM * cosf(a), cy + GRID_MARK_R_MM * sinf(a), tuning.gridSpeed);
    }
    penUp();
  }
  if (ok) return true;
  if (strcmp(plotterError(), "stopped") == 0) return false;
  Serial.printf("grid: mark (%.0f, %.0f) skipped: %s\n", cx, cy, plotterError());
  return true;
}

// 紙の範囲に GRID_PITCH_MM ごとの格子を描く。届かない部分は飛ばす キャリブレーション済みの状態で呼ぶ。止めるには x を送るか BTN2 を押す → 最後まで描けたら true
inline bool drawGrid() {
  penMs = travelMs = drawMs = 0;
  const uint32_t startMs = millis();
  const bool ok = drawGridLines();
  Serial.printf("grid time: total %.1f s  (pen %.1f s, travel %.1f s, draw %.1f s)\n",
                (millis() - startMs) / 1000.0f, penMs / 1000.0f, travelMs / 1000.0f, drawMs / 1000.0f);
  return ok;
}

inline bool drawGridLines() {
  plotterClearStop();
  bool reverse = false;

  // 丸を先に描く。前は最後に描いていて、補正なしでも丸だけが指令の位置から 10mm ほどずれていた
  // (格子の線は合っていた)。描く途中で位置がずれていくのかを、丸を先に描いて確かめる
  sendText("grid: marks");
  for (const auto &m : GRID_MARKS) {
    if (!gridDryRun && !drawMark(m[0], m[1])) return false;
  }

  sendText("grid: horizontal lines");
  for (float y = PAPER_Y_MIN; !isnan(y); y = nextGridValue(y, PAPER_Y_MAX)) {
    const float left = reverse ? PAPER_X_MAX : PAPER_X_MIN;
    const float right = reverse ? PAPER_X_MIN : PAPER_X_MAX;
    if (!drawClippedLine(left, y, right, y)) return false;
    reverse = !reverse;
  }

  sendText("grid: vertical lines");
  for (float x = PAPER_X_MIN; !isnan(x); x = nextGridValue(x, PAPER_X_MAX)) {
    const float bottom = reverse ? PAPER_Y_MAX : PAPER_Y_MIN;
    const float top = reverse ? PAPER_Y_MIN : PAPER_Y_MAX;
    if (!drawClippedLine(x, bottom, x, top)) return false;
    reverse = !reverse;
  }

  return true;
}

// キャリブレーションをしてから格子を描き、結果を送る
inline void runGridTest() {
  penUp();
  if (!runCalibration()) return;
  const bool ok = drawGrid();
  penUp();
  Serial.printf(ok ? "grid test OK\n" : "grid test stopped: %s\n", plotterError());
  parkNow();   // 描き終わったら(止めたときも)待機位置でペンを下ろす
}

// 補正の写真用の格子を描く: モーターの設定 → キャリブレーション → 格子 → 待機位置
// 格子や繰り返しのテストの前に: モーターを使える状態にする → 使えれば true
// 位置が分かっているとき(キャリブレーション済みで、パークなどにいるとき)は、モーターを設定し直さず、位置も消さない。
// runCalibration が、先に開始の姿勢(両腕とも真上)へ移動してから始める(cf と同じ)
// (前は毎回位置を消してから始めていたので、パークの姿勢のまま「B が真上」とみなして回し、腕を壊す向きに動いた)
// 位置が分からないとき(起動直後、励磁を切ったあと)は、設定し直す。このときだけ、右の腕 B を手で真上に向けてから始める
inline bool prepareForCalibration(const char *name) {
  penUp();
  float x, y;
  if (motorsReady() && plotterGetPosition(x, y)) return true;
  plotterSetCalibrated(false);
  motorsInit();   // 12V を後から入れたときも動くように、設定し直す
  if (!motorsReady()) {
    Serial.printf("%s: motors not ready (12V?)\n", name);
    return false;
  }
  return true;
}

// 位置が分からないときは、右の腕 B を手で真上に向けてから始める(cf と同じ)
// withCorrection: false なら補正を切って描く(補正データを新しく作るとき)
// forWave: true なら、補正の表は使い、角度のむら(wave)と向きのずれ(dir)の補正だけを切って描く(波の係数を当てはめる写真用)
//          向きのずれも切るのは、ページが「どの角度を指令したか」を表と寸法だけから計算できるようにするため
inline void runCalGrid(bool withCorrection, bool forWave = false) {
  if (!prepareForCalibration("cal grid")) return;
  if (!runCalibration(true)) return;
  const bool was = correctionEnabled();
  correctionSetEnabled(withCorrection || forWave);
  if (forWave) { correctionSetWaveEnabled(false); correctionSetDirectionEnabled(false); }
  const bool ok = drawGrid();
  if (forWave) { correctionSetWaveEnabled(true); correctionSetDirectionEnabled(true); }
  correctionSetEnabled(was);
  penUp();
  Serial.printf(ok ? "cal grid OK (%s)\n" : "cal grid stopped (%s): %s\n",
                forWave ? "for wave: table only" : withCorrection ? "with correction" : "no correction", plotterError());
  parkNow();
}

// ---- 繰り返しのテスト(rt) ----
// 位置が毎回同じになるかを確かめる。補正を切って、同じ 5 か所に十字を 3 回描く
//   1 回目: キャリブレーションの直後
//   2 回目: ペンを上げたまま格子と同じ動きをしたあと(描いている途中で位置がずれていくか)
//   3 回目: もう一度キャリブレーションしたあと(キャリブレーションが毎回同じ位置で決まるか)
// 十字が重なれば位置は再現している。ずれた量と向きを写真で見る
static const float REPEAT_POINTS[][2] = {{-60, 85}, {60, 85}, {0, 112}, {-60, 140}, {60, 140}};
static const float REPEAT_CROSS_MM = 3.0f;

inline bool drawRepeatCrosses(const char *label) {
  sendText(String("repeat test: crosses (") + label + ")");
  for (const auto &p : REPEAT_POINTS) {
    if (!drawSegment(p[0] - REPEAT_CROSS_MM, p[1], p[0] + REPEAT_CROSS_MM, p[1])) return false;
    if (!drawSegment(p[0], p[1] - REPEAT_CROSS_MM, p[0], p[1] + REPEAT_CROSS_MM)) return false;
  }
  float x, y;
  if (plotterGetPosition(x, y)) Serial.printf("repeat test: position estimate after crosses (%.2f, %.2f)\n", x, y);
  return true;
}

inline void runRepeatTest() {
  if (!prepareForCalibration("repeat test")) return;
  if (!runCalibration(true)) return;
  const bool was = correctionEnabled();
  correctionSetEnabled(false);
  plotterClearStop();
  bool ok = drawRepeatCrosses("1: after calibration");
  if (ok) {
    sendText("repeat test: grid moves with pen up");
    gridDryRun = true;
    ok = drawGridLines();
    gridDryRun = false;
  }
  if (ok) ok = drawRepeatCrosses("2: after grid moves");
  if (ok) ok = runCalibration(true);
  if (ok) ok = drawRepeatCrosses("3: after second calibration");
  gridDryRun = false;
  correctionSetEnabled(was);
  penUp();
  Serial.printf(ok ? "repeat test OK\n" : "repeat test stopped: %s\n", plotterError());
  parkNow();
}
