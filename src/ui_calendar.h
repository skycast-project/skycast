#pragma once
#include <Arduino.h>

// Экран «Настенный календарь + праздники и важные даты» (800x480, листание месяцев по тачу)
void uiCalendarOpen();
void uiCalendarClose();
void uiCalendarTick();
// Возвращает true, если нужно вернуться на главный экран; false — обработано внутри
bool uiCalendarTouch(int x, int y);
