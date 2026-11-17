// モーターの設定と初期化、キャリブレーションの実行
#pragma once

#include <Arduino.h>
#include "L6470.h"
#include "Stepper2Axis.h"
#include <SPI.h>
#include "../comm/SerialLink.h"
#include "../motion/Kinematics.h"
#include "../motion/Correction.h"
#include "Pen.h"
#include "../config/Tuning.h"
#include "../config/PlotterConfig.h"
#include <Preferences.h>

// ---- 電気角の基準(線の波の補正のため) ----
// 線の波は、モーターの電気角(4 フルステップ = 7.2 度で 1 周)で決まるむらで起きる。波の補正は角度 θ から位相を計算するので、
// 「θ = 0 のときの電気角」が毎回同じでないと、補正の山と実際の山がずれて消し残る。
// ホールセンサーでの原点出しは ±数マイクロステップばらつくので、原点出しのあとに L6470 の電気角(EL_POS)を読み、
// 「位置 0 での電気角」が前に覚えた値(NVS)と同じになるように、位置を数マイクロステップだけ付け直す。
// 最初の 1 回(または elref のあと)は、その回の値を基準として覚える
static const int32_t EL_PERIOD = 4 * (int32_t)MICROSTEPS;   // 電気角 1 周のマイクロステップ数
inline int32_t elRefA = -1, elRefB = -1;                    // 覚えている「位置 0 での電気角」(-1 = まだない)
inline bool elRefLoaded = false;

inline void elRefLoad() {
  if (elRefLoaded) return;
  Preferences prefs;
  if (prefs.begin("elref", true)) {
    elRefA = prefs.getInt("a", -1);
    elRefB = prefs.getInt("b", -1);
    prefs.end();
  }
  elRefLoaded = true;
}

inline void elRefSave() {
  Preferences prefs;
  if (prefs.begin("elref", false)) {
    prefs.putInt("a", elRefA);
    prefs.putInt("b", elRefB);
    prefs.end();
  }
}

// 今の電気角と位置から、「位置 0 での電気角」を求める → 0〜EL_PERIOD-1(マイクロステップ)
// 位置が増える向きは、invert でなければ L6470 の正転(電気角が増える向き)
inline int32_t electricalAtZero(L6470 &driver, int32_t position, bool invert) {
  const int32_t el = (int32_t)(driver.getParam(L6470::REG_EL_POS) & 0x1FF) / (128 / (int32_t)MICROSTEPS);
  const int32_t dir = invert ? -1 : 1;
  int32_t z = (el - dir * position) % EL_PERIOD;
  if (z < 0) z += EL_PERIOD;
  return z;
}

// Plotter.h はこのファイルを読み込むので、ここでは読み込まずに使う関数だけ宣言する(循環を避ける)
inline void plotterSetCalibrated(bool done);
inline bool plotterGetPosition(float &x, float &y);
inline bool plotterTravelTo(float x, float y, float speed);
inline void plotterClearStop();
inline const char *plotterError();
inline void motorsInit();   // 定義はこの下

// マイクロステップの分割数を L6470 の STEP_SEL の値にする → STEP_SEL(0 = フル 〜 7 = 1/128)
constexpr uint8_t stepSelFor(uint32_t microsteps) {
  return microsteps <= 1 ? 0 : 1 + stepSelFor(microsteps / 2);
}

static const L6470::Config MOTOR_CONFIG = {
  stepSelFor(MICROSTEPS),   // stepSel(MICROSTEPS から決める)
  // STCK で動かしている間、L6470 は「停止中」扱いなので、効くのは kvalHold
  // 0x30 → 0x60 で線のうねりが約半分になった(0x80 では変わらず)。発熱に注意
  KVAL_BASE,  // kvalHold
  KVAL_BASE,  // kvalRun
  KVAL_BASE,  // kvalAcc
  KVAL_BASE,  // kvalDec
  0x41,  // maxSpeedReg: 約 990 フルステップ/秒
  0x8A,  // accReg: 約 2000 フルステップ/秒^2
  0x8A,  // decReg
};

