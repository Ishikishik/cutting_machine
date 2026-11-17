// 大きな作業用の配列を PSRAM に置く(内部 RAM は Wi-Fi と HTTPS、タスクのスタックに残す)
// PSRAM に置けるのは、タスクからだけ読み書きするもの(割り込みで読むものは内部 RAM に置く)
#pragma once

#include <Arduino.h>
#include <esp_heap_caps.h>

// PSRAM に確保する(取れなければ内部 RAM)。setup で 1 回だけ呼び、解放しない
template <typename T>
inline T *psramAlloc(size_t count, const char *name) {
  void *p = heap_caps_malloc(sizeof(T) * count, MALLOC_CAP_SPIRAM);
  if (!p) {
    p = malloc(sizeof(T) * count);
    Serial.printf("memory: %s is in internal RAM (no PSRAM)\n", name);
  }
  if (!p) Serial.printf("memory: no memory for %s\n", name);
  return (T *)p;
}

// 内部 RAM の空きを表示する
inline void memoryReport(const char *where) {
  Serial.printf("memory (%s): internal free %u, largest block %u, PSRAM free %u\n", where,
                (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
                (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
                (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
}
