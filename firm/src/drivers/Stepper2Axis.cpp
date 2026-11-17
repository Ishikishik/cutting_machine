#include "Stepper2Axis.h"

#include <esp_rom_sys.h>
#include <soc/gpio_reg.h>
#include <soc/soc.h>

#if ESP_ARDUINO_VERSION_MAJOR < 3
#error "arduino-esp32 コア 3.x が必要です"
#endif

namespace {
const uint32_t TIMER_HZ = 1000000;   // タイマーの 1 カウント = 1µs
const uint32_t MIN_PERIOD_US = 50;   // パルス周期の下限(20kHz)。割り込みの負荷を抑える
const uint32_t IDLE_PERIOD_US = 1000;
const uint32_t PULSE_WIDTH_US = 2;   // STCK の High 幅
const int HALL_CONFIRM_COUNT = 3;    // 同じ状態が何回続いたら確定するか(1ms ごとに読む)

portMUX_TYPE stepperMux = portMUX_INITIALIZER_UNLOCKED;
}  // namespace

Stepper2Axis *Stepper2Axis::instance_ = nullptr;

Stepper2Axis::Stepper2Axis(L6470 &driverA, L6470 &driverB, uint8_t stckPinA, uint8_t stckPinB,
                           bool invertA, bool invertB)
    : driverA_(driverA), driverB_(driverB), stckPinA_(stckPinA), stckPinB_(stckPinB),
      invertA_(invertA), invertB_(invertB) {}

bool Stepper2Axis::begin() {
  // GPIO_OUT_W1TS_REG で同時に動かせるのは GPIO0〜31 だけ
  if (stckPinA_ >= 32 || stckPinB_ >= 32 || stckPinA_ == stckPinB_) return false;

  pinMode(stckPinA_, OUTPUT);
  pinMode(stckPinB_, OUTPUT);
  digitalWrite(stckPinA_, LOW);
  digitalWrite(stckPinB_, LOW);
  maskA_ = 1UL << stckPinA_;
  maskB_ = 1UL << stckPinB_;

  instance_ = this;
  timer_ = timerBegin(TIMER_HZ);
  if (timer_ == nullptr) return false;
  timerAttachInterrupt(timer_, &Stepper2Axis::onTimer);
  timerAlarm(timer_, IDLE_PERIOD_US, true, 0);  // 移動していない間の割り込みは何もしない
  return true;
}

bool Stepper2Axis::startMove(int32_t targetA, int32_t targetB, float speed) {
  beginPath();
  return startSegment(targetA, targetB, speed);
}

void Stepper2Axis::beginPath() {
  preparedDirectionA_ = 0;
  preparedDirectionB_ = 0;
}

bool Stepper2Axis::startSegment(int32_t targetA, int32_t targetB, float speed) {
  if (timer_ == nullptr || running_ || speed <= 0) return false;

  float periodUs = 1000000.0f / speed;
  if (periodUs < MIN_PERIOD_US) return false;

  int32_t deltaA = targetA - positionA_;
  int32_t deltaB = targetB - positionB_;
  uint32_t stepsA = (uint32_t)abs(deltaA);
  uint32_t stepsB = (uint32_t)abs(deltaB);
  uint32_t totalTicks = max(stepsA, stepsB);
  if (totalTicks == 0) return true;

  // 動かさない軸には触らない(calibrate 中は励磁 OFF のままにしておくため)
  // 同じ向きに続けて動かす軸にも送らない(区間の間で止まらないようにするため)
  const int8_t directionA = deltaA >= 0 ? 1 : -1;
  const int8_t directionB = deltaB >= 0 ? 1 : -1;
  if (stepsA > 0 && directionA != preparedDirectionA_) {
    if (!prepareDriver(driverA_, (deltaA >= 0) != invertA_)) return false;
    preparedDirectionA_ = directionA;
  }
  if (stepsB > 0 && directionB != preparedDirectionB_) {
    if (!prepareDriver(driverB_, (deltaB >= 0) != invertB_)) return false;
    preparedDirectionB_ = directionB;
  }

  timerWrite(timer_, 0);
  timerAlarm(timer_, (uint64_t)(periodUs + 0.5f), true, 0);

  portENTER_CRITICAL(&stepperMux);
  directionA_ = deltaA >= 0 ? 1 : -1;
  directionB_ = deltaB >= 0 ? 1 : -1;
  stepsA_ = stepsA;
  stepsB_ = stepsB;
  totalTicks_ = totalTicks;
  ticksLeft_ = totalTicks;
  errorA_ = totalTicks / 2;
  errorB_ = totalTicks / 2;
  running_ = true;
  portEXIT_CRITICAL(&stepperMux);
  return true;
}

