// 機構の寸法(幾何)。IK と FK(Kinematics.h)はこの値で計算する
// PlotSender のページが、補正なしで描いた格子の写真から逆算してサーバーに置き(補正データの "geom")、
// 機械は補正の表と一緒に受け取る。受け取っていなければ設計値(PlotterConfig.h の LINK_*)を使う
// 項目は PlotSender の public/js/geometry.js、server/main.py の GEOM_LIMITS と同じ
#pragma once

#include "../config/PlotterConfig.h"

struct Geometry {
  float d;            // モーター軸の間隔 [mm]
  float l1a, l1b;     // 第 1 リンクの長さ(a = 左の腕 A、b = 右の腕 B) [mm]
  float l2a, l2b;     // 第 2 リンクの長さ [mm]
  float e;            // 左の第 2 リンクの延長(ペン先まで) [mm]
  float offA, offB;   // 原点の角度のずれ [度](実際の角度 = 指令の角度 + off)
  float tx, ty, rot;  // 機械の座標と天板のマーカーとのずれ(天板の座標 = 回転(rot) × 機械の座標 + (tx, ty))[mm]、[度]
};

// 設計値
inline Geometry geometryDefault() {
  return {LINK_D, LINK_L1, LINK_L1, LINK_L2, LINK_L2, LINK_E, 0, 0, 0, 0, 0};
}
