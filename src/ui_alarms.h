#pragma once
#include <Arduino.h>

// Экран «Будильники и кухонный таймер» с тач-управлением прямо на 7" дисплее
void uiAlarmsOpen();
void uiAlarmsClose();
void uiAlarmsTick();
// Возвращает true, если нужно вернуться на главный экран; false — обработано внутри
bool uiAlarmsTouch(int x, int y);
