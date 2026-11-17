// 通信(HTTPS)のタスク。補正データの確認(CorrectionSync.h)と絵の受け取り(PlotSync.h)を、この 1 本のタスクで順に行う
//
// 1 本にした理由:
//   - TLS の準備にはまとまった内部 RAM が要る。通信のタスクが 2 本あると、待っている方のスタックも内部 RAM を使う
//   - 優先度を 0(アイドルのタスクと同じ)にする。受信中に暗号の処理でコア 0 を使い続けると、アイドルのタスクが
//     5 秒以上動けず、タスクのウォッチドッグで再起動していた(task_wdt: IDLE0、CPU 0: corr)。
//     同じ優先度なら交互に動くので、ウォッチドッグは止まらない。画面のタスク(優先度 1)の方が先に動く
// 画面のタスクが netRequest() で起こす。起きたら、頼まれていれば補正データを確認し、続けて絵を受け取る
#pragma once

#include <Arduino.h>

const uint32_t NET_TASK_STACK = 16384;   // [バイト]
inline TaskHandle_t netTaskHandle = nullptr;

// 通信のタスクを起こす(画面のタスクから)
inline void netRequest() {
  if (netTaskHandle) xTaskNotifyGive(netTaskHandle);
}