bool Stepper2Axis::moveTo(int32_t targetA, int32_t targetB, float speed) {
  if (!startMove(targetA, targetB, speed)) return false;
  waitDone();
  return true;
}

bool Stepper2Axis::isBusy() const {
  return running_;
}

void Stepper2Axis::waitDone() {
  while (running_) delay(1);
}

void Stepper2Axis::stop() {
  portENTER_CRITICAL(&stepperMux);
  running_ = false;
  portEXIT_CRITICAL(&stepperMux);
}

void Stepper2Axis::getPosition(int32_t &positionA, int32_t &positionB) const {
  portENTER_CRITICAL(&stepperMux);
  positionA = positionA_;
  positionB = positionB_;
  portEXIT_CRITICAL(&stepperMux);
}

bool Stepper2Axis::setPosition(int32_t positionA, int32_t positionB) {
  if (running_) return false;
  portENTER_CRITICAL(&stepperMux);
  positionA_ = positionA;
  positionB_ = positionB;
  portEXIT_CRITICAL(&stepperMux);
  return true;
}

bool Stepper2Axis::calibrate(const CalibrationConfig &config) {
  calibrationError_ = "none";
  calibrationFailedAxis_ = '-';
  stop();
  pinMode(config.hallPinA, INPUT_PULLUP);
  pinMode(config.hallPinB, INPUT_PULLUP);

  // A を動かす間、B は今の位置で励磁して保持する(真上に置いておく前提)
  // 自由にすると、A が下へ振れたときにリンクが伸び切って B が反対側へ倒れ、B が見つからなくなる
  driverB_.hardStop();
  if (!calibrateAxis(true, config.hallPinA, config, config.holdDegreesA)) {
    calibrationFailedAxis_ = 'A';
    return false;
  }
  if (!calibrateAxis(false, config.hallPinB, config, config.homeDegrees)) {
    calibrationFailedAxis_ = 'B';
    return false;
  }

  // B が終わったので、保持していた A を初期位置へ動かす
  int32_t homeA = (int32_t)(config.homeDegrees * config.stepsPerDegree + 0.5f);
  if (!moveAxis(true, homeA, config.moveSpeed)) {
    calibrationError_ = "move to home failed";
    calibrationFailedAxis_ = 'A';
    return false;
  }
  return true;
}

void Stepper2Axis::getCalibrationWindow(int32_t &windowA, int32_t &windowB) const {
  windowA = calibrationWindowA_;
  windowB = calibrationWindowB_;
}