static const Stepper2Axis::CalibrationConfig CALIBRATION = {
  PIN_HALL1, PIN_HALL2, STEPS_PER_DEGREE, CAL_SEARCH_SPEED, CAL_MOVE_SPEED,
  CAL_HOLD_DEGREES_A, CAL_HOME_DEGREES, CAL_MAX_SEARCH_DEG, CAL_MAX_WINDOW_DEG, CAL_MARGIN_DEG,
  CAL_FINE_SPEED, CAL_BACKOFF_DEG, CAL_FINE_REPEAT,
};

inline SPIClass motorSPI(HSPI);   // ESP32-S3 では HSPI = SPI3
inline L6470 motorA(motorSPI, PIN_L6470_CS_A);   // 図の左腕
inline L6470 motorB(motorSPI, PIN_L6470_CS_B);   // 図の右腕
inline Stepper2Axis stepper(motorA, motorB, PIN_STCK_A, PIN_STCK_B, INVERT_A, INVERT_B);

inline bool stepperReady = false;
inline bool ready = false;

// SPI と STCK を準備し、両方の L6470 を初期化する。setup で 1 回呼ぶ
inline void motorsBegin() {
  // 片方の初期化中にもう片方が反応しないよう、先に両方の CS を High にする
  pinMode(PIN_L6470_CS_A, OUTPUT);
  pinMode(PIN_L6470_CS_B, OUTPUT);
  digitalWrite(PIN_L6470_CS_A, HIGH);
  digitalWrite(PIN_L6470_CS_B, HIGH);
  delay(10);

  motorSPI.begin(PIN_SPI3_SCK, PIN_SPI3_MISO, PIN_SPI3_MOSI, -1);
  stepperReady = stepper.begin();
  Serial.printf("stepper: %s\n", stepperReady ? "OK" : "NG");
  motorsInit();
}

// 両方の L6470 を初期化し直して、結果を送る。位置の情報は失われる 12V を後から入れたときに使う
inline void motorsInit() {
  bool okA = motorA.begin(MOTOR_CONFIG);
  bool okB = motorB.begin(MOTOR_CONFIG);
  Serial.printf("motor A: CONFIG=0x%04X %s\n", motorA.configValue(), okA ? "OK" : "NG");
  Serial.printf("motor B: CONFIG=0x%04X %s\n", motorB.configValue(), okB ? "OK" : "NG");
  ready = okA && okB && stepperReady;
}

// 両方の L6470 と通信できる状態かを返す → 動かせる状態なら true
inline bool motorsReady() {
  return ready;
}

// 動かす前に呼ぶ。L6470 が使えない状態なら初期化し直す(i と同じ。12V を後から入れたとき用) → 動かせるなら true
inline bool motorsEnsure() {
  if (!ready) motorsInit();
  if (!ready) sendText("not ready (12V?)");
  return ready;
}

// ---- 待機中の励磁 OFF ----
// 止まったまま電流を流すとモーターが鳴るので、動作が終わって MOTOR_IDLE_OFF_MS たったら励磁を切る
// 位置(ステップ数)とキャリブレーションはそのまま残す。手で腕を動かしたらキャリブレーションし直す
const uint32_t MOTOR_IDLE_OFF_MS = 1500;
inline bool motorsSleeping = true;     // 励磁 OFF 中
inline bool motorsIdleArmed = false;   // 待機の時間を数えている
inline uint32_t motorsIdleSince = 0;

// 動かす前に呼ぶ。両軸を今の位置で励磁 ON にする(動かさない軸が引きずられないように)
inline void motorsWake() {
  if (!ready) return;
  motorA.hardStop();   // HardStop で HiZ から抜けて、今の位置で保持する
  motorB.hardStop();
  motorsSleeping = false;
  delay(5);
}

// 何か操作をしたあとに呼ぶ。ここから待機の時間を数える
inline void motorsActivity() {
  motorsIdleSince = millis();
  motorsIdleArmed = true;
}

// loop で毎回呼ぶ。待機が続いたら励磁を切る
inline void motorsIdleService() {
  if (!motorsIdleArmed || !ready || stepper.isBusy() || millis() - motorsIdleSince < MOTOR_IDLE_OFF_MS) return;
  motorsIdleArmed = false;
  motorA.hardHiZ();   // どの操作で ON になったかに関係なく切る
  motorB.hardHiZ();
  motorsSleeping = true;
}

// 両軸の励磁を切る
inline void motorsRelease() {
  motorA.hardHiZ();
  motorB.hardHiZ();
  motorsSleeping = true;
  motorsIdleArmed = false;
  sendText("HardHiZ (motors released)");
}

