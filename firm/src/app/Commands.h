// シリアル(USB / Web Serial)から受けた 1 行のコマンドを実行する。コマンドの一覧は firm/README.md
#pragma once

#include "../motion/Kinematics.h"
#include "../jobs/PlotTest.h"
#include "../jobs/FillTest.h"
#include "../jobs/WaveTest.h"
#include "../jobs/BacklashTest.h"
#include "../motion/PenWipe.h"
#include "../motion/Park.h"
#include "../jobs/MotorTest.h"
#include "../drivers/Pen.h"
#include "../drivers/Motors.h"
#include "../drivers/Buttons.h"
#include "../comm/SerialLink.h"
#include "../comm/Totp.h"
#include "../motion/Plotter.h"
#include "../motion/Park.h"
#include "../motion/Correction.h"
#include "../jobs/Message.h"
#include "../config/PlotterConfig.h"
#include "../config/Tuning.h"

// モーターを動かすコマンドを実行する → コマンドが分かれば true
inline bool handleMotorCommand(const String &command) {
  if (command != "c" && command != "cf" && command != "a" && command != "b" && command != "m" &&
      command != "n" && command != "s") {
    return false;
  }
  if (!motorsEnsure()) return true;
  penUp();  // キャリブレーションや確認用の移動でも、腕を動かす前に必ずペンを上げる
  if (command == "c" || command == "cf") {
    if (runCalibration(command == "cf")) parkNow();   // キャリブレーションが終わったら、待機位置でペンを下ろす
    return true;
  }
  plotterSetCalibrated(false);  // 片軸だけ動かすと腕の位置が分からなくなる
  if (command == "a") nudgeAxis(true);
  else if (command == "b") nudgeAxis(false);
  else if (command == "m") moveAxisInternal(true);
  else if (command == "n") moveAxisInternal(false);
  else runSyncTest();
  return true;
}

// 現在のペン先の座標と角度を送る
inline void reportPosition() {
  float x, y;
  if (!plotterGetPosition(x, y)) {
    sendText("position unknown (not calibrated)");
    return;
  }
  int32_t stepsA, stepsB;
  stepper.getPosition(stepsA, stepsB);
  Serial.printf("pen %.2f, %.2f  theta %.2f, %.2f  paper %s\n", x, y,
                stepsA / STEPS_PER_DEGREE, stepsB / STEPS_PER_DEGREE,
                isOnPaper(x, y) ? "on" : "off");
}

// g コマンドでペン先を動かす
inline void handleMoveCommand(const String &command) {
  float x, y, speed = MOVE_SPEED_MM_S;
  if (sscanf(command.c_str(), "g %f %f %f", &x, &y, &speed) < 2) {
    sendText("usage: g x y [speed]");
    return;
  }
  if (parkIsParked()) {   // 待機位置で下ろしたペンを引きずらないように上げる
    penUp();
    parkForget();
  }
  if (!plotterMoveTo(x, y, speed)) {
    Serial.printf("move NG: %s\n", plotterError());
    return;
  }
  reportPosition();
}

// line コマンドで直線を 1 本描く(移動 → ペンを下ろす → 描く → ペンを上げる) 1 つのコマンドで描くので、途中で待機位置へ行ってしまうことがない
inline void handleLineCommand(const String &command) {
  float x0, y0, x1, y1, speed = GRID_SPEED_MM_S;
  if (sscanf(command.c_str(), "line %f %f %f %f %f", &x0, &y0, &x1, &y1, &speed) < 4) {
    sendText("usage: line x0 y0 x1 y1 [speed]");
    return;
  }
  plotterClearStop();
  penUp();
  if (!plotterMoveTo(x0, y0, tuning.travelSpeed)) {
    Serial.printf("line NG (move to start): %s\n", plotterError());
    return;
  }
  penDown();
  const bool ok = plotterMoveTo(x1, y1, speed);
  penUp();
  if (ok) Serial.printf("line done (%.0f mm/s)\n", speed);
  else Serial.printf("line NG: %s\n", plotterError());
}

