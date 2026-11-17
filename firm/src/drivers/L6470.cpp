#include "L6470.h"

namespace {
const uint32_t SPI_HZ = 4000000;          // L6470 の上限は 5MHz
const uint16_t CONFIG_RESET_VALUE = 0x2E88;
const float SPEED_PER_FULLSTEP = 67.108864f;  // 2^28 × 250ns。Run の速度の単位へ換算する係数

enum : uint8_t {
  CMD_NOP = 0x00,
  CMD_SETPARAM = 0x00,
  CMD_GETPARAM = 0x20,
  CMD_MOVE = 0x40,
  CMD_RUN = 0x50,
  CMD_STEPCLOCK = 0x58,
  CMD_RESETPOS = 0xD8,
  CMD_RESETDEVICE = 0xC0,
  CMD_SOFTSTOP = 0xB0,
  CMD_HARDSTOP = 0xB8,
  CMD_HARDHIZ = 0xA8,
  CMD_GETSTATUS = 0xD0,
};
}  // namespace

L6470::L6470(SPIClass &spi, uint8_t csPin) : spi_(spi), csPin_(csPin) {}

bool L6470::begin(const Config &config) {
  pinMode(csPin_, OUTPUT);
  digitalWrite(csPin_, HIGH);

  // 途中まで届いたコマンドが残っていても、NOP で読み捨てて同期をとる
  for (int i = 0; i < 3; i++) transfer(CMD_NOP);
  transfer(CMD_RESETDEVICE);
  delay(5);

  configValue_ = getParam(REG_CONFIG);
  if (configValue_ != CONFIG_RESET_VALUE) return false;

  setParam(REG_STEP_MODE, config.stepSel);
  setParam(REG_KVAL_HOLD, config.kvalHold);
  setParam(REG_KVAL_RUN, config.kvalRun);
  setParam(REG_KVAL_ACC, config.kvalAcc);
  setParam(REG_KVAL_DEC, config.kvalDec);
  setParam(REG_MAX_SPEED, config.maxSpeedReg);
  setParam(REG_ACC, config.accReg);
  setParam(REG_DEC, config.decReg);

  clearStatus();  // 起動時に立つ UVLO などのフラグを消す
  hardStop();     // リセット直後は励磁 OFF なので、ここで現在位置に保持させる
  return true;
}

void L6470::setParam(uint8_t reg, uint32_t value) {
  transfer(CMD_SETPARAM | reg);
  for (int i = regBytes(reg) - 1; i >= 0; i--) {
    transfer((value >> (8 * i)) & 0xFF);
  }
}

uint32_t L6470::getParam(uint8_t reg) {
  transfer(CMD_GETPARAM | reg);
  uint32_t value = 0;
  for (int i = regBytes(reg); i > 0; i--) {
    value = (value << 8) | transfer(CMD_NOP);
  }
  return value;
}

uint16_t L6470::readStatus() {
  return (uint16_t)getParam(REG_STATUS);
}

uint16_t L6470::clearStatus() {
  transfer(CMD_GETSTATUS);
  uint16_t value = transfer(CMD_NOP) << 8;
  value |= transfer(CMD_NOP);
  return value;
}

bool L6470::isMoving() {
  return (readStatus() & STATUS_MOT_MASK) != 0;
}

void L6470::run(bool forward, float fullStepsPerSec) {
  uint32_t speed = (uint32_t)(fullStepsPerSec * SPEED_PER_FULLSTEP);
  if (speed > 0xFFFFF) speed = 0xFFFFF;  // SPEED は 20 bit
  transfer(CMD_RUN | (forward ? 1 : 0));
  transfer((speed >> 16) & 0x0F);
  transfer((speed >> 8) & 0xFF);
  transfer(speed & 0xFF);
}

void L6470::move(bool forward, uint32_t microsteps) {
  transfer(CMD_MOVE | (forward ? 1 : 0));
  transfer((microsteps >> 16) & 0x3F);
  transfer((microsteps >> 8) & 0xFF);
  transfer(microsteps & 0xFF);
}

void L6470::softStop() {
  transfer(CMD_SOFTSTOP);
}

void L6470::hardStop() {
  transfer(CMD_HARDSTOP);
}

void L6470::hardHiZ() {
  transfer(CMD_HARDHIZ);
}

void L6470::stepClock(bool forward) {
  transfer(CMD_STEPCLOCK | (forward ? 1 : 0));
}

void L6470::resetPosition() {
  transfer(CMD_RESETPOS);
}

int32_t L6470::readPosition() {
  int32_t value = getParam(REG_ABS_POS) & 0x3FFFFF;
  if (value & 0x200000) value |= ~0x3FFFFF;  // 22 bit の符号拡張
  return value;
}

uint8_t L6470::transfer(uint8_t value) {
  spi_.beginTransaction(SPISettings(SPI_HZ, MSBFIRST, SPI_MODE3));
  digitalWrite(csPin_, LOW);
  uint8_t received = spi_.transfer(value);
  digitalWrite(csPin_, HIGH);
  spi_.endTransaction();
  delayMicroseconds(1);  // CS の High 時間(最小 800ns)を確保する
  return received;
}

int L6470::regBytes(uint8_t reg) {
  switch (reg) {
    case REG_ABS_POS:
    case 0x03:  // MARK
    case 0x04:  // SPEED
      return 3;
    case 0x02:  // EL_POS(電気角。9 bit)
    case REG_ACC:
    case REG_DEC:
    case REG_MAX_SPEED:
    case 0x08:  // MIN_SPEED
    case 0x0D:  // INT_SPEED
    case 0x15:  // FS_SPD
    case REG_CONFIG:
    case REG_STATUS:
      return 2;
    default:
      return 1;
  }
}