bool Stepper2Axis::calibrateAxis(bool isAxisA, uint8_t hallPin, const CalibrationConfig &config,
                                 float endDegrees) {
  const int32_t margin = (int32_t)(config.marginDegrees * config.stepsPerDegree);
  const int32_t maxSearch = (int32_t)(config.maxSearchDegrees * config.stepsPerDegree);
  const int32_t maxWindow = (int32_t)(config.maxWindowDegrees * config.stepsPerDegree);
  const float speed = config.searchSpeed;
  int32_t edge;

  const char axisName = isAxisA ? 'A' : 'B';
  Serial.printf("cal %c: start pos %ld (%.1f deg)  hall %s\n", axisName,
                (long)axisPosition(isAxisA), axisPosition(isAxisA) / config.stepsPerDegree,
                digitalRead(hallPin) == LOW ? "ON" : "off");

  // 反応範囲の中から始まったら、角度が増える側へ抜ける
  if (digitalRead(hallPin) == LOW) {
    const int32_t before = axisPosition(isAxisA);
    const bool left = moveUntilHall(isAxisA, hallPin, maxWindow, false, speed, edge);
    Serial.printf("cal %c: leave hall %s  moved %.1f deg  hall %s\n", axisName,
                  left ? "OK" : "NG", (axisPosition(isAxisA) - before) / config.stepsPerDegree,
                  digitalRead(hallPin) == LOW ? "ON" : "off");
    if (!left) {
      calibrationError_ = "start: could not leave hall";
      return false;
    }
    if (!moveAxis(isAxisA, axisPosition(isAxisA) + margin, speed)) {
      calibrationError_ = "start: move failed";
      return false;
    }
  }

  // 上側の境目: 角度を減らしながら、反応した位置
  // 速く当たりをつけてから、上へ戻ってゆっくり近づき直す
  int32_t roughUpper, upperEdge;
  if (!moveUntilHall(isAxisA, hallPin, -maxSearch, true, speed, roughUpper)) {
    calibrationError_ = "upper edge not found";
    return false;
  }
  if (!refineEdge(isAxisA, hallPin, roughUpper, -1, config, upperEdge)) {
    calibrationError_ = "upper edge: refine failed";
    return false;
  }

  // 反応範囲を下側へ抜ける
  if (!moveUntilHall(isAxisA, hallPin, -maxWindow, false, speed, edge)) {
    calibrationError_ = "hall window too wide";
    return false;
  }
  if (!moveAxis(isAxisA, axisPosition(isAxisA) - margin, speed)) {
    calibrationError_ = "pass: move failed";
    return false;
  }

  // 下側の境目: 角度を増やしながら、反応した位置
  // 上側と同じく「外から入って反応した位置」を使うので、ヒステリシスの偏りが出ない
  int32_t roughLower, lowerEdge;
  if (!moveUntilHall(isAxisA, hallPin, maxWindow, true, speed, roughLower)) {
    calibrationError_ = "lower edge not found";
    return false;
  }
  if (!refineEdge(isAxisA, hallPin, roughLower, +1, config, lowerEdge)) {
    calibrationError_ = "lower edge: refine failed";
    return false;
  }

  Serial.printf("cal %c: upper edge %ld (rough %ld)  lower edge %ld (rough %ld)  window %.2f deg\n",
                axisName, (long)upperEdge, (long)roughUpper, (long)lowerEdge, (long)roughLower,
                (upperEdge - lowerEdge) / config.stepsPerDegree);

  // 2 つの境目の中央を 0 度にする
  int32_t center = (upperEdge + lowerEdge) / 2;
  // 前のキャリブレーションのあと脱調していなければ、center は 0 に近い(ばらつきは ±数マイクロステップ)
  Serial.printf("cal %c: drift since last calibration %ld microsteps (%.2f full steps)\n", axisName,
                (long)center, (float)center / (config.stepsPerDegree * 1.8f));
  int32_t window = upperEdge - lowerEdge;
  int32_t otherPosition = axisPosition(!isAxisA);
  int32_t position = axisPosition(isAxisA) - center;
  if (isAxisA) {
    calibrationWindowA_ = window;
    setPosition(position, otherPosition);
  } else {
    calibrationWindowB_ = window;
    setPosition(otherPosition, position);
  }

  int32_t end = (int32_t)(endDegrees * config.stepsPerDegree + 0.5f);
  if (!moveAxis(isAxisA, end, config.moveSpeed)) {
    calibrationError_ = "move to home failed";
    return false;
  }
  return true;
}

bool Stepper2Axis::refineEdge(bool isAxisA, uint8_t hallPin, int32_t roughEdge, int direction,
                              const CalibrationConfig &config, int32_t &edge) {
  const int32_t backoff = (int32_t)(config.backoffDegrees * config.stepsPerDegree);
  const int32_t maxWindow = (int32_t)(config.maxWindowDegrees * config.stepsPerDegree);
  const char axisName = isAxisA ? 'A' : 'B';
  const int repeat = constrain(config.fineRepeat, 1, 9);
  int32_t founds[9];
  Serial.printf("cal %c: refine %s edge:", axisName, direction < 0 ? "upper" : "lower");

  // 外へ戻ってゆっくり近づく、を repeat 回くり返し、見つかった位置の中央値をとる
  // (平均だと、ときどき出る大きく外れた 1 回に引っぱられる。中央値ならそれを無視できる)
  for (int k = 0; k < repeat; k++) {
    // 境目の外側(近づく向きと逆)へ、反応が消えるまで戻る
    // ホールセンサーにはヒステリシスがあり、消える位置は反応した位置より外側になる
    int32_t released;
    if (digitalRead(hallPin) == LOW &&
        !moveUntilHall(isAxisA, hallPin, -direction * maxWindow, false, config.searchSpeed,
                       released)) {
      Serial.printf("\ncal %c: refine: could not leave hall\n", axisName);
      return false;
    }
    // 反応が消えた位置から、さらに backoff だけ外へ出る
    if (!moveAxis(isAxisA, axisPosition(isAxisA) - direction * backoff, config.searchSpeed)) {
      Serial.printf("\ncal %c: refine: backoff move failed\n", axisName);
      return false;
    }
    delay(50);   // 止まって落ち着いてから近づく
    const int32_t distance = abs(axisPosition(isAxisA) - roughEdge) + backoff;
    int32_t found;
    if (!moveUntilHall(isAxisA, hallPin, direction * distance, true, config.fineSpeed, found)) {
      Serial.printf("\ncal %c: refine: edge not found (rough %ld, searched %.1f deg)\n", axisName,
                    (long)roughEdge, distance / config.stepsPerDegree);
      return false;
    }
    Serial.printf(" %ld", (long)found);
    founds[k] = found;
  }
  // 中央値(偶数回なら真ん中 2 つの平均)
  for (int i = 1; i < repeat; i++) {
    for (int j = i; j > 0 && founds[j - 1] > founds[j]; j--) {
      const int32_t t = founds[j]; founds[j] = founds[j - 1]; founds[j - 1] = t;
    }
  }
  edge = (repeat % 2) ? founds[repeat / 2] : (founds[repeat / 2 - 1] + founds[repeat / 2]) / 2;
  Serial.printf("  -> %ld\n", (long)edge);
  return true;
}

