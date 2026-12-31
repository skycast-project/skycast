#pragma once
#include <Arduino.h>
#include <time.h>
#include "weather.h"
#include <LovyanGFX.hpp>

// Общий PSRAM-спрайт 800×480 для v3 и v4 экранов (0 байт когда закрыты)
extern LGFX_Sprite g_v3Spr;
extern bool        g_v3SprReady;
bool uiV3EnsureSprite();
void uiV3DrawHeader(const char* title, const char* rightBtn = "< назад");
void uiV3CloseAll();

// 14: Список дел и заметки (тач чек-лист)
void uiNotesOpen();
void uiNotesTick();
bool uiNotesTouch(int x, int y);

// 15: Качество воздуха (AQI / PM2.5 / УФ / CO2 HA) + Барометр + Рекорды
void uiAirOpen();
void uiAirTick(const Weather& wx);
bool uiAirTouch(int x, int y);

// 16: Камера / Домофон (до 3 локальных JPEG-потоков)
void uiCamOpen(int camIdx = -1);
void uiCamTick();
bool uiCamTouch(int x, int y);

// 17: Прикроватный ночник / Лампа (цвет + таймер сна + часы в углу)
void uiLampOpen();
void uiLampTick();
bool uiLampTouch(int x, int y);

// 18: Монитор дома, сети (пинг 6 хостов) и батареек Wi-Fi датчиков
void uiNetOpen();
void uiNetTick();
bool uiNetTouch(int x, int y);

// 19: Живой метео-радар осадков (RainViewer 4 кадра + анимация)
void uiRadarOpen();
void uiRadarTick(const Weather& wx);
bool uiRadarTouch(int x, int y);

// 20: Интерактивный план комнат (температуры + тап вкл/выкл свет HA)
void uiPlanOpen();
void uiPlanTick();
bool uiPlanTouch(int x, int y);

// 21: Трекер привычек и бытовых дел дома (6 карточек)
void uiHabitsOpen();
void uiHabitsTick();
bool uiHabitsTouch(int x, int y);

// 22: Курсы валют ЦБ РФ (USD / EUR / CNY) и крипто (BTC)
void uiFinanceOpen();
void uiFinanceTick();
bool uiFinanceTouch(int x, int y);

// 23: Гостевой Wi-Fi (крупный сканируемый QR-код)
void uiQrOpen();
void uiQrTick();
bool uiQrTouch(int x, int y);

// 24: Записка пальцем (интерактивная доска рисования + отправка в Telegram)
void uiDoodleOpen();
void uiDoodleTick();
bool uiDoodleDrag(int x, int y, bool first); // рисование пальцем в реальном времени
bool uiDoodleTouch(int x, int y);            // нажатия по кнопкам панели

// 25: Фокус / Помодоро (25/5 мин) + фоновые звуки с SD + кнопка «Карточка утра»
void uiFocusOpen();
void uiFocusTick();
bool uiFocusTouch(int x, int y);

// Полноэкранная «Карточка утра» (после будильника или по команде)
void uiMorningOpen(const Weather& wx);
bool uiMorningTouch(int x, int y);
