// 塗りつぶし: 輪郭(穴も含む)で囲まれた範囲を、外から内へ同心の輪で塗る(PlotSender から BEZ2 の塗りとして届く)
//
// 塗り方は機械の側で決める(ペンの太さに合わせるため)。輪の間隔は tuning.fillPitch [mm](set fillpitch)。
//   1. 範囲を細かい升目(fillCell)にして、内側の升を決める(偶奇規則なので穴は塗らない)
//   2. 各升から輪郭までの距離を求める(距離変換)
//   3. 距離 = (k + 0.5) × 間隔 の等高線を k = 0, 1, 2… の順に引く(k = 0 がペンの縁が輪郭に合う輪)
//      等高線は升目を 1 つずつたどって閉じた輪にする(マーチングスクエア)
//   4. 1 つの塗りのあいだはペンを上げない(外から内へぐりぐり)。次に描く所へは、ペンを下ろしたまま
//      塗りの内側だけを通って移る(まっすぐ行けなければ、升目で内側の道を探す)。同じ等高線の輪は近い順に描く
//   5. 輪のあいだの塗り残し(外側と穴のあいだの尾根などで、輪が届かないところ)を、横の短い線で埋める
//      描いた線の太さ(間隔と同じとみなす)で塗れた升を記録しておき、塗れていない内側の升だけを描く
//   6. 仕上げに、斜め 45° の平行線でもう一度塗る(set fillcross 0 で切れる)。輪の線はモーターの角度のむらで
//      波打ち、輪のあいだに白い筋が残る。向きの違う線を重ねると、筋と波が目立たなくなる
//   速さ: いちばん外の輪(輪郭そのもの)だけは丁寧に tuning.fillEdgeSpeed で描き、内側(残りの輪、塗り残し、
//      斜めの線)は tuning.fillSpeed で速く塗る。内側の線はよれてもよいが、輪郭からはみ出さないように、
//      いちばん外の輪より内側(輪郭から間隔 1 本分以上)だけを通す
//   ペンを上げるのは、塗りの最初の 1 回と、内側を通る道がどうしても見つからないときだけ
#pragma once

#include <Arduino.h>
#include <math.h>
#include <string.h>
#include "../drivers/Memory.h"
#include "../drivers/Pen.h"
#include "../motion/Plotter.h"
#include "../config/Tuning.h"

const int FILL_MAX_POINTS = 4000;      // 1 つの塗りの輪郭の点の合計
const int FILL_MAX_RINGS = 32;         // 1 つの塗りの輪郭の数(外側と穴)
const int FILL_MAX_CELLS = 250000;     // 升目の数の上限(大きい塗りは升を粗くする)
const int FILL_MAX_LOOP = 20000;       // 1 つの等高線(いくつかの輪)の点の上限
const int FILL_MAX_LOOPS = 256;        // 1 つの等高線の輪の数の上限
const float FILL_MIN_CELL_MM = 0.04f;  // 升の大きさの下限

// 1 つの塗りの輪郭。輪 r の点は xs[ringStart[r]] 〜 xs[ringStart[r + 1] - 1]
struct FillShape {
  float *xs = nullptr, *ys = nullptr;
  int ringStart[FILL_MAX_RINGS + 1] = {0};
  int rings = 0;
};

inline float *fillDist = nullptr;      // 升ごとの輪郭までの距離 [mm](外は 0)
inline uint8_t *fillVisited = nullptr; // 升ごとに、たどった線分の印
inline uint8_t *fillCovered = nullptr; // 升ごとに、もうインクが乗ったか
inline float *fillLoopX = nullptr, *fillLoopY = nullptr;
inline float *fillShapeX = nullptr, *fillShapeY = nullptr;
inline int32_t *fillParent = nullptr, *fillQueue = nullptr;   // 内側の道を探すとき(幅優先探索)
inline int fillLoopStart[FILL_MAX_LOOPS + 1];

