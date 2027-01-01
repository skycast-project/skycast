#pragma once
#include <Arduino.h>
#include <ArduinoJson.h>

// Транспорт: данные с bus-сервиса роутера или напрямую с API Ярославской области.
// Сетевые запросы выполняются в фоновой задаче (transportPollBackground), loop() не блокируется.
void transportBegin(const char* const* stops, int count);
void transportPollBackground();                 // вызывать из фоновой сетевой задачи (Core 0)
void transportTick(uint32_t nowMs, bool activeScreen = false);  // только перерисовка (без сети!)
void transportDraw();
void transportForceRefresh();

bool transportHasData();
const char* transportStopName(int idx = 0);
int  transportStopCount();
bool transportIsDirect();
void transportJson(String& out);                // JSON-массив маршрутов
void transportFillState(JsonDocument& doc);     // заполнить поля "bus" и "bus_stops" для /api/state
String transportSummaryText();                  // текстовая сводка для Telegram /bus
bool   transportNextBus(char* outNum, size_t numSz, char* outStop, size_t stopSz, int& outMin);
void transportSaveStops(const char* s1, const char* s2, const char* s3);
void transportSetDirect(bool on);               // true - не использовать сервис роутера