// 原点出しのあと: 「位置 0 での電気角」が基準と同じになるように、位置を付け直す(基準がなければ覚える)
inline void snapToElectricalReference() {
  elRefLoad();
  int32_t pa, pb;
  stepper.getPosition(pa, pb);
  const int32_t za = electricalAtZero(motorA, pa, INVERT_A), zb = electricalAtZero(motorB, pb, INVERT_B);
  bool learned = false;
  auto shiftOf = [&](int32_t z, int32_t &ref) -> int32_t {
    if (ref < 0) { ref = z; learned = true; return 0; }
    int32_t d = ((z - ref) % EL_PERIOD + EL_PERIOD) % EL_PERIOD;
    if (d >= EL_PERIOD / 2) d -= EL_PERIOD;   // -2 〜 +2 フルステップの範囲で一番近いもの
    return d;
  };
  const int32_t da = shiftOf(za, elRefA), db = shiftOf(zb, elRefB);
  if (learned) {
    elRefSave();
    Serial.printf("electrical ref: learned A=%ld B=%ld\n", (long)elRefA, (long)elRefB);
  }
  stepper.setPosition(pa + (INVERT_A ? -da : da), pb + (INVERT_B ? -db : db));
  Serial.printf("electrical ref: shift A %ld, B %ld microsteps%s\n", (long)da, (long)db,
                (abs(da) > 16 || abs(db) > 16) ? "  (large: sensor or magnet moved? send elref to relearn)" : "");
}

// 今の「位置 0 での電気角」を表示する(腕を動かしても変わらなければ、向きの扱いが合っている)
inline void reportElectrical() {
  elRefLoad();
  int32_t pa, pb;
  stepper.getPosition(pa, pb);
  Serial.printf("electrical at zero: A=%ld (ref %ld)  B=%ld (ref %ld)  [0..%ld]\n",
                (long)electricalAtZero(motorA, pa, INVERT_A), (long)elRefA,
                (long)electricalAtZero(motorB, pb, INVERT_B), (long)elRefB, (long)(EL_PERIOD - 1));
}

// キャリブレーションを実行し、結果を送る 位置が分かっていれば、先に開始の姿勢(A、B とも真上)へ移動してから始める → 成功したら true
inline bool runCalibration(bool force = false) {
  penUp();  // 腕を動かす前に必ずペンを上げる
  sendText("calibration start");

  // 位置が分かっていれば、先に A、B とも保持の角度(真上)の姿勢へ移動してから始める
  // 分からなければ、右の腕(B)を手で真上に向けてあることを前提にする
  float x, y, poseX, poseY;
  if (plotterGetPosition(x, y) &&
      forwardKinematics(CAL_HOLD_DEGREES_A, CAL_HOLD_DEGREES_B, poseX, poseY)) {
    correctionRemove(poseX, poseY, poseX, poseY);   // 補正をかけたあとにこの角度になる位置
    plotterClearStop();
    if (plotterTravelTo(poseX, poseY, tuning.travelSpeed)) sendText("moved to start pose");
    else Serial.printf("could not move to start pose: %s\n", plotterError());
  } else if (!force) {
    // 位置が分からないまま始めると、B が横向き(待機位置など)のとき、A が下へ回れずに失敗する
    sendText("calibration: position unknown. point right arm (B) straight up by hand, then send cf");
    return false;
  } else {
    sendText("position unknown: assuming right arm (B) points straight up");
  }
  plotterSetCalibrated(false);
  if (!stepper.calibrate(CALIBRATION)) {
    Serial.printf("calibration NG: axis %c: %s\n", stepper.calibrationFailedAxis(),
                  stepper.calibrationError());
    return false;
  }
  int32_t windowA, windowB, positionA, positionB;
  stepper.getCalibrationWindow(windowA, windowB);
  stepper.getPosition(positionA, positionB);
  Serial.printf("calibration OK: hall window A=%.1f deg  B=%.1f deg  position %ld, %ld\n",
                windowA / STEPS_PER_DEGREE, windowB / STEPS_PER_DEGREE,
                (long)positionA, (long)positionB);
  snapToElectricalReference();
  plotterSetCalibrated(true);
  return true;
}
