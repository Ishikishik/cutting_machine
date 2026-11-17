// L6470 層: L6470 1 台分の SPI 制御
//
// 2 軸の同期はこの層では扱わない(Stepper2Axis 層の役割)。
// SPI の begin は呼び出し側で先に済ませておく。
#pragma once

#include <Arduino.h>
#include <SPI.h>

class L6470 {
 public:
  // レジスタのアドレス(setParam / getParam の reg に渡す)
  enum Reg : uint8_t {
    REG_ABS_POS   = 0x01,
    REG_EL_POS    = 0x02,   // 電気角(9 bit: 上位 2 bit がフルステップ 0〜3、下位 7 bit が 1/128 ステップ)
    REG_ACC       = 0x05,
    REG_DEC       = 0x06,
    REG_MAX_SPEED = 0x07,
    REG_KVAL_HOLD = 0x09,
    REG_KVAL_RUN  = 0x0A,
    REG_KVAL_ACC  = 0x0B,
    REG_KVAL_DEC  = 0x0C,
    REG_STEP_MODE = 0x16,
    REG_CONFIG    = 0x18,
    REG_STATUS    = 0x19,
  };

  // STATUS レジスタのビット(readStatus / clearStatus の戻り値に使う)
  static constexpr uint16_t STATUS_HIZ       = 0x0001;  // 1 = 励磁 OFF
  static constexpr uint16_t STATUS_MOT_MASK  = 0x0060;  // 0 = 停止中(STCK で動かしている間も 0)
  static constexpr uint16_t STATUS_OCD_N     = 0x1000;  // 0 = 過電流を検出(負論理)
  static constexpr uint16_t STATUS_THSD_N    = 0x0800;  // 0 = 過熱で停止(負論理)
  static constexpr uint16_t STATUS_UVLO_N    = 0x0200;  // 0 = 電圧低下を検出(負論理)
  static constexpr uint16_t STATUS_SCK_MOD   = 0x8000;  // 1 = ステップクロックモード

  // begin に渡す初期設定
  struct Config {
    uint8_t stepSel;        // マイクロステップ: 0=フル, 1=1/2, 2=1/4, 3=1/8, 4=1/16, 5=1/32, 6=1/64, 7=1/128
    uint8_t kvalHold;       // 停止中の電圧(電源電圧 × 値 / 256)
    uint8_t kvalRun;        // 定速中の電圧
    uint8_t kvalAcc;        // 加速中の電圧
    uint8_t kvalDec;        // 減速中の電圧
    uint16_t maxSpeedReg;   // MAX_SPEED レジスタの生の値(1 あたり約 15.25 フルステップ/秒)
    uint16_t accReg;        // ACC レジスタの生の値(1 あたり約 14.55 フルステップ/秒^2)
    uint16_t decReg;        // DEC レジスタの生の値(単位は ACC と同じ)
  };

  // 使う SPI バスと CS ピンを記憶する(まだ通信はしない)
  L6470(SPIClass &spi, uint8_t csPin);

  // リセット、通信確認、設定の書き込みを行い、現在位置で励磁する → リセット後の CONFIG が 0x2E88 なら true(false なら配線・電源を疑う)
  bool begin(const Config &config);

  // リセット後に読んだ CONFIG の値を返す(不具合の調査用) → CONFIG の値
  uint16_t configValue() const { return configValue_; }

  // レジスタに書き込む(レジスタごとの長さは自動で判断する)
  void setParam(uint8_t reg, uint32_t value);

  // レジスタを読み出す → レジスタの値
  uint32_t getParam(uint8_t reg);

  // STATUS をエラーフラグを消さずに読む(普段の確認用) → STATUS の値
  uint16_t readStatus();

  // STATUS を読み、エラーフラグも解除する(GetStatus コマンド) → 解除する前の STATUS の値
  uint16_t clearStatus();

  // ドライバーが自分で回っているかを調べる → run や減速の途中なら true(STCK で動かしている間は false)
  bool isMoving();

  // ドライバー自身の加減速で、止めるまで一定速で回す
  void run(bool forward, float fullStepsPerSec);

  // ドライバー自身の加減速で、指定量だけ動かす
  void move(bool forward, uint32_t microsteps);

  // 設定した減速度で止める。励磁は続く
  void softStop();

  // 減速せずすぐに止める。励磁は続く
  void hardStop();

  // すぐに止めて励磁を切る(手で軸を回せるようになる)
  void hardHiZ();

  // ステップクロックモードに入り、STCK パルスで進む向きを決める 停止中にだけ送れる。動作中に送ると無視される
  void stepClock(bool forward);

  // 現在位置を 0 にする(ABS_POS を消す)
  void resetPosition();

  // 現在位置を読む → ABS_POS(マイクロステップ単位。22 bit を符号付きに直した値)
  int32_t readPosition();

 private:
  // 1 バイト送受信する(L6470 は 1 バイトごとに CS の上げ下げが必要) → 受け取ったバイト
  uint8_t transfer(uint8_t value);

  // レジスタの長さを返す → バイト数
  static int regBytes(uint8_t reg);

  SPIClass &spi_;
  uint8_t csPin_;
  uint16_t configValue_ = 0;
};
