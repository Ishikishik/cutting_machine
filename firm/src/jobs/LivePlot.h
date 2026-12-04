// ライブ描画: PC のページ(PlotSender の文字(SVG)の欄)から Web Serial で項目を 1 つずつ受け取り、すぐに描く
//
// 流れ(1 行 = 1 メッセージ):
//   ページ → live            ライブを始める(動作のタスク。キャリブレーション → ペンぬぐい → "live ready" を返す)
//   ページ → L <番号> <base64>  BEZ3 の 1 項目(線か字。jobs/SdPlot.h)。受け取ったら待ち行列に入れる
//   機械 → ld <番号>          その項目を描き終わった(ページは描き終わりを待ちながら、少しずつ先に送る)
//   ページ → lend             ライブを終える(待ち行列を描き終えたら待機位置へ。"live end" を返す)
//   x / BTN2                   すぐ止める
//
// シリアルで打った文を書く(write): PC のページがなくても、シリアルモニタからタイプライターのように書ける
//   write [h|v] [大きさ mm]   書き始める(h 横書き・v 縦書き、1 字の大きさ。既定は h 8)。キャリブレーション → "write ready"
//   (その後の行)              1 行ずつ、紙の上の今の位置から書く。行の終わりで改行、紙の端で折り返す。書き終わると "wd"
//   endwrite                   書くのをやめる(受け取った行を書き終えたら待機位置へ)。紙がいっぱいになっても終わる
//   字の置き方は PlotSender の文字(public/js/svgtext.js のライブ)と同じ。左右の余白は腕が届く範囲から決める
// 次の項目が LIVE_PEN_IDLE_MS 来なければペンを上げる(打っている途中で止まっている間に、インクがにじまないように)
// LIVE_PARK_IDLE_MS 来なければ待機位置へ行ってペンを下ろす(待ち時間にソレノイドを OFF にして、発熱を止める)。
// 始めた直後(最初の字を待つ間)もすぐ待機位置で待つ。次の字が来たら、強く引き込んでから紙へ戻る
#pragma once

#include <Arduino.h>
#include <mbedtls/base64.h>
#include "SdPlot.h"
#include "PlotTest.h"   // prepareForCalibration
#include "StrokeFont.h"
#include "../comm/SerialLink.h"
#include "../motion/Park.h"
#include "../motion/PenWipe.h"

const int LIVE_QUEUE_LEN = 32;
const uint32_t LIVE_PEN_IDLE_MS = 400;
const uint32_t LIVE_PARK_IDLE_MS = 3000;
const int LIVE_MAX_ITEM = 2048;     // 1 項目の大きさの上限 [バイト](ページは線を 64 区間ごとに分けて送る)
const int LIVE_MAX_POINTS = 2000;   // 1 画を折れ線にしたときの点の上限

struct LiveItem {
  uint8_t kind;   // 0: BEZ3 の項目(L)、1: 書く文(write。data は UTF-8)
  uint32_t seq;
  uint16_t len;
  uint8_t data[LIVE_MAX_ITEM];
};

inline QueueHandle_t liveQueue = nullptr;
inline volatile bool liveActive = false;
inline volatile bool liveEndRequested = false;
inline volatile bool liveWriteMode = false;   // write の最中(画面のタスクは、打った行を文として受け取る)
inline bool liveWriteVertical = false;
inline float liveWriteSize = 8.0f;

inline void liveQueueInit() {
  if (!liveQueue) liveQueue = xQueueCreate(LIVE_QUEUE_LEN, sizeof(LiveItem *));
}

// 画面のタスクで、受け取った "L <番号> <base64>" を待ち行列に入れる
inline void liveReceive(const String &line) {
  if (!liveActive || !liveQueue) { sendText("live not running"); return; }
  const int sp = line.indexOf(' ', 2);
  if (sp < 0) { sendText("live bad"); return; }
  LiveItem *it = (LiveItem *)heap_caps_malloc(sizeof(LiveItem), MALLOC_CAP_SPIRAM);   // 内部 RAM は Wi-Fi と HTTPS に残す
  if (!it) { sendText("live no memory"); return; }
  it->kind = 0;
  it->seq = (uint32_t)line.substring(2, sp).toInt();
  size_t len = 0;
  const String b64 = line.substring(sp + 1);
  const uint32_t seq = it->seq;
  if (mbedtls_base64_decode(it->data, LIVE_MAX_ITEM, &len, (const unsigned char *)b64.c_str(), b64.length()) != 0 || len < 2) {
    free(it);
    sendText("live bad " + String(seq));
    return;
  }
  it->len = len;
  if (xQueueSend(liveQueue, &it, 0) != pdTRUE) {
    free(it);
    sendText("live full " + String(seq));
  }
}

