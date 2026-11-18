// ボタンとジョイスティックの入力(チャタリング除去、上下は押し続けると繰り返す)
// ジョイスティックの左は壊れている(GPIO6 が押していなくても LOW になる)ので読まない。
// 代わりに右の長押しで「一番左の項目へ戻る」(Key::Home)。右は離したときに右として扱う
#pragma once

#include <Arduino.h>
#include "../config/PlotterConfig.h"

enum class Key : uint8_t { None, Up, Down, Left, Right, Center, Back, Stop, Home };

struct KeyState {
  uint8_t pin;
  Key key;
  const char *name;
  bool repeat;        // 押し続けたときに繰り返すか
  bool longToHome;    // 長押しで Key::Home を出す(短く押したときは、離したときに key を出す)
  bool down;          // チャタリングを除いた状態(true = 押されている)
  bool raw;
  uint32_t changedAt;
  uint32_t nextRepeat;
  uint32_t pressedAt;
  bool armed;         // 離れている状態から押されたことがある(押されたままのピンを、押した扱いにしない)
  bool longFired;     // 長押しの Key::Home を出した
};

inline KeyState keys[] = {
  {PIN_JOY_UP, Key::Up, "up", true, false},
  {PIN_JOY_DOWN, Key::Down, "down", true, false},
  {PIN_JOY_RIGHT, Key::Right, "right", false, true},   // 短く押すと右、長押しで一番左へ
  {PIN_JOY_CENTER, Key::Center, "center", false, false},
  {PIN_BTN1, Key::Back, "back", false, false},    // 回路図の BACK
  {PIN_BTN2, Key::Stop, "stop", false, false},    // ブートボタンと兼用
};

const uint32_t KEY_DEBOUNCE_MS = 40;       // 20 → 40(一覧で 1 回押しただけなのに 2 つ進むことがあった)
const uint32_t KEY_REPEAT_DELAY_MS = 600;   // 押し続けて繰り返し始めるまで。400 → 600(少し長く押しただけで 2 つ進まないように)
const uint32_t KEY_REPEAT_MS = 120;
const uint32_t KEY_LONG_MS = 600;   // これ以上押し続けたら長押し

// 今の状態を、押した扱いにせずに取り込む(長い動作のあとに呼ぶ)
inline void buttonsSync() {
  for (auto &k : keys) {
    k.raw = k.down = digitalRead(k.pin) == LOW;
    k.changedAt = millis();
    k.armed = false;   // 今押されているピンは、一度離れるまで何もしない
    k.longFired = false;
  }
}

// 各ボタンのピンの今の状態を表示する(1 = 離れている、0 = 押されている)。押していないのに 0 なら、配線かスイッチの不良
inline void buttonsReport() {
  String line = "keys:";
  for (const auto &k : keys) line += " " + String(k.name) + "(GPIO" + String(k.pin) + ")=" + String(digitalRead(k.pin) == LOW ? 0 : 1);
  line += "  (left GPIO" + String(PIN_JOY_LEFT) + " is not used)";
  Serial.println(line);
}

inline void buttonsBegin() {
  for (auto &k : keys) pinMode(k.pin, INPUT_PULLUP);
  delay(5);
  buttonsReport();   // 起動時に押されたままのピンがないか確かめる
  buttonsSync();
}

// ボタンを読んで、押された(または繰り返しの)キーを 1 つ返す → なければ Key::None
inline Key buttonsPoll() {
  const uint32_t now = millis();
  for (auto &k : keys) {
    const bool raw = digitalRead(k.pin) == LOW;
    if (raw != k.raw) { k.raw = raw; k.changedAt = now; }
    if (raw != k.down && now - k.changedAt >= KEY_DEBOUNCE_MS) {
      k.down = raw;
      if (raw) {                       // 押した
        k.armed = true;
        k.longFired = false;
        k.pressedAt = now;
        k.nextRepeat = now + KEY_REPEAT_DELAY_MS;
        if (!k.longToHome) return k.key;
      } else if (k.longToHome && k.armed && !k.longFired) {   // 長押しにならずに離した
        k.armed = false;
        return k.key;
      }
    }
    if (k.down && k.armed && k.longToHome && !k.longFired && now - k.pressedAt >= KEY_LONG_MS) {
      k.longFired = true;
      return Key::Home;
    }
    if (k.down && k.armed && k.repeat && (int32_t)(now - k.nextRepeat) >= 0) {
      k.nextRepeat = now + KEY_REPEAT_MS;
      return k.key;
    }
  }
  return Key::None;
}

// 今押されているかを直接読む(描画中など、ループが回らないときに使う)
inline bool keyHeld(uint8_t pin) {
  return digitalRead(pin) == LOW;
}
