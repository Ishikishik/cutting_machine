// SD の描画データ(.bez、3 次ベジェ曲線)を読んで描く
//
// .bez の形式(リトルエンディアン)。頭は 2 種類:
//   BEZ1(手で作る。tools/make_bez.py): "BEZ1"(4 バイト)、線の数 uint16、予約 uint16(0)
//   BEZ2(PlotSender から届く): "BEZ2"、線の数 uint16、印 uint8(bit0 = 星)、名前のバイト数 uint8、
//         作った時刻 uint32(Unix 秒)、UUID 16 バイト、名前(UTF-8)
//         SD には /plots/<UUID>.bez で保存する。星のないものは古いものから消える(drivers/SdCard.h)
//   そのあと線ごとに(下の「線ごとに」): 区間の数 uint16、始点 int16 x, y、
//             区間ごとに int16 × 6(制御点1 x, y、制御点2 x, y、終点 x, y)
//   BEZ2 で印の bit1 があれば、線のあとに塗り: 塗りの数 uint16、塗りごとに 輪の数 uint8、
//         輪ごとに 点の数 uint16、点 int16 x, y × 点の数(閉じた輪。外側と穴。偶奇規則で内側を塗る)。塗り方は jobs/Fill.h
//   座標の単位は 0.01 mm。機械の座標(原点はモーター軸の中点、x は右、y は上)。紙は PAPER_* の範囲
//   BEZ3(PlotSender の文字): 頭は BEZ2 と同じ。線の並びの中に「字」の項目を混ぜられる:
//         区間の数が 0xFFFF なら字。フォントの番号 u8、文字コード u32、置き方 float × 6
//         (字の座標 → 機械の座標 [mm] の 2×3 の行列。jobs/StrokeFont.h)。字の線は SD の /fonts/*.fnt から読んで、書き順どおりに描く
#pragma once

#include <Arduino.h>
#include <SD.h>
#include <math.h>
#include "../drivers/Pen.h"
#include "../drivers/SdCard.h"
#include "../drivers/Spi2Lock.h"
#include "../motion/Park.h"
#include "../motion/Plotter.h"
#include "../config/Tuning.h"
#include "Fill.h"
#include "StrokeFont.h"

// 描く速さは tuning.plotSpeed(PlotterConfig.h の PLOT_SPEED_MM_S。set plotspeed で変えられる)
const float BEZ_STEP_MM = 0.8f;          // 曲線を折れ線にするときの 1 本の長さ
const float BEZ_UNIT_MM = 0.01f;
const uint16_t BEZ_GLYPH = 0xFFFF;       // BEZ3 で、区間の数がこの値なら字の項目

// .bez を前から順に読む
class BezFile {
  File f_;

  bool readI16(float &v) {
    int16_t raw;
    if (f_.read((uint8_t *)&raw, 2) != 2) return false;
    v = raw * BEZ_UNIT_MM;
    return true;
  }

 public:
  uint16_t strokes = 0;   // 線の数(BEZ3 は字の項目も 1 つと数える)
  uint16_t fills = 0;   // 塗りの数(線のあと)
  GlyphRef glyph;       // nextStroke が字の項目を読んだとき(segs == BEZ_GLYPH)の中身

  bool open(const char *path) {
    Spi2Lock lock;   // SD を読むところは全部ロックする(画面のタスクが LCD へ送るのと重ならないように)
    f_ = SD.open(path, FILE_READ);
    PlotInfo info;
    fills = 0;
    if (!bezReadHeader(f_, strokes, &info)) {
      close();
      return false;
    }
    if (info.flags & BEZ_FLAG_FILLS) {   // 塗りの数は線のあとにあるので、読んでから線の先頭へ戻る
      const uint32_t first = f_.position();
      if (!skipStrokes(strokes) || f_.read((uint8_t *)&fills, 2) != 2 || !f_.seek(first)) {
        close();
        return false;
      }
    }
    return true;
  }

  // 線を全部読んだあと(または skipStrokes(strokes) のあと)に呼ぶ。塗りの数を読み飛ばす
  bool beginFills() {
    if (fills == 0) return true;
    Spi2Lock lock;
    uint16_t n;
    return f_.read((uint8_t *)&n, 2) == 2;
  }

