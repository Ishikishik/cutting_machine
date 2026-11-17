// 位置の補正(表の「指令に足す量」を足して、ずれを打ち消す)
// 表は PlotSender(パンタグラフのタブの一番下)が、補正シートに描いた格子の写真から作ってサーバーに置く。
// 起動時と数分ごとにサーバーの最新を取りに行き(comm/CorrectionSync.h)、NVS にも保存する。
// 何も取れていないときは、ファームに入っている表(CorrectionTable.h)を使う
// 「論理座標」= 描きたい位置。「指令座標」= IK に渡す位置(ずれの分だけ逆へずらしたもの)
#pragma once

#include <Arduino.h>
#include <Preferences.h>
#include <math.h>
#include "../data/CorrectionTable.h"
#include "../config/PlotterConfig.h"
#include "Geometry.h"

const int CORR_MAX_N = 40;   // 表の大きさの上限(x、y それぞれ)
const int WAVE_MAX_TERMS = 6;   // 角度のむらの成分の数の上限

// 角度のむら(線の波)の係数。実際の角度 = 指令 + Σ (cos[k] cos + sin[k] sin)(2π × h[k] × θ / 7.2 度) [度]
// PlotSender が格子の写真から当てはめる(public/js/wave.js)。なければ PlotterConfig.h の WAVE_*
struct WaveCoefs {
  int n;
  float h[WAVE_MAX_TERMS];
  float aCos[WAVE_MAX_TERMS], aSin[WAVE_MAX_TERMS], bCos[WAVE_MAX_TERMS], bSin[WAVE_MAX_TERMS];
};

inline WaveCoefs waveDefault() {
  WaveCoefs w = {};
  w.n = WAVE_TERMS;
  for (int k = 0; k < WAVE_TERMS; k++) {
    w.h[k] = WAVE_HARMONIC[k];
    w.aCos[k] = WAVE_A_COS[k]; w.aSin[k] = WAVE_A_SIN[k];
    w.bCos[k] = WAVE_B_COS[k]; w.bSin[k] = WAVE_B_SIN[k];
  }
  return w;
}

// 今使っている補正データ
struct CorrectionData {
  uint32_t magic;
  int nx, ny;
  float x0, y0, step;
  float dx[CORR_MAX_N][CORR_MAX_N], dy[CORR_MAX_N][CORR_MAX_N];   // [x の番号][y の番号]
  float dirCx, dirSx, dirCy, dirSy, dirXY[3], dirYX[3];
  char version[32];          // いつの補正データか(サーバーが付ける日時。Setting タブに出す)
  char id[8];                // サーバーが付ける番号(QR に入れて、PlotSender が「更新」の元にする表を探す)。"0" はファームの表
  Geometry geom;             // 機構の寸法(写真から逆算したもの。なければ設計値)
  bool geomFitted;           // geom が写真から逆算したものなら true(Setting タブに出す)
  WaveCoefs wave;            // 角度のむらの係数
  bool waveFitted;           // wave が写真から当てはめたものなら true
};
const uint32_t CORR_MAGIC = 0xC0AA0004;   // 形を変えたら変える(前の形の保存データは使わない)
inline CorrectionData corr;

// ファームに入っている表(CorrectionTable.h)を使う
inline void correctionLoadBuiltIn() {
  corr.magic = CORR_MAGIC;
  corr.nx = CORR_NX;
  corr.ny = CORR_NY;
  corr.x0 = CORR_X0;
  corr.y0 = CORR_Y0;
  corr.step = CORR_STEP;
  for (int i = 0; i < CORR_NX; i++) for (int j = 0; j < CORR_NY; j++) {
    corr.dx[i][j] = CORR_DX[i][j];
    corr.dy[i][j] = CORR_DY[i][j];
  }
  corr.dirCx = DIR_CX; corr.dirSx = DIR_SX; corr.dirCy = DIR_CY; corr.dirSy = DIR_SY;
  for (int k = 0; k < 3; k++) { corr.dirXY[k] = DIR_XY[k]; corr.dirYX[k] = DIR_YX[k]; }
  strlcpy(corr.version, "built-in", sizeof(corr.version));
  strlcpy(corr.id, "0", sizeof(corr.id));
  corr.geom = geometryDefault();
  corr.geomFitted = false;
  corr.wave = waveDefault();
  corr.waveFitted = false;
}