// ペンを上げての移動のあと、腕の揺れが収まるまで待つ(SdPlot と試し描きの移動で使う)
// 移動で止まった反動で腕がしばらく揺れ、すぐ描き始めると描き始めに波とかぎが出る(wt pendown 30 100 200 で、
// 待つほど減った)。揺れは移動の最高速度が速いほど大きいので、待ち時間も最高速度に比例させる(短い移動はほとんど待たない)
// 移動のあとは必ずペンを下ろし、penDown が tuning.penDownMs 待つ。ペンが下りていく時間も揺れが収まるのを待つ時間に
// 数えられるので、その分を引く(待ちを足し算ではなく、長い方だけにする。1 回あたり最大 30 ms 短くなる)
inline void travelSettle(float fromX, float fromY, float x, float y) {
  if (tuning.settleMs == 0) return;
  const float d = hypotf(x - fromX, y - fromY);
  const float peak = min(tuning.travelSpeed, sqrtf(tuning.travelAccel * d));
  const float wait = tuning.settleMs * peak / tuning.travelSpeed - tuning.penDownMs;
  if (wait > 0) delay((uint32_t)wait);
}

// 作業用の配列を PSRAM に用意する(最初に塗るときに 1 回だけ) → 用意できたら true
inline bool fillBuffersReady() {
  if (!fillDist) {
    fillDist = psramAlloc<float>(FILL_MAX_CELLS, "fillDist");
    fillVisited = psramAlloc<uint8_t>(FILL_MAX_CELLS, "fillVisited");
    fillCovered = psramAlloc<uint8_t>(FILL_MAX_CELLS, "fillCovered");
    fillLoopX = psramAlloc<float>(FILL_MAX_LOOP, "fillLoopX");
    fillLoopY = psramAlloc<float>(FILL_MAX_LOOP, "fillLoopY");
    fillShapeX = psramAlloc<float>(FILL_MAX_POINTS, "fillShapeX");
    fillShapeY = psramAlloc<float>(FILL_MAX_POINTS, "fillShapeY");
    fillParent = psramAlloc<int32_t>(FILL_MAX_CELLS, "fillParent");
    fillQueue = psramAlloc<int32_t>(FILL_MAX_CELLS, "fillQueue");
  }
  return fillDist && fillVisited && fillCovered && fillLoopX && fillLoopY && fillShapeX && fillShapeY && fillParent && fillQueue;
}

// 折れ線を、経路の点の数(MAX_PATH_POINTS)に収まるところまでまとめて描く(SdPlot と同じ区切り方)
class FillFeed {
  static const int CHUNK = 500;
  float xs_[CHUNK], ys_[CHUNK];
  int n_ = 0, pathPoints_ = 1;
  float lx_ = 0, ly_ = 0, speed_;

 public:
  explicit FillFeed(float speed) : speed_(speed) {}
  // 速さを変える(ここまでの分は前の速さで描く)
  bool setSpeed(float speed) {
    if (speed == speed_) return true;
    const bool ok = flush();
    speed_ = speed;
    return ok;
  }
  void start(float x, float y) { n_ = 0; pathPoints_ = 1; lx_ = x; ly_ = y; }
  void last(float &x, float &y) const { x = lx_; y = ly_; }
  bool flush() {
    const bool ok = n_ == 0 || plotterDrawPolyline(xs_, ys_, n_, speed_);
    n_ = 0;
    pathPoints_ = 1;
    return ok;
  }
  bool add(float x, float y) {
    const int add = max(1, (int)ceilf(hypotf(x - lx_, y - ly_) / SEGMENT_MM));
    if (n_ == CHUNK || pathPoints_ + add > MAX_PATH_POINTS - 10) if (!flush()) return false;
    xs_[n_] = x;
    ys_[n_] = y;
    n_++;
    pathPoints_ += add;
    lx_ = x;
    ly_ = y;
    return true;
  }
};

