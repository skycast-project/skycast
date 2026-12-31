#pragma once
// Конфигурация дисплея. Выбор платы - флагом сборки (см. platformio.ini):
//   по умолчанию        - Elecrow CrowPanel 5.0" (из рабочего тестового кода)
//   -DBOARD_SKYCAST    - Sunton ESP32-8048S070, 7" 800x480 (ESP32-S3 N16R8, GT911)
#include <Arduino.h>
#include <string.h>
#if __has_include(<esp_cache.h>)
  #include <esp_cache.h>
#endif
#if __has_include(<esp_rom_sys.h>)
  #include <esp_rom_sys.h>
#endif
#define LGFX_USE_V1
#include <LovyanGFX.hpp>
#include <lgfx/v1/platforms/esp32s3/Panel_RGB.hpp>
#include <lgfx/v1/platforms/esp32s3/Bus_RGB.hpp>
#if __has_include(<soc/gdma_struct.h>)
  #include <soc/gdma_struct.h>
#endif
#if __has_include(<soc/gdma_channel.h>)
  #include <soc/gdma_channel.h>
#endif

#define PIN_SDA 19
#define PIN_SCL 20
#define PIN_BL   2        // подсветка (на обеих платах GPIO 2)

#ifdef BOARD_SKYCAST
  #define PIN_TOUCH_RST 38        // сброс GT911 на Sunton
  #define TOUCH_I2C_ADDR 0x5D     // если тач молчит - попробуйте 0x14
  #ifndef LCD_PCLK_HZ
  #define LCD_PCLK_HZ   12000000  // 12 МГц (240/20 точный делитель, ~26 Гц без мерцания VCOM и срыва PSRAM)
  #endif
  #define LCD_ROTATION  0         // 0 или 2 - если картинка вверх ногами
#else
  #define PIN_TOUCH_RST -1
  #define TOUCH_I2C_ADDR 0x14
  #define LCD_PCLK_HZ   15000000
  #define LCD_ROTATION  0
#endif

class LGFX : public lgfx::LGFX_Device {
public:
  lgfx::Bus_RGB     _bus;
  lgfx::Panel_RGB   _panel;
  lgfx::Touch_GT911 _touch;

