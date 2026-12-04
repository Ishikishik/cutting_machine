// 画面とボタンでの操作
//
// 上のタブ: ペン(SD のデータを描く)、>_(手動の操作)。右上は PlotSender の QR コード(選べない、常に表示)
// ジョイスティックで選んで押し込みで決定。BACK(BTN1)で 1 つ前へ戻る
// ペンのタブ: 左にプレビュー、下に 削除 / 一時停止 / 再生、右に SD のファイル一覧
//   一覧: 上下で選ぶ(ページの端でさらに進むと次・前のページ)。押し込みで下の 3 つのボタンへ
//   ボタン: 右・上下で 削除 → 一時停止 → 再生 → 削除 … と回る(ジョイスティックの左は壊れているため)。押し込みで実行、BACK で一覧へ戻る
#pragma once

#include <Arduino.h>
#include <esp_memory_utils.h>   // esp_ptr_external_ram
#include "Commands.h"
#include "Job.h"
#include "../comm/CorrectionSync.h"
#include "../comm/PlotSync.h"
#include "../drivers/Buttons.h"
#include "../drivers/Display.h"
#include "../drivers/SdCard.h"
#include "../jobs/SdPlot.h"

// ---- 色(RGB565) ----
const uint16_t UI_BG = TFT_BLACK;
const uint16_t UI_PANEL = 0x18E3;
const uint16_t UI_LINE = 0x7BEF;
const uint16_t UI_DIM = 0x4208;
const uint16_t UI_TEXT = TFT_WHITE;
const uint16_t UI_FOCUS = TFT_YELLOW;
const uint16_t UI_INK = 0x5DDF;     // プレビューの線

// ---- 配置 ----
// タブ 3 つ(ペン、>_、Setting)と、右上の QR コード(タブではない。1 マス 2px で出すため 60px 角)
const int TAB_X[4] = {4, 60, 116, 176};
const int TAB_Y = 1, TAB_W = 52, TAB_H = 60;
const int QR_SIZE = 60;
const int QR_BAR_Y = TAB_Y + TAB_H + 1;   // QR の下の、次に変わるまでの残り時間の線
const int PANEL_X = 2, PANEL_Y = 64, PANEL_W = 236, PANEL_H = 174;
const int PREV_X = 8, PREV_Y = 70, PREV_W = 140, PREV_H = 92;
const int STATUS_Y = 166;
const int BTN_Y = 192, BTN_W = 42, BTN_H = 36;
const int BTN_X[3] = {8, 57, 106};
const int LIST_X = 154, LIST_W = 78, ROW_H = 26;
const int MENU_PITCH = 23, MENU_H = 21, MENU_ROWS = 7;   // >_ のタブは 7 行ずつ見せてスクロール
const int LIST_ROWS = 4;
const int PAGE_Y = BTN_Y + BTN_H / 2;   // 一覧の下のページ番号(選べない)

enum class Tab : uint8_t { Plot, Manual, Setting };
enum class Focus : uint8_t { Tabs, List, Buttons, Menu };
enum PlotButton { BTN_TRASH, BTN_PAUSE, BTN_PLAY };

struct MenuItem { const char *label; const char *command; };
const MenuItem MENU[] = {
  {"Pen Up", "u"}, {"Pen Down", "d"}, {"A +5 deg", "a"}, {"B +5 deg", "b"},
  {"Calibrate", "cf"}, {"Park", "park"}, {"Motors off", ""},
  {"Cal grid", "cg"},         // 補正の写真用の格子(補正ありで描く)
  {"Cal grid raw", "cg0"},    // 補正の写真用の格子(補正なしで描く)
  {"Cal grid wave", "cgw"},   // 波の係数の写真用の格子(表だけ使い、wave と dir は切る)
  {"Repeat test", "rt"},      // 位置が毎回同じになるかを確かめる(十字を 3 回描く)
};
const int MENU_COUNT = sizeof(MENU) / sizeof(MENU[0]);

struct UiState {
  Tab tab = Tab::Plot;
  Focus focus = Focus::Tabs;
  int sel = 0;            // 選んでいるファイル
  int button = BTN_PLAY;
  int menu = 0;
  int previewOf = -1;     // プレビューを描いたファイル
  bool running = false;
  String status;
  // 一時停止中の描画
  bool paused = false;
  String jobName;
  int jobNext = 0, jobTotal = 0;
  // 削除の確認
  String confirmName;
  uint32_t confirmUntil = 0;
  // 動作のタスクで動いているもの
  String runningName;     // 描いているファイル
  bool cancelRequested = false;
  int runningMenu = -1;   // >_ のタブで実行中の項目
  uint32_t seenSeq = 0;   // 処理した job.finishedSeq
};
inline UiState ui;

// 画面全体をいったんスプライト(メモリ上の画面)に描いてから、まとめて LCD へ送る(チラつき防止)
inline LGFX_Sprite canvas(&lcd);
inline LGFX_Sprite previewSpr(&lcd);   // プレビューは SD を読むので、選んだファイルが変わったときだけ描く

