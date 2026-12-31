#pragma once
#include <Arduino.h>
#include <time.h>

struct CurrentWx {
  float  temp = 0, feels = 0, wind = 0, windGust = 0;
  int    humidity = 0;
  int    pressureMmHg = 0;
  int    windDeg = 0;
  int    clouds = 0;
  char   icon[4] = "01d";
  char   desc[64] = "";
  time_t sunrise = 0, sunset = 0;
};

struct DayWx {
  time_t ts = 0;          // момент внутри этого дня (для названия дня)
  float  tmin = 0, tmax = 0;
  int    pop = 0;         // вероятность осадков, %
  char   icon[4] = "01d"; // всегда дневной вариант
};

struct HourWx {
  time_t ts = 0;          // время прогноза (шаг ~3 ч)
  float  temp = 0;
  int    pop = 0;         // вероятность осадков, %
  float  wind = 0;        // ветер, м/с
  float  gust = 0;        // порывы, м/с
  char   icon[4] = "03d"; // код иконки (день/ночь)
};

struct Weather {
  bool      hasCur = false;
  CurrentWx cur;
  int       dayCount = 0;
  DayWx     days[5];
  int       hourCount = 0;
  HourWx    hours[8];     // 8 точек на ближайшие 24 ч (шаг 3 ч) для метеографа
  time_t    updated = 0;
  int       popNow = 0;   // максимум вероятности осадков по оставшимся часам сегодня
};

// Обновляет погоду. true, если получена хотя бы текущая погода или прогноз.
// В err - краткое описание проблемы (если что-то не получилось).
bool weatherUpdate(Weather& w, String& err);

// Название фактического источника последнего успешного обновления (OWM / Pirate / Роутер / Open-Meteo).
const char* weatherLastSourceName();

// История давления за последние часы из архива Open-Meteo (без ключа).
// out[0] - самое свежее значение, дальше в прошлое. Возвращает сколько заполнено.
int weatherFetchPressureHistory(float* out, int maxN);

// Ключ суток по локальному времени (для сравнения дат)
int dayKey(time_t t);

// Геомагнитный Kp-индекс (магнитные бури) из открытого API NOAA SWPC (без ключа)
bool weatherFetchKpIndex(float& curKp, float* hist8, int& histN);

// Умный краткий совет по одежде и погоде на русском языке
void weatherAdviceRu(const Weather& w, float effT, int effH, char* out, size_t n);

// Изменение продолжительности светового дня относительно вчера (в минутах, по широте и дню года)
int weatherDaylightDeltaMin(float latDeg, int yday);