  LGFX() {
    {
      auto cfg = _panel.config();
      cfg.memory_width  = 800;
      cfg.memory_height = 480;
      cfg.panel_width   = 800;
      cfg.panel_height  = 480;
      cfg.offset_x = 0;
      cfg.offset_y = 0;
      _panel.config(cfg);
    }
    {
      auto cfg = _panel.config_detail();
      cfg.use_psram = 1;
      _panel.config_detail(cfg);
    }
    {
      auto cfg = _bus.config();
      cfg.panel = &_panel;
#ifdef BOARD_SKYCAST
      // порядок: d0..d4 = B0..B4, d5..d10 = G0..G5, d11..d15 = R0..R4
      cfg.pin_d0  = GPIO_NUM_15;  // B0
      cfg.pin_d1  = GPIO_NUM_7;   // B1
      cfg.pin_d2  = GPIO_NUM_6;   // B2
      cfg.pin_d3  = GPIO_NUM_5;   // B3
      cfg.pin_d4  = GPIO_NUM_4;   // B4
      cfg.pin_d5  = GPIO_NUM_9;   // G0
      cfg.pin_d6  = GPIO_NUM_46;  // G1
      cfg.pin_d7  = GPIO_NUM_3;   // G2
      cfg.pin_d8  = GPIO_NUM_8;   // G3
      cfg.pin_d9  = GPIO_NUM_16;  // G4
      cfg.pin_d10 = GPIO_NUM_1;   // G5
      cfg.pin_d11 = GPIO_NUM_14;  // R0
      cfg.pin_d12 = GPIO_NUM_21;  // R1
      cfg.pin_d13 = GPIO_NUM_47;  // R2
      cfg.pin_d14 = GPIO_NUM_48;  // R3
      cfg.pin_d15 = GPIO_NUM_45;  // R4
      cfg.pin_henable = GPIO_NUM_41;  // DE
      cfg.pin_vsync   = GPIO_NUM_40;
      cfg.pin_hsync   = GPIO_NUM_39;
      cfg.pin_pclk    = GPIO_NUM_42;
      cfg.freq_write  = LCD_PCLK_HZ;
      cfg.hsync_polarity    = 0;
      cfg.hsync_front_porch = 10;
      cfg.hsync_pulse_width = 40;
      cfg.hsync_back_porch  = 16;
      cfg.vsync_polarity    = 0;
      cfg.vsync_front_porch = 22;
      cfg.vsync_pulse_width = 20;
      cfg.vsync_back_porch  = 10;
#else
      cfg.pin_d0  = GPIO_NUM_8;   // B0
      cfg.pin_d1  = GPIO_NUM_3;   // B1
      cfg.pin_d2  = GPIO_NUM_46;  // B2
      cfg.pin_d3  = GPIO_NUM_9;   // B3
      cfg.pin_d4  = GPIO_NUM_1;   // B4
      cfg.pin_d5  = GPIO_NUM_5;   // G0
      cfg.pin_d6  = GPIO_NUM_6;   // G1
      cfg.pin_d7  = GPIO_NUM_7;   // G2
      cfg.pin_d8  = GPIO_NUM_15;  // G3
      cfg.pin_d9  = GPIO_NUM_16;  // G4
      cfg.pin_d10 = GPIO_NUM_4;   // G5
      cfg.pin_d11 = GPIO_NUM_45;  // R0
      cfg.pin_d12 = GPIO_NUM_48;  // R1
      cfg.pin_d13 = GPIO_NUM_47;  // R2
      cfg.pin_d14 = GPIO_NUM_21;  // R3
      cfg.pin_d15 = GPIO_NUM_14;  // R4
      cfg.pin_henable = GPIO_NUM_40;
      cfg.pin_vsync   = GPIO_NUM_41;
      cfg.pin_hsync   = GPIO_NUM_39;
      cfg.pin_pclk    = GPIO_NUM_0;
      cfg.freq_write  = LCD_PCLK_HZ;
      cfg.hsync_polarity    = 0;
      cfg.hsync_front_porch = 40;
      cfg.hsync_pulse_width = 48;
      cfg.hsync_back_porch  = 40;
      cfg.vsync_polarity    = 0;
      cfg.vsync_front_porch = 1;
      cfg.vsync_pulse_width = 31;
      cfg.vsync_back_porch  = 13;
#endif
      cfg.pclk_active_neg   = 1;
      cfg.de_idle_high      = 0;
      cfg.pclk_idle_high    = 0;
      _bus.config(cfg);
      _panel.setBus(&_bus);
    }
    {
      auto cfg = _touch.config();
      cfg.x_min = 0;
      cfg.x_max = 799;
      cfg.y_min = 0;
      cfg.y_max = 479;
      cfg.pin_int = -1;
      cfg.pin_rst = PIN_TOUCH_RST;
      cfg.bus_shared = false;
      cfg.offset_rotation = 0;
      cfg.i2c_port = 1;
      cfg.i2c_addr = TOUCH_I2C_ADDR;
      cfg.pin_sda = PIN_SDA;
      cfg.pin_scl = PIN_SCL;
      cfg.freq = 400000;
      _touch.config(cfg);
      _panel.setTouch(&_touch);
    }
    setPanel(&_panel);
  }

  void setPclkHz(uint32_t hz) {
    auto cfg = _bus.config();
    cfg.freq_write = hz;
    _bus.config(cfg);
  }
};