// マーチングスクエアの表: 4 隅(a 左下 = 1、b 右下 = 2、c 右上 = 4、d 左上 = 8)の内外から、升の線分(辺の組)
// 辺: 0 = 下(a-b)、1 = 右(b-c)、2 = 上(c-d)、3 = 左(d-a)
static const int8_t FILL_SEG[16][2][2] = {
  {{-1, -1}, {-1, -1}}, {{3, 0}, {-1, -1}}, {{0, 1}, {-1, -1}}, {{3, 1}, {-1, -1}},
  {{1, 2}, {-1, -1}},   {{3, 0}, {1, 2}},   {{0, 2}, {-1, -1}}, {{3, 2}, {-1, -1}},
  {{2, 3}, {-1, -1}},   {{0, 2}, {-1, -1}}, {{0, 1}, {2, 3}},   {{1, 2}, {-1, -1}},
  {{1, 3}, {-1, -1}},   {{0, 1}, {-1, -1}}, {{0, 3}, {-1, -1}}, {{-1, -1}, {-1, -1}},
};

struct FillGrid {
  int w = 0, h = 0;
  float x0 = 0, y0 = 0, cell = 0;
  float level = 0;   // 今の等高線(距離 [mm])
  float f(int i, int j) const { return fillDist[j * w + i] - cell * 0.5f - level; }
  int caseAt(int i, int j) const {
    return (f(i, j) > 0) | (f(i + 1, j) > 0) << 1 | (f(i + 1, j + 1) > 0) << 2 | (f(i, j + 1) > 0) << 3;
  }
  // 升 (i, j) の辺 e の上の等高線の点
  void edgePoint(int i, int j, int e, float &x, float &y) const {
    int ia, ja, ib, jb;
    switch (e) {
      case 0: ia = i; ja = j; ib = i + 1; jb = j; break;
      case 1: ia = i + 1; ja = j; ib = i + 1; jb = j + 1; break;
      case 2: ia = i + 1; ja = j + 1; ib = i; jb = j + 1; break;
      default: ia = i; ja = j + 1; ib = i; jb = j; break;
    }
    const float fa = f(ia, ja), fb = f(ib, jb);
    const float t = fa == fb ? 0.5f : constrain(fa / (fa - fb), 0.0f, 1.0f);
    x = x0 + (ia + (ib - ia) * t) * cell;
    y = y0 + (ja + (jb - ja) * t) * cell;
  }
};

// (x0, y0) から (x1, y1) へ引いた線(太さ = 間隔)で塗れる升に印を付ける
// 半径は間隔の 0.65 倍(線の太さの半分より少し広め)。それより細い隙間は目立たないので、埋めに戻らない
// (0.5 倍だと、輪のあいだの 0.1 mm ほどの隙間まで埋めに行き、往復の無駄な動きが多かった)
const float FILL_COVER_RATIO = 0.65f;

inline void fillStamp(const FillGrid &g, float x0, float y0, float x1, float y1, float pitch) {
  const float r = pitch * FILL_COVER_RATIO;
  const int steps = max(1, (int)ceilf(hypotf(x1 - x0, y1 - y0) / g.cell));
  const int rc = (int)ceilf(r / g.cell);
  for (int k = 0; k <= steps; k++) {
    const float t = (float)k / steps;
    const float x = x0 + (x1 - x0) * t, y = y0 + (y1 - y0) * t;
    const int ci = (int)lroundf((x - g.x0) / g.cell), cj = (int)lroundf((y - g.y0) / g.cell);
    for (int j = max(0, cj - rc); j <= min(g.h - 1, cj + rc); j++)
      for (int i = max(0, ci - rc); i <= min(g.w - 1, ci + rc); i++) {
        const float dx = g.x0 + i * g.cell - x, dy = g.y0 + j * g.cell - y;
        if (dx * dx + dy * dy <= r * r) fillCovered[j * g.w + i] = 1;
      }
  }
}