// NVS に保存するときの形(表は使っている nx × ny の分だけ別に保存する。NVS は小さいので)
struct CorrectionMeta {
  uint32_t magic;
  int nx, ny;
  float x0, y0, step;
  float dirCx, dirSx, dirCy, dirSy, dirXY[3], dirYX[3];
  char version[32];
  char id[8];
  Geometry geom;
  bool geomFitted;
  WaveCoefs wave;
  bool waveFitted;
};

// meta(と表)から corr に入れる
inline void correctionFromMeta(const CorrectionMeta &m, const float *dx, const float *dy) {
  corr.nx = m.nx; corr.ny = m.ny; corr.x0 = m.x0; corr.y0 = m.y0; corr.step = m.step;
  for (int i = 0; i < m.nx; i++) for (int j = 0; j < m.ny; j++) {
    corr.dx[i][j] = dx[i * m.ny + j];
    corr.dy[i][j] = dy[i * m.ny + j];
  }
  corr.dirCx = m.dirCx; corr.dirSx = m.dirSx; corr.dirCy = m.dirCy; corr.dirSy = m.dirSy;
  for (int k = 0; k < 3; k++) { corr.dirXY[k] = m.dirXY[k]; corr.dirYX[k] = m.dirYX[k]; }
  strlcpy(corr.version, m.version, sizeof(corr.version));
  strlcpy(corr.id, m.id, sizeof(corr.id));
  corr.geom = m.geom;
  corr.geomFitted = m.geomFitted;
  corr.wave = m.wave;
  corr.waveFitted = m.waveFitted;
}

// corr を meta と表(並べた配列)にする
inline void correctionToMeta(CorrectionMeta &m, float *dx, float *dy) {
  m = {CORR_MAGIC, corr.nx, corr.ny, corr.x0, corr.y0, corr.step,
       corr.dirCx, corr.dirSx, corr.dirCy, corr.dirSy,
       {corr.dirXY[0], corr.dirXY[1], corr.dirXY[2]}, {corr.dirYX[0], corr.dirYX[1], corr.dirYX[2]}, {0}, {0}};
  strlcpy(m.version, corr.version, sizeof(m.version));
  strlcpy(m.id, corr.id, sizeof(m.id));
  m.geom = corr.geom;
  m.geomFitted = corr.geomFitted;
  m.wave = corr.wave;
  m.waveFitted = corr.waveFitted;
  for (int i = 0; i < corr.nx; i++) for (int j = 0; j < corr.ny; j++) {
    dx[i * corr.ny + j] = corr.dx[i][j];
    dy[i * corr.ny + j] = corr.dy[i][j];
  }
}

inline bool correctionMetaValid(const CorrectionMeta &m) {
  return m.magic == CORR_MAGIC && m.nx >= 2 && m.nx <= CORR_MAX_N && m.ny >= 2 && m.ny <= CORR_MAX_N && m.step > 0 &&
         m.wave.n >= 0 && m.wave.n <= WAVE_MAX_TERMS &&
         m.geom.d > 0 && m.geom.l1a > 0 && m.geom.l1b > 0 && m.geom.l2a > 0 && m.geom.l2b > 0 && m.geom.e > 0;
}

// NVS と SD の読み書きに使う作業用の配列(12.8KB)。前は関数ごとに持っていて、内部 RAM を 51KB 使っていた
// (内部 RAM が足りないと HTTPS の準備ができず、補正データの確認が HTTP -1 になる)
// 使うのは setup と画面のタスクだけで、同時には使わないので 1 つでよい
// PSRAM に置く(main.cpp の setup で、correctionBegin より前に確保)
inline float *correctionScratch = nullptr;   // 2 * CORR_MAX_N * CORR_MAX_N 個