extern LGFX gfx;       // определён в main.cpp
extern int8_t g_lcdGdmaCh;  // канал GDMA RGB LCD (определяется в boostLcdGdmaPriority)
extern bool g_nightRedActive; // красный ночной фильтр «режим кабины» (определён в main.cpp)

// Преобразование байт-свапнутого RGB565 пикселя в красный/янтарный ночной режим (0 байт доп. ОЗУ)
static inline uint16_t gfxRedNightSwap(uint16_t sw) {
  uint16_t c = (uint16_t)((sw >> 8) | (sw << 8));
  uint32_t r = (c >> 11) & 31U;
  uint32_t g = (c >> 5)  & 63U;
  uint32_t b =  c        & 31U;
  uint32_t lum = (r * 90U + g * 64U + b * 38U) >> 8;
  if (lum > 31U) lum = 31U;
  uint32_t rg = lum >> 2;
  uint16_t out = (uint16_t)((lum << 11) | (rg << 5));
  return (uint16_t)((out >> 8) | (out << 8));
}

// Преобразование обычного (не свапнутого) цвета RGB565 для экранов прямого вывода
static inline uint16_t gfxTintCol(uint16_t c) {
  if (!g_nightRedActive) return c;
  uint32_t r = (c >> 11) & 31U;
  uint32_t g = (c >> 5)  & 63U;
  uint32_t b =  c        & 31U;
  uint32_t lum = (r * 90U + g * 64U + b * 38U) >> 8;
  if (lum > 31U) lum = 31U;
  uint32_t rg = lum >> 2;
  return (uint16_t)((lum << 11) | (rg << 5));
}

// Текущая аппаратная строка развёртки RGB LCD (0..479) напрямую из регистра GDMA.
// Позволяет синхронизировать бегущую строку строго с VSYNC (0 разрывов и 0 мерцания!).
static inline int gfxCurrentScanline() {
#ifdef SOC_GDMA_TRIG_PERIPH_LCD0
  if (g_lcdGdmaCh < 0 || g_lcdGdmaCh >= 5) return -1;
  const uint8_t* fb = gfx._bus.getDMABuffer(0);
  if (!fb) return -1;
  const uintptr_t addr = (uintptr_t)GDMA.channel[g_lcdGdmaCh].out.dscr;
  if (addr < 0x3FC80000u || addr >= 0x3FD00000u || (addr & 3u) != 0) return -1;
  const dma_descriptor_t* d = (const dma_descriptor_t*)addr;
  const uint8_t* buf = (const uint8_t*)d->buffer;
  if (buf < fb || buf >= fb + (size_t)800U * 480U * 2U) return -1;
  return (int)((size_t)(buf - fb) / 1600U);
#else
  return -1;
#endif
}

// Точечный сброс DCache -> PSRAM для узкого диапазона видеобуфера (вместо 147–768 КБ за один блокирующий вызов)
static inline void gfxFlushFbSpan(const void* ptr, uint32_t bytes) {
#if defined(ESP_CACHE_MSYNC_FLAG_DIR_C2M)
  if (!bytes) return;
  uintptr_t a0 = ((uintptr_t)ptr) & ~127u;
  uintptr_t a1 = (((uintptr_t)ptr) + bytes + 127u) & ~127u;
  if (a1 > a0) {
    esp_cache_msync((void*)a0, a1 - a0, ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_TYPE_DATA);
  }
#else
  (void)ptr; (void)bytes;
#endif
}

