#pragma once
#include <time.h>

// Экран "Дома": показания комнатного датчика и график за 3/6/12/24 часа.
void uiHomeInit();                       // в setup(): загрузка сохранённой суточной истории из LittleFS
void uiHomeSampleTick();                 // вызывать в loop() независимо от активного экрана (пишет историю раз в 5 мин)
void uiHomeOpen();                       // нарисовать экран (создаёт буфер при первом вызове)
void uiHomeTick(const tm* t);            // вызывать часто на экране "Дома": перерисовка раз в несколько секунд
// Касание. Возвращает true, если нужно выйти на главный экран.
bool uiHomeTouch(int x, int y);
void uiHomeClose();                      // освободить буфер

// Экспорт суточной истории для веб-графика (GET /api/history?m=0|1|2&h=3..24)
#include <Arduino.h>
String uiHomeHistoryJson(int metric, int hours);
