// 通信のタスク本体(説明は NetLock.h)。起こされるたびに: 補正データの確認(頼まれていれば) → 絵の受け取り
#pragma once

#include "NetLock.h"
#include "CorrectionSync.h"
#include "PlotSync.h"

inline void netTaskMain(void *) {
  for (;;) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    correctionFetchRun();   // 補正データ(起動時、Setting のタブを開いたとき、Wi-Fi が繋がり直したとき)
    plotSyncRun();          // 続けて、PlotSender から届いた絵(30 秒ごとと、Plot のタブを開いたとき)
  }
}

// setup で、画面のタスクを作る前に 1 回呼ぶ。優先度は 0(アイドルと同じ。理由は NetLock.h)
inline void netBegin() {
  xTaskCreatePinnedToCore(netTaskMain, "net", NET_TASK_STACK, nullptr, tskIDLE_PRIORITY, &netTaskHandle, 0);
}