// 起動時に呼ぶ。前に受け取った補正データが NVS にあればそれを、なければファームの表を使う
// (SD のバックアップは、SD の準備ができてから comm/CorrectionSync.h の correctionLoadSd で読む)
inline void correctionBegin() {
  correctionLoadBuiltIn();
  Preferences prefs;
  if (prefs.begin("corr", true)) {
    CorrectionMeta m;
    float *buf[2] = {correctionScratch, correctionScratch + CORR_MAX_N * CORR_MAX_N};
    if (prefs.getBytes("meta", &m, sizeof(m)) == sizeof(m) && correctionMetaValid(m)) {
      const size_t bytes = sizeof(float) * m.nx * m.ny;
      if (prefs.getBytes("dx", buf[0], bytes) == bytes && prefs.getBytes("dy", buf[1], bytes) == bytes) {
        correctionFromMeta(m, buf[0], buf[1]);
      }
    }
    prefs.end();
  }
  Serial.printf("correction: %s\n", corr.version);
}

// 受け取った補正データを使い始めて、NVS に保存する(次の起動でも使う)
inline void correctionSave(const CorrectionData &data) {
  corr = data;
  corr.magic = CORR_MAGIC;
  CorrectionMeta m;
  float *buf[2] = {correctionScratch, correctionScratch + CORR_MAX_N * CORR_MAX_N};
  correctionToMeta(m, buf[0], buf[1]);
  Preferences prefs;
  if (prefs.begin("corr", false)) {
    const size_t bytes = sizeof(float) * corr.nx * corr.ny;
    prefs.putBytes("dx", buf[0], bytes);
    prefs.putBytes("dy", buf[1], bytes);
    prefs.putBytes("meta", &m, sizeof(m));   // 最後に書く(途中で電源が切れたら、前のものか作り直し)
    prefs.end();
  }
  Serial.printf("correction updated: %s\n", corr.version);
}

inline bool enabled = true;
inline bool directionEnabled = true;
inline bool waveEnabled = true;
static const float FADE_MM = 10.0f;   // 表の外ではこの距離で補正を 0 まで弱める

// (x, y) での補正量(指令に足す量)を表から補間して求める
inline void offsetAt(float x, float y, float &dx, float &dy, bool fade = true) {
  dx = dy = 0;
  if (!enabled) return;
  const float fx = (x - corr.x0) / corr.step;
  const float fy = (y - corr.y0) / corr.step;
  const float cx = constrain(fx, 0.0f, (float)(corr.nx - 1));
  const float cy = constrain(fy, 0.0f, (float)(corr.ny - 1));
  // 表の外に出た距離に応じて弱める(待機位置など紙の外で大きくずらさないため)
  const float outside = hypotf(fx - cx, fy - cy) * corr.step;
  const float weight = fade ? max(0.0f, 1.0f - outside / FADE_MM) : 1.0f;
  if (weight <= 0) return;
  const int i = min((int)cx, corr.nx - 2), j = min((int)cy, corr.ny - 2);
  const float u = cx - i, v = cy - j;
  dx = weight * ((1 - u) * (1 - v) * corr.dx[i][j] + u * (1 - v) * corr.dx[i + 1][j] +
                 (1 - u) * v * corr.dx[i][j + 1] + u * v * corr.dx[i + 1][j + 1]);
  dy = weight * ((1 - u) * (1 - v) * corr.dy[i][j] + u * (1 - v) * corr.dy[i + 1][j] +
                 (1 - u) * v * corr.dy[i][j + 1] + u * v * corr.dy[i + 1][j + 1]);
}

// 補正を使うかを切り替える(corr コマンド用)
inline void correctionSetEnabled(bool on) {
  enabled = on;
}

// 補正を使っているかを返す → 使っていれば true
inline bool correctionEnabled() {
  return enabled;
}

// 向きのずれの補正を使うかを切り替える(dir コマンド用)
inline void correctionSetDirectionEnabled(bool on) {
  directionEnabled = on;
}

// 向きのずれの補正を使っているかを返す(補正テーブルを切っているときも false) → 使っていれば true
inline bool correctionDirectionEnabled() {
  return enabled && directionEnabled;
}

