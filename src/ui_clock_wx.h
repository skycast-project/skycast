#pragma once
#include <Arduino.h>
#include <time.h>
#include "weather.h"

// ===== Дополнительный экран: «Крупные часы + прогноз погоды на 5 дней» (800x480) =====
namespace ClockWxLayout {
  constexpr int W = 800;
  constexpr int H = 480;

  // Разделители
  constexpr int X_SPLIT = 572; // Вертикальный (верх: часы | текущая погода)
  constexpr int Y_SPLIT = 282; // Горизонтальный (верх: часы+сейчас | низ: прогноз 5 дней)

  // Контейнер крупных часов (любой выбранный стиль g_clockFont)
  constexpr int CLOCK_X = 12;
  constexpr int CLOCK_Y = 12;
  constexpr int CLOCK_W = 548;
  constexpr int CLOCK_H = 224;

  // Строка даты и комнатного датчика под часами
  constexpr int DATE_Y  = 248;

  // Правая верхняя колонка: текущая погода
  constexpr int RIGHT_X  = X_SPLIT + 4;             // 576
  constexpr int RIGHT_W  = W - RIGHT_X - 4;         // 220
  constexpr int RIGHT_CX = RIGHT_X + RIGHT_W / 2;   // 686

  // Нижняя полоса: прогноз на 5 дней
  constexpr int FC_X0    = 10;
  constexpr int FC_COL_W = 156;                     // 5 * 156 = 780 px
  constexpr int FC_Y0    = Y_SPLIT + 6;             // 288

  // Палитра RGB565 (COL_BG = 0x0000 для бесшовной стыковки с глифами и иконками)
  constexpr uint16_t COL_BG    = 0x0000;
  constexpr uint16_t COL_LINE  = 0x226F; // #244B7A
  constexpr uint16_t COL_TEXT  = 0xFFFF;
  constexpr uint16_t COL_MUTED = 0x8D58; // #8BA8C7
  constexpr uint16_t COL_CYAN  = 0x269F; // #26D0FF
  constexpr uint16_t COL_COLD  = 0x463F; // #42C4FF
  constexpr uint16_t COL_WARN  = 0xFE20; // #FFC400
  constexpr uint16_t COL_OR    = 0xFC65; // #FF8C28
  constexpr uint16_t COL_DOT   = 0x3693; // изумрудная точка внешнего датчика (#34D399)
}

struct ClockWxExtra {
  bool  hasHome    = false;
  float homeTemp   = 0.0f;
  int   homeHum    = 0;

  bool  hasOut     = false; // температура с внешнего уличного датчика (Wi-Fi / MQTT)
  float outTemp    = 0.0f;
  bool  hasOutHum  = false;
  int   outHum     = 0;
  bool  hasOutPres = false;
  int   outPresMm  = 0;
};

// Полная перерисовка экрана (рамка + все блоки)
void uiClockWxOpen();

// Вызывать в loop(): обновляет часы при смене минуты, анимацию иконок и погодные блоки
void uiClockWxTick(const tm* t, const Weather& wx, const ClockWxExtra& extra);

// Принудительно перерисовать погодные блоки (после обновления OWM или датчиков)
void uiClockWxInvalidate();