// 画面のタスクで、write の最中に打たれた 1 行を待ち行列に入れる(キャリブレーション中に打った行も取っておく)
inline void liveWriteReceive(const String &line) {
  liveQueueInit();
  LiveItem *it = (LiveItem *)heap_caps_malloc(sizeof(LiveItem), MALLOC_CAP_SPIRAM);
  if (!it) { sendText("write: no memory"); return; }
  it->kind = 1;
  it->seq = 0;
  it->len = min((int)line.length(), LIVE_MAX_ITEM);
  memcpy(it->data, line.c_str(), it->len);
  if (xQueueSend(liveQueue, &it, 0) != pdTRUE) {
    free(it);
    sendText("write: busy, line dropped (wait for wd)");
  }
}

// ---- 動作のタスク ----

struct LivePen {
  bool down = false;
  bool parked = false;   // 待機位置でペンを下ろして待っている
  float lastX = 0, lastY = 0;
  uint32_t lastDrawMs = 0;
};

// 待機位置から紙へ戻る準備: ペンを強く引き込み、待機位置へ来た道(PARK_VIA)を戻る → 動けなければ false
inline bool liveUnpark(LivePen &pen) {
  if (!pen.parked) return true;
  pen.parked = false;
  parkForget();
  penUpStrong(WIPE_PULL_V, WIPE_PULL_MS);   // 下ろしていたペンは、普段の引き込みでは上がりきらないことがある
  delay(WIPE_LIFT_MS / 4);
  plotterClearStop();
  return plotterTravelTo(PARK_VIA_X, PARK_VIA_Y, tuning.travelSpeed);
}

// 1 画(始点と区間)を描く。腕が届かない所は飛ばす → 止められたら false
inline bool liveDrawStroke(LivePen &pen, float x, float y, int segs, const float *c6) {
  static float xs[LIVE_MAX_POINTS], ys[LIVE_MAX_POINTS];
  static bool reach[LIVE_MAX_POINTS];
  int n = 0;
  xs[n] = x; ys[n] = y; n++;
  float cx = x, cy = y;
  for (int k = 0; k < segs; k++) {
    const float *c = c6 + 6 * k;
    const int steps = bezSteps(cx, cy, c);
    for (int i = 1; i <= steps && n < LIVE_MAX_POINTS; i++) {
      bezPoint(cx, cy, c, (float)i / steps, xs[n], ys[n]);
      n++;
    }
    cx = c[4];
    cy = c[5];
  }
  for (int i = 0; i < n; i++) reach[i] = isInMoveArea(xs[i], ys[i]) && plotterReachable(xs[i], ys[i]);
  // 届く点の続きごとに描く
  for (int i = 0; i < n;) {
    if (!reach[i]) { i++; continue; }
    int j = i;
    while (j + 1 < n && reach[j + 1]) j++;
    float len = 0;
    for (int k = i + 1; k <= j; k++) len += hypotf(xs[k] - xs[k - 1], ys[k] - ys[k - 1]);
    if (!(pen.down && hypotf(xs[i] - pen.lastX, ys[i] - pen.lastY) <= tuning.joinGap)) {
      if (!liveUnpark(pen)) return false;
      penUp();
      pen.down = false;
      if (!sdPlotTravelTo(xs[i], ys[i])) return false;
      penDown();
      pen.down = true;
    }
    if (j > i && !plotterDrawPolyline(xs + i + 1, ys + i + 1, j - i, strokeSpeed(len, tuning.plotSpeed))) return false;
    pen.lastX = xs[j];
    pen.lastY = ys[j];
    i = j + 1;
  }
  return true;
}

static float liveSeg[GLYPH_MAX_SEGS * 6 > 6 * 200 ? GLYPH_MAX_SEGS * 6 : 6 * 200];

