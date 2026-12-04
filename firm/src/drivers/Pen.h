// ペン上下のソレノイド(MOSFET MTN2306AN3 で駆動)
// ソレノイド ON でペンが上がり、OFF で自重で下がる
// 上げるときはピーク&ホールド: 最初の PEN_PULL_MS は PEN_PULL_V で引き込み、そのあとは
// PEN_HOLD_V に下げて保持する(発熱と音を減らす)。電圧は 12V を PWM で下げて作る
#pragma once

#include <Arduino.h>
#include "../comm/SerialLink.h"
#include "../config/PlotterConfig.h"
#include "../config/Tuning.h"

inline void penUp();   // 定義はこの下

static const uint8_t PWM_BITS = 10;                   // デューティの分解能(25kHz なら 11 bit まで使える)
// LEDC のチャンネル。チャンネルは 2 つずつ同じタイマーを使う(0・1 がタイマー 0、2・3 がタイマー 1 …)。
// LCD のバックライト(LovyanGFX)は空いている一番小さいチャンネル(0)を使うので、ペンは 2 にして
// タイマーを分ける。同じタイマーだと、バックライトの設定(44.1kHz、8 bit)でペンの PWM が変わってしまう
static const uint8_t PEN_LEDC_CHANNEL = 2;
static const uint32_t PWM_FULL = 1UL << PWM_BITS;     // この値で常に High(デューティ 100%)

inline bool isDown = false;
inline uint32_t penWaitMs = 0;    // ペンの上げ下げで待った時間の合計 [ms](描画の時間の内訳用。SdPlot が 0 に戻す)
inline uint32_t penMoves = 0;     // ペンを下ろした回数
inline uint32_t lastPullMs = 0;   // 最後に引き込んだ時刻(保持が長く続くと、振動でペンが落ちていることがある)
inline float pullVolts = PEN_PULL_V;
inline float holdVolts = PEN_HOLD_V;
// ペンが上がりにくい所(紙の右側)にいるか → true なら強く引き込む。位置は motion/Plotter.h が知っているので、main で入れる
inline bool (*penStrongHere)() = nullptr;

// 平均の電圧を PWM の値にする → ledcWrite に渡す値
inline uint32_t voltsToValue(float volts) {
  volts = constrain(volts, 0.0f, min(PEN_MAX_V, PEN_SUPPLY_V));
  return (uint32_t)(volts / PEN_SUPPLY_V * PWM_FULL + 0.5f);
}

// PWM を準備し、ペンを上げた状態にする
inline void penBegin() {
  const bool ok = ledcAttachChannel(PIN_PEN, PEN_PWM_HZ, PWM_BITS, PEN_LEDC_CHANNEL);
  Serial.printf("pen PWM: %s (%lu Hz, %u bit)\n", ok ? "OK" : "NG", (unsigned long)PEN_PWM_HZ, PWM_BITS);
  isDown = true;   // 起動直後は OFF(下がっている)とみなして、penUp で引き込む
  penUp();
}

// ペンを下げて(ソレノイド OFF)、動き終わるまで待つ
inline void penDown() {
  ledcWrite(PIN_PEN, 0);
  isDown = true;
  delay(tuning.penDownMs);
  penWaitMs += tuning.penDownMs;
  penMoves++;
}

// ペンを上げて(全開で引き込んでから保持)、動き終わるまで待つ
inline void penUp() {
  // 「上がっているはず」でも、保持が弱くて落ちていることがあるので、毎回引き込み直す
  // 紙の右側では上がりにくいので、強く長く引き込む(tuning.strongX)
  const bool strong = penStrongHere && penStrongHere();
  const float v = strong ? max(pullVolts, tuning.strongV) : pullVolts;
  const uint32_t ms = strong ? max(tuning.penPullMs, tuning.strongMs) : tuning.penPullMs;
  ledcWrite(PIN_PEN, voltsToValue(v));   // 定格より少し高い電圧で引き込む
  delay(ms);
  ledcWrite(PIN_PEN, voltsToValue(holdVolts));     // 電圧を下げて保持する
  isDown = false;
  delay(tuning.penUpMs);
  penWaitMs += ms + tuning.penUpMs;
  lastPullMs = millis();
}

