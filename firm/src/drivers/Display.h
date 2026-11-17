// LCD(秋月 M154-240240-RGB、1.54 インチ 240x240、ST7789)を LovyanGFX で動かす
// SPI2 を microSD と共用する(bus_shared)。SD より先に displayBegin を呼ぶ
#pragma once

#include <Arduino.h>
#include <LovyanGFX.hpp>
#include "../config/PlotterConfig.h"

#ifndef LCD_SPI_HZ
#define LCD_SPI_HZ 40000000   // 乱れるときは platformio.ini の build_flags で下げる
#endif

class CuttingLGFX : public lgfx::LGFX_Device {
  lgfx::Panel_ST7789 panel_;
  lgfx::Bus_SPI bus_;
  lgfx::Light_PWM light_;

 public:
  CuttingLGFX() {
    auto b = bus_.config();
    b.spi_host = SPI2_HOST;
    b.spi_mode = 0;
    b.freq_write = LCD_SPI_HZ;
    b.freq_read = 16000000;
    b.dma_channel = SPI_DMA_CH_AUTO;
    b.spi_3wire = false;
    b.use_lock = true;
    b.pin_sclk = PIN_SPI2_SCK;
    b.pin_mosi = PIN_SPI2_MOSI;
    b.pin_miso = PIN_SPI2_MISO;   // SD と共用
    b.pin_dc = PIN_LCD_DC;
    bus_.config(b);
    panel_.setBus(&bus_);

    auto p = panel_.config();
    p.pin_cs = PIN_LCD_CS;
    p.pin_rst = PIN_LCD_RST;
    p.pin_busy = -1;
    p.panel_width = 240;
    p.panel_height = 240;
    p.memory_width = 240;
    p.memory_height = 320;   // ST7789 の内部メモリは 240x320
    p.offset_x = 0;
    p.offset_y = 0;          // 枠が上下にずれたら 80 を試す
    p.readable = false;
    p.invert = true;         // 色が反転して見えたら false
    p.rgb_order = false;     // 赤と青が入れ替わったら true
    p.bus_shared = true;     // SD カードと SPI バスを共用する
    panel_.config(p);

    auto l = light_.config();
    l.pin_bl = PIN_LCD_BL;
    l.invert = false;
    l.freq = 44100;
    l.pwm_channel = 7;
    light_.config(l);
    panel_.setLight(&light_);
    setPanel(&panel_);
  }
};

inline CuttingLGFX lcd;

// LCD を初期化し、起動中の表示を出す
inline void displayBegin() {
  // SPI2 を共用する 2 つの CS を High にしてから初期化する
  pinMode(PIN_SD_CS, OUTPUT);
  digitalWrite(PIN_SD_CS, HIGH);
  pinMode(PIN_LCD_CS, OUTPUT);
  digitalWrite(PIN_LCD_CS, HIGH);
  lcd.init();
  lcd.setRotation(0);
  lcd.setBrightness(255);
  lcd.fillScreen(TFT_BLACK);
}

// 起動中などの 1 行メッセージを画面の中央に出す
inline void displayMessage(const char *text) {
  lcd.fillScreen(TFT_BLACK);
  lcd.setFont(&fonts::Font2);
  lcd.setTextColor(TFT_WHITE, TFT_BLACK);
  lcd.setTextDatum(textdatum_t::middle_center);
  lcd.drawString(text, 120, 120);
}