// ペンを下ろしたまま (x, y) へ線を引き、塗れた升に印を付ける
inline bool fillLineTo(const FillGrid &g, FillFeed &feed, float pitch, float x, float y) {
  float px, py;
  feed.last(px, py);
  fillStamp(g, px, py, x, y, pitch);
  return feed.add(x, y);
}

// 升の番号と座標
inline int fillCellAt(const FillGrid &g, float x, float y) {
  const int i = constrain((int)lroundf((x - g.x0) / g.cell), 0, g.w - 1);
  const int j = constrain((int)lroundf((y - g.y0) / g.cell), 0, g.h - 1);
  return j * g.w + i;
}

// (x0, y0) から (x1, y1) へまっすぐ引いても、輪郭まで minD 以上離れたところだけを通るか
inline bool fillLineInside(const FillGrid &g, float x0, float y0, float x1, float y1, float minD) {
  const int steps = max(1, (int)ceilf(hypotf(x1 - x0, y1 - y0) / g.cell));
  for (int k = 1; k < steps; k++) {
    const float t = (float)k / steps;
    if (fillDist[fillCellAt(g, x0 + (x1 - x0) * t, y0 + (y1 - y0) * t)] < minD) return false;
  }
  return true;
}

// 升目の上で、輪郭まで minD 以上離れた升だけを通る道を探す(幅優先、斜めも可)
// → 見つかれば、行き先から戻る向きに fillParent をたどれる。見つからなければ false
inline bool fillFindPath(const FillGrid &g, int from, int to, float minD) {
  memset(fillVisited, 0, g.w * g.h);
  int head = 0, tail = 0;
  fillQueue[tail++] = from;
  fillVisited[from] = 1;
  fillParent[from] = -1;
  static const int DI[8] = {1, -1, 0, 0, 1, 1, -1, -1}, DJ[8] = {0, 0, 1, -1, 1, -1, 1, -1};
  while (head < tail) {
    const int c = fillQueue[head++];
    if (c == to) return true;
    const int ci = c % g.w, cj = c / g.w;
    for (int d = 0; d < 8; d++) {
      const int ni = ci + DI[d], nj = cj + DJ[d];
      if (ni < 0 || nj < 0 || ni >= g.w || nj >= g.h) continue;
      const int n = nj * g.w + ni;
      if (fillVisited[n] || (n != to && fillDist[n] < minD)) continue;
      fillVisited[n] = 1;
      fillParent[n] = c;
      fillQueue[tail++] = n;
    }
  }
  return false;
}

// ペンを下ろしたまま、塗りの内側だけを通って (x, y) へ移る → 移れたら true、内側の道がなければ false
inline bool fillRouteInside(const FillGrid &g, FillFeed &feed, float pitch, float x, float y, bool &ok) {
  ok = true;
  float px, py;
  feed.last(px, py);
  const float safe = pitch * 0.9f;   // 内側を速く移るので、輪郭から間隔 1 本分近く離れたところを通る
  if (hypotf(x - px, y - py) <= g.cell * 2 || fillLineInside(g, px, py, x, y, safe)) {
    ok = fillLineTo(g, feed, pitch, x, y);
    return true;
  }
  const int from = fillCellAt(g, px, py), to = fillCellAt(g, x, y);
  // 細いくびれでは安全な升がつながらないことがあるので、そのときは内側ならどこでも通る
  if (!fillFindPath(g, from, to, safe) && !fillFindPath(g, from, to, 1e-6f)) return false;
  // 行き先から戻って道を並べ(fillQueue を使い回す)、まっすぐ行けるところは飛ばす
  int n = 0;
  for (int c = to; c >= 0 && n < FILL_MAX_CELLS; c = fillParent[c]) fillQueue[n++] = c;
  auto cx = [&](int c) { return g.x0 + (c % g.w) * g.cell; };
  auto cy = [&](int c) { return g.y0 + (c / g.w) * g.cell; };
  float ax = px, ay = py;
  int k = n - 2;   // fillQueue[n - 1] は出発の升
  while (k >= 0 && ok) {
    int far = k;
    while (far > 0 && fillLineInside(g, ax, ay, cx(fillQueue[far - 1]), cy(fillQueue[far - 1]), 1e-6f)) far--;
    if (far == 0) break;   // 最後は行き先そのものへ
    ax = cx(fillQueue[far]);
    ay = cy(fillQueue[far]);
    ok = fillLineTo(g, feed, pitch, ax, ay);
    k = far - 1;
  }
  if (ok) ok = fillLineTo(g, feed, pitch, x, y);
  return true;
}