// canvas の内容を LCD へ送る
inline void uiPresent() {
  Spi2Lock lock;   // 動作のタスクが SD を読んでいる間は待つ
  canvas.pushSprite(0, 0);
}

// ---- 小さな部品 ----

inline void uiText(const String &s, int x, int y, uint16_t color, uint16_t bg, textdatum_t datum, int maxW = 0) {
  canvas.setFont(&fonts::Font2);
  canvas.setTextDatum(datum);
  canvas.setTextColor(color, bg);
  String t = s;
  if (maxW > 0) while (t.length() > 1 && canvas.textWidth(t) > maxW) t.remove(t.length() - 1);
  canvas.drawString(t, x, y);
}

// 日本語の文字(PlotSender で付けた絵の名前)。幅に収まらなければ文字の切れ目で切る
inline void uiTextJa(const String &s, int x, int y, uint16_t color, uint16_t bg, int maxW) {
  canvas.setFont(&fonts::lgfxJapanGothic_12);
  canvas.setTextDatum(textdatum_t::middle_left);
  canvas.setTextColor(color, bg);
  String t = s;
  while (t.length() > 0 && canvas.textWidth(t) > maxW) {
    int n = t.length() - 1;
    while (n > 0 && ((uint8_t)t[n] & 0xC0) == 0x80) n--;   // UTF-8 の続きのバイトは一緒に消す
    t.remove(n);
  }
  canvas.drawString(t, x, y);
}

// 少し大きい文字(Setting のタブの日時など)
inline void lcdBigText(const String &s, int x, int y) {
  canvas.setFont(&fonts::Font4);
  canvas.setTextDatum(textdatum_t::top_left);
  canvas.setTextColor(UI_TEXT, UI_PANEL);
  canvas.drawString(s, x, y);
}

// 枠つきの四角。選んでいれば黄色の枠
inline void uiBox(int x, int y, int w, int h, bool selected, bool active, uint16_t fill = UI_PANEL) {
  canvas.fillRoundRect(x, y, w, h, 5, fill);
  canvas.drawRoundRect(x, y, w, h, 5, selected ? (active ? UI_FOCUS : UI_LINE) : UI_DIM);
  if (selected && active) canvas.drawRoundRect(x + 1, y + 1, w - 2, h - 2, 4, UI_FOCUS);
}

inline void iconPen(int cx, int cy, uint16_t c) {
  canvas.drawWideLine(cx - 6, cy + 6, cx + 8, cy - 8, 4, c);
  canvas.fillTriangle(cx - 11, cy + 11, cx - 9, cy + 3, cx - 3, cy + 9, c);
}
inline void iconTerminal(int cx, int cy, uint16_t c) {
  canvas.drawWideLine(cx - 10, cy - 8, cx - 2, cy, 2, c);
  canvas.drawWideLine(cx - 2, cy, cx - 10, cy + 8, 2, c);
  canvas.drawWideLine(cx + 1, cy + 9, cx + 11, cy + 9, 2, c);
}
inline void iconGear(int cx, int cy, uint16_t c, uint16_t bg) {
  for (int k = 0; k < 8; k++) {
    const float a = k * (float)M_PI / 4;
    canvas.drawWideLine(cx + 8 * cosf(a), cy + 8 * sinf(a), cx + 13 * cosf(a), cy + 13 * sinf(a), 2.5f, c);
  }
  canvas.fillCircle(cx, cy, 10, c);
  canvas.fillCircle(cx, cy, 4, bg);
}
inline void iconTrash(int cx, int cy, uint16_t c) {
  canvas.drawRect(cx - 7, cy - 5, 14, 15, c);
  canvas.drawFastHLine(cx - 10, cy - 8, 20, c);
  canvas.drawRect(cx - 3, cy - 11, 6, 3, c);
  canvas.drawFastVLine(cx - 2, cy - 2, 9, c);
  canvas.drawFastVLine(cx + 2, cy - 2, 9, c);
}
inline void iconPause(int cx, int cy, uint16_t c) {
  canvas.fillRect(cx - 7, cy - 9, 5, 18, c);
  canvas.fillRect(cx + 2, cy - 9, 5, 18, c);
}
inline void iconPlay(int cx, int cy, uint16_t c) {
  canvas.fillTriangle(cx - 6, cy - 10, cx - 6, cy + 10, cx + 9, cy, c);
}

// ---- タブ ----

// 右上に PlotSender の URL(QR 用の鍵の TOTP 付き)の QR コードを出す。30 秒ごとに変わる
inline void drawQrSquare() {
  const int x = TAB_X[3], y = TAB_Y;
  canvas.fillRect(x, y, QR_SIZE, QR_BAR_Y - y + 1, UI_BG);
  const String url = qrUrl();
  if (url.length() == 0) {   // 時刻が合っていない(Wi-Fi につながらなかった)
    canvas.drawRoundRect(x, y, QR_SIZE, QR_SIZE, 6, UI_DIM);
    uiText("no time", x + QR_SIZE / 2, y + QR_SIZE / 2, UI_LINE, UI_BG, textdatum_t::middle_center);
    return;
  }
  // 白で塗ってから、25 マスを 1 マス 2px で真ん中に描く(まわり 4px が白い余白になる)
  canvas.qrcode(url.c_str(), x + 1, y + 1, QR_SIZE - 2);
  const uint32_t t = time(nullptr);
  const int left = QR_TOTP_PERIOD_SEC - (t + QR_TOTP_PERIOD_SEC / 2) % QR_TOTP_PERIOD_SEC;
  canvas.drawFastHLine(x, QR_BAR_Y, QR_SIZE, UI_DIM);
  canvas.drawFastHLine(x, QR_BAR_Y, QR_SIZE * left / QR_TOTP_PERIOD_SEC, UI_INK);
}


