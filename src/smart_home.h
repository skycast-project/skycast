#pragma once
#include <Arduino.h>
#include <ArduinoJson.h>

class AsyncWebServer;

#define SMART_BTN_COUNT  6
#define SMART_INFO_COUNT 4

struct SmartBtn {
  char     label[32];
  char     topic[96];
  char     payload[48];
  char     stateTopic[96];
  uint32_t color;
  bool     stateOn;
  uint32_t lastPressMs;
};

struct SmartInfo {
  char     label[24];
  char     topic[96];
  char     unit[12];
  char     value[28];
  bool     hasVal;
  uint32_t updatedMs;
};

struct SmartMedia {
  char     title[80];
  char     artist[64];
  char     source[32];
  char     state[16];     // playing / paused / idle / off
  int      progress;      // 0..100
  int      volume;        // 0..100
  bool     hasData;
  uint32_t updatedMs;
};

void smartInit();
void smartTick();                                        // в loop(): отложенная запись NVS
void smartRegisterWeb(AsyncWebServer& srv);              // /settings/smart, /api/smart, /api/smart/press, /api/timer

int      smartBtnCount();
bool     smartGetBtn(int idx, SmartBtn& out);
bool     smartPressBtn(int idx);                         // отправить MQTT-команду для плитки idx
void     smartOnMqttMessage(const char* topic, const char* payload);
uint32_t smartVersion();                                 // растёт при смене настроек/состояний

// Инфо-плитки HA на экране «Умный дом»
bool     smartGetInfo(int idx, SmartInfo& out);
String   smartInfoTopic(int idx);

// Медиаплеер Home Assistant (экран «Сейчас играет»)
void     smartGetMedia(SmartMedia& out);
bool     smartMediaCmd(const char* cmd);                 // prev / play_pause / next / vol_down / vol_up

// Получить stateTopic кнопки (для подписки в integrations.cpp)
String   smartBtnStateTopic(int idx);

// Экспорт / импорт для полного JSON-бэкапа
void smartExportJson(JsonObject out);
void smartImportJson(JsonObjectConst in);
