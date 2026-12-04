// cutting_machine v2 本番ファームウェア。操作とコマンドの一覧は firm/README.md
//
// タスクは 2 つ:
//   画面のタスク(コア 0): 画面、ボタン、シリアルの受信、TOTP、補正データの反映(確認の通信は別のタスク)
//   動作のタスク(コア 1、app/Job.h): 描画やキャリブレーションなど、モーターを動かす長い動作
// Arduino の loop は使わない

#include <Arduino.h>
#include "app/Commands.h"
#include "app/Job.h"
#include "app/Ui.h"
#include "comm/CorrectionSync.h"
#include "comm/NetTask.h"
#include "drivers/Memory.h"

// シリアルで受けた 1 行を処理する
void handleSerialLine(const String &command) {
  // write の最中は、打った行を文として書く(jobs/LivePlot.h)。endwrite でやめる、x ですぐ止める
  if (liveWriteMode && command != "x") {
    if (command == "endwrite") { liveWriteMode = false; liveEndRequested = true; }
    else liveWriteReceive(command);
    return;
  }
  if (command == "x") { liveWriteMode = false; jobRequestStop(); }   // 動作を止める
  else if (command == "write" || command.startsWith("write ")) { if (!liveWriteStart(command)) sendText("busy (send x to stop)"); }
  else if (command.startsWith("L ")) liveReceive(command);    // ライブ描画の項目(jobs/LivePlot.h)
  else if (command == "lend") liveEndRequested = true;        // ライブ描画を終える
  else if (command == "live") { if (!jobStartLive()) sendText("busy (send x to stop)"); }
  else if (isQuickCommand(command)) handleCommand(command);   // 動かさないものは、その場で
  else if (!jobStartCommand(command)) sendText("busy (send x to stop)");
}

void uiTaskMain(void *) {
  for (;;) {
    if (uiLoop() && !jobBusy()) motorsActivity();
    uiTick();

    String command;
    if (receiveText(command)) handleSerialLine(command);

    // 動作中はモーターと補正データに触らない(動作が始まるのはこのタスクからだけなので、ここで確かめれば重ならない)
    if (!jobBusy()) {
      motorsIdleService();       // 止まったまま 1.5 秒たったら励磁を切る(音を止める)
      correctionSyncService();   // 起動時に最新の補正データの確認を始め、取ってきた表を使い始める(確認は別のタスク)
      plotSyncService();         // PlotSender から届いた絵を 30 秒ごとに確認して SD に保存する(別のタスク)
    }
    // 起動時に Wi-Fi か時刻合わせに失敗していたら繋ぎ直し、繋がったら補正データの確認をやり直す
    if (wifiService()) correctionFetchStart();
    serviceTotp();
    delay(2);
  }
}

// 前に止まった理由(電源が落ちたように見えたとき、電圧の低下かファームの異常かを見分ける)
const char *resetReasonName(esp_reset_reason_t r) {
  switch (r) {
    case ESP_RST_POWERON: return "power on";
    case ESP_RST_SW: return "software restart";
    case ESP_RST_PANIC: return "PANIC (firmware crash)";
    case ESP_RST_INT_WDT: return "INT WDT (firmware hang)";
    case ESP_RST_TASK_WDT: return "TASK WDT (firmware hang)";
    case ESP_RST_WDT: return "WDT (firmware hang)";
    case ESP_RST_BROWNOUT: return "BROWNOUT (supply voltage dropped)";
    case ESP_RST_DEEPSLEEP: return "deep sleep";
    case ESP_RST_EXT: return "reset pin";
    default: return "unknown";
  }
}

void setup() {
  Serial.setRxBufferSize(4096);   // ライブ描画の項目(1 行 1 KB ほど)を取りこぼさないように(jobs/LivePlot.h)
  Serial.begin(115200);
  delay(1500);
  sendText("firm start");
  const esp_reset_reason_t why = esp_reset_reason();
  Serial.printf("reset reason: %s\n", resetReasonName(why));

  // 大きな作業用の配列は PSRAM に置く(内部 RAM は Wi-Fi と HTTPS に残す)
  path = psramAlloc<PathPoint>(MAX_PATH_POINTS, "path");
  planWork = psramAlloc<float>(MAX_PATH_POINTS, "planWork");
  correctionScratch = psramAlloc<float>(2 * CORR_MAX_N * CORR_MAX_N, "correctionScratch");

  spi2Init();
  correctionBegin();   // 前に受け取った補正データ(なければファームの表)
  buttonsBegin();
  penBegin();
  penStrongHere = plotterPenStrongHere;   // 紙の右側では、ペンを強く引き込む
  displayBegin();
  displayMessage("starting...");
  if (why != ESP_RST_POWERON && why != ESP_RST_SW) {   // 思わぬ再起動は、画面にも理由を 3 秒出す
    displayMessage((String("reset: ") + resetReasonName(why)).c_str());
    delay(3000);
  }
  sdBegin();          // LCD と SPI2 を共用するので、displayBegin のあと
  correctionLoadSd(); // SD のバックアップの方が新しければ使う(フラッシュを消したとき用)
  motorsBegin();
  displayMessage("Wi-Fi / NTP ...");
  totpBegin();
  uiBegin();

  jobBegin();
  netBegin();   // 通信のタスク(補正データの確認と絵の受け取り)
  // HTTPS(補正データの確認)は別のタスクで動くので、画面のタスクのスタックは 16KB で足りる
  xTaskCreatePinnedToCore(uiTaskMain, "ui", 16384, nullptr, 1, nullptr, 0);
  memoryReport("boot");
}

void loop() {
  vTaskDelay(portMAX_DELAY);   // 使わない(画面のタスクと動作のタスクで動かす)
}
