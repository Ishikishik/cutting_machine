// SD カードの字の線のデータ(/fonts/<名前>.fnt)から、1 字分の線を読む
//
// 字のデータは PlotSender の tools/make_font.py で ShujiDB(書き順付きの中心線)から作り、SD カードに手で入れる
// (フォント由来なので公開しない)。形式(FNT1、リトルエンディアン):
//   "FNT1"、em u16(109)、字の数 u16、
//   目次: 字の数 × (文字コード u32、字のデータの位置 u32)。文字コードの小さい順
//   字のデータ: 画の数 u8、画ごとに 区間の数 u16、始点 int16 x, y、区間ごとに int16 × 6(制御点1、制御点2、終点)
//   座標は 0.1 単位(109 × 109 の字の枠、左上が原点、y は下向き)。画は書き順どおり
// 絵のデータ(BEZ3)の字の項目は「フォントの番号、文字コード、置き方(字の座標 → 機械の座標の 2×3 の行列)」(jobs/SdPlot.h)
#pragma once

#include <Arduino.h>
#include <SD.h>
#include "../drivers/Spi2Lock.h"

// フォントの番号 → ファイル(番号は PlotSender の public/js/svgtext.js の TEXT_FONTS と同じ順)
const char *const STROKE_FONT_FILES[] = {"/fonts/klee.fnt"};
const int STROKE_FONT_COUNT = sizeof(STROKE_FONT_FILES) / sizeof(STROKE_FONT_FILES[0]);
const int GLYPH_MAX_STROKES = 48;   // 一番多い字で 29 画
const int GLYPH_MAX_SEGS = 160;     // 一番多い字で 63 区間

// BEZ3 の字の項目
struct GlyphRef {
  uint8_t font = 0;
  uint32_t cp = 0;    // 文字コード
  float m[6] = {};    // 字の座標(gx, gy) → 機械の座標: x = m0 gx + m2 gy + m4、y = m1 gx + m3 gy + m5
};

// 1 字分の線(字の座標)。画 j は pts[first[j]] から 始点 x, y、続けて区間ごとに 6 つ
struct Glyph {
  int strokes = 0;
  uint16_t segs[GLYPH_MAX_STROKES];
  uint16_t first[GLYPH_MAX_STROKES];
  float pts[GLYPH_MAX_STROKES * 2 + GLYPH_MAX_SEGS * 6];
};

// 字をたくさん読むとき(絵の描画・プレビュー)は、strokeFontBegin() 〜 strokeFontEnd() の間、フォントのファイルを
// 開いたままにして目次を PSRAM に読んでおく。1 字ごとにファイルを開いて目次を探すと、1000 字の文で何秒もかかり、
// 画面のタスクではタスクのウォッチドッグで再起動していた(プレビューで Wi-Fi / NTP の画面に戻っていた)
struct StrokeFontCache {
  int users = 0;
  int font = -1;       // 開いているフォント
  File f;
  uint32_t *index = nullptr;   // 目次(文字コード, 位置)× count
  uint16_t count = 0;
};
inline StrokeFontCache strokeFontCache;

inline void strokeFontBegin() {
  Spi2Lock lock;
  strokeFontCache.users++;
}
inline void strokeFontEnd() {
  Spi2Lock lock;
  StrokeFontCache &c = strokeFontCache;
  if (c.users > 0 && --c.users > 0) return;
  if (c.f) c.f.close();
  free(c.index);
  c.index = nullptr;
  c.count = 0;
  c.font = -1;
}

// ファイルの頭を読む → 字の数(読めなければ -1)
inline int strokeFontHead(File &f) {
  uint8_t head[8];
  if (!f.seek(0) || f.read(head, 8) != 8 || memcmp(head, "FNT1", 4) != 0) return -1;
  uint16_t count;
  memcpy(&count, head + 6, 2);
  return count;
}

// 字を読む → 読めたら true(フォントがない、字がない、壊れているときは false)
inline bool strokeFontLoad(uint8_t font, uint32_t cp, Glyph &g) {
  g.strokes = 0;
  if (font >= STROKE_FONT_COUNT) return false;
  Spi2Lock lock;
  StrokeFontCache &fc = strokeFontCache;
  const bool cached = fc.users > 0;
  File own;
  File *fp = &own;
  bool ok = true;
  uint32_t off = 0;
  bool found = false;
  if (cached) {
    if (fc.font != font) {   // 開き直して目次を読む
      if (fc.f) fc.f.close();
      free(fc.index);
      fc.index = nullptr;
      fc.font = font;
      fc.f = SD.open(STROKE_FONT_FILES[font], FILE_READ);
      const int n = fc.f ? strokeFontHead(fc.f) : -1;
      fc.count = n > 0 ? n : 0;
      if (fc.count) {
        fc.index = (uint32_t *)heap_caps_malloc(8UL * fc.count, MALLOC_CAP_SPIRAM);
        if (!fc.index || fc.f.read((uint8_t *)fc.index, 8UL * fc.count) != 8UL * fc.count) { free(fc.index); fc.index = nullptr; fc.count = 0; }
      }
      if (!fc.count) Serial.printf("font: cannot read %s\n", STROKE_FONT_FILES[font]);
    }
    if (!fc.index) return false;
    fp = &fc.f;
    int lo = 0, hi = (int)fc.count - 1;
    while (lo <= hi) {
      const int mid = (lo + hi) / 2;
      const uint32_t k = fc.index[2 * mid];
      if (k == cp) { off = fc.index[2 * mid + 1]; found = true; break; }
      if (k < cp) lo = mid + 1; else hi = mid - 1;
    }
  } else {
    own = SD.open(STROKE_FONT_FILES[font], FILE_READ);
    if (!own) return false;
    const int count = strokeFontHead(own);
    ok = count >= 0;
    // 目次を二分探索する
    int lo = 0, hi = count - 1;
    while (ok && lo <= hi) {
      const int mid = (lo + hi) / 2;
      uint32_t e[2];
      if (!own.seek(8 + 8UL * mid) || own.read((uint8_t *)e, 8) != 8) { ok = false; break; }
      if (e[0] == cp) { off = e[1]; found = true; break; }
      if (e[0] < cp) lo = mid + 1; else hi = mid - 1;
    }
  }
  File &f = *fp;
  ok = ok && found && f.seek(off);
  uint8_t strokes = 0;
  ok = ok && f.read(&strokes, 1) == 1 && strokes <= GLYPH_MAX_STROKES;
  int used = 0, segTotal = 0;
  for (int j = 0; ok && j < strokes; j++) {
    uint16_t n;
    int16_t start[2];
    ok = f.read((uint8_t *)&n, 2) == 2 && f.read((uint8_t *)start, 4) == 4 && segTotal + n <= GLYPH_MAX_SEGS;
    if (!ok) break;
    g.segs[j] = n;
    g.first[j] = used;
    g.pts[used++] = start[0] / 10.0f;
    g.pts[used++] = start[1] / 10.0f;
    for (int k = 0; ok && k < n; k++) {
      int16_t c[6];
      ok = f.read((uint8_t *)c, 12) == 12;
      for (int i = 0; ok && i < 6; i++) g.pts[used++] = c[i] / 10.0f;
    }
    segTotal += n;
  }
  if (!cached) own.close();
  if (ok) g.strokes = strokes;
  return ok;
}

// 字の座標 → 機械の座標
inline void glyphToMachine(const GlyphRef &r, float gx, float gy, float &x, float &y) {
  x = r.m[0] * gx + r.m[2] * gy + r.m[4];
  y = r.m[1] * gx + r.m[3] * gy + r.m[5];
}