inline void drawTabs() {
  canvas.fillRect(0, 0, 240, PANEL_Y, UI_BG);
  canvas.drawRoundRect(PANEL_X, PANEL_Y, PANEL_W, PANEL_H, 8, UI_LINE);
  for (int i = 0; i < 3; i++) {
    const bool current = (int)ui.tab == i;
    const int x = TAB_X[i], cx = x + TAB_W / 2, cy = TAB_Y + TAB_H / 2;
    const uint16_t fill = current ? UI_PANEL : UI_BG;
    const uint16_t edge = current && ui.focus == Focus::Tabs ? UI_FOCUS : current ? UI_LINE : UI_DIM;
    canvas.fillRoundRect(x, TAB_Y, TAB_W, TAB_H + (current ? 4 : 0), 6, fill);
    canvas.drawRoundRect(x, TAB_Y, TAB_W, TAB_H + (current ? 4 : 0), 6, edge);
    if (current) canvas.fillRect(x + 1, PANEL_Y, TAB_W - 2, 6, UI_PANEL);   // 下の枠とつなげる
    const uint16_t c = current ? UI_TEXT : UI_LINE;
    if (i == 0) iconPen(cx, cy, c);
    else if (i == 1) iconTerminal(cx, cy, c);
    else iconGear(cx, cy, c, fill);
  }
  drawQrSquare();
}

inline void clearPanel() {
  canvas.fillRoundRect(PANEL_X + 1, PANEL_Y + 1, PANEL_W - 2, PANEL_H - 2, 7, UI_PANEL);
  drawTabs();
}

// ---- ペンのタブ ----

// プレビューは、機械の前(紙の側)に座って見た向きにする。機械の座標は x が右・y が奥(モーターから離れる向き)だが、
// 前から見ると x は左・y は手前になるので、両方を反転する(= 180° 回す)。PlotSender は絵を 180° 回して送るので、
// 画面にもページのプレビューと同じ向きで出る
inline int previewX(float x) {
  const float scale = min(PREV_W / (PAPER_X_MAX - PAPER_X_MIN), PREV_H / (PAPER_Y_MAX - PAPER_Y_MIN));
  return PREV_X + PREV_W / 2 - (int)lroundf((x - (PAPER_X_MIN + PAPER_X_MAX) / 2) * scale);
}
inline int previewY(float y) {
  const float scale = min(PREV_W / (PAPER_X_MAX - PAPER_X_MIN), PREV_H / (PAPER_Y_MAX - PAPER_Y_MIN));
  return PREV_Y + PREV_H / 2 + (int)lroundf((y - (PAPER_Y_MIN + PAPER_Y_MAX) / 2) * scale);
}

// ---- プレビューの保存(SD の PREVIEW_DIR) ----
// 字の多い絵は、プレビューを描くのに何秒もかかる(字ごとに SD のフォントを読む)。描いたプレビューの画素を SD に保存し、
// 次からはそれを読むだけにする(140×92×2 = 26 KB)。絵のファイルの大きさ・更新時刻、フォントの大きさが変わったら描き直す
// 形式: "PRV1"、幅 u16、高さ u16、鍵 u32 × 3、画素(RGB565、スプライトのバッファそのまま)
struct PreviewKey { uint32_t v[3]; };

inline PreviewKey previewKeyOf(const String &name) {
  PreviewKey k = {{0, 0, 0}};
  Spi2Lock lock;
  File f = SD.open(sdPlotPath(name), FILE_READ);
  if (f) { k.v[0] = f.size(); k.v[1] = (uint32_t)f.getLastWrite(); f.close(); }
  File font = SD.open(STROKE_FONT_FILES[0], FILE_READ);
  if (font) { k.v[2] = font.size(); font.close(); }
  return k;
}

inline bool previewCacheLoad(const String &name, const PreviewKey &key) {
  LGFX_Sprite &g = previewSpr;
  if (!g.getBuffer()) return false;
  Spi2Lock lock;
  File f = SD.open(sdPreviewPath(name), FILE_READ);
  if (!f) return false;
  uint8_t head[20];
  bool ok = f.read(head, 20) == 20 && memcmp(head, "PRV1", 4) == 0;
  uint16_t w = 0, h = 0;
  PreviewKey k;
  if (ok) {
    memcpy(&w, head + 4, 2);
    memcpy(&h, head + 6, 2);
    memcpy(k.v, head + 8, 12);
    ok = w == PREV_W && h == PREV_H && memcmp(k.v, key.v, 12) == 0;
  }
  const size_t bytes = (size_t)PREV_W * PREV_H * 2;
  ok = ok && f.read((uint8_t *)g.getBuffer(), bytes) == bytes;
  f.close();
  return ok;
}