// 読み込んだ字を、置き方 r で描く → 止められたら false
inline bool liveDrawGlyph(LivePen &pen, const GlyphRef &r, const Glyph &glyph) {
  for (int j = 0; j < glyph.strokes; j++) {
    const float *g = glyph.pts + glyph.first[j];
    float sx, sy;
    glyphToMachine(r, g[0], g[1], sx, sy);
    for (int k = 0; k < glyph.segs[j] * 6; k += 2) glyphToMachine(r, g[2 + k], g[3 + k], liveSeg[k], liveSeg[k + 1]);
    if (!liveDrawStroke(pen, sx, sy, glyph.segs[j], liveSeg)) return false;
  }
  return true;
}

// 1 項目(BEZ3 の線か字)を描く → 止められたら false
inline bool liveDrawItem(LivePen &pen, const LiveItem &it) {
  float *seg = liveSeg;
  static Glyph glyph;
  const uint8_t *p = it.data;
  uint16_t segs;
  memcpy(&segs, p, 2);
  if (segs == BEZ_GLYPH) {
    if (it.len < 31) return true;
    GlyphRef r;
    r.font = p[2];
    memcpy(&r.cp, p + 3, 4);
    memcpy(r.m, p + 7, 24);
    if (!strokeFontLoad(r.font, r.cp, glyph)) { Serial.printf("live: no glyph U+%04lX\n", (unsigned long)r.cp); return true; }
    return liveDrawGlyph(pen, r, glyph);
  }
  if (segs > 200 || it.len < 6 + 12 * segs) return true;   // 大きすぎる・壊れている項目は飛ばす
  int16_t v[2];
  memcpy(v, p + 2, 4);
  for (int k = 0; k < segs * 6; k++) {
    int16_t q;
    memcpy(&q, p + 6 + 2 * k, 2);
    seg[k] = q * BEZ_UNIT_MM;
  }
  return liveDrawStroke(pen, v[0] * BEZ_UNIT_MM, v[1] * BEZ_UNIT_MM, segs, seg);
}

// ---- write: 打った文をタイプライターのように並べる(public/js/svgtext.js の liveType と同じ決まり) ----

const float WRITE_PAD_MM = 4.0f;        // 紙の端からあける幅
const float WRITE_LINE_GAP = 1.4f;      // 行の間隔(字の大きさの何倍か)
const float WRITE_FONT_EM = 109.0f;     // フォントの字の枠の大きさ(klee.fnt の em)
const float WRITE_REACH_SAFETY = 1.5f;  // 腕が届く端からさらにあける幅
const char16_t WRITE_VERTICAL_SHIFT[] = u"、。，．";             // 縦書きで右上へ寄せる字
const char16_t WRITE_VERTICAL_ROTATE[] = u"ー－-「」（）()―〜～…";  // 縦書きで 90° 回す字
const char16_t WRITE_LINE_HEAD_NG[] = u"、。，．,.)）」』】〕〉》！？!?ー～ぁぃぅぇぉっゃゅょゎァィゥェォッャュョヮヵヶ々";  // 行の頭に来ない字

inline bool u16Has(const char16_t *list, uint32_t cp) {
  for (; *list; list++) if (*list == cp) return true;
  return false;
}

struct WriteState {
  bool vertical = false;
  float size = 8.0f;
  float marginL = 3.0f, marginR = 3.0f;   // 紙の左右(前から見て)の余白
  int line = 0;                           // 何行目(縦書きは何列目)
  float pos = 0;                          // 行の始まりからの長さ [mm]
  bool full = false;                      // 紙がいっぱい
};

// 紙の左右の余白を、腕が届く範囲から決める(PlotSender の reachRangeX と同じ考え)
// 紙の座標(前から見て左が 0、右が 140)と機械の座標は 180° 回っている: 機械の x = PAPER_X_MAX - 紙の x
inline bool writeColumnReachable(float paperX) {
  const float mx = PAPER_X_MAX - paperX;
  for (float my = PAPER_Y_MIN; my <= PAPER_Y_MAX + 0.01f; my += 1.0f)
    if (!plotterReachable(mx, my)) return false;
  return true;
}
inline void writeMargins(WriteState &w) {
  const float W = PAPER_X_MAX - PAPER_X_MIN;
  float l = 0, r = 0;
  while (l < 30 && !writeColumnReachable(l)) l += 0.5f;
  while (r < 30 && !writeColumnReachable(W - r)) r += 0.5f;
  w.marginL = l + WRITE_REACH_SAFETY;
  w.marginR = r + WRITE_REACH_SAFETY;
  Serial.printf("write: margins left %.1f right %.1f mm\n", w.marginL, w.marginR);
}

