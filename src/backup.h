#pragma once
#include <Arduino.h>

class AsyncWebServer;

// Полный экспорт и импорт всех настроек станции (wxstation, wsens, integr, telegram, buscfg, smart, v3, v4) в 1 JSON.
String backupBuildJson();
void   backupRegisterWeb(AsyncWebServer& srv);
bool   backupTakeForceFlush();
bool   backupHasForceFlush();
