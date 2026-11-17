// モーターの動作確認用の関数
#pragma once

#include <Arduino.h>
#include "../drivers/Motors.h"
#include "../drivers/Pen.h"
#include "../comm/SerialLink.h"
#include "../config/PlotterConfig.h"

static const int32_t TEST_SIZE = 200 * MICROSTEPS;     // 1.8° モーターで 1 回転
static const float TEST_SPEED = 100.0f * MICROSTEPS;   // 100 フルステップ/秒(加減速なしなので低速)
static const float NUDGE_SPEED = 25.0f * MICROSTEPS;   // 向きの確認の速さ(25 フルステップ/秒 = 45 度/秒)

// 片方の軸だけを STCK で 5 度増やす向きへ動かす。もう片方の励磁は切る
inline void nudgeAxis(bool isAxisA) {
  penUp();
  L6470 &driver = isAxisA ? motorA : motorB;
  int32_t positionA, positionB;
  stepper.getPosition(positionA, positionB);
  int32_t delta = (int32_t)(5.0f * STEPS_PER_DEGREE);
  int32_t absBefore = driver.readPosition();
  uint16_t statusBefore = driver.readStatus();
  bool ok;
  if (isAxisA) {
    motorB.hardHiZ();
    ok = stepper.moveTo(positionA + delta, positionB, NUDGE_SPEED);
  } else {
    motorA.hardHiZ();
    ok = stepper.moveTo(positionA, positionB + delta, NUDGE_SPEED);
  }
  driver.hardStop();  // ステップクロックモードを抜ける(STCK のノイズで勝手に進むのを防ぐ)
  int32_t afterA, afterB;
  stepper.getPosition(afterA, afterB);
  Serial.printf("nudge %c: %s  ESP %ld -> %ld  ABS_POS %ld -> %ld  STATUS 0x%04X -> 0x%04X\n",
                isAxisA ? 'A' : 'B', ok ? "done" : "failed",
                (long)(isAxisA ? positionA : positionB), (long)(isAxisA ? afterA : afterB),
                (long)absBefore, (long)driver.readPosition(), statusBefore, driver.readStatus());
}

// 片方の軸だけを L6470 自身の Move で 5 度動かす。もう片方の励磁は切る STCK を使わない切り分け用。ESP32 側の位置は更新しない
inline void moveAxisInternal(bool isAxisA) {
  penUp();
  L6470 &driver = isAxisA ? motorA : motorB;
  L6470 &other = isAxisA ? motorB : motorA;
  bool invert = isAxisA ? INVERT_A : INVERT_B;
  other.hardHiZ();
  int32_t absBefore = driver.readPosition();
  uint16_t statusBefore = driver.readStatus();
  driver.hardStop();
  driver.move(!invert, (uint32_t)(5.0f * STEPS_PER_DEGREE));
  uint32_t start = millis();
  while (driver.isMoving() && millis() - start < 3000) delay(1);
  Serial.printf("move %c: ABS_POS %ld -> %ld  STATUS 0x%04X -> 0x%04X\n",
                isAxisA ? 'A' : 'B', (long)absBefore, (long)driver.readPosition(),
                statusBefore, driver.readStatus());
}

// 両軸の励磁を切り、STCK A / B に 1kHz、デューティ 50% の信号を 20 秒出す テスターの DC 電圧で約 1.6V になるかを見て、STCK の経路を確認する
inline void outputStckSignal() {
  motorA.hardHiZ();
  motorB.hardHiZ();
  sendText("STCK signal start (20 sec)");
  uint32_t start = millis();
  while (millis() - start < 20000) {
    digitalWrite(PIN_STCK_A, HIGH);
    digitalWrite(PIN_STCK_B, HIGH);
    delayMicroseconds(500);
    digitalWrite(PIN_STCK_A, LOW);
    digitalWrite(PIN_STCK_B, LOW);
    delayMicroseconds(500);
  }
  sendText("STCK signal end");
}

// 1 回移動して、ESP32 の位置と L6470 の ABS_POS を表示する → 移動を開始でき、2 つの位置が目標と一致したら true
inline bool moveAndCheck(int32_t targetA, int32_t targetB) {
  if (!stepper.moveTo(targetA, targetB, TEST_SPEED)) {
    sendText("  move failed");
    return false;
  }
  int32_t positionA, positionB;
  stepper.getPosition(positionA, positionB);
  int32_t absA = INVERT_A ? -motorA.readPosition() : motorA.readPosition();
  int32_t absB = INVERT_B ? -motorB.readPosition() : motorB.readPosition();
  Serial.printf("  target %ld, %ld  ESP %ld, %ld  ABS_POS %ld, %ld\n",
                (long)targetA, (long)targetB, (long)positionA, (long)positionB,
                (long)absA, (long)absB);
  return positionA == targetA && positionB == targetB && absA == targetA && absB == targetB;
}

// 2 軸同期の確認(四角形 → 対角線 → 3:1 の斜め移動で原点に戻る) ★1 回転するので、腕を外した状態で実行する
inline void runSyncTest() {
  penUp();
  motorA.resetPosition();
  motorB.resetPosition();
  stepper.setPosition(0, 0);

  const int32_t s = TEST_SIZE;
  const int32_t path[][2] = {
    {s, 0}, {s, s}, {0, s}, {0, 0},   // 四角形
    {s, s}, {0, 0},                   // 対角線(A:B = 1:1)
    {s, s / 3}, {0, 0},               // 斜め(A:B = 3:1)
  };

  bool ok = true;
  sendText("sync test start");
  for (const auto &point : path) {
    ok = moveAndCheck(point[0], point[1]) && ok;
    delay(200);
  }
  sendText(ok ? "sync test OK" : "sync test NG");
}