// UTF-8 の 1 字を読む → 文字コード(壊れていたら 0xFFFD)
inline uint32_t utf8Next(const uint8_t *&p, const uint8_t *end) {
  const uint8_t c = *p++;
  int n = c < 0x80 ? 0 : (c >> 5) == 6 ? 1 : (c >> 4) == 14 ? 2 : (c >> 3) == 30 ? 3 : -1;
  if (n < 0) return 0xFFFD;
  uint32_t cp = n == 0 ? c : c & (0x3F >> n);
  for (int i = 0; i < n; i++) {
    if (p >= end || (*p & 0xC0) != 0x80) return 0xFFFD;
    cp = (cp << 6) | (*p++ & 0x3F);
  }
  return cp;
}

inline bool writeIsHalf(uint32_t cp) { return cp < 0x2000 || (cp >= 0xFF61 && cp <= 0xFF9F); }

// 2×3 の行列の積(b を先にかける)。[a b c d e f]: x' = a x + c y + e、y' = b x + d y + f
inline void mat3Mul(const float *a, const float *b, float *out) {
  float t[6] = {
    a[0] * b[0] + a[2] * b[1], a[1] * b[0] + a[3] * b[1],
    a[0] * b[2] + a[2] * b[3], a[1] * b[2] + a[3] * b[3],
    a[0] * b[4] + a[2] * b[5] + a[4], a[1] * b[4] + a[3] * b[5] + a[5]};
  memcpy(out, t, sizeof(t));
}

inline void writeNewLine(WriteState &w) { w.line++; w.pos = 0; }

// 1 字を今の位置に書いて、位置を進める → 止められたら false(紙がいっぱいなら w.full)
inline bool writeChar(LivePen &pen, WriteState &w, uint32_t cp) {
  static Glyph glyph;
  const float area = PAPER_X_MAX - PAPER_X_MIN - w.marginL - w.marginR;   // 描ける範囲の幅
  const float h = PAPER_Y_MAX - PAPER_Y_MIN;
  const float size = w.size, gap = size * WRITE_LINE_GAP;
  const bool space = cp == 0x20 || cp == 0x3000;
  bool have = false;
  if (!space) {
    have = strokeFontLoad(0, cp, glyph);
    if (!have && cp >= 0xFF01 && cp <= 0xFF5E) {   // 全角の英数字・記号は、半角の字で書く
      cp -= 0xFEE0;
      have = strokeFontLoad(0, cp, glyph);
    }
  }
  const bool half = writeIsHalf(cp);
  const float adv = (cp == 0x20 ? 0.4f : cp == 0x3000 ? 1.0f : half ? 0.6f : 1.0f) * size;
  const float lineLen = (w.vertical ? h : area) - 2 * WRITE_PAD_MM;
  if (w.pos > 0 && w.pos + adv > lineLen && !u16Has(WRITE_LINE_HEAD_NG, cp)) {   // 端で折り返す
    writeNewLine(w);
    if (space) return true;   // 折り返した行の頭の空白は捨てる
  }
  // 字の枠の左上(描ける範囲の座標: 前から見て左上が原点、y は下向き、mm)
  float left, top;
  if (w.vertical) {
    left = area - WRITE_PAD_MM - size - w.line * gap;
    top = WRITE_PAD_MM + w.pos;
    if (left < 0) { w.full = true; return true; }
  } else {
    left = WRITE_PAD_MM + w.pos - (half ? 0.2f * size : 0);
    top = WRITE_PAD_MM + w.line * gap;
    if (top + size > h) { w.full = true; return true; }
  }
  w.pos += adv;
  if (space) return true;
  if (!have) { Serial.printf("write: no glyph U+%04lX\n", (unsigned long)cp); return true; }
  const float k = size / WRITE_FONT_EM;
  const float vs = w.vertical && u16Has(WRITE_VERTICAL_SHIFT, cp) ? 0.6f * WRITE_FONT_EM : 0;
  float G[6] = {k, 0, 0, k, left + vs * k, top - vs * k};   // 字の座標 → 描ける範囲の座標
  if (w.vertical && u16Has(WRITE_VERTICAL_ROTATE, cp)) {
    const float rot[6] = {0, 1, -1, 0, WRITE_FONT_EM, 0};
    mat3Mul(G, rot, G);
  }
  // 描ける範囲 → 機械の座標(紙の座標から 180° 回す。PlotSender の svgToMachine と同じ): x = PAPER_X_MAX - marginL - x、y = PAPER_Y_MIN + y
  const float A[6] = {-1, 0, 0, 1, PAPER_X_MAX - w.marginL, PAPER_Y_MIN};
  GlyphRef r;
  r.font = 0;
  r.cp = cp;
  mat3Mul(A, G, r.m);
  return liveDrawGlyph(pen, r, glyph);
}

