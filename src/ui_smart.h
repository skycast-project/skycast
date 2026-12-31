#pragma once
#include <Arduino.h>

// Интерактивный 7" экран «Умный дом» (800×480):
// 6 нажимаемых MQTT-плиток Home Assistant + встроенный кухонный таймер.
void uiSmartOpen();
void uiSmartTick();
// Возвращает true, если нажата кнопка «< назад» в шапке.
bool uiSmartTouch(int x, int y);
void uiSmartClose();