  // 次の塗りの輪郭を読む(点が多すぎる輪は捨てる) → 読めたら true
  bool nextFill(FillShape &s) {
    Spi2Lock lock;
    uint8_t rings;
    if (f_.read(&rings, 1) != 1) return false;
    s.rings = 0;
    int used = 0;
    for (int r = 0; r < rings; r++) {
      uint16_t n;
      if (f_.read((uint8_t *)&n, 2) != 2) return false;
      const bool keep = s.rings < FILL_MAX_RINGS && used + n <= FILL_MAX_POINTS;
      for (int k = 0; k < n; k++) {
        int16_t p[2];
        if (f_.read((uint8_t *)p, 4) != 4) return false;
        if (keep) { s.xs[used + k] = p[0] * BEZ_UNIT_MM; s.ys[used + k] = p[1] * BEZ_UNIT_MM; }
      }
      if (keep) { s.ringStart[s.rings] = used; used += n; s.rings++; }
    }
    s.ringStart[s.rings] = used;
    return true;
  }

  // 塗りを k 個読み飛ばす
  bool skipFills(int k) {
    Spi2Lock lock;
    for (int i = 0; i < k; i++) {
      uint8_t rings;
      if (f_.read(&rings, 1) != 1) return false;
      for (int r = 0; r < rings; r++) {
        uint16_t n;
        if (f_.read((uint8_t *)&n, 2) != 2 || !f_.seek(f_.position() + 4UL * n)) return false;
      }
    }
    return true;
  }

  // 次の線の始点と区間の数を読む。字の項目(segs == BEZ_GLYPH)なら中身を glyph に読む(x, y は 0)
  bool nextStroke(float &x, float &y, uint16_t &segs) {
    Spi2Lock lock;
    if (f_.read((uint8_t *)&segs, 2) != 2) return false;
    if (segs == BEZ_GLYPH) {
      x = y = 0;
      return f_.read(&glyph.font, 1) == 1 && f_.read((uint8_t *)&glyph.cp, 4) == 4 && f_.read((uint8_t *)glyph.m, 24) == 24;
    }
    return readI16(x) && readI16(y);
  }

  // 次の区間を読む。c = {制御点1 x, y, 制御点2 x, y, 終点 x, y}
  bool nextSeg(float c[6]) {
    Spi2Lock lock;
    for (int i = 0; i < 6; i++) if (!readI16(c[i])) return false;
    return true;
  }

  // k 本目の線の先頭まで読み飛ばす(今は 0 本目の先頭にいること)
  bool skipStrokes(int k) {
    Spi2Lock lock;
    for (int i = 0; i < k; i++) {
      uint16_t segs;
      if (f_.read((uint8_t *)&segs, 2) != 2) return false;
      if (!f_.seek(f_.position() + (segs == BEZ_GLYPH ? 29UL : 4 + 12UL * segs))) return false;
    }
    return true;
  }

  void close() {
    Spi2Lock lock;
    if (f_) f_.close();
  }
};

// 始点 (x0, y0) と c の 3 次ベジェ曲線を、だいたい BEZ_STEP_MM ごとに分けたときの数
inline int bezSteps(float x0, float y0, const float c[6]) {
  const float poly = hypotf(c[0] - x0, c[1] - y0) + hypotf(c[2] - c[0], c[3] - c[1]) + hypotf(c[4] - c[2], c[5] - c[3]);
  const float chord = hypotf(c[4] - x0, c[5] - y0);
  return constrain((int)ceilf((poly + chord) / 2 / BEZ_STEP_MM), 1, 200);
}

// 3 次ベジェ曲線の t(0〜1)の点
inline void bezPoint(float x0, float y0, const float c[6], float t, float &x, float &y) {
  const float u = 1 - t, a = u * u * u, b = 3 * u * u * t, d = 3 * u * t * t, e = t * t * t;
  x = a * x0 + b * c[0] + d * c[2] + e * c[4];
  y = a * y0 + b * c[1] + d * c[3] + e * c[5];
}

inline const char *sdPlotLastError = "";

// 描画の時間の内訳(sdPlotRun の最後にシリアルに出す)。何を速くすれば効くかを決めるため
struct SdPlotTimes {
  uint32_t travelMs = 0, drawMs = 0, fillMs = 0;
  float drawMm = 0;
};
inline SdPlotTimes sdPlotTimes;

