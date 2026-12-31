#pragma once
#include <Arduino.h>
#include <time.h>
#include "weather.h"

// ===== Геометрия экрана "Метеостанция PRO" (800x480) =====
namespace ClockProLayout {
  constexpr int W = 800;
  constexpr int H = 480;

  // Основные разделители
  constexpr int X_SPLIT = 550; // Главный вертикальный (лево: часы/погода, право: луна/ветер)
  constexpr int Y_SPLIT = 275; // Горизонтальный слева (верх: часы, низ: погода + давление)
  constexpr int X_BARO  = 370; // Вертикальный в левом нижнем блоке (погода | давление)

  // Контейнер часов (под любой выбранный стиль g_clockFont)
  constexpr int CLOCK_X = 16;
  constexpr int CLOCK_Y = 12;
  constexpr int CLOCK_W = 518;
  constexpr int CLOCK_H = 172;

  // Дата и строка статуса
  constexpr int DATE_Y   = 196;
  constexpr int STATUS_Y = 240;

  // Блок "Улица + Дом" (левый нижний)
  constexpr int CUR_ICON_X = 12;
  constexpr int CUR_ICON_Y = 294;
  constexpr int CUR_ICON_W = 124;
  constexpr int CUR_ICON_H = 72;
  constexpr int CUR_TEMP_X = 144;
  constexpr int CUR_TEMP_Y = 304;
  constexpr int HOME_Y     = 426;

  // Блок "Давление + История" (центр нижний)
  constexpr int BARO_X  = X_BARO + 12;
  constexpr int BARO_W  = X_SPLIT - X_BARO - 24; // 156 px
  constexpr int CHART_Y = 396;
  constexpr int CHART_H = 70;

  // Правая колонка: Луна + Восход/Закат + Ветер
  constexpr int RIGHT_CX   = X_SPLIT + (W - X_SPLIT) / 2; // 675
  constexpr int MOON_S     = 180;
  constexpr int MOON_X     = RIGHT_CX - MOON_S / 2;       // 585
  constexpr int MOON_Y     = 16;
  constexpr int MOON_PCT_Y = 206;

  constexpr int SUN_Y      = 272;
  constexpr int WIND_Y     = 394;

  // Палитра RGB565 (COL_BG = 0x0000 для бесшовной стыковки с глифами ui_clock)
  constexpr uint16_t COL_BG    = 0x0000;
  constexpr uint16_t COL_LINE  = 0x226F; // #244B7A
  constexpr uint16_t COL_TEXT  = 0xFFFF;
  constexpr uint16_t COL_MUTED = 0x8D58; // #8BA8C7
  constexpr uint16_t COL_CYAN  = 0x269F; // #26D0FF
  constexpr uint16_t COL_COLD  = 0x463F; // #42C4FF (как C_COLD в ui.cpp)
  constexpr uint16_t COL_BAR   = 0x3C1E; // #3B82F6
  constexpr uint16_t COL_WARN  = 0xFE20; // #FFC400
  constexpr uint16_t COL_SENS  = 0x3693; // изумрудная точка уличного датчика (#34D399)
}

struct ClockProExtra {
  bool   hasHome     = false;
  float  homeTemp    = 0.0f;
  int    homeHum     = 0;
  bool   hasOut      = false;
  float  outTemp     = 0.0f;
  bool   hasOutHum   = false;
  int    outHum      = 0;
  bool   hasOutPres  = false;
  int    outPresMm   = 0;
  int    moonPhaseIdx = 0;   // индекс кадра в moon.bin (0..moonCount()-1)
  int    moonPct      = 0;   // освещённость Луны, 0..100%
  char   ipStr[24]    = "";  // текущий IP станции
};

// Полная перерисовка экрана (рамка + все блоки)
void uiClockProOpen();

// Вызывать в loop(): обновляет часы при смене минуты, анимацию иконки и данные
void uiClockProTick(const tm* t, const Weather& wx, const ClockProExtra& extra);

// Принудительно перерисовать погодные/астро-блоки (после обновления OWM или датчиков)
void uiClockProInvalidate();

// Добавить точку давления (мм рт. ст.) в кольцевой буфер барографа (до 24 точек)
void uiClockProPushPressure(int pressureMmHg);