// (x, y) から描き始める。塗りの最初だけペンを上げて移動し、あとはペンを下ろしたまま内側を通って移る
inline bool fillMoveTo(const FillGrid &g, FillFeed &feed, float pitch, bool &pen, bool (*travel)(float, float),
                       float x, float y) {
  if (pen) {
    bool ok;
    if (fillRouteInside(g, feed, pitch, x, y, ok)) return ok;
    Serial.println("fill: no inside path, pen up");
  }
  if (!feed.flush()) return false;
  penUp();
  if (!travel(x, y)) return false;
  penDown();
  pen = true;
  feed.start(x, y);
  fillStamp(g, x, y, x, y, pitch);
  return true;
}

// 輪郭から升目を作り、距離を求める → 一番内側の距離 [mm](升目が作れなければ負)
inline float fillPrepare(const FillShape &s, float pitch, FillGrid &g) {
  float minX = 1e9f, minY = 1e9f, maxX = -1e9f, maxY = -1e9f;
  for (int k = 0; k < s.ringStart[s.rings]; k++) {
    minX = min(minX, s.xs[k]); maxX = max(maxX, s.xs[k]);
    minY = min(minY, s.ys[k]); maxY = max(maxY, s.ys[k]);
  }
  if (maxX <= minX || maxY <= minY) return -1;
  float cell = max(FILL_MIN_CELL_MM, pitch / 6);
  const float area = (maxX - minX) * (maxY - minY);
  if (area / (cell * cell) > FILL_MAX_CELLS * 0.8f) cell = sqrtf(area / (FILL_MAX_CELLS * 0.8f));
  const int pad = 2;
  g.cell = cell;
  g.x0 = minX - pad * cell;
  g.y0 = minY - pad * cell;
  g.w = (int)ceilf((maxX - minX) / cell) + 2 * pad + 1;
  g.h = (int)ceilf((maxY - minY) / cell) + 2 * pad + 1;
  if (g.w * g.h > FILL_MAX_CELLS) return -1;

  // 内側の升(偶奇規則)。行ごとに、輪郭の辺がこの行の高さを横切る x を集めて、2 つずつ組にする
  const float INF = 1e9f;
  float cross[256];
  for (int j = 0; j < g.h; j++) {
    float *row = fillDist + j * g.w;
    for (int i = 0; i < g.w; i++) row[i] = 0;
    const float y = g.y0 + j * cell;
    int n = 0;
    for (int r = 0; r < s.rings; r++) {
      const int a = s.ringStart[r], b = s.ringStart[r + 1];
      for (int k = a; k < b && n < 256; k++) {
        const int k2 = k + 1 < b ? k + 1 : a;   // 輪は閉じている(最後の点から最初の点へ)
        const float ya = s.ys[k], yb = s.ys[k2];
        if ((ya <= y) == (yb <= y)) continue;
        cross[n++] = s.xs[k] + (y - ya) / (yb - ya) * (s.xs[k2] - s.xs[k]);
      }
    }
    std::sort(cross, cross + n);
    for (int k = 0; k + 1 < n; k += 2) {
      const int i0 = max(0, (int)ceilf((cross[k] - g.x0) / cell));
      const int i1 = min(g.w - 1, (int)floorf((cross[k + 1] - g.x0) / cell));
      for (int i = i0; i <= i1; i++) row[i] = INF;
    }
  }
  // 距離変換(3×3 の近似。斜めは √2 倍)
  const float c1 = cell, c2 = cell * 1.41421356f;
  float *d = fillDist;
  const int w = g.w, h = g.h;
  for (int j = 1; j < h; j++)
    for (int i = 1; i < w - 1; i++) {
      float &v = d[j * w + i];
      if (v == 0) continue;
      v = min(v, min(min(d[j * w + i - 1] + c1, d[(j - 1) * w + i] + c1),
                     min(d[(j - 1) * w + i - 1] + c2, d[(j - 1) * w + i + 1] + c2)));
    }
  float maxD = 0;
  for (int j = h - 2; j >= 0; j--)
    for (int i = w - 2; i >= 1; i--) {
      float &v = d[j * w + i];
      if (v == 0) continue;
      v = min(v, min(min(d[j * w + i + 1] + c1, d[(j + 1) * w + i] + c1),
                     min(d[(j + 1) * w + i + 1] + c2, d[(j + 1) * w + i - 1] + c2)));
      maxD = max(maxD, v);
    }
  return maxD - cell * 0.5f;
}

