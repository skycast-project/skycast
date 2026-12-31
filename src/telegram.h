#pragma once
// ============================================================
// TELEGRAM: уведомления, автоалерты и удалённое управление станцией SKYCAST.
// Команды: /status, /weather, /temp, /sensors, /bus, /screen, /say, /timer, /alerts, /menu, /ip, /reboot, /help
// ============================================================
#include <Arduino.h>
#include <ArduinoJson.h>
#include "weather.h"

class AsyncWebServer;

struct TelegramConfig {
  bool enabled  = false;   // включить интеграцию целиком
  bool onBoot   = true;    // сообщение при запуске станции
  bool onAlarm  = true;    // сообщение при срабатывании будильника / таймера
  bool commands = true;    // отвечать на команды боту
  int  statusMin = 0;      // периодическая сводка, минут (0 - не присылать)
  String token = "";       // токен бота вида 123456789:AA...
  String chat  = "";       // id чата

  // Внешние датчики (по Wi-Fi)
  bool   sendSensors = false;
  int    sensorMin = 30;
  String sensorKeys = "";

  // Автоматические умные уведомления
  bool   alertFrost       = false;   // предупреждать о ночных заморозках (<= 0 °C)
  bool   alertPresDrop    = false;   // резкое изменение давления (>= 4 мм рт. ст. за 3 ч)
  bool   alertSensOffline = false;   // датчик Wi-Fi пропал со связи
  float  alertTempLo      = -99.0f;  // порог низкой температуры датчика (-99 = выкл)
  float  alertTempHi      = 99.0f;   // порог высокой температуры датчика (99 = выкл)
};

void telegramInit();
void telegramStart();
void telegramFlushIfNeeded();   // в loop(): безопасная отложенная запись NVS
void telegramRegisterWeb(AsyncWebServer& srv);

TelegramConfig telegramGetConfig();
void telegramSetConfig(const TelegramConfig& c);

void telegramSetWeather(const Weather& w);
void telegramSend(const String& text, bool withMenu = false);
void telegramRequestShot();     // отправить живой скриншот экрана в Telegram
void telegramRequestBackup();   // отправить полный JSON-бэкап настроек файлом (sendDocument)
bool telegramTakeBanner(char* out, size_t n);

void telegramNotifyBoot(const char* ip, int rssi);
void telegramNotifyAlarm(int hour, int minute);
void telegramNotifyTimer(const char* label);

String telegramStatus();
bool   telegramStackInDram();

// Экспорт / импорт для полного JSON-бэкапа
void telegramExportJson(JsonObject out);
void telegramImportJson(JsonObjectConst in);