inline void previewCacheSave(const String &name, const PreviewKey &key) {
  LGFX_Sprite &g = previewSpr;
  if (!g.getBuffer()) return;
  Spi2Lock lock;
  if (!SD.exists(PREVIEW_DIR)) SD.mkdir(PREVIEW_DIR);
  File f = SD.open(sdPreviewPath(name), FILE_WRITE);
  if (!f) return;
  uint8_t head[20];
  memcpy(head, "PRV1", 4);
  const uint16_t w = PREV_W, h = PREV_H;
  memcpy(head + 4, &w, 2);
  memcpy(head + 6, &h, 2);
  memcpy(head + 8, key.v, 12);
  const size_t bytes = (size_t)PREV_W * PREV_H * 2;
  const bool ok = f.write(head, 20) == 20 && f.write((const uint8_t *)g.getBuffer(), bytes) == bytes;
  f.close();
  if (!ok) SD.remove(sdPreviewPath(name));
}

// 選んだファイルを紙の上に描いたときの様子を previewSpr に描く(保存したプレビューがあればそれを読む)
inline void renderPreview() {
  LGFX_Sprite &g = previewSpr;
  auto px = [](float x) { return previewX(x) - PREV_X; };
  auto py = [](float y) { return previewY(y) - PREV_Y; };
  g.fillScreen(UI_BG);
  g.setFont(&fonts::Font2);
  g.setTextDatum(textdatum_t::middle_center);
  ui.previewOf = ui.sel;
  if (!sdReady || plotFileCount == 0) {
    g.setTextColor(UI_LINE, UI_BG);
    g.drawString(sdReady ? "No .bez in /plots" : "No SD card", PREV_W / 2, PREV_H / 2);
    return;
  }
  const String name = plotFiles[ui.sel];
  const PreviewKey key = previewKeyOf(name);
  if (previewCacheLoad(name, key)) return;
  g.fillScreen(UI_BG);   // 読みかけで失敗したときのために消しておく
  g.drawRect(px(PAPER_X_MAX), py(PAPER_Y_MIN), px(PAPER_X_MIN) - px(PAPER_X_MAX) + 1, py(PAPER_Y_MAX) - py(PAPER_Y_MIN) + 1, UI_DIM);
  BezFile bf;
  if (!bf.open(sdPlotPath(plotFiles[ui.sel]).c_str())) {
    g.setTextColor(TFT_RED, UI_BG);
    g.drawString("bad file", PREV_W / 2, PREV_H / 2);
    return;
  }
  float x, y, c[6];
  uint16_t segs;
  static Glyph glyph;   // 字の線(BEZ3 の字の項目。jobs/StrokeFont.h)
  strokeFontBegin();    // 字のたびにフォントを開き直さない
  for (int s = 0; s < bf.strokes && bf.nextStroke(x, y, segs); s++) {
    if ((s & 63) == 63) vTaskDelay(1);   // 長いプレビューでも、ほかのタスク(ウォッチドッグ)を止めない
    if (segs == BEZ_GLYPH) {   // 字: SD のフォントから線を読んで、画ごとに折れ線で描く(なければ飛ばす)
      if (!strokeFontLoad(bf.glyph.font, bf.glyph.cp, glyph)) continue;
      for (int j = 0; j < glyph.strokes; j++) {
        const float *p = glyph.pts + glyph.first[j];
        float gx = p[0], gy = p[1], mx, my;
        glyphToMachine(bf.glyph, gx, gy, mx, my);
        int lx = px(mx), ly = py(my);
        for (int k = 0; k < glyph.segs[j]; k++) {
          const float *q = p + 2 + 6 * k;
          for (int i = 1; i <= 4; i++) {
            const float t = i / 4.0f, u = 1 - t;
            const float bx = u * u * u * gx + 3 * u * u * t * q[0] + 3 * u * t * t * q[2] + t * t * t * q[4];
            const float by = u * u * u * gy + 3 * u * u * t * q[1] + 3 * u * t * t * q[3] + t * t * t * q[5];
            glyphToMachine(bf.glyph, bx, by, mx, my);
            const int nx = px(mx), ny = py(my);
            g.drawLine(lx, ly, nx, ny, UI_INK);
            lx = nx;
            ly = ny;
          }
          gx = q[4];
          gy = q[5];
        }
      }
      continue;
    }
    int lx = px(x), ly = py(y);
    for (int k = 0; k < segs && bf.nextSeg(c); k++) {
      for (int i = 1; i <= 6; i++) {
        float bx, by;
        bezPoint(x, y, c, i / 6.0f, bx, by);
        const int nx = px(bx), ny = py(by);
        g.drawLine(lx, ly, nx, ny, UI_INK);
        lx = nx;
        ly = ny;
      }
      x = c[4];
      y = c[5];
    }
  }
  strokeFontEnd();
  bf.close();
  previewCacheSave(name, key);
}