// 強く・長く引き込んでペンを上げる(ぬぐったあとなど、普段の引き込みでは上がりきらないとき)
// pullV [V] で pullMs [ms] 引き込んでから、保持の電圧に下げる
inline void penUpStrong(float pullV, uint32_t pullMs) {
  ledcWrite(PIN_PEN, voltsToValue(pullV));
  delay(pullMs);
  ledcWrite(PIN_PEN, voltsToValue(holdVolts));
  isDown = false;
  delay(tuning.penUpMs);
  penWaitMs += pullMs + tuning.penUpMs;
  lastPullMs = millis();
}

// ペンを上げたまま移動する前に呼ぶ。保持が PEN_REFRESH_MS より長く続いていたら、引き込み直す
// (キャリブレーションのあいだ保持だけで上げていて、振動でペンが落ち、開始点までの移動で線を引いていた)
static const uint32_t PEN_REFRESH_MS = 3000;
inline void penRefresh() {
  if (!isDown && millis() - lastPullMs > PEN_REFRESH_MS) penUp();
}

// ペンが下がっているかを返す → 下がっていれば true
inline bool penIsDown() {
  return isDown;
}

// 保持の電圧を変える(保持できる最小の値を探す調整用。再起動で元に戻る) ペンが上がっていれば、すぐに反映する
inline void penSetHoldVolts(float volts) {
  holdVolts = constrain(volts, 0.3f, PEN_MAX_V);
  if (!isDown) ledcWrite(PIN_PEN, voltsToValue(holdVolts));
  Serial.printf("pen hold %.2f V (%.2f A)\n", holdVolts, holdVolts / PEN_COIL_OHM);
}

// 引き込むときの電圧を変える(調整用。再起動で元に戻る)。次の u から使う
inline void penSetPullVolts(float volts) {
  pullVolts = constrain(volts, 1.0f, PEN_MAX_V);
  Serial.printf("pen pull %.2f V (%.2f A) for %lu ms. try: d, u\n", pullVolts,
                pullVolts / PEN_COIL_OHM, (unsigned long)PEN_PULL_MS);
}

// 指定の時間だけ待つ。途中で x の受信か BTN2 があれば止める → 止める操作があれば true
inline bool waitOrStop(uint32_t ms) {
  uint32_t start = millis();
  while (millis() - start < ms) {
    if (digitalRead(PIN_BTN2) == LOW || serialStopRequested) return true;
    delay(1);
  }
  return false;
}

// ペンの上げ下げを繰り返して動作を確認する。最後は上げた状態で終わる x を送るか BTN2 を押すと途中で止まる
inline void penTest(int count, uint32_t holdMs) {
  count = constrain(count, 1, 50);
  Serial.printf("pen test: %d times, hold %lu ms (x to stop)\n", count, (unsigned long)holdMs);
  bool stopped = false;
  for (int i = 0; i < count && !stopped; i++) {
    Serial.printf("  %d/%d\n", i + 1, count);
    penDown();
    stopped = waitOrStop(holdMs);
    penUp();
    if (!stopped) stopped = waitOrStop(holdMs);
  }
  penUp();
  sendText(stopped ? "pen test stopped" : "pen test done");
}

// PWM を使わず、ゲートのピンを直接 High / Low にする(故障の切り分け用。再起動で元に戻る)
inline void penRaw(bool on) {
  ledcDetach(PIN_PEN);
  pinMode(PIN_PEN, OUTPUT);
  digitalWrite(PIN_PEN, on ? HIGH : LOW);
  isDown = !on;
  Serial.printf("pen raw: GPIO%d = %s (PWM off. reboot to restore)\n", PIN_PEN, on ? "HIGH" : "LOW");
}
