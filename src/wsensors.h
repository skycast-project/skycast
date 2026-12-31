#pragma once
// ============================================================
// ДАТЧИКИ ПО Wi-Fi: станция принимает показания от внешних ESP8266/ESP32 датчиков
// и рассылает UDP-маячок на порту 42175 (SKYCAST-DISCOVER/1) для автопоиска без IP.
//   POST /api/sensor  JSON: {"id":"balkon","k":"ключ","s":[{"n":"bme1","t":12.3,"h":65,"p":1013.2}]}
//   GET  /api/sensor?id=balkon&n=sens&t=12.3&h=65&p=1013.2&b=4.12&rssi=-65&k=ключ
// Если параметр n не передан (например, от PixelSensor_ESP8266), подставляется "sens".
// ============================================================
#include <Arduino.h>
#include <ArduinoJson.h>

class AsyncWebServer;

void wsensorsInit();                              // в setup(): загрузка настроек из NVS
void wsensorsStartDiscovery();                    // в setup() после Wi-Fi: запуск UDP-маячка 42175
void wsensorsTick();                              // в loop(): UDP-маячок + безопасная отложенная запись NVS
void wsensorsRegisterWeb(AsyncWebServer& srv);    // до server.begin(): /api/sensor и /settings/sensors

// Бегущая строка (пустая строка - нечего показывать)
String   wsensorsLineText();
uint32_t wsensorsLineColor();   // 0xRRGGBB
int      wsensorsLineSpeed();   // 1..10

// Первое свежее значение датчика с галочкой "основной" / "в доме"
bool wsensorsMain(float& tempC, float& humPct, float& pressHpa);
bool wsensorsHome(float& tempC, float& humPct, float& pressHpa);

// Выбор источника для экрана «Дома» по каждому показателю:
//   metric: 0 температура, 1 влажность, 2 давление
//   sel: 0 = авто (первый датчик со свежими данными), 1..N = номер датчика (1-based)
int  wsensorsSrc(int metric);
bool wsensorsPick(int sel, float& tempC, float& humPct, float& pressHpa);

// Перечисление датчиков (для /api/state, Telegram, HA)
int  wsensorsCount();
bool wsensorsInfo(int idx, String& key, String& label);
bool wsensorsValues(int idx, float& tempC, float& humPct, float& pressHpa, uint32_t& ageMs);
bool wsensorsExtra(int idx, float& battV, int& rssi);
int  wsensorsStaleMin();
// Сырое давление (гПа, без интернет-поправки высоты) первого свежего Wi-Fi датчика (приоритет: основной -> дом -> любой)
bool wsensorsRawPressureHpa(float& outRawHpa);

// Экспорт / импорт для полного JSON-бэкапа
void wsensorsExportJson(JsonObject out);
void wsensorsImportJson(JsonObjectConst in);
