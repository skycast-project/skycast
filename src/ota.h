#pragma once
#include <Arduino.h>

class AsyncWebServer;

// Страница /update: обновление прошивки (firmware.bin), диагностика и откат OTA, полный бэкап JSON.
void otaRegisterWeb(AsyncWebServer& srv);

// Инициализация диагностики (причина перезагрузки, слот OTA, журнал загрузок в LittleFS).
void otaInitHealth();

// Вызывать в loop(): через 60 с стабильной работы подтверждает OTA-прошивку (отменяет автооткат).
void otaTickHealth();

const char* otaResetReasonRu();
const char* otaPartitionLabel();
bool        otaIsConfirmed();
String      otaBootLogText();
