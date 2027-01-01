#pragma once
#include <Arduino.h>
#include <time.h>
#include "weather.h"

// Живые данные с датчиков (улица + дом) и статус для новых тем главного экрана погоды
struct WxThemeExtra {
  bool        outTFromSensor = false;
  float       outT = 0;
  bool        outHFromSensor = false;
  float       outH = 0;
  bool        outPFromSensor = false;
  float       outPMmHg = 0;
  const char* outSourceLabel = "ИНТЕРНЕТ";  // "ДАТЧИК Wi-Fi", "ДАТЧИК MQTT" или "ИНТЕРНЕТ"

  bool        homeHas = false;
  float       homeT = 0;
  float       homeH = 0;

  const char* footerNote = "";              // строка статуса или активного таймера/Snooze
  bool        footerErr  = false;
};

// Инициализация / закрытие (создаёт/освобождает 800×480 спрайт в PSRAM)
void uiWxThemeOpen();
void uiWxThemeClose();

// Передавать текущее давление (мм рт. ст.) раз в ~15–20 мин или при обновлении погоды для расчёта тренда за 3 ч
void uiWxThemePushPressure(int mmHg);
// Заполнить историю давления из 16-часового архива Open-Meteo (p[0] — текущий час, p[3] — 3 часа назад)
void uiWxThemeSeedPressure(const float* newestFirst, int count);

// Отрисовка и анимация активной темы (g_weatherTheme == 1..5). Вызывать в loop() при mode == MODE_MAIN.
void uiWxThemeTick(const tm* t, const Weather& w, const WxThemeExtra& ex);
// Отрисовка ночного iOS StandBy (чистый чёрный + красный/янтарный без синего света) поверх любого дневного экрана
void uiWxThemeRenderIosNight(const tm* t, const Weather& w, const WxThemeExtra& ex);
void uiWxThemeInvalidate();
// Обработка интерактивных плиток на Темах 4 («Умный дашборд») и 5 («iOS StandBy»). true — касание обработано.
bool uiWxThemeTouch(int x, int y);