bool Stepper2Axis::moveUntilHall(bool isAxisA, uint8_t hallPin, int32_t delta, bool wantOn,
                                 float speed, int32_t &edge) {
  int32_t target = axisPosition(isAxisA) + delta;
  int32_t other = axisPosition(!isAxisA);
  bool started = isAxisA ? startMove(target, other, speed) : startMove(other, target, speed);
  if (!started) return false;

  int confirmCount = 0;
  while (true) {
    bool busy = isBusy();
    bool on = digitalRead(hallPin) == LOW;
    if (on == wantOn) {
      if (confirmCount == 0) edge = axisPosition(isAxisA);  // 最初に変わった位置を覚える
      confirmCount++;
      if (confirmCount >= HALL_CONFIRM_COUNT) {
        stop();
        return true;
      }
    } else {
      confirmCount = 0;
    }
    if (!busy) return false;  // 指定の範囲を動いても見つからなかった
    delay(1);
  }
}

bool Stepper2Axis::moveAxis(bool isAxisA, int32_t target, float speed) {
  int32_t other = axisPosition(!isAxisA);
  return isAxisA ? moveTo(target, other, speed) : moveTo(other, target, speed);
}

int32_t Stepper2Axis::axisPosition(bool isAxisA) const {
  int32_t positionA, positionB;
  getPosition(positionA, positionB);
  return isAxisA ? positionA : positionB;
}

void ARDUINO_ISR_ATTR Stepper2Axis::onTimer() {
  Stepper2Axis *self = instance_;
  portENTER_CRITICAL_ISR(&stepperMux);
  if (self->running_) {
    // Bresenham: 多い軸は毎回、少ない軸は比率に合わせて間引く
    uint32_t mask = 0;
    self->errorA_ -= self->stepsA_;
    if (self->errorA_ < 0) {
      self->errorA_ += self->totalTicks_;
      mask |= self->maskA_;
      self->positionA_ = self->positionA_ + self->directionA_;
    }
    self->errorB_ -= self->stepsB_;
    if (self->errorB_ < 0) {
      self->errorB_ += self->totalTicks_;
      mask |= self->maskB_;
      self->positionB_ = self->positionB_ + self->directionB_;
    }

    // 1 回の書き込みで 2 本を同時に立ち上げる
    REG_WRITE(GPIO_OUT_W1TS_REG, mask);
    esp_rom_delay_us(PULSE_WIDTH_US);
    REG_WRITE(GPIO_OUT_W1TC_REG, mask);

    self->ticksLeft_--;
    if (self->ticksLeft_ == 0) self->running_ = false;
  }
  portEXIT_CRITICAL_ISR(&stepperMux);
}

bool Stepper2Axis::prepareDriver(L6470 &driver, bool forward) {
  uint16_t status = driver.readStatus();
  if (status & L6470::STATUS_MOT_MASK) return false;      // run などで動作中
  // 移動ごとに HardStop を入れる。これがないと STCK で動かなくなることを実機で確認した
  // 励磁 OFF の軸も、これで ON に戻る
  driver.hardStop();
  driver.stepClock(forward);
  return true;
}