// 折れ線を描き、時間と長さを数える
inline bool sdPlotDraw(const float *xs, const float *ys, int n, float speed, float fromX, float fromY) {
  const uint32_t t0 = millis();
  float lx = fromX, ly = fromY;
  for (int i = 0; i < n; i++) { sdPlotTimes.drawMm += hypotf(xs[i] - lx, ys[i] - ly); lx = xs[i]; ly = ys[i]; }
  // 短い線(ペンを下ろしてから上げるまでがこのまとまりだけのもの)は、遅い速さで丁寧に描く
  float len = 0;
  lx = fromX; ly = fromY;
  for (int i = 0; i < n; i++) { len += hypotf(xs[i] - lx, ys[i] - ly); lx = xs[i]; ly = ys[i]; }
  plannerCurveLimit = true;   // 曲がりのきつい所だけ遅くする(MotionPlanner.h の curveSpeedLimit)
  const bool ok = plotterDrawPolyline(xs, ys, n, strokeSpeed(len, speed));
  plannerCurveLimit = false;
  sdPlotTimes.drawMs += millis() - t0;
  return ok;
}

// ペンを上げたまま (x, y) へ移動する。直線で通れないときは (0, 110) を通る → 移動できたら true
inline bool sdPlotTravelTo(float x, float y) {
  const uint32_t t0 = millis();
  float fx = x, fy = y;
  plotterGetPosition(fx, fy);
  const bool ok = plotterCanMoveTo(x, y)
      ? plotterMoveTo(x, y, tuning.travelSpeed)
      : plotterMoveTo(0.0f, 110.0f, tuning.travelSpeed) && plotterMoveTo(x, y, tuning.travelSpeed);
  if (ok) travelSettle(fx, fy, x, y);
  sdPlotTimes.travelMs += millis() - t0;
  return ok;
}