// k コマンドで IK の結果を送る。モーターは動かさない
inline void handleKinematicsCommand(const String &command) {
  float x, y, thetaL, thetaR, backX, backY;
  if (sscanf(command.c_str(), "k %f %f", &x, &y) < 2) {
    sendText("usage: k x y");
    return;
  }
  if (!inverseKinematics(x, y, thetaL, thetaR)) {
    sendText("IK: no solution");
    return;
  }
  bool ok = forwardKinematics(thetaL, thetaR, backX, backY);
  Serial.printf("IK: theta %.2f, %.2f  FK %.2f, %.2f  %s  area %s\n", thetaL, thetaR, backX, backY,
                ok ? "OK" : "NG", isInMoveArea(x, y) ? "in" : "out");
}

// pt コマンドでペンの上げ下げをくり返す
inline void handlePenTestCommand(const String &command) {
  int count = 5;
  unsigned long holdMs = 500;
  sscanf(command.c_str(), "pt %d %lu", &count, &holdMs);
  penTest(count, holdMs);
}

// pp / ph コマンドで、引き込み / 保持の電圧を変える
inline void handlePenVoltCommand(const String &command) {
  float volts;
  if (sscanf(command.c_str() + 3, "%f", &volts) < 1) {
    sendText("usage: pp volts / ph volts");
    return;
  }
  if (command.startsWith("pp")) penSetPullVolts(volts);
  else penSetHoldVolts(volts);
}

// kv コマンドで両軸の KVAL を変える(波打ちの確認用。再起動か i で元に戻る) STCK 駆動中の L6470 は「停止中」扱いなので、効くのは KVAL_HOLD
inline void handleKvalCommand(const String &command) {
  unsigned long value = strtoul(command.c_str() + 3, nullptr, 0);
  if (value < 0x10 || value > 0xA0) {
    sendText("usage: kv n  (0x10-0xA0)");
    return;
  }
  for (L6470 *driver : {&motorA, &motorB}) {
    driver->setParam(L6470::REG_KVAL_HOLD, value);
    driver->setParam(L6470::REG_KVAL_RUN, value);
    driver->setParam(L6470::REG_KVAL_ACC, value);
    driver->setParam(L6470::REG_KVAL_DEC, value);
  }
  tuning.kvalBase = (uint8_t)value;   // 速さで KVAL を上げるときの基準も合わせる
  Serial.printf("KVAL = 0x%02lX (%.1f%%)\n", value, value * 100.0f / 256);
}

// st コマンドで両方の L6470 の STATUS を表示する(動かないときの原因の切り分け用) 表示したあとフラグを消すので、もう一度 st を送ると「そのあと起きたもの」だけが出る
inline void reportDriverStatus() {
  const char names[] = {'A', 'B'};
  int index = 0;
  for (L6470 *driver : {&motorA, &motorB}) {
    uint16_t s = driver->clearStatus();   // 読んだ値を表示して、ラッチされたフラグを消す
    Serial.printf("motor %c: STATUS=0x%04X%s%s%s%s%s%s%s%s\n", names[index++], s,
                  (s & 0x0001) ? "  HiZ(励磁OFF)" : "",
                  (s & 0x8000) ? "  STCKモード" : "",
                  (s & 0x0200) ? "" : "  UVLO(電圧低下)",
                  (s & 0x0400) ? "" : "  TH_WRN(過熱警告)",
                  (s & 0x0800) ? "" : "  TH_SD(過熱停止)",
                  (s & 0x1000) ? "" : "  OCD(過電流)",
                  (s & 0x2000) ? "" : "  STEP_LOSS_A(A相脱調)",
                  (s & 0x4000) ? "" : "  STEP_LOSS_B(B相脱調)");
  }
}