// 1 行を書いて改行する → 止められたら false
inline bool writeLine(LivePen &pen, WriteState &w, const uint8_t *p, int len) {
  const uint8_t *end = p + len;
  while (p < end && !w.full) {
    const uint32_t cp = utf8Next(p, end);
    if (cp == '\r' || cp == '\n') continue;
    if (!writeChar(pen, w, cp)) return false;
  }
  writeNewLine(w);
  return true;
}

// 待ち行列を空にする
inline void liveDrain() {
  LiveItem *it;
  while (liveQueue && xQueueReceive(liveQueue, &it, 0) == pdTRUE) free(it);
}

// ライブ描画(動作のタスク)。lend か止める操作まで続ける
inline void liveRun() {
  liveQueueInit();
  const bool writing = liveWriteMode;
  if (!writing) liveDrain();   // write はキャリブレーション中に打った行も書く(古い行は write を始めるときに捨てている)
  liveEndRequested = false;
  plotterClearStop();
  bool ok = true;
  if (tuning.autoCal) ok = prepareForCalibration("live") && runCalibration(true);
  float x, y;
  if (ok && !plotterGetPosition(x, y)) ok = false;
  if (!ok) { sendText(writing ? "write NG: calibration" : "live NG: calibration"); liveWriteMode = false; liveDrain(); parkNow(); return; }
  penWipe();
  liveActive = true;
  strokeFontBegin();   // 字のたびにフォントを開き直さない
  WriteState ws;
  if (writing) {
    ws.vertical = liveWriteVertical;
    ws.size = liveWriteSize;
    writeMargins(ws);
    sendText("write ready (type text; endwrite to stop)");
  } else {
    sendText("live ready");
  }
  LivePen pen;
  pen.lastDrawMs = millis() - LIVE_PARK_IDLE_MS;   // 最初の字を待つ間は、すぐ待機位置で待つ
  while (true) {
    if (checkStop()) break;
    LiveItem *it = nullptr;
    if (xQueueReceive(liveQueue, &it, pdMS_TO_TICKS(30)) == pdTRUE) {
      const bool text = it->kind == 1;
      const bool drawn = text ? writeLine(pen, ws, it->data, it->len) : liveDrawItem(pen, *it);
      const uint32_t seq = it->seq;
      free(it);
      if (!drawn) break;   // 止められた
      sendText(text ? String("wd") : "ld " + String(seq));
      pen.lastDrawMs = millis();
      if (ws.full) { sendText("write: paper full"); break; }   // 紙がいっぱい: 残りは書かずに待機位置へ
    } else {
      if (liveEndRequested) break;
      if (pen.down && millis() - pen.lastDrawMs > LIVE_PEN_IDLE_MS) { penUp(); pen.down = false; }
      if (!pen.parked && millis() - pen.lastDrawMs > LIVE_PARK_IDLE_MS) {
        parkNow();   // ペンを上げて待機位置へ行き、ペンを下ろす
        pen.parked = true;
        pen.down = false;
      }
    }
  }
  liveActive = false;
  liveWriteMode = false;
  strokeFontEnd();
  liveDrain();
  if (!pen.parked) parkNow();   // 待機位置で待っていたなら、そのまま
  sendText(writing ? "write end" : "live end");
}
