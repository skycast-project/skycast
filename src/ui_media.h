#pragma once
#include <Arduino.h>

// Экран «Сейчас играет» (медиаплеер из Home Assistant через MQTT)
void uiMediaOpen();
void uiMediaClose();
void uiMediaTick();
// Возвращает true, если нужно вернуться на главный экран; false — обработано внутри
bool uiMediaTouch(int x, int y);
