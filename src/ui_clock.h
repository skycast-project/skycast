#pragma once
#include <time.h>
#include "weather.h"

namespace lgfx { inline namespace v1 { class LovyanGFX; } }

// Экран часов (по мотивам главного экрана PixelHub 75): крупные сегментные цифры ЧЧ:ММ,
// секунды справа, день недели / число / месяц и бегущая строка с текстами по очереди
// (дата, погода сейчас, прогноз на завтра).

void uiClockOpen();                      // очистить экран и подготовить (потом вызывать uiClockTick)
void uiClockClose();                     // освободить вспомогательный спрайт (для раскладок 2/3)
void uiClockTick(const tm* t);           // вызывать часто (каждый проход loop): сам ограничивает частоту
void uiClockSetWeather(const Weather& w);

// Нарисовать ЧЧ:ММ выбранным стилем часов (g_clockFont 0..6) в прямоугольник высотой h.
// Возвращает ширину. x, y - левый верхний угол.
int uiClockDrawTime(int x, int y, int h, int hour, int minute, uint16_t col, int second = -1);

// То же самое, но рисует в произвольный спрайт (LGFX_Sprite) с прозрачным фоном для всех 7 шрифтов!
int uiClockMeasureTime(int h, int hour, int minute);
int uiClockDrawTimeTo(lgfx::LovyanGFX& dst, int x, int y, int h, int hour, int minute,
                      uint16_t col, bool drawOffSegs = true, uint16_t offCol = 0x10A2);
