// Web Serial と USB シリアル共通の通信(1 行 = 1 メッセージ、改行 '\n' 区切り)
#pragma once

#include <Arduino.h>

inline String rx;

// シリアルで x を受けたら true(画面のタスクが受けて、動作のタスクが見る)。止める処理が終わったら戻す
inline volatile bool serialStopRequested = false;

// 文字列を 1 行送る(末尾に改行を付ける)
inline void sendText(const String &text) {
  Serial.println(text);
}

// 受信した文字をためて、1 行そろったら取り出す(待たずにすぐ戻る) → 1 行そろったら true
inline bool receiveText(String &out) {
  while (Serial.available()) {
    char c = Serial.read();
    if (c == '\n' || c == '\r') {   // 改行が CR だけのターミナルでも 1 行になるようにする
      if (rx.length() == 0) continue;
      out = rx;
      rx = "";
      return true;
    }
    rx += c;
  }
  return false;
}
