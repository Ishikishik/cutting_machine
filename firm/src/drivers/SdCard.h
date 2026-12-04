// microSD。描画データ(.bez)は PLOT_DIR に置く
// LCD と SPI2 を共用するので、displayBegin のあとで sdBegin を呼ぶ
#pragma once

#include <Arduino.h>
#include <SPI.h>
#include <SD.h>
#include <algorithm>
#include "../config/PlotterConfig.h"
#include "Spi2Lock.h"

#ifndef SD_SPI_HZ
#define SD_SPI_HZ 20000000   // 読み書きが失敗するときは platformio.ini で 4000000 などに下げる
#endif

static const char *PLOT_DIR = "/plots";
const int MAX_PLOT_FILES = 100;
// PlotSender から届いた絵(BEZ2)は、星のないものをこの数まで残し、超えたら古いものから消す。
// 星のある絵と、手で入れた BEZ1 の絵は消さない
const int PLOT_KEEP_UNSTARRED = 30;
const uint64_t SD_FREE_MARGIN = 2ULL * 1024 * 1024;   // 新しい絵を入れるときに残す空き

const uint8_t BEZ_FLAG_STAR = 0x01;
const uint8_t BEZ_FLAG_FILLS = 0x02;   // 線のあとに塗り(輪郭)がある
const int BEZ2_HEAD = 28;   // BEZ2 の名前より前の長さ(形式は jobs/SdPlot.h の先頭)

// SD の絵 1 枚の情報
struct PlotInfo {
  String file;            // PLOT_DIR の中のファイル名
  String name;            // 画面に出す名前(BEZ2 は中の名前、BEZ1 はファイル名)
  uint32_t at = 0;        // 作った時刻(Unix 秒。BEZ1 は 0)
  bool starred = false;   // 星(消さない)
  bool managed = false;   // PlotSender から届いた BEZ2(古くなったら消す対象)
  uint8_t flags = 0;      // BEZ2 の印(BEZ_FLAG_*)
};

inline bool sdReady = false;
inline String plotFiles[MAX_PLOT_FILES];   // PLOT_DIR の .bez の名前(新しい順。BEZ1 はそのあとに名前順)
inline PlotInfo plotInfo[MAX_PLOT_FILES];  // plotFiles と同じ順の情報
inline int plotFileCount = 0;
inline char plotKeepFile[64] = "";        // 描いている・一時停止中のファイル(自動では消さない。画面のタスクが書く)

// SD をマウントする。PLOT_DIR がなければ作る → 使えるなら true
inline bool sdBegin() {
  Spi2Lock lock;
  SPI.begin(PIN_SPI2_SCK, PIN_SPI2_MISO, PIN_SPI2_MOSI, -1);   // 2 回目以降は何もしない
  SD.end();
  sdReady = SD.begin(PIN_SD_CS, SPI, SD_SPI_HZ) && SD.cardType() != CARD_NONE;
  if (sdReady && !SD.exists(PLOT_DIR)) SD.mkdir(PLOT_DIR);
  Serial.printf("SD: %s\n", sdReady ? "OK" : "not found");
  return sdReady;
}

// 開いた .bez の頭を読み、最初の線の先頭まで進める(SPI2 のロックは呼ぶ側で取る)。
// info があれば名前などを入れる → 読めたら true
inline bool bezReadHeader(File &f, uint16_t &strokes, PlotInfo *info = nullptr) {
  uint8_t h[BEZ2_HEAD];
  if (!f || f.read(h, 8) != 8) return false;
  memcpy(&strokes, h + 4, 2);
  if (memcmp(h, "BEZ1", 4) == 0) return true;
  // BEZ3 は頭が BEZ2 と同じ(線の並びに字の項目を混ぜられる。jobs/SdPlot.h)
  if ((memcmp(h, "BEZ2", 4) != 0 && memcmp(h, "BEZ3", 4) != 0) || f.read(h + 8, BEZ2_HEAD - 8) != BEZ2_HEAD - 8) return false;
  const uint8_t nameLen = h[7];
  char name[256];
  if (f.read((uint8_t *)name, nameLen) != nameLen) return false;
  name[nameLen] = 0;
  if (info) {
    info->managed = true;
    info->starred = h[6] & BEZ_FLAG_STAR;
    info->flags = h[6];
    memcpy(&info->at, h + 8, 4);
    if (nameLen > 0) info->name = name;
  }
  return true;
}

