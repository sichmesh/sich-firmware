// ============================================================
//  LGFX_SICH.hpp  -  LovyanGFX panel config for SICH-S3
//  ST7789V 240x320 (Waveshare 2") on ESP32-S3 SPI2 (FSPI); the LoRa
//  radios use SPI3 (HSPI). Pins from config.h (DIN 39 / CLK 40 swapped
//  on the assembled board, fixed in software).
//
// ============================================================
#pragma once
#ifndef LGFX_USE_V1
#define LGFX_USE_V1
#endif
#include <LovyanGFX.hpp>
#include "config.h"

class LGFX_SICH : public lgfx::LGFX_Device {
  lgfx::Panel_ST7789 _panel;
  lgfx::Bus_SPI      _bus;

public:
  LGFX_SICH() {
    { // --- SPI bus ---
      auto c = _bus.config();
      c.spi_host   = SPI2_HOST;   // FSPI. If you hit issues, try SPI3_HOST.
      c.spi_mode   = 0;
      c.freq_write = 40000000;
      c.freq_read  = 16000000;
      c.spi_3wire  = true;        // no MISO wired to the panel
      c.use_lock   = true;
      c.dma_channel = SPI_DMA_CH_AUTO;
      c.pin_sclk = pin::DISP_SCK;
      c.pin_mosi = pin::DISP_MOSI;
      c.pin_miso = -1;
      c.pin_dc   = pin::DISP_DC;
      _bus.config(c);
      _panel.setBus(&_bus);
    }
    { // --- panel ---
      auto c = _panel.config();
      c.pin_cs   = pin::DISP_CS;
      c.pin_rst  = pin::DISP_RST;
      c.pin_busy = -1;

      // ⚠ ФІЗИЧНА геометрія матриці, не залежить від повороту.
      //   disp::W / disp::H — логічні (після повороту), сюди їх не можна:
      //   контролер отримає хибний розмір і зображення поїде.
      c.panel_width   = disp::PANEL_W;   // 240
      c.panel_height  = disp::PANEL_H;   // 320
      c.memory_width  = disp::PANEL_W;
      c.memory_height = disp::PANEL_H;
      c.offset_x      = disp::OFFSET_X;
      c.offset_y      = disp::OFFSET_Y;
      c.offset_rotation = 0;

      c.readable   = false;
      c.invert     = true;    // ST7789 IPS panels need colour inversion
      c.rgb_order  = false;
      c.dlen_16bit = false;
      c.bus_shared = false;
      _panel.config(c);
    }
    setPanel(&_panel);
  }
};