inline void drawStatus() {
  canvas.fillRect(PREV_X, STATUS_Y, PREV_W, 18, UI_PANEL);
  uiText(ui.status, PREV_X + 2, STATUS_Y + 1, UI_TEXT, UI_PANEL, textdatum_t::top_left, PREV_W - 4);
}

// 描いている途中の進み具合
inline void drawProgress(int done, int total) {
  canvas.fillRect(PREV_X, STATUS_Y, PREV_W, 18, UI_PANEL);
  canvas.drawRect(PREV_X, STATUS_Y + 2, PREV_W, 14, UI_LINE);
  if (total > 0) canvas.fillRect(PREV_X + 2, STATUS_Y + 4, (PREV_W - 4) * done / total, 10, UI_INK);
  uiText(String(done) + "/" + String(total), PREV_X + PREV_W / 2, STATUS_Y + 9, UI_TEXT, UI_DIM, textdatum_t::middle_center);
}

inline void drawPlotButtons() {
  for (int i = 0; i < 3; i++) {
    const bool selected = ui.focus == Focus::Buttons && ui.button == i;
    uiBox(BTN_X[i], BTN_Y, BTN_W, BTN_H, selected, true);
    const int cx = BTN_X[i] + BTN_W / 2, cy = BTN_Y + BTN_H / 2;
    // 描いている途中は再生を暗く、一時停止中は再生を黄色にする
    const uint16_t c = i == BTN_PLAY && ui.running ? UI_DIM : i == BTN_PLAY && ui.paused ? UI_FOCUS : UI_TEXT;
    if (i == BTN_TRASH) iconTrash(cx, cy, c);
    else if (i == BTN_PAUSE) iconPause(cx, cy, c);
    else iconPlay(cx, cy, c);
  }
}

inline int pageCount() { return max(1, (plotFileCount + LIST_ROWS - 1) / LIST_ROWS); }
inline int currentPage() { return ui.sel / LIST_ROWS; }

inline void drawList() {
  const int first = currentPage() * LIST_ROWS;
  for (int r = 0; r < LIST_ROWS; r++) {
    const int i = first + r, y = PREV_Y + r * (ROW_H + 4);
    if (i >= plotFileCount) {
      canvas.fillRect(LIST_X, y, LIST_W, ROW_H, UI_PANEL);
      continue;
    }
    // 選んでいるファイルは、下のボタンを操作しているときも分かるように地の色を変える(枠が黄色なのは一覧を操作しているとき)
    // 一時停止しているファイルは、名前の左に一時停止の印(前は名前を黄色にしていて、選んでいる印と紛らわしかった)
    const bool selected = i == ui.sel;
    const uint16_t fill = selected ? UI_DIM : UI_PANEL;
    uiBox(LIST_X, y, LIST_W, ROW_H, selected, ui.focus == Focus::List, fill);
    // 名前は PlotSender で付けたもの(BEZ1 はファイル名)。星の絵は左に ★(自動では消えない)
    const PlotInfo &info = plotInfo[i];
    int tx = LIST_X + 5;
    if (ui.paused && plotFiles[i] == ui.jobName) {
      canvas.fillRect(tx, y + ROW_H / 2 - 5, 3, 11, UI_FOCUS);
      canvas.fillRect(tx + 5, y + ROW_H / 2 - 5, 3, 11, UI_FOCUS);
      tx += 12;
    }
    if (info.starred) {
      uiTextJa("★", tx, y + ROW_H / 2, UI_FOCUS, fill, 14);
      tx += 13;
    }
    uiTextJa(info.name, tx, y + ROW_H / 2, UI_TEXT, fill, LIST_X + LIST_W - 4 - tx);
  }
  // ページ番号(表示だけ。一覧の端でさらに上下に進むとページが変わる)
  canvas.fillRect(LIST_X, BTN_Y, LIST_W, BTN_H, UI_PANEL);
  uiText(String(currentPage() + 1) + " / " + String(pageCount()), LIST_X + LIST_W / 2, PAGE_Y,
         UI_TEXT, UI_PANEL, textdatum_t::middle_center);
}

inline void drawPlotTab(bool preview) {
  if (preview || ui.previewOf != ui.sel) renderPreview();
  previewSpr.pushSprite(&canvas, PREV_X, PREV_Y);
  drawStatus();
  drawPlotButtons();
  drawList();
}

// ---- 手動のタブ ----

// 見せている最初の行(選んでいる行が見えるようにスクロールする)
inline int menuFirst() {
  return constrain(ui.menu - (MENU_ROWS - 1), 0, max(0, MENU_COUNT - MENU_ROWS));
}

inline void drawManualTab() {
  const int first = menuFirst();
  for (int r = 0; r < MENU_ROWS && first + r < MENU_COUNT; r++) {
    const int i = first + r, y = PREV_Y + r * MENU_PITCH;
    const bool running = i == ui.runningMenu;   // 動作のタスクで実行中
    const uint16_t bg = running ? UI_DIM : UI_PANEL;
    uiBox(10, y, 220, MENU_H, i == ui.menu, ui.focus == Focus::Menu, bg);
    uiText(String(MENU[i].label) + (running ? " ..." : ""), 20, y + MENU_H / 2, UI_TEXT, bg, textdatum_t::middle_left);
  }
  // まだ下(上)に項目があれば、右端に小さな三角を出す
  canvas.fillRect(232, PREV_Y, 4, MENU_ROWS * MENU_PITCH, UI_PANEL);
  if (first > 0) canvas.fillTriangle(234, PREV_Y, 231, PREV_Y + 5, 237, PREV_Y + 5, UI_LINE);
  if (first + MENU_ROWS < MENU_COUNT) {
    const int y = PREV_Y + MENU_ROWS * MENU_PITCH - 3;
    canvas.fillTriangle(234, y, 231, y - 5, 237, y - 5, UI_LINE);
  }
}

