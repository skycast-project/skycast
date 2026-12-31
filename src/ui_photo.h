#pragma once
#include <Arduino.h>
#include <time.h>

// Экран «Фоторамка с SD-карты»: показ /photos/*.jpg|.bmp на 800x480 с часами и температурой поверх
void uiPhotoOpen();
void uiPhotoClose();
void uiPhotoTick(const tm* t, bool hasTemp, float tempC);
// Возвращает true для возврата на главный экран; тап по левой/правой половине листает фото
bool uiPhotoTouch(int x, int y);