// PLOT_DIR の .bez を調べて out に入れる(新しい順、BEZ1 はそのあとに名前順) → 数
inline int sdScanPlots(PlotInfo *out, int maxCount) {
  int n = 0;
  Spi2Lock lock;
  File dir = SD.open(PLOT_DIR);
  if (!dir) return -1;
  for (File f = dir.openNextFile(); f && n < maxCount; f = dir.openNextFile()) {
    String file = f.name();
    // . で始まるファイルは出さない(Mac が作る ._名前 の隠しファイルと、受け取り途中のファイル)
    if (!f.isDirectory() && file.endsWith(".bez") && !file.startsWith(".")) {
      PlotInfo info;
      info.file = file;
      info.name = file.substring(0, file.length() - 4);
      uint16_t strokes;
      bezReadHeader(f, strokes, &info);   // 読めなくても一覧には出す(選ぶと bad file)
      out[n++] = info;
    }
    f.close();
  }
  dir.close();
  std::sort(out, out + n, [](const PlotInfo &a, const PlotInfo &b) {
    if (a.managed != b.managed) return a.managed;
    if (a.managed && a.at != b.at) return a.at > b.at;
    return a.file < b.file;
  });
  return n;
}

// PLOT_DIR の .bez を読み直して plotFiles と plotInfo に入れる → ファイルの数(画面のタスクから呼ぶ)
inline int sdListPlots() {
  plotFileCount = 0;
  if (!sdReady && !sdBegin()) return 0;
  const int n = sdScanPlots(plotInfo, MAX_PLOT_FILES);
  if (n < 0) { sdReady = false; return 0; }
  plotFileCount = n;
  for (int i = 0; i < n; i++) plotFiles[i] = plotInfo[i].file;
  return plotFileCount;
}

// 画面のプレビュー(選ぶ画面の小さな絵)の保存先。1 つの絵につき 1 ファイル(app/Ui.h の renderPreview)
static const char *PREVIEW_DIR = "/prevcache";
inline String sdPreviewPath(const String &name) {
  return String(PREVIEW_DIR) + "/" + name + ".prv";
}
inline void sdRemovePreview(const String &name) {
  Spi2Lock lock;
  const String p = sdPreviewPath(name);
  if (SD.exists(p)) SD.remove(p);
}

// 新しい絵(incoming バイト)を入れる前に、星のない古い絵を消す。
// 星のない絵が PLOT_KEEP_UNSTARRED 枚未満で、空きが incoming + SD_FREE_MARGIN 以上になるまで → 入れられるなら true
inline bool sdMakeRoomForPlot(size_t incoming) {
  if (!sdReady) return false;
  static PlotInfo list[MAX_PLOT_FILES];   // 受け取りのタスクだけが使う
  const int n = sdScanPlots(list, MAX_PLOT_FILES);
  if (n < 0) return false;
  // 消してよいもの(星のない BEZ2。描いているものは除く)を古い順に
  int idx[MAX_PLOT_FILES], m = 0;
  for (int i = n - 1; i >= 0; i--)
    if (list[i].managed && !list[i].starred && list[i].file != plotKeepFile) idx[m++] = i;
  uint64_t freeBytes;
  {
    Spi2Lock lock;
    freeBytes = SD.totalBytes() - SD.usedBytes();
  }
  int k = 0;
  while (k < m && (m - k >= PLOT_KEEP_UNSTARRED || freeBytes < incoming + SD_FREE_MARGIN)) {
    const PlotInfo &old = list[idx[k++]];
    File f;
    size_t size = 0;
    Spi2Lock lock;
    f = SD.open(String(PLOT_DIR) + "/" + old.file);
    if (f) { size = f.size(); f.close(); }
    if (SD.remove(String(PLOT_DIR) + "/" + old.file)) {
      sdRemovePreview(old.file);
      freeBytes += size;
      Serial.printf("plots: removed old %s (%s)\n", old.file.c_str(), old.name.c_str());
    }
  }
  return freeBytes >= incoming + SD_FREE_MARGIN;
}

// PLOT_DIR の中のファイルのフルパスを返す
inline String sdPlotPath(const String &name) {
  return String(PLOT_DIR) + "/" + name;
}

// PLOT_DIR の中のファイルを消す(プレビューも) → 消せたら true
inline bool sdRemovePlot(const String &name) {
  Spi2Lock lock;
  sdRemovePreview(name);
  return SD.remove(sdPlotPath(name));
}