// 描く向きで変わるずれ(ペン先の摩擦で腕がたわむ分など)を打ち消すために、指令に足す量を求める ペンを下ろして動くときだけ使う。補正テーブル(corr 0)か、これ(dir 0)を切ると 0
inline void correctionDirection(float x, float y, float ux, float uy, float &ox, float &oy) {
  ox = oy = 0;
  if (!correctionDirectionEnabled()) return;
  // 係数は紙の上で当てはめたもの。紙の外へ大きく伸ばさないように少しで止める
  const float u = constrain((x - corr.dirCx) / corr.dirSx, -1.2f, 1.2f);
  const float v = constrain((y - corr.dirCy) / corr.dirSy, -1.2f, 1.2f);
  // +y 向きに動くと x が dirXY だけ、+x 向きに動くと y が dirYX だけずれる。その逆を足す
  ox = -(corr.dirXY[0] + corr.dirXY[1] * u + corr.dirXY[2] * v) * uy;
  oy = -(corr.dirYX[0] + corr.dirYX[1] * u + corr.dirYX[2] * v) * ux;
}

// 角度のむらの補正を使うかを切り替える(wave コマンド用)
inline void correctionSetWaveEnabled(bool on) {
  waveEnabled = on;
}

// 角度のむらの補正を使っているかを返す(補正テーブルを切っているときも false) → 使っていれば true
inline bool correctionWaveEnabled() {
  return enabled && waveEnabled;
}

// モーターの角度のむら(マイクロステップが均等でない分)を求める 実際の角度 = 指令した角度 + この値。補正テーブル(corr 0)か、これ(wave 0)を切ると 0 → ずれ [度]
inline float correctionWave(float theta, bool axisA) {
  if (!correctionWaveEnabled()) return 0;
  const WaveCoefs &w = corr.wave;
  const float *cosTerms = axisA ? w.aCos : w.bCos;
  const float *sinTerms = axisA ? w.aSin : w.bSin;
  float result = 0;
  for (int k = 0; k < w.n; k++) {
    const float phase = 2.0f * (float)M_PI * w.h[k] * theta / 7.2f;
    result += cosTerms[k] * cosf(phase) + sinTerms[k] * sinf(phase);
  }
  return result;
}

// 描きたい位置から、IK に渡す位置を求める
inline void correctionApply(float x, float y, float &cx, float &cy) {
  // 表は「描きたい位置」ごとの「指令に足す量」なので、足すだけでよい
  float dx, dy;
  offsetAt(x, y, dx, dy);
  cx = x + dx;
  cy = y + dy;
}

// x + 補正量(x) = c となる x をニュートン法で求める → 残り(大きければ収束していない)[mm]
inline float solveRemove(float cx, float cy, float &x, float &y, bool fade) {
  const float h = 0.5f;   // 傾きを求める幅 [mm]
  float fx = 0, fy = 0;
  for (int k = 0; k < 12; k++) {
    float dx, dy, dx1, dy1, dx2, dy2;
    offsetAt(x, y, dx, dy, fade);
    fx = x + dx - cx;
    fy = y + dy - cy;
    if (fabsf(fx) < 0.002f && fabsf(fy) < 0.002f) break;
    offsetAt(x + h, y, dx1, dy1, fade);
    offsetAt(x, y + h, dx2, dy2, fade);
    // ヤコビ行列 J = I + d(補正量)/dx
    const float a = 1 + (dx1 - dx) / h, b = (dx2 - dx) / h;
    const float c = (dy1 - dy) / h, d = 1 + (dy2 - dy) / h;
    const float det = a * d - b * c;
    if (fabsf(det) < 1e-3f) break;
    x -= (d * fx - b * fy) / det;
    y -= (-c * fx + a * fy) / det;
  }
  return hypotf(fx, fy);
}

// IK(FK)の位置から、実際にペンがある位置を求める(correctionApply の逆)
inline void correctionRemove(float cx, float cy, float &x, float &y) {
  // c は表の外(紙の手前側など)にあることがあるので、最初は表の端の値で見当をつける
  float dx, dy;
  offsetAt(cx, cy, dx, dy, false);
  const float x0 = cx - dx, y0 = cy - dy;
  x = x0;
  y = y0;
  if (solveRemove(cx, cy, x, y, true) < 0.05f) return;
  // 表の外で弱める部分で収束しなかったときは、弱めずに解き直す
  x = x0;
  y = y0;
  solveRemove(cx, cy, x, y, false);
}
