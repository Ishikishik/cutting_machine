// ペン先の座標とモーター角の変換(ik_report.pdf の閉形式解)
// レポートはペンが右リンクの延長上にある機構なので、x を反転して左右を入れ替えて使う
// 角度の単位は度、座標の単位は mm
#pragma once

#include <Arduino.h>
#include <math.h>
#include "../config/PlotterConfig.h"
#include "Correction.h"   // corr.geom(機構の寸法)

static const float EPSILON = 1e-6f;
static const float RAD_TO_DEGREE = 180.0f / (float)M_PI;
static const float DEGREE_TO_RAD = (float)M_PI / 180.0f;

// 角度を -180 度以上 180 度未満に直す → 直した角度(度)
inline float wrapDegrees(float degrees) {
  degrees = fmodf(degrees + 180.0f, 360.0f);
  if (degrees < 0) degrees += 360.0f;
  return degrees - 180.0f;
}

// 天板の座標 ⇄ 機械の座標(モーター軸の中点が原点)。寸法の rot、tx、ty で変換する
inline void plateToMachine(const Geometry &g, float x, float y, float &mx, float &my) {
  const float c = cosf(-g.rot * DEGREE_TO_RAD), s = sinf(-g.rot * DEGREE_TO_RAD);
  const float ux = x - g.tx, uy = y - g.ty;
  mx = c * ux - s * uy;
  my = s * ux + c * uy;
}
inline void machineToPlate(const Geometry &g, float mx, float my, float &x, float &y) {
  const float c = cosf(g.rot * DEGREE_TO_RAD), s = sinf(g.rot * DEGREE_TO_RAD);
  x = c * mx - s * my + g.tx;
  y = s * mx + c * my + g.ty;
}

// ペン先の座標からモーター角を求める(両肘とも外向きの解) → 解があり、干渉の条件も満たせば true
// 寸法は corr.geom(写真から逆算したもの。なければ設計値)。PlotSender の geometry.js の ik と同じ計算
inline bool inverseKinematics(float x, float y, float &thetaL, float &thetaR) {
  const Geometry &g = corr.geom;
  plateToMachine(g, x, y, x, y);
  // レポートは右リンクの延長上にペンがある。x を反転するとこの機構と同じ形になり、
  // レポートの θR が θL に、θL が θR に対応する
  const float mx = -x;
  const float l3 = g.l2a + g.e;

  // Step 1: ペン側の腕(左の腕 A: l1a、l3)
  const float ux = mx - g.d / 2;
  const float penRadius = hypotf(ux, y);
  if (penRadius < EPSILON) return false;
  const float penCos = (g.l1a * g.l1a + penRadius * penRadius - l3 * l3) / (2 * g.l1a * penRadius);
  if (fabsf(penCos) > 1.0f) return false;
  const float penTheta = atan2f(y, ux) - acosf(penCos);

  // Step 2: 結合点 P
  const float bx = g.d / 2 + g.l1a * cosf(penTheta);
  const float by = g.l1a * sinf(penTheta);
  const float px = bx + (g.l2a / l3) * (mx - bx);
  const float py = by + (g.l2a / l3) * (y - by);

  // Step 3: 反対側の腕(右の腕 B: l1b、l2b)
  const float vx = px + g.d / 2;
  const float otherRadius = hypotf(vx, py);
  if (otherRadius < EPSILON) return false;
  const float otherCos = (g.l1b * g.l1b + otherRadius * otherRadius - g.l2b * g.l2b) / (2 * g.l1b * otherRadius);
  if (fabsf(otherCos) > 1.0f) return false;
  const float otherTheta = atan2f(py, -vx) - acosf(otherCos);
  const float ax = -g.d / 2 - g.l1b * cosf(otherTheta);
  const float ay = g.l1b * sinf(otherTheta);

  // 組立モード: FK と同じ上側の交点になっているか
  const float bax = bx - ax, bay = by - ay;
  const float pax = px - ax, pay = py - ay;
  const float cross = bax * pay - bay * pax;
  if ((cross >= 0) != (bax >= 0)) return false;

  // 干渉の条件
  if (!(ax + SAFE_JOINT_MARGIN < px && px < bx - SAFE_JOINT_MARGIN)) return false;
  if (ay < SAFE_ELBOW_Y && by < SAFE_ELBOW_Y) return false;
  if (ax > g.d / 2 + SAFE_CROSS_X && ay < -SAFE_CROSS_Y) return false;
  if (bx < -g.d / 2 - SAFE_CROSS_X && by < -SAFE_CROSS_Y) return false;

  // 指令の角度 = 実際の角度 - 原点のずれ
  thetaL = wrapDegrees(penTheta * RAD_TO_DEGREE - g.offA);
  thetaR = wrapDegrees(otherTheta * RAD_TO_DEGREE - g.offB);
  return true;
}

// モーター角からペン先の座標を求める → 腕が組める角度なら true(geometry.js の fk と同じ計算)
inline bool forwardKinematics(float thetaL, float thetaR, float &x, float &y) {
  const Geometry &g = corr.geom;
  const float tl = (thetaL + g.offA) * DEGREE_TO_RAD;
  const float tr = (thetaR + g.offB) * DEGREE_TO_RAD;
  const float ax = -g.d / 2 - g.l1a * cosf(tl);
  const float ay = g.l1a * sinf(tl);
  const float bx = g.d / 2 + g.l1b * cosf(tr);
  const float by = g.l1b * sinf(tr);

  // A を中心とする半径 l2a と、B を中心とする半径 l2b の円の交点のうち、上側を P とする
  const float dx = bx - ax, dy = by - ay;
  const float distance = hypotf(dx, dy);
  if (distance < EPSILON || distance > g.l2a + g.l2b || distance < fabsf(g.l2a - g.l2b)) return false;
  const float along = (g.l2a * g.l2a - g.l2b * g.l2b + distance * distance) / (2 * distance);
  const float h = sqrtf(max(0.0f, g.l2a * g.l2a - along * along));
  const float mx = ax + along * dx / distance, my = ay + along * dy / distance;
  const float rx = -dy * h / distance, ry = dx * h / distance;
  const float px = ry >= 0 ? mx + rx : mx - rx;
  const float py = ry >= 0 ? my + ry : my - ry;

  // ペン先は A から P へ向かう線を e だけ延ばした先
  const float penX = px + (px - ax) / g.l2a * g.e;
  const float penY = py + (py - ay) / g.l2a * g.e;
  machineToPlate(g, penX, penY, x, y);
  return true;
}

// 座標が PlotterConfig.h の可動領域の中かを調べる → 可動領域の中なら true
inline bool isInMoveArea(float x, float y) {
  const float tolerance = 0.5f;   // 1 ステップ分のずれ(最大 0.3mm 程度)で端の点を外さないための余裕
  return x >= MOVE_X_MIN - tolerance && x <= MOVE_X_MAX + tolerance &&
         y >= MOVE_Y_MIN - tolerance && y <= MOVE_Y_MAX + tolerance;
}

// 座標が PlotterConfig.h の紙の範囲の中かを調べる → 紙の範囲の中なら true
inline bool isOnPaper(float x, float y) {
  return x >= PAPER_X_MIN && x <= PAPER_X_MAX && y >= PAPER_Y_MIN && y <= PAPER_Y_MAX;
}
