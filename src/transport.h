#pragma once
#include <Arduino.h>
#include <ArduinoJson.h>

// Транспорт: данные с bus-сервиса роутера (http://192.168.1.1:8080/bus/rt?name=...).
// Поддерживается несколько остановок.
void transportBegin(const char* const* stops, int count);
void transportTick(uint32_t nowMs, bool activeScreen = false);
void transportDraw();
void transportForceRefresh();

bool transportHasData();
const char* transportStopName(int idx = 0);
int  transportStopCount();
void transportJson(String& out);              // JSON-массив маршрутов
void transportFillState(JsonDocument& doc);
void transportSaveStops(const char* s1, const char* s2, const char* s3);
void transportSetDirect(bool on);   // true - не использовать сервис роутера   // заполнить поля "bus" и "bus_stops" для /api/state