// ---- Setting のタブ ----

inline String uiShownCorrection;   // Setting のタブに出している補正データの日時

inline void drawSettingTab() {
  uiShownCorrection = corr.version;
  uiText("Correction data", 14, PREV_Y + 4, UI_LINE, UI_PANEL, textdatum_t::top_left);
  lcdBigText(corr.version, 14, PREV_Y + 26);
  uiText("No. " + String(corr.id[0] ? corr.id : "?") + "   " + String(corr.nx) + " x " + String(corr.ny) + " points", 14, PREV_Y + 56, UI_LINE, UI_PANEL, textdatum_t::top_left);
  uiText(String("Geom: ") + (corr.geomFitted ? "fitted" : "design") + "  Wave: " + (corr.waveFitted ? "fitted" : "default"),
         14, PREV_Y + 96, UI_LINE, UI_PANEL, textdatum_t::top_left);
  uiText(String("Checked: ") + correctionCheckResult, 14, PREV_Y + 80, UI_LINE, UI_PANEL, textdatum_t::top_left);
  uiText("Opening this tab checks", 14, PREV_Y + 112, UI_DIM, UI_PANEL, textdatum_t::top_left);
  uiText("PlotSender for the latest.", 14, PREV_Y + 130, UI_DIM, UI_PANEL, textdatum_t::top_left);
}


// 今のタブの中身を描き直す。full なら背景から
inline void uiRedraw(bool full = false) {
  if (full) clearPanel(); else drawTabs();
  if (ui.tab == Tab::Plot) drawPlotTab(full);
  else if (ui.tab == Tab::Manual) drawManualTab();
  else drawSettingTab();
}

inline void uiJobFinished();   // 定義はこの下

// loop で毎回呼ぶ。右上の QR を 1 秒ごとに描き直す(残り時間の線。QR は 30 秒ごとに変わる)
inline void uiSetStatus(const String &s);   // 下で定義

inline void uiTick() {
  // 動作が終わったら、結果を画面に出す
  if (job.finishedSeq != ui.seenSeq && !jobBusy()) {
    ui.seenSeq = job.finishedSeq;
    uiJobFinished();
    uiPresent();
  }
  // 描いている途中は、進み具合を 0.2 秒ごとに描き直す
  static uint32_t lastProgress = 0;
  if (ui.running && ui.tab == Tab::Plot && millis() - lastProgress > 200) {
    lastProgress = millis();
    if (job.calibrating) {   // 描く前のキャリブレーション中
      canvas.fillRect(PREV_X, STATUS_Y, PREV_W, 18, UI_PANEL);
      uiText("Calibrating...", PREV_X + 2, STATUS_Y + 1, UI_TEXT, UI_PANEL, textdatum_t::top_left, PREV_W - 4);
    } else {
      drawProgress(job.done, job.total);
    }
    uiPresent();
  }
  static uint32_t lastSec = 0;
  const uint32_t t = time(nullptr);
  if (t == lastSec) return;
  lastSec = t;
  drawQrSquare();
  // PlotSender から新しい絵が届いたら、一覧を読み直す(描いている途中は終わってから。選んでいるファイルはそのまま)
  static uint32_t shownPlotSeq = 0;
  if (ui.tab == Tab::Plot && !ui.running && shownPlotSeq != plotSyncSeq) {
    shownPlotSeq = plotSyncSeq;
    const String selected = plotFileCount > 0 ? plotFiles[ui.sel] : String();
    sdListPlots();
    ui.sel = 0;
    for (int i = 0; i < plotFileCount; i++) if (plotFiles[i] == selected) ui.sel = i;
    ui.previewOf = -1;
    uiSetStatus("New plot from PlotSender");
    uiRedraw(true);
  }
  // 補正データが新しくなったら、Setting のタブを描き直す
  static uint32_t shownSeq = 0;
  if (ui.tab == Tab::Setting && (uiShownCorrection != corr.version || shownSeq != correctionResultSeq)) {
    shownSeq = correctionResultSeq;
    uiRedraw(true);
  }
  uiPresent();
}

inline void uiSetStatus(const String &s) {
  ui.status = s;
  if (ui.tab == Tab::Plot) drawStatus();
}

// ---- 動作 ----

