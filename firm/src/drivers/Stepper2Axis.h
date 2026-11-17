// Stepper 層: 2 台の L6470 を STCK パルスで同期して動かす
//
// タイマー割り込みの中で 2 軸分のパルスを判定し、同じレジスタ書き込みで同時に出す。
// 位置の単位はすべてマイクロステップで、+ が図の θL、θR が増える向き。
// calibrate の後は、位置 0 が角度 0 度になる。今は一定速のみで、加減速はない。
// 加減速がないので、高速での起動は脱調しやすい(まず低速で試す)。
//
// arduino-esp32 コア 3.x のタイマー API を使う。
#pragma once

#include <Arduino.h>
#include "L6470.h"

class Stepper2Axis {
 public:
  // calibrate に渡す設定
  struct CalibrationConfig {
    uint8_t hallPinA;         // A 側のホールセンサー(磁石が近いと Low)
    uint8_t hallPinB;         // B 側のホールセンサー
    float stepsPerDegree;     // 1 度あたりのマイクロステップ数
    float searchSpeed;        // 境目を探す速さ(マイクロステップ/秒)
    float moveSpeed;          // 初期位置へ移動する速さ(マイクロステップ/秒)
    float holdDegreesA;       // B のキャリブレーション中に A を保持する角度(度)
    float homeDegrees;        // 最後に両軸が止まる初期位置の角度(度)
    float maxSearchDegrees;   // 最初の境目を探す最大の移動量(度)
    float maxWindowDegrees;   // ホールセンサーが反応する幅の上限(度)
    float marginDegrees;      // 反応範囲を抜けてから余分に進む量(度)
    float fineSpeed;          // 境目へゆっくり近づき直す速さ(マイクロステップ/秒)
    float backoffDegrees;     // 近づき直す前に、境目から外へ戻る量(度)
    int fineRepeat;           // ゆっくり近づき直す回数(見つかった位置を平均する)
  };

  // 使うドライバーと STCK ピンを記憶する(まだ動かさない)
  Stepper2Axis(L6470 &driverA, L6470 &driverB, uint8_t stckPinA, uint8_t stckPinB,
               bool invertA, bool invertB);

  // STCK ピンとタイマー割り込みを準備する → 準備できたら true(ピン番号が不正、タイマーを確保できないときは false)
  bool begin();

  // 指定位置への移動を始めて、すぐに戻る(移動は割り込みで進む) 移動中にセンサーを見たいとき(キャリブレーションなど)に使う → 開始できたら true。移動中、速さが範囲外、L6470 が動作中のときは false 移動量が 0 の軸には何も送らない(励磁 OFF の軸はそのまま)
  bool startMove(int32_t targetA, int32_t targetB, float speed);

  // 点をつないで動かす移動の準備をする。startSegment の前に 1 回呼ぶ
  void beginPath();

  // 前の区間に続けて次の区間を始める。向きが変わる軸にだけ SPI を送るので、 区間の間でほとんど止まらない。前の区間が終わってから呼ぶ → startMove と同じ
  bool startSegment(int32_t targetA, int32_t targetB, float speed);

  // 指定位置へ移動し、終わるまで待つ → startMove と同じ
  bool moveTo(int32_t targetA, int32_t targetB, float speed);

  // 移動中かどうかを返す → 移動中なら true
  bool isBusy() const;

  // 移動が終わるまで待つ
  void waitDone();

  // パルスをすぐに止める(減速しない)。位置は止めた時点の値が残る センサーが反応したときなどに使う
  void stop();

  // 現在位置を読む
  void getPosition(int32_t &positionA, int32_t &positionB) const;

  // 現在位置の値を書き換える(実際には動かない) キャリブレーションで原点を決めたときに使う。移動中は false を返す → 書き換えられたら true
  bool setPosition(int32_t positionA, int32_t positionB);

  // A、B の順に原点を出し、最後に両方を初期位置へ動かす A の間は B の励磁を切る。B の間は A を holdDegreesA で保持する ホールの両側の境目の中央を 0 度とする → 成功なら true。失敗すると動きを止め、理由は calibrationError で読める
  bool calibrate(const CalibrationConfig &config);

  // calibrate が失敗した理由を返す → 理由の文字列。失敗していなければ "none"
  const char *calibrationError() const { return calibrationError_; }

  // calibrate が失敗した軸を返す → 'A' または 'B'。失敗していなければ '-'
  char calibrationFailedAxis() const { return calibrationFailedAxis_; }

  // calibrate で測ったホールセンサーの反応幅を読む
  void getCalibrationWindow(int32_t &windowA, int32_t &windowB) const;

 private:
  // 1 軸の原点を出して指定の角度へ動かす。もう片方の軸には触らない → 成功なら true
  bool calibrateAxis(bool isAxisA, uint8_t hallPin, const CalibrationConfig &config,
                     float endDegrees);

  // 速く見つけた境目の外側へ少し戻り、ゆっくり近づき直して、境目の正確な位置を求める config.fineRepeat 回くり返し、見つかった位置の平均を境目とする → 見つかれば true
  bool refineEdge(bool isAxisA, uint8_t hallPin, int32_t roughEdge, int direction,
                  const CalibrationConfig &config, int32_t &edge);

  // 1 軸を動かし、ホールセンサーが指定の状態になった位置で止める → delta の範囲で見つかれば true
  bool moveUntilHall(bool isAxisA, uint8_t hallPin, int32_t delta, bool wantOn, float speed,
                     int32_t &edge);

  // 1 軸だけを移動し、終わるまで待つ → 移動できたら true
  bool moveAxis(bool isAxisA, int32_t target, float speed);

  // 1 軸の現在位置を読む → 現在位置(マイクロステップ)
  int32_t axisPosition(bool isAxisA) const;

  // タイマーが一定周期で呼ぶ割り込み。1 周期分のパルスを出す
  static void onTimer();

  // 移動の直前に HardStop で状態をそろえて励磁し、向きを設定する → 設定できたら true。ドライバーが動作中なら false
  static bool prepareDriver(L6470 &driver, bool forward);

  static Stepper2Axis *instance_;  // 割り込みから参照する本体

  L6470 &driverA_;
  L6470 &driverB_;
  uint8_t stckPinA_;
  uint8_t stckPinB_;
  bool invertA_;
  bool invertB_;
  const char *calibrationError_ = "none";
  char calibrationFailedAxis_ = '-';
  int32_t calibrationWindowA_ = 0;
  int32_t calibrationWindowB_ = 0;
  uint32_t maskA_ = 0;  // STCK A のレジスタ上のビット
  uint32_t maskB_ = 0;  // STCK B のレジスタ上のビット
  hw_timer_t *timer_ = nullptr;

  // ---- 割り込みと共有する値 ----
  volatile bool running_ = false;
  volatile int32_t positionA_ = 0;
  volatile int32_t positionB_ = 0;
  int8_t preparedDirectionA_ = 0;   // L6470 に設定済みの向き(0 = 未設定)
  int8_t preparedDirectionB_ = 0;
  int32_t directionA_ = 1;   // 1 パルスで位置が変わる量(+1 または -1)
  int32_t directionB_ = 1;
  uint32_t stepsA_ = 0;      // この移動で A に出すパルス数
  uint32_t stepsB_ = 0;      // この移動で B に出すパルス数
  uint32_t totalTicks_ = 0;  // この移動の周期数(多い軸のパルス数)
  uint32_t ticksLeft_ = 0;   // 残りの周期数
  int32_t errorA_ = 0;       // Bresenham の誤差
  int32_t errorB_ = 0;
};