// Бесшовный diff-вывод 16-битного LGFX_Sprite в RGB-видеобуфер через внутренний SRAM-буфер:
// пропускает неизменившиеся участки и сбрасывает DCache маленькими порциями с окнами для LCD GDMA.
static inline void gfxPushSpriteDiff(lgfx::LGFX_Sprite& spr, int dstX = 0, int dstY = 0) {
  const int sw = spr.width();
  const int sh = spr.height();
  uint16_t* fb = (uint16_t*)gfx._bus.getDMABuffer(0);
  const uint16_t* src = (const uint16_t*)spr.getBuffer();
  if (!fb || !src || gfx.getRotation() != 0 ||
      spr.getColorDepth() != lgfx::color_depth_t::rgb565_2Byte ||
      dstX < 0 || dstY < 0 || dstX + sw > 800 || dstY + sh > 480) {
    spr.pushSprite(dstX, dstY);
    return;
  }
  uint16_t sramChunk[160];
  int changedChunks = 0;
  for (int y = 0; y < sh; y++) {
    const uint16_t* srcRow = src + (size_t)y * (size_t)sw;
    uint16_t* fbRow = fb + (size_t)(dstY + y) * 800U + (size_t)dstX;
    for (int cx = 0; cx < sw; cx += 160) {
      const int cw = (sw - cx < 160) ? (sw - cx) : 160;
      memcpy(sramChunk, srcRow + cx, (size_t)cw * 2U);
      if (g_nightRedActive) {
        for (int i = 0; i < cw; i++) sramChunk[i] = gfxRedNightSwap(sramChunk[i]);
      }
      if (memcmp(sramChunk, fbRow + cx, (size_t)cw * 2U) == 0) continue;
      int x0 = 0;
      while (x0 < cw && fbRow[cx + x0] == sramChunk[x0]) x0++;
      int x1 = cw - 1;
      while (x1 > x0 && fbRow[cx + x1] == sramChunk[x1]) x1--;
      const uint32_t spanBytes = (uint32_t)(x1 - x0 + 1) * 2U;
      memcpy(fbRow + cx + x0, sramChunk + x0, spanBytes);
      gfxFlushFbSpan(fbRow + cx + x0, spanBytes);
      if ((++changedChunks & 3) == 0) {
        esp_rom_delay_us(40);
      }
    }
  }
}

// Сверхбыстрый VSYNC-безопасный вывод горизонтальной полосы (бегущая строка 800×68):
// укладывается в ~4–5 мс (пока луч LCD в верхней половине экрана y < 260 — за 15–25 мс ДО полосы!)
static inline void gfxPushBandFast(lgfx::LGFX_Sprite& spr, int dstY) {
  const int sw = spr.width();
  const int sh = spr.height();
  uint16_t* fb = (uint16_t*)gfx._bus.getDMABuffer(0);
  const uint16_t* src = (const uint16_t*)spr.getBuffer();
  if (!fb || !src || gfx.getRotation() != 0 ||
      spr.getColorDepth() != lgfx::color_depth_t::rgb565_2Byte ||
      sw != 800 || dstY < 0 || dstY + sh > 480) {
    spr.pushSprite(0, dstY);
    return;
  }
  uint16_t halfRow[400];
  int changedHalves = 0;
  for (int y = 0; y < sh; y++) {
    const uint16_t* srcRow = src + (size_t)y * 800U;
    uint16_t* fbRow = fb + (size_t)(dstY + y) * 800U;
    for (int cx = 0; cx < 800; cx += 400) {
      memcpy(halfRow, srcRow + cx, 400U * 2U);
      if (g_nightRedActive) {
        for (int i = 0; i < 400; i++) halfRow[i] = gfxRedNightSwap(halfRow[i]);
      }
      if (memcmp(halfRow, fbRow + cx, 400U * 2U) == 0) continue;
      int x0 = 0;
      while (x0 < 400 && fbRow[cx + x0] == halfRow[x0]) x0++;
      int x1 = 399;
      while (x1 > x0 && fbRow[cx + x1] == halfRow[x1]) x1--;
      const uint32_t spanBytes = (uint32_t)(x1 - x0 + 1) * 2U;
      memcpy(fbRow + cx + x0, halfRow + x0, spanBytes);
      gfxFlushFbSpan(fbRow + cx + x0, spanBytes);
      if ((++changedHalves & 3) == 0) {
        esp_rom_delay_us(20);
      }
    }
  }
}
