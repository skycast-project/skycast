#pragma once
#include <Arduino.h>
#include <time.h>
#include "weather.h"

// Экран «Почасовой прогноз 24 ч + Астрономия + Геомагнитный индекс Kp + Совет по одежде»
void uiHourlyOpen();
void uiHourlyClose();
void uiHourlyInvalidate();
void uiHourlyTick(const tm* t, const Weather& wx, float effOutT, int effOutH);
