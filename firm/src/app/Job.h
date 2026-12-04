// 長い動作(描画、キャリブレーション、格子、モーターを動かすコマンドなど)を、専用のタスクで動かす
// 画面・ボタン・シリアルの受信は別のタスク(main.cpp の uiTaskMain)で回り続けるので、動作中も画面が使える
//
// 動作のタスクはコア 1 で、画面のタスク(コア 0)より優先度を高くする。
// 区間のつなぎ目でパルスの間隔が空かないよう、動作のタスクは待たずに次の区間を始める(今までの loop と同じ)
// 動作中は新しい動作を受け付けない(jobStart… が false を返す)。止めるのは x、BTN2、画面の停止ボタン
#pragma once

#include <Arduino.h>
#include "Commands.h"
#include "../comm/SerialLink.h"
#include "../jobs/SdPlot.h"
#include "../motion/Park.h"
#include "../motion/PenWipe.h"
#include "../jobs/LivePlot.h"

enum class JobKind : uint8_t { None, Command, SdPlot, Live };

struct JobState {
  volatile bool busy = false;
  JobKind kind = JobKind::None;
  String command;                 // Command のとき: 実行するコマンド
  String path;                    // SdPlot のとき: ファイル
  int from = 0;                   // SdPlot のとき: 何本目の線から描くか
  volatile int done = 0, total = 0;   // SdPlot の進み具合(線の数)
  volatile bool pauseRequested = false;
  volatile bool calibrating = false;  // SdPlot の前のキャリブレーション中
  // 終わったときの結果(画面のタスクが finishedSeq の変化で気づく)
  volatile uint32_t finishedSeq = 0;
  JobKind finishedKind = JobKind::None;
  int next = 0;                   // SdPlot: 次に描く線(最後まで描けたら total、失敗したら -1)
  const char *error = "";
};
inline JobState job;
inline TaskHandle_t jobTaskHandle = nullptr;

// SD の描画で、線を描く前に呼ばれる。進み具合を記録して、一時停止の要求があれば止める
inline bool jobKeepGoing(int done, int total) {
  job.done = done;
  job.total = total;
  return !job.pauseRequested;
}

inline void jobTaskMain(void *) {
  for (;;) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    const JobKind kind = job.kind;
    if (kind == JobKind::SdPlot) {
      int total = 0;
      int next = -1;
      // 描く前にキャリブレーションをする(PlotterConfig.h の AUTO_CALIBRATE_BEFORE_PLOT)。
      // 位置が分かっていれば、runCalibration が先に開始の姿勢(両腕とも真上)へ移動してから始める。
      // 分からなければ(起動直後、Motors off のあと)、メニューの Calibrate と同じく右の腕 B が真上を向いているとみなす
      bool calibrated = true;
      if (tuning.autoCal) {
        job.calibrating = true;
        calibrated = prepareForCalibration("plot") && runCalibration(true);
        job.calibrating = false;
        if (!calibrated) sdPlotLastError = "calibration NG";
      }
      // 描く前にペン先をぬぐう(天板の右の画用紙。失敗しても描く)
      if (calibrated && !job.pauseRequested) penWipe();
      if (calibrated && !job.pauseRequested) next = sdPlotRun(job.path.c_str(), job.from, total, jobKeepGoing);
      else if (calibrated) sdPlotLastError = "stopped";   // キャリブレーション中に止めたときは描かない
      while (digitalRead(PIN_BTN2) == LOW) delay(10);   // BTN2 で止めたときは、離してから待機位置へ
      parkNow();
      job.next = next;
      job.total = total;
      job.error = next < 0 ? sdPlotLastError : "";
    } else if (kind == JobKind::Live) {
      liveRun();   // PC のページから Web Serial で受け取って描く(jobs/LivePlot.h)
    } else if (kind == JobKind::Command) {
      handleCommand(job.command);
    }
    job.finishedKind = kind;
    job.finishedSeq = job.finishedSeq + 1;
    job.busy = false;
  }
}

// setup で 1 回呼ぶ
inline void jobBegin() {
  xTaskCreatePinnedToCore(jobTaskMain, "job", 16384, nullptr, 2, &jobTaskHandle, 1);
}

inline bool jobBusy() {
  return job.busy;
}

inline bool jobStart(JobKind kind) {
  if (job.busy || !jobTaskHandle) return false;
  job.kind = kind;
  job.pauseRequested = false;
  serialStopRequested = false;
  job.busy = true;
  xTaskNotifyGive(jobTaskHandle);
  return true;
}

// コマンドを動作のタスクで実行する → 動作中なら false
inline bool jobStartCommand(const String &command) {
  if (job.busy) return false;
  job.command = command;
  return jobStart(JobKind::Command);
}

// SD の描画を始める → 動作中なら false
inline bool jobStartSdPlot(const String &path, int from) {
  if (job.busy) return false;
  job.path = path;
  job.from = from;
  job.done = from;
  job.total = 0;
  return jobStart(JobKind::SdPlot);
}

// ライブ描画を始める → 動作中なら false
inline bool jobStartLive() {
  if (job.busy) return false;
  return jobStart(JobKind::Live);
}

// write を始める(画面のタスク)。"write [h|v] [大きさ mm]" → 動作中なら false
inline bool liveWriteStart(const String &command) {
  bool vertical = false;
  float size = 8.0f;
  int i = 5;   // "write" のあと
  while (i < (int)command.length()) {
    while (i < (int)command.length() && command[i] == ' ') i++;
    int j = command.indexOf(' ', i);
    if (j < 0) j = command.length();
    const String t = command.substring(i, j);
    if (t == "v" || t == "tate" || t == "vertical") vertical = true;
    else if (t == "h" || t == "yoko" || t == "horizontal") vertical = false;
    else if (t.length() && t.toFloat() > 0) size = constrain(t.toFloat(), 2.0f, 40.0f);
    i = j;
  }
  if (jobBusy()) return false;
  liveQueueInit();
  liveDrain();   // 前の write の残りを捨てる
  liveWriteVertical = vertical;
  liveWriteSize = size;
  liveWriteMode = true;
  if (!jobStartLive()) { liveWriteMode = false; return false; }
  Serial.printf("write: %s, %.1f mm (calibrating...)\n", vertical ? "vertical" : "horizontal", size);
  return true;
}

// 線の切れ目で一時停止する(SD の描画)
inline void jobRequestPause() {
  job.pauseRequested = true;
}

// すぐに止める(x を受けたときと同じ。線の途中でも止まる)
inline void jobRequestStop() {
  job.pauseRequested = true;
  serialStopRequested = true;
}

// 動作中でも、その場ですぐ実行してよいコマンドか(動かさない・SPI を使わない)
inline bool isQuickCommand(const String &c) {
  return c == "TOTP" || c == "w" || c == "keys" || c == "el" || c == "elref" || c == "geom" || c.startsWith("k ") || c == "set" || c.startsWith("set ") ||
         c == "corr 0" || c == "corr 1" || c == "dir 0" || c == "dir 1" || c == "wave 0" || c == "wave 1";
}