// ホールセンサーの状態を 10 秒間、変化したときに表示する BTN2 で励磁を切ってから、手で腕を回して反応する位置を確認する
inline void reportHall() {
  pinMode(PIN_HALL1, INPUT_PULLUP);
  pinMode(PIN_HALL2, INPUT_PULLUP);
  sendText("hall check (10 sec, x to stop)  ON = magnet detected");
  int last1 = -1, last2 = -1;
  uint32_t start = millis();
  while (millis() - start < 10000) {
    if (serialStopRequested) break;
    int on1 = digitalRead(PIN_HALL1) == LOW, on2 = digitalRead(PIN_HALL2) == LOW;
    if (on1 != last1 || on2 != last2) {
      Serial.printf("  A(HALL1) %s   B(HALL2) %s\n", on1 ? "ON " : "off", on2 ? "ON " : "off");
      last1 = on1;
      last2 = on2;
    }
    delay(5);
  }
  sendText("hall check end");
}

// (x, y) を中心に × を描く → 描けたら true
inline bool drawMark(float x, float y, float size) {
  const float ends[2][4] = {{x - size, y - size, x + size, y + size},
                            {x - size, y + size, x + size, y - size}};
  for (const auto &e : ends) {
    penUp();
    if (!plotterMoveTo(e[0], e[1], tuning.travelSpeed)) return false;
    penDown();
    const bool ok = plotterMoveTo(e[2], e[3], 20.0f);
    penUp();
    if (!ok) return false;
  }
  return true;
}

// ht コマンド。キャリブレーションと × の描画を繰り返し、原点出しのばらつきを見る × がすべて同じ場所に重なれば、原点出しの繰り返し精度が良い
inline void handleHomingTest(const String &command) {
  int count = 5;
  sscanf(command.c_str(), "ht %d", &count);
  count = constrain(count, 1, 20);
  const float marks[2][2] = {{-30.0f, 100.0f}, {30.0f, 130.0f}};   // 回転のずれも見るため 2 か所
  for (int i = 0; i < count; i++) {
    Serial.printf("homing test %d / %d\n", i + 1, count);
    if (!runCalibration()) return;
    plotterClearStop();
    for (const auto &m : marks) {
      if (!drawMark(m[0], m[1], 3.0f)) {
        Serial.printf("homing test stopped: %s\n", plotterError());
        parkNow();
        return;
      }
    }
  }
  sendText("homing test done");
  parkNow();
}