inline void selectTab(Tab t) {
  ui.tab = t;
  if (t == Tab::Plot) {
    sdListPlots();
    ui.sel = constrain(ui.sel, 0, max(0, plotFileCount - 1));
    ui.previewOf = -1;
    plotSyncSoon();   // PlotSender から届いている絵がないか、すぐ確認する
  }
  uiRedraw(true);
  // Setting のタブを開いたら、サーバーの最新の補正データを確認する。確認は別のタスクで動くので、ボタンは止まらない
  // (前はここで通信が終わるまで待っていたので、その間ボタンが効かなかった)
  // 取ってきた表を使い始めるのは、動作していないとき(main.cpp の correctionSyncService)
  if (t == Tab::Setting && correctionFetchStart()) uiRedraw(true);
}

inline void startDrawing() {
  if (plotFileCount == 0) { uiSetStatus("No file"); return; }
  float x, y;
  if (!motorsEnsure()) { uiSetStatus("Motors not ready (12V?)"); return; }
  // 自動キャリブレーションのときは、位置が分からなくても始められる(描く前に Calibrate と同じことをする)
  if (!tuning.autoCal && !plotterGetPosition(x, y)) { uiSetStatus("Calibrate (>_ tab)"); return; }
  const String name = plotFiles[ui.sel];
  const int from = ui.paused && name == ui.jobName ? ui.jobNext : 0;
  // 描くのは動作のタスク。終わったら uiJobFinished で結果を受け取る
  if (!jobStartSdPlot(sdPlotPath(name), from)) { uiSetStatus("Busy"); return; }
  strlcpy(plotKeepFile, name.c_str(), sizeof(plotKeepFile));   // 描いている絵は、古くなっても自動では消さない
  ui.running = true;
  ui.runningName = name;
  ui.cancelRequested = false;
  ui.button = BTN_PAUSE;
  drawProgress(from, 0);
  drawPlotButtons();
}

// 動作のタスクの動作が終わったときに呼ぶ(uiTick から)
inline void uiJobFinished() {
  if (job.finishedKind == JobKind::SdPlot) {
    ui.running = false;
    const int next = job.next, total = job.total;
    ui.paused = !ui.cancelRequested && next >= 0 && next < total;
    if (ui.paused) {
      ui.jobName = ui.runningName;
      ui.jobNext = next;
      ui.jobTotal = total;
      uiSetStatus("Paused " + String(next) + "/" + String(total));
    } else if (ui.cancelRequested) {
      uiSetStatus("Stopped");
    } else {
      uiSetStatus(next < 0 ? String("NG: ") + job.error : String("Done"));
    }
    if (!ui.paused) plotKeepFile[0] = 0;
    ui.button = BTN_PLAY;
  }
  ui.runningMenu = -1;
  motorsActivity();   // ここから待機の時間を数えて、励磁を切る
  uiRedraw(true);
}

inline void pressPlotButton() {
  if (ui.running) {   // 描いている途中: 一時停止(線の切れ目で止まる)か中止(すぐ止まる)
    if (ui.button == BTN_PAUSE) { jobRequestPause(); uiSetStatus("Pausing..."); }
    else if (ui.button == BTN_TRASH) { ui.cancelRequested = true; jobRequestStop(); uiSetStatus("Stopping..."); }
    else uiSetStatus("Drawing...");
    return;
  }
  if (jobBusy()) { uiSetStatus("Busy"); return; }
  if (ui.button == BTN_PLAY) {
    startDrawing();
  } else if (ui.button == BTN_PAUSE) {
    uiSetStatus("Center: pause");   // 描いている途中は、押し込みで止まる
  } else if (ui.paused) {
    ui.paused = false;
    plotKeepFile[0] = 0;
    uiSetStatus("Canceled");
    drawList();
  } else if (plotFileCount > 0) {
    const String name = plotFiles[ui.sel];
    if (ui.confirmName == name && (int32_t)(ui.confirmUntil - millis()) > 0) {
      sdRemovePlot(name);
      ui.confirmName = "";
      sdListPlots();
      ui.sel = constrain(ui.sel, 0, max(0, plotFileCount - 1));
      uiSetStatus("Deleted");
      drawPlotTab(true);
    } else {
      ui.confirmName = name;
      ui.confirmUntil = millis() + 3000;
      uiSetStatus("Again to delete");
    }
  }
}

inline void runMenu() {
  const MenuItem &m = MENU[ui.menu];
  const int y = PREV_Y + (ui.menu - menuFirst()) * MENU_PITCH;
  uiBox(10, y, 220, MENU_H, true, true, UI_DIM);
  uiText(String(m.label) + " ...", 20, y + MENU_H / 2, UI_TEXT, UI_DIM, textdatum_t::middle_left);
  if (!m.command[0]) {           // Motors off(BTN2 と同じ)。動作中なら止める
    if (jobBusy()) jobRequestStop();
    else if (motorsReady()) { plotterSetCalibrated(false); motorsRelease(); }
    drawManualTab();
    return;
  }
  // 動かす項目は動作のタスクで実行する。終わるまで「...」を出したままにする
  if (jobStartCommand(m.command)) ui.runningMenu = ui.menu;
  else uiText(String(m.label) + " busy", 20, y + MENU_H / 2, UI_TEXT, UI_DIM, textdatum_t::middle_left);
}

// ---- キーの処理 ----

