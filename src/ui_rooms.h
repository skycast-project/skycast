#pragma once
#include <Arduino.h>

// Экран «Все комнаты / Датчики»: сетка карточек всех Wi-Fi, MQTT и локальных датчиков (800x480)
void uiRoomsOpen();
void uiRoomsClose();
void uiRoomsTick();
// Возвращает true, если нужно вернуться на главный экран; false — обработано внутри
bool uiRoomsTouch(int x, int y);