// 受信した 1 行のコマンドを実行する
inline void handleCommand(const String &command) {
  if (command == "TOTP") sendTotp();
  else if (command == "keys") buttonsReport();
  else if (command == "el") reportElectrical();   // 「位置 0 での電気角」(腕を動かしても同じなら正しい)
  else if (command == "elref") {                   // 電気角の基準を忘れる(次のキャリブレーションで覚え直す)
    elRefA = elRefB = -1;
    elRefLoaded = true;
    elRefSave();
    sendText("electrical ref cleared (relearned at next calibration)");
  }
  else if (command == "geom") {   // 使っている機構の寸法
    const Geometry &g = corr.geom;
    Serial.printf("geometry (%s, No. %s): d %.3f  l1a %.3f  l1b %.3f  l2a %.3f  l2b %.3f  e %.3f  "
                  "offA %.3f  offB %.3f  tx %.3f  ty %.3f  rot %.3f\n", corr.geomFitted ? "fitted" : "design", corr.id,
                  g.d, g.l1a, g.l1b, g.l2a, g.l2b, g.e, g.offA, g.offB, g.tx, g.ty, g.rot);
    const WaveCoefs &w = corr.wave;
    Serial.printf("wave (%s): %d terms\n", corr.waveFitted ? "fitted" : "default", w.n);
    for (int k = 0; k < w.n; k++) {
      Serial.printf("  h %.0f  A cos %+.4f sin %+.4f  B cos %+.4f sin %+.4f\n", w.h[k], w.aCos[k], w.aSin[k], w.bCos[k], w.bSin[k]);
    }
  }
  else if (command == "wipe") {   // ペン先をぬぐう動作を試す(キャリブレーション済みのとき。set wipe 0 でも動く)
    const bool was = tuning.wipe;
    tuning.wipe = true;
    if (penWipe()) parkNow();
    tuning.wipe = was;
  }
  else if (command == "bt") runBacklashTest(0);   // カーブの途中の段を調べる(向きが変わる位置に印)
  else if (command.startsWith("bt ")) {   // bt 速さ [助走 1/0] [描き始めの角度]
    String rest = command.substring(3);
    rest.trim();
    float v[3] = {0, 0, 0};
    for (int i = 0; i < 3 && rest.length() > 0; i++) {
      v[i] = rest.toFloat();
      const int sp = rest.indexOf(' ');
      if (sp < 0) break;
      rest = rest.substring(sp + 1);
      rest.trim();
    }
    runBacklashTest(v[0], v[1] != 0, v[2]);
  }
  else if (command.startsWith("wt")) runWaveTest(command);   // 波打ちの調整用(set の値を変えて 1 行ずつ)
  else if (command == "ft") runFillTest(0);                              // 塗りつぶしの調整用(間隔を変えて 5 列)
  else if (command.startsWith("ft ")) runFillTest(command.substring(3).toFloat());   // 間隔を決めて 1 列
  else if (command == "rt") runRepeatTest();   // 繰り返しのテスト(十字を 3 回描く)   // ボタンのピンの今の状態(1 = 離れている、0 = 押されている)
  else if (command == "i") { plotterSetCalibrated(false); motorsInit(); }
  else if (command == "st") reportDriverStatus();
  else if (command == "p") { plotterSetCalibrated(false); outputStckSignal(); }
  else if (command == "w") reportPosition();
  else if (command == "corr 0" || command == "corr 1") {
    correctionSetEnabled(command == "corr 1");
    Serial.printf("correction %s\n", correctionEnabled() ? "on" : "off");
  }
  else if (command == "dir 0" || command == "dir 1") {
    correctionSetDirectionEnabled(command == "dir 1");
    Serial.printf("direction correction %s\n", correctionDirectionEnabled() ? "on" : "off");
  }
  else if (command == "wave 0" || command == "wave 1") {
    correctionSetWaveEnabled(command == "wave 1");
    Serial.printf("wave correction %s\n", correctionWaveEnabled() ? "on" : "off");
  }

  else if (command == "h") reportHall();
  else if (command == "d") { penDown(); parkForget(); sendText("pen down"); }
  else if (command == "u") { penUp(); sendText("pen up"); }
  else if (command == "pr 0") penRaw(false);
  else if (command == "pr 1") penRaw(true);
  else if (command == "park") parkNow();
  else if (command == "pt" || command.startsWith("pt ")) handlePenTestCommand(command);
  else if (command.startsWith("pp ") || command.startsWith("ph ")) handlePenVoltCommand(command);
  else if (command == "ht" || command.startsWith("ht ")) {
    if (motorsEnsure()) handleHomingTest(command);
  }
  else if (command == "grid") {
    float x, y;
    if (!plotterGetPosition(x, y)) sendText("grid: not calibrated (send c first)");
    else {
      penUp();
      const bool ok = drawGrid();
      Serial.printf(ok ? "grid OK\n" : "grid stopped: %s\n", plotterError());
      parkNow();
    }
  }
  else if (command == "test") {
    if (motorsEnsure()) runGridTest();
  }
  else if (command == "cg") runCalGrid(true);     // 補正の写真用の格子(補正あり)
  else if (command == "cg0") runCalGrid(false);
  else if (command == "cgw") runCalGrid(true, true);   // 波の係数の写真用の格子(表だけ使い、wave と dir は切る)   // 補正の写真用の格子(補正なし。新しく作るとき)
  else if (command == "msg" || command.startsWith("msg ")) {
    float speed = 30.0f;
    sscanf(command.c_str(), "msg %f", &speed);
    if (motorsEnsure()) drawMessage(constrain(speed, 5.0f, 300.0f));
  }
  else if (command.startsWith("g ")) handleMoveCommand(command);
  else if (command.startsWith("line ")) handleLineCommand(command);
  else if (command.startsWith("k ")) handleKinematicsCommand(command);
  else if (command.startsWith("kv ")) handleKvalCommand(command);
  else if (tuningCommand(command)) {}
  else if (!handleMotorCommand(command)) sendText("echo: " + command);
}
