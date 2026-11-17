// LCD と microSD が使う SPI2 のロック
// 描画(動作のタスク)が SD を読むのと、画面のタスクが LCD へ送るのが重ならないようにする
#pragma once

#include <Arduino.h>

inline SemaphoreHandle_t spi2Mutex = nullptr;

// setup で、タスクを作る前に 1 回呼ぶ
inline void spi2Init() {
  if (!spi2Mutex) spi2Mutex = xSemaphoreCreateRecursiveMutex();
}

// この変数がある間、SPI2 を使う({ Spi2Lock lock; ... } のように使う)
struct Spi2Lock {
  Spi2Lock() { if (spi2Mutex) xSemaphoreTakeRecursive(spi2Mutex, portMAX_DELAY); }
  ~Spi2Lock() { if (spi2Mutex) xSemaphoreGiveRecursive(spi2Mutex); }
  Spi2Lock(const Spi2Lock &) = delete;
  Spi2Lock &operator=(const Spi2Lock &) = delete;
};
