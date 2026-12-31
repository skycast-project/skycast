#pragma once
#include <Arduino.h>
#include "weather.h"

// Фоновая сетевая задача (Core 0): неблокирующее обновление погоды и транспорта.
// Исключает зависания тачскрина, анимаций и звука во время HTTPS-запросов.

void netWorkerStart();
void netWorkerTriggerWeather();
bool netWorkerWeatherBusy();

// Если задача завершила обновление погоды, копирует результат и возвращает true.
bool netWorkerTakeWeather(Weather& outWx, bool& outOk, String& outErr);

// Если задача получила 16-часовую историю давления (мм рт. ст., [0] — самый свежий час), отдаёт её один раз.
bool netWorkerTakePressureHist(float* out, int maxN, int& outCount);

// Геомагнитный Kp-индекс (NOAA SWPC, обновляется раз в 3 часа в фоне)
bool netWorkerGetKp(float& curKp, float* hist8, int& histN);

// Общий мьютекс для HTTPS/TLS-запросов (Telegram, Open-Meteo, транспорт):
// исключает одновременные тяжёлые TLS-рукопожатия mbedTLS в ограниченной внутренней RAM.
void netTlsLock();
void netTlsUnlock();
bool netWorkerStackInDram();