inline void onKeyTabs(Key k) {
  // 右で次のタブへ。一番右からは一番左へ回る。右の長押し(Home)で一番左のタブへ(左キーは使わない)
  if (k == Key::Home) { if (ui.tab != Tab::Plot) selectTab(Tab::Plot); }
  else if (k == Key::Right) selectTab(ui.tab == Tab::Setting ? Tab::Plot : (Tab)((int)ui.tab + 1));
  else if (k == Key::Down || k == Key::Center) {
    if (ui.tab == Tab::Plot) ui.focus = plotFileCount > 0 ? Focus::List : Focus::Buttons;
    else if (ui.tab == Tab::Manual) ui.focus = Focus::Menu;
    else return;   // Setting のタブは見るだけ
    uiRedraw();
  }
}

inline void onKeyList(Key k) {
  if (k == Key::Up) {
    // 1 つ上へ。ページの一番上でさらに上なら前のページの一番下へ(全体の一番上ならタブへ)
    if (ui.sel > 0) ui.sel--;
    else ui.focus = Focus::Tabs;
  } else if (k == Key::Down) {
    // 1 つ下へ。ページの一番下でさらに下なら次のページの一番上へ(全体の一番下ではそのまま)
    if (ui.sel < plotFileCount - 1) ui.sel++;
  } else if (k == Key::Home) {   // 右の長押し: 削除のボタンへ
    ui.focus = Focus::Buttons;
    ui.button = BTN_TRASH;
  } else if (k == Key::Center) {   // ファイルを押したら下の 3 つのボタンへ(再生を選んだ状態)
    ui.focus = Focus::Buttons;
    ui.button = BTN_PLAY;
  } else {
    return;
  }
  uiRedraw();
}

inline void onKeyButtons(Key k) {
  // 3 つのボタンを回って選ぶ(左が使えないので、右と下は次へ、上は前へ。端から反対の端へ回る)
  if (k == Key::Right || k == Key::Down) ui.button = (ui.button + 1) % 3;
  else if (k == Key::Up) ui.button = (ui.button + 2) % 3;
  else if (k == Key::Home) ui.button = BTN_TRASH;   // 右の長押し: 削除へ
  else if (k == Key::Center) {
    pressPlotButton();
    return;
  } else {
    return;
  }
  uiRedraw();
}

inline void onKeyMenu(Key k) {
  if (k == Key::Up) {
    if (ui.menu > 0) ui.menu--; else ui.focus = Focus::Tabs;
  } else if (k == Key::Down && ui.menu < MENU_COUNT - 1) {
    ui.menu++;
  } else if (k == Key::Home) {   // 右の長押し: 一番左のタブへ
    ui.focus = Focus::Tabs;
    selectTab(Tab::Plot);
    return;
  } else if (k == Key::Center) {
    runMenu();
    return;
  } else {
    return;
  }
  uiRedraw();
}

// ---- 入口 ----

// スプライトを作る。inPsram なら PSRAM、そうでなければ内部 RAM に置く(取れなければもう一方)
// どちらも PSRAM に置く(canvas は 115KB。内部 RAM に置くと、HTTPS の準備に要る内部 RAM が足りなくなる)
// PSRAM からの LCD への送信は、1 回 24ms で問題なく動くことを確かめた
inline void createSprite(LGFX_Sprite &s, int w, int h, bool inPsram, const char *name) {
  s.setColorDepth(16);
  s.setPsram(inPsram);
  if (!s.createSprite(w, h)) {
    s.setPsram(!inPsram);
    if (!s.createSprite(w, h)) { Serial.printf("sprite %s: no memory\n", name); return; }
  }
  Serial.printf("sprite %s: %s\n", name, esp_ptr_external_ram(s.getBuffer()) ? "PSRAM" : "internal RAM");
}

inline void uiBegin() {
  createSprite(canvas, 240, 240, true, "canvas");
  createSprite(previewSpr, PREV_W, PREV_H, true, "preview");
  canvas.fillScreen(UI_BG);
  selectTab(Tab::Plot);
  uiPresent();
}

// loop で毎回呼ぶ → キーを処理したら true
inline bool uiLoop() {
  const Key k = buttonsPoll();
  if (k == Key::None) return false;
  if (k == Key::Stop) {   // BTN2: 動作中なら止める(動作のタスクも BTN2 を見ている)。止まっていれば励磁を切る
    if (jobBusy()) jobRequestStop();
    else if (motorsReady()) { plotterSetCalibrated(false); motorsRelease(); }
    return true;
  }
  if (k == Key::Back) {   // 1 つ前へ: ボタン → 一覧 → タブ
    if (ui.focus == Focus::Buttons && plotFileCount > 0) ui.focus = Focus::List;
    else if (ui.focus != Focus::Tabs) ui.focus = Focus::Tabs;
    else return true;
    uiRedraw();
    uiPresent();
    return true;
  }
  switch (ui.focus) {
    case Focus::Tabs: onKeyTabs(k); break;
    case Focus::List: onKeyList(k); break;
    case Focus::Buttons: onKeyButtons(k); break;
    case Focus::Menu: onKeyMenu(k); break;
  }
  uiPresent();   // 描き終わってから一度に送る
  return true;
}