// 今の等高線(g.level)の輪を全部取り出して fillLoopX/Y に並べる → 輪の数(fillLoopStart に始まり)
inline int fillExtractLevel(FillGrid &g) {
  memset(fillVisited, 0, g.w * g.h);
  int loops = 0, used = 0;
  fillLoopStart[0] = 0;
  for (int j0 = 0; j0 < g.h - 1; j0++) {
    for (int i0 = 0; i0 < g.w - 1; i0++) {
      const int c0 = g.caseAt(i0, j0);
      for (int s0 = 0; s0 < 2; s0++) {
        if (FILL_SEG[c0][s0][0] < 0 || (fillVisited[j0 * g.w + i0] & (1 << s0))) continue;
        if (loops == FILL_MAX_LOOPS || used >= FILL_MAX_LOOP - 1) return loops;   // 入りきらない分は塗り残しの線で埋める
        // この線分から升目をたどって、閉じた輪にする
        int n = used;
        int i = i0, j = j0, s = s0, c = c0;
        float px, py, lastX, lastY;
        int exitEdge = FILL_SEG[c][s][1];
        g.edgePoint(i, j, FILL_SEG[c][s][0], px, py);
        fillLoopX[n] = lastX = px; fillLoopY[n] = lastY = py; n++;
        for (;;) {
          fillVisited[j * g.w + i] |= 1 << s;
          g.edgePoint(i, j, exitEdge, px, py);
          // 点が近すぎるときは間引く(升の大きさの 2 倍ごと)
          if (hypotf(px - lastX, py - lastY) >= g.cell * 2 && n < FILL_MAX_LOOP) {
            fillLoopX[n] = lastX = px; fillLoopY[n] = lastY = py; n++;
          }
          int ni = i, nj = j, enter;
          switch (exitEdge) {
            case 0: nj--; enter = 2; break;
            case 1: ni++; enter = 3; break;
            case 2: nj++; enter = 0; break;
            default: ni--; enter = 1; break;
          }
          if (ni < 0 || nj < 0 || ni >= g.w - 1 || nj >= g.h - 1) break;
          const int nc = g.caseAt(ni, nj);
          int ns = -1;
          for (int k = 0; k < 2; k++)
            if (FILL_SEG[nc][k][0] == enter || FILL_SEG[nc][k][1] == enter) ns = k;
          if (ns < 0 || (fillVisited[nj * g.w + ni] & (1 << ns))) break;   // 一周した
          i = ni; j = nj; s = ns; c = nc;
          exitEdge = FILL_SEG[c][s][0] == enter ? FILL_SEG[c][s][1] : FILL_SEG[c][s][0];
        }
        if (n - used < 3) continue;   // 点のような小さな輪は、塗り残しの線で埋める
        used = n;
        fillLoopStart[++loops] = used;
      }
    }
  }
  return loops;
}