// path の from 本目の線から描く。線を描く前に keepGoing(描いた数, 全体) を呼び、false なら止める
// BTN2 か x でも線の途中で止まる → 次に描く線の番号(最後まで描けたら全体の数)。失敗したら -1(理由は sdPlotLastError)
inline int sdPlotRun(const char *path, int from, int &total, bool (*keepGoing)(int done, int total)) {
  BezFile bf;
  total = 0;
  sdPlotLastError = "";
  float x, y;
  if (!plotterGetPosition(x, y)) { sdPlotLastError = "not calibrated"; return -1; }
  if (!bf.open(path)) { sdPlotLastError = "bad file"; return -1; }
  // 番号は 線(0 〜 strokes - 1)、そのあとに塗り(strokes 〜 total - 1)。一時停止からはこの番号で続ける
  const int strokes = bf.strokes;
  total = strokes + bf.fills;
  if (!bf.skipStrokes(min(from, strokes))) { bf.close(); sdPlotLastError = "bad file"; return -1; }
  plotterClearStop();
  Serial.printf("sdplot %s: %d / %d (strokes %d, fills %d)\n", path, from, total, strokes, bf.fills);
  sdPlotTimes = SdPlotTimes();
  drawStats = DrawStats();
  penWaitMs = 0;
  penMoves = 0;
  const uint32_t startMs = millis();

  int s = from;
  // 線を、経路の点(SEGMENT_MM ごと)が MAX_PATH_POINTS に収まるところまでまとめて描く。区切りでは止まるので、なるべく長くする
  // (前は 64 点 = 約 51mm ごとに止まっていて、円などの曲線が遅かった)
  // 次の線の始まりが今のペンの位置から tuning.joinGap 以内なら、ペンを上げずにそのままつないで描く
  // (ペンの上げ下げと移動は 1 本あたり 0.3 秒ほどかかり、線の多い絵では描く時間より長かった)
  static const int SD_CHUNK = 1000;
  static float xs[SD_CHUNK], ys[SD_CHUNK];
  int n = 0;
  int pathPoints = 1;            // plotterDrawPolyline が作る経路の点の数(始点の分 1)
  float lastX = 0, lastY = 0;    // 最後に足した点
  float chunkX = 0, chunkY = 0;  // 今のまとまりの始点(長さを数えるため)
  bool penDownNow = false;       // ペンを下ろしてつないでいる途中
  int groupStart = s;            // ペンを下ろしたままつないでいる線の、最初の番号(止めたらここから描き直す)
  int joined = 0;
  bool ok = true;
  auto flush = [&]() {
    if (n == 0) return true;
    const bool r = sdPlotDraw(xs, ys, n, tuning.plotSpeed, chunkX, chunkY);
    chunkX = xs[n - 1];
    chunkY = ys[n - 1];
    n = 0;
    pathPoints = 1;
    return r;
  };
  int clamped = 0;   // 紙の範囲から少しはみ出して、範囲の端に寄せた点の数
  int skipped = 0;   // 腕が届かないので描かずに飛ばした点の数
  auto canDraw = [](float px, float py) { return isInMoveArea(px, py) && plotterReachable(px, py); };
  auto addPoint = [&](float px, float py) {
    // 曲線の制御点の影響で、紙の端の線がわずかに外へ膨らむことがある。1 mm までは端に寄せて描く(それより外は止める)
    const float cx = constrain(px, MOVE_X_MIN, MOVE_X_MAX), cy = constrain(py, MOVE_Y_MIN, MOVE_Y_MAX);
    if ((cx != px || cy != py) && fabsf(cx - px) <= 1.0f && fabsf(cy - py) <= 1.0f) {
      px = cx;
      py = cy;
      clamped++;
    }
    // 腕が届かない点(紙の角など)は描かずに飛ばす。前は 1 点でも届かないと絵の途中で止まり、残りの線と塗りが描かれなかった
    if (!canDraw(px, py)) {
      if (!flush()) return false;
      if (penDownNow) { penUp(); penDownNow = false; }
      skipped++;
      lastX = px;
      lastY = py;
      return true;
    }
    if (!penDownNow) {   // 届かない所を抜けたら、ペンを上げて移動してから続きを描く
      penUp();
      if (!sdPlotTravelTo(px, py)) return false;
      penDown();
      penDownNow = true;
      lastX = chunkX = px;
      lastY = chunkY = py;
      return true;
    }
    const int add = max(1, (int)ceilf(hypotf(px - lastX, py - lastY) / SEGMENT_MM));
    if ((n == SD_CHUNK || pathPoints + add > MAX_PATH_POINTS - 10) && !flush()) return false;
    xs[n] = px;
    ys[n] = py;
    n++;
    pathPoints += add;
    lastX = px;
    lastY = py;
    return true;
  };

  // 1 画(ペンを下ろす単位の線)を描く。getSeg(c) で区間を 1 つずつもらう(ファイルからでも、字のデータからでも)
  auto drawStroke = [&](float x, float y, int segs, auto getSeg) {
    {   // 線の始まりも、少しはみ出していれば端に寄せる(addPoint と同じ)
      const float cx = constrain(x, MOVE_X_MIN, MOVE_X_MAX), cy = constrain(y, MOVE_Y_MIN, MOVE_Y_MAX);
      if ((cx != x || cy != y) && fabsf(cx - x) <= 1.0f && fabsf(cy - y) <= 1.0f) { x = cx; y = cy; clamped++; }
    }
    if (penDownNow && hypotf(x - lastX, y - lastY) <= tuning.joinGap) {
      if (!addPoint(x, y)) return false;   // ペンを下ろしたまま、次の線の始まりへ
      joined++;
    } else {
      if (!flush()) return false;
      penDownNow = false;
      groupStart = s;
      penUp();
      if (canDraw(x, y)) {
        if (!sdPlotTravelTo(x, y)) return false;
        penDown();
        penDownNow = true;
        lastX = chunkX = x;
        lastY = chunkY = y;
      } else {   // 始まりが届かない所なら、届く所まで来たら addPoint が描き始める
        skipped++;
        lastX = x;
        lastY = y;
      }
    }
    float c[6];
    for (int k = 0; k < segs; k++) {
      if (!getSeg(c)) { sdPlotLastError = "bad file"; return false; }
      const int steps = bezSteps(x, y, c);
      for (int i = 1; i <= steps; i++) {
        float px, py;
        bezPoint(x, y, c, (float)i / steps, px, py);
        if (!addPoint(px, py)) return false;
      }
      x = c[4];
      y = c[5];
    }
    return true;
  };
  static Glyph glyph;   // 字の線(4 KB ほど。描くタスクのスタックに置かない)
  strokeFontBegin();    // 字のたびにフォントを開き直さない(jobs/StrokeFont.h)
  int missingGlyphs = 0;

  for (; s < strokes; s++) {
    if (!keepGoing(s, total)) break;
    uint16_t segs;
    if (!bf.nextStroke(x, y, segs)) { ok = false; sdPlotLastError = "bad file"; break; }
    if (segs != BEZ_GLYPH) {
      ok = drawStroke(x, y, segs, [&](float c[6]) { return bf.nextSeg(c); });
    } else if (!strokeFontLoad(bf.glyph.font, bf.glyph.cp, glyph)) {
      missingGlyphs++;   // SD にフォントがない、または字がない。飛ばして続ける
    } else {
      // 字の画を 1 つずつ、機械の座標に直して描く(書き順どおり)
      const GlyphRef &r = bf.glyph;
      for (int j = 0; j < glyph.strokes && ok; j++) {
        const float *p = glyph.pts + glyph.first[j];
        float sx, sy;
        glyphToMachine(r, p[0], p[1], sx, sy);
        int k = 0;
        ok = drawStroke(sx, sy, glyph.segs[j], [&](float c[6]) {
          const float *q = p + 2 + 6 * k++;
          for (int i = 0; i < 6; i += 2) glyphToMachine(r, q[i], q[i + 1], c[i], c[i + 1]);
          return true;
        });
      }
    }
    if (!ok) break;
  }
  if (ok) ok = flush();
  if (!ok) {
    if (strcmp(sdPlotLastError, "bad file") == 0) {
      s = -1;
    } else if (strcmp(plotterError(), "stopped") != 0) {
      sdPlotLastError = plotterError();
      s = -1;
    } else {
      s = groupStart;   // 止めたときは、ペンを下ろしてからの線を最初から描き直す
    }
  }
  if (missingGlyphs > 0) Serial.printf("sdplot: %d characters were not found in the SD font (/fonts)\n", missingGlyphs);
  if (skipped > 0) Serial.printf("sdplot: %d points the arm cannot reach were skipped\n", skipped);
  if (clamped > 0) Serial.printf("sdplot: %d points slightly outside the paper were moved to the edge\n", clamped);
  if (joined > 0) Serial.printf("sdplot: %d strokes joined without pen up (gap <= %.2f mm)\n", joined, tuning.joinGap);
  // 塗り(線を全部描けたときだけ。止めたときは s が線の番号のまま)
  if (s >= strokes && s < total) {
    FillShape shape;
    if (!fillBuffersReady() || !bf.beginFills() || !bf.skipFills(s - strokes)) {
      s = -1;
      sdPlotLastError = fillDist ? "bad file" : "no memory";
    } else {
      shape.xs = fillShapeX;
      shape.ys = fillShapeY;
      for (; s < total; s++) {
        if (!keepGoing(s, total)) break;
        if (!bf.nextFill(shape)) { s = -1; sdPlotLastError = "bad file"; break; }
        // 塗りの中の移動とペンの上げ下げは travel と pen に数えるので、塗りの時間からは引く
        const uint32_t f0 = millis(), tr0 = sdPlotTimes.travelMs, pw0 = penWaitMs;
        const bool filled = fillShape(shape, sdPlotTravelTo);
        sdPlotTimes.fillMs += (millis() - f0) - (sdPlotTimes.travelMs - tr0) - (penWaitMs - pw0);
        if (!filled) {
          if (strcmp(plotterError(), "stopped") != 0) { sdPlotLastError = plotterError(); s = -1; }
          break;   // 止めたときは、この塗りを最初から塗り直す
        }
      }
    }
  }
  penUp();
  strokeFontEnd();
  bf.close();
  {
    const SdPlotTimes &t = sdPlotTimes;
    const float totalS = (millis() - startMs) / 1000.0f;
    Serial.printf("sdplot time: total %.1f s = draw %.1f s (%.0f mm, avg %.0f mm/s) + travel %.1f s + pen %.1f s (%lu downs)"
                  " + fill %.1f s + other %.1f s\n",
                  totalS, t.drawMs / 1000.0f, t.drawMm, t.drawMs > 0 ? t.drawMm / (t.drawMs / 1000.0f) : 0.0f,
                  t.travelMs / 1000.0f, penWaitMs / 1000.0f, (unsigned long)penMoves, t.fillMs / 1000.0f,
                  totalS - (t.drawMs + t.travelMs + t.fillMs + penWaitMs) / 1000.0f);
  }
  {
    // 描く時間の内訳: 速さが落ちた理由ごとの距離と、計画上の時間。actual との差は区間の切り替えなどの待ち
    const DrawStats &d = drawStats;
    float planned = 0;
    for (int k = 0; k < SLOW_KINDS; k++) planned += d.sec[k];
    Serial.printf("sdplot speed: %lu paths, moving %.1f s (planned %.1f s)\n", (unsigned long)d.paths, d.actualUs / 1e6f, planned);
    for (int k = 0; k < SLOW_KINDS; k++) {
      if (d.mm[k] <= 0) continue;
      Serial.printf("  %-8s %6.0f mm  %5.1f s  avg %4.0f mm/s\n", SLOW_NAMES[k], d.mm[k], d.sec[k], d.mm[k] / d.sec[k]);
    }
  }
  Serial.printf("sdplot end: %d / %d %s\n", s, total, s < 0 ? sdPlotLastError : "");
  return s;
}