// 今の等高線の輪を、今のペンの位置から近い順に描く。輪は閉じているので、いちばん近い点から始めて一周する
inline bool fillDrawLevel(FillGrid &g, float pitch, FillFeed &feed, bool &pen, bool (*travel)(float, float)) {
  const int loops = fillExtractLevel(g);
  static bool done[FILL_MAX_LOOPS];
  for (int l = 0; l < loops; l++) done[l] = false;
  for (int left = loops; left > 0; left--) {
    float x, y;
    if (pen) feed.last(x, y);
    else plotterGetPosition(x, y);
    int bestLoop = -1, bestPoint = 0;
    float best = 1e9f;
    for (int l = 0; l < loops; l++) {
      if (done[l]) continue;
      for (int k = fillLoopStart[l]; k < fillLoopStart[l + 1]; k++) {
        const float d = hypotf(fillLoopX[k] - x, fillLoopY[k] - y);
        if (d < best) { best = d; bestLoop = l; bestPoint = k; }
      }
    }
    done[bestLoop] = true;
    const int a = fillLoopStart[bestLoop], n = fillLoopStart[bestLoop + 1] - a;
    if (!fillMoveTo(g, feed, pitch, pen, travel, fillLoopX[bestPoint], fillLoopY[bestPoint])) return false;
    for (int k = 1; k <= n; k++) {
      const int idx = a + (bestPoint - a + k) % n;
      if (!fillLineTo(g, feed, pitch, fillLoopX[idx], fillLoopY[idx])) return false;
    }
  }
  return true;
}

// 輪が届かなかった内側の升を、横の短い線で埋める(行の間隔は間隔の半分。行ごとに向きを変える)
inline bool fillGaps(FillGrid &g, float pitch, FillFeed &feed, bool &pen, bool (*travel)(float, float)) {
  const int rowStep = max(1, (int)floorf(pitch * 0.5f / g.cell));
  int runs = 0;
  bool leftToRight = true;
  for (int j = 0; j < g.h; j += rowStep, leftToRight = !leftToRight) {
    const float y = g.y0 + j * g.cell;
    for (int k = 0; k < g.w; k++) {
      const int i = leftToRight ? k : g.w - 1 - k;
      const int idx = j * g.w + i;
      if (fillDist[idx] <= 0 || fillCovered[idx]) continue;
      // 塗れていない内側の升が続くところまでを 1 本にする
      int k2 = k;
      for (;;) {
        const int ni = leftToRight ? k2 + 1 : g.w - 2 - k2;
        if (ni < 0 || ni >= g.w) break;
        const int nidx = j * g.w + ni;
        if (fillDist[nidx] <= 0 || fillCovered[nidx]) break;
        k2++;
      }
      const int i2 = leftToRight ? k2 : g.w - 1 - k2;
      if (!fillMoveTo(g, feed, pitch, pen, travel, g.x0 + i * g.cell, y)) return false;
      if (!fillLineTo(g, feed, pitch, g.x0 + i2 * g.cell, y)) return false;
      runs++;
      k = k2;
    }
  }
  if (runs > 0) Serial.printf("fill: %d gap lines\n", runs);
  return true;
}

// 斜めの平行線で塗る(angleDeg の向き、間隔 pitch)。行ごとに向きを変え、ペンを下ろしたまま内側を通ってつなぐ
// 線はペンの縁が輪郭からはみ出さないところ(輪郭から間隔の半分以上内側)だけに引く
inline bool fillHatch(FillGrid &g, float pitch, float angleDeg, FillFeed &feed, bool &pen, bool (*travel)(float, float)) {
  const float a = angleDeg * (float)M_PI / 180, ux = cosf(a), uy = sinf(a), nx = -uy, ny = ux;
  const float safe = pitch;   // 速く塗るので、いちばん外の輪より内側だけに引く
  // 升目の 4 隅を、線の向き(s)と法線(t)に直した範囲
  float tMin = 1e9f, tMax = -1e9f, sMin = 1e9f, sMax = -1e9f;
  for (int c = 0; c < 4; c++) {
    const float x = g.x0 + (c & 1 ? g.w - 1 : 0) * g.cell, y = g.y0 + (c & 2 ? g.h - 1 : 0) * g.cell;
    tMin = min(tMin, x * nx + y * ny); tMax = max(tMax, x * nx + y * ny);
    sMin = min(sMin, x * ux + y * uy); sMax = max(sMax, x * ux + y * uy);
  }
  bool forward = true;
  int lines = 0;
  for (float t = tMin + pitch * 0.5f; t < tMax; t += pitch, forward = !forward) {
    // この線の上で、内側(safe 以上)の区間を順に描く
    const int steps = (int)ceilf((sMax - sMin) / g.cell);
    int runStart = -1;
    for (int k = 0; k <= steps + 1; k++) {
      const float sv = forward ? sMin + k * g.cell : sMax - k * g.cell;
      const float x = sv * ux + t * nx, y = sv * uy + t * ny;
      const int i = (int)lroundf((x - g.x0) / g.cell), j = (int)lroundf((y - g.y0) / g.cell);
      const bool in = k <= steps && i >= 0 && j >= 0 && i < g.w && j < g.h && fillDist[j * g.w + i] >= safe;
      if (in && runStart < 0) runStart = k;
      if (!in && runStart >= 0) {
        const float s0 = forward ? sMin + runStart * g.cell : sMax - runStart * g.cell;
        const float s1 = forward ? sMin + (k - 1) * g.cell : sMax - (k - 1) * g.cell;
        if (!fillMoveTo(g, feed, pitch, pen, travel, s0 * ux + t * nx, s0 * uy + t * ny)) return false;
        if (!fillLineTo(g, feed, pitch, s1 * ux + t * nx, s1 * uy + t * ny)) return false;
        lines++;
        runStart = -1;
      }
    }
  }
  if (lines > 0) Serial.printf("fill: %d cross lines\n", lines);
  return true;
}

// 1 つの塗りを描く。travel はペンを上げたまま移動する関数 → 描けたら true(止めたときは false)
inline bool fillShape(const FillShape &s, bool (*travel)(float, float)) {
  if (s.rings == 0) return true;
  FillGrid g;
  const float pitch = tuning.fillPitch;
  const float maxD = fillPrepare(s, pitch, g);
  if (maxD <= 0) {
    Serial.println("fill: skipped (too large or empty)");
    return true;
  }
  FillFeed feed(tuning.fillEdgeSpeed);
  bool pen = false;
  memset(fillCovered, 0, g.w * g.h);
  // 間隔の半分より細い塗りは、真ん中に 1 本だけ引く
  const int levels = maxD > pitch * 0.5f ? (int)floorf(maxD / pitch - 0.5f) + 1 : 1;
  for (int k = 0; k < levels; k++) {
    g.level = maxD > pitch * 0.5f ? (k + 0.5f) * pitch : maxD * 0.5f;
    if (k == 1 && !feed.setSpeed(tuning.fillSpeed)) return false;   // 輪郭の輪だけ丁寧に、内側は速く
    if (!fillDrawLevel(g, pitch, feed, pen, travel)) return false;
  }
  if (!feed.setSpeed(tuning.fillSpeed) || !fillGaps(g, pitch, feed, pen, travel)) return false;
  if (tuning.fillCross && !fillHatch(g, pitch, 45, feed, pen, travel)) return false;
  const bool ok = feed.flush();
  penUp();
  return ok;
}
