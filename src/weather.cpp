#include "weather.h"
#include <time.h>
#include "config.h"
#include "settings.h"
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <math.h>

int dayKey(time_t t) {
  tm lt;
  localtime_r(&t, &lt);
  return lt.tm_year * 400 + lt.tm_yday;
}

// GET + разбор JSON с фильтром (экономит память). Сертификат сервера не проверяется.
// err - короткий текст для подвала экрана (место там узкое, ~25 символов), подробности идут в Serial.
// fatal = true: повторять запрос бессмысленно (нет связи, ключ не принят, лимит) - второй запрос не делаем.
static bool getJson(const char* path, JsonDocument& doc, JsonDocument& filter, String& err, bool& fatal) {
  fatal = false;
  String url = String("https://api.openweathermap.org/data/2.5/") + path +
               "?lat=" + String(g_set.lat, 6) + "&lon=" + String(g_set.lon, 6) +
               "&units=metric&lang=ru&appid=" + g_set.owmKey;

  WiFiClientSecure client;
  client.setInsecure();
  client.setTimeout(15);

  HTTPClient http;
  http.setConnectTimeout(10000);
  http.setTimeout(10000);
  http.useHTTP10(true);   // без chunked - поток можно парсить напрямую
  int code = -1;
  for (int attempt = 0; attempt < 2; attempt++) {   // повтор при обрыве связи
    if (!http.begin(client, url)) { err = "http.begin"; return false; }
    code = http.GET();
    if (code == HTTP_CODE_OK) break;
    http.end();
    if (code >= 0) break;                            // HTTP-ошибку не повторяем
    delay(400);
  }
  if (code != HTTP_CODE_OK) {
    Serial.printf("OWM %s: HTTP %d (%s)\n", path, code, HTTPClient::errorToString(code).c_str());
    if (code == 401) {
      err = "ключ не принят";
      fatal = true;
      Serial.println("OWM: 401 - ключ неверный, либо ещё не активирован (новый ключ работает через 10 минут - 2 часа после регистрации)");
    } else if (code == 429) {
      err = "лимит запросов";
      fatal = true;
    } else if (code < 0) {
      err = "нет связи с OWM";
    } else {
      err = "HTTP " + String(code);
    }
    http.end();
    return false;
  }
  DeserializationError je =
      deserializeJson(doc, http.getStream(), DeserializationOption::Filter(filter));
  http.end();
  if (je) { err = String("JSON: ") + je.c_str(); return false; }
  return true;
}

static bool fetchCurrent(CurrentWx& c, String& err, bool& fatal) {
  JsonDocument filter;
  filter["main"]["temp"] = true;
  filter["main"]["feels_like"] = true;
  filter["main"]["humidity"] = true;
  filter["main"]["pressure"] = true;
  filter["wind"]["speed"] = true;
  filter["wind"]["deg"] = true;
  filter["clouds"]["all"] = true;
  filter["sys"]["sunrise"] = true;
  filter["sys"]["sunset"] = true;
  filter["weather"][0]["icon"] = true;
  filter["weather"][0]["description"] = true;

  JsonDocument doc;
  if (!getJson("weather", doc, filter, err, fatal)) return false;
  if (doc["main"]["temp"].isNull()) { err = "пустой ответ"; return false; }   // иначе на экране тихо появилось бы 0 градусов

  c.temp         = doc["main"]["temp"] | 0.0f;
  c.feels        = doc["main"]["feels_like"] | c.temp;
  c.humidity     = doc["main"]["humidity"] | 0;
  c.pressureMmHg = (int)lroundf((doc["main"]["pressure"] | 0.0f) * 0.750062f);
  c.wind         = doc["wind"]["speed"] | 0.0f;
  c.windDeg      = doc["wind"]["deg"] | 0;
  c.clouds       = doc["clouds"]["all"] | 0;
  c.sunrise      = (time_t)(doc["sys"]["sunrise"] | 0L);
  c.sunset       = (time_t)(doc["sys"]["sunset"] | 0L);
  strlcpy(c.icon, doc["weather"][0]["icon"] | "01d", sizeof(c.icon));
  strlcpy(c.desc, doc["weather"][0]["description"] | "", sizeof(c.desc));
  return true;
}

// Прогноз на 5 суток с шагом 3 ч -> группируем по локальным датам
static bool fetchForecast(Weather& w, String& err, bool& fatal) {
  JsonDocument filter;
  filter["list"][0]["dt"] = true;
  filter["list"][0]["main"]["temp"] = true;
  filter["list"][0]["weather"][0]["icon"] = true;
  filter["list"][0]["pop"] = true;            // вероятность осадков (0..1)

  JsonDocument doc;
  if (!getJson("forecast", doc, filter, err, fatal)) return false;

  const time_t nowT = time(nullptr);
  struct tm nowTm; localtime_r(&nowT, &nowTm);
  const int todayYday = nowTm.tm_yday;
  int popRest = 0;                      // максимум по оставшимся часам сегодня
  struct Acc { int key; int bestDiff; DayWx d; } acc[5];
  int n = 0;
  w.hourCount = 0;

  for (JsonObject e : doc["list"].as<JsonArray>()) {
    time_t dt = (time_t)(e["dt"] | 0L);
    if (!dt) continue;
    float t = e["main"]["temp"] | 0.0f;
    const char* ic = e["weather"][0]["icon"] | "01d";
    const int popPct = (int)lroundf((e["pop"] | 0.0f) * 100.0f);

    if (dt >= nowT - 1800 && w.hourCount < 8) {
      w.hours[w.hourCount].ts   = dt;
      w.hours[w.hourCount].temp = t;
      w.hours[w.hourCount].pop  = popPct;
      w.hourCount++;
    }

    tm lt;
    localtime_r(&dt, &lt);
    int key = lt.tm_year * 400 + lt.tm_yday;

    int idx = -1;
    for (int i = 0; i < n; i++) if (acc[i].key == key) { idx = i; break; }
    if (idx < 0) {
      if (n >= 5) break;                 // записи идут по времени - дальше новые дни
      idx = n++;
      acc[idx].key = key;
      acc[idx].bestDiff = 99;
      acc[idx].d.ts = dt;
      acc[idx].d.tmin = acc[idx].d.tmax = t;
    acc[idx].d.pop = 0;
      strlcpy(acc[idx].d.icon, "01d", sizeof(acc[idx].d.icon));
    }
    DayWx& d = acc[idx].d;
    if (t < d.tmin) d.tmin = t;
    if (t > d.tmax) d.tmax = t;
    if (popPct > d.pop) d.pop = popPct;   // за день - максимум из 3-часовых значений
    if (lt.tm_yday == todayYday && dt >= nowT && popPct > popRest) popRest = popPct;

    // иконка дня - ближайшая к 13:00 запись
    int diff = abs(lt.tm_hour - 13);
    if (diff < acc[idx].bestDiff) {
      acc[idx].bestDiff = diff;
      d.ts = dt;
      strlcpy(d.icon, ic, sizeof(d.icon));
      d.icon[2] = 'd';
    }
  }
  if (n == 0) { err = "пустой прогноз"; return false; }

  w.dayCount = n;
  w.popNow = popRest;
  for (int i = 0; i < n; i++) w.days[i] = acc[i].d;
  return true;
}




// ================= Pirate Weather (формат Dark Sky) =================
static int pwToOwm(const char* icon) {
  if (!icon) return 4;
  if (!strcmp(icon, "clear-day")) return 1;
  if (!strcmp(icon, "clear-night")) return 1;
  if (!strcmp(icon, "partly-cloudy-day")) return 3;
  if (!strcmp(icon, "partly-cloudy-night")) return 3;
  if (!strcmp(icon, "cloudy")) return 4;
  if (!strcmp(icon, "fog")) return 50;
  if (!strcmp(icon, "rain")) return 10;
  if (!strcmp(icon, "snow")) return 13;
  if (!strcmp(icon, "sleet")) return 13;
  if (!strcmp(icon, "thunderstorm")) return 11;
  if (!strcmp(icon, "wind")) return 4;
  return 4;
}

static bool fetchPirateWeather(Weather& w, String& err) {
  if (!g_set.pwKey[0]) { err = "нет ключа Pirate Weather"; return false; }
  char url[360];
  snprintf(url, sizeof(url),
           "https://api.pirateweather.net/forecast/%s/%.4f,%.4f?units=si&lang=ru&exclude=minutely,alerts",
           g_set.pwKey, (double)g_set.lat, (double)g_set.lon);

  WiFiClientSecure client;
  client.setInsecure();
  HTTPClient http;
  http.setConnectTimeout(10000);
  http.setTimeout(15000);
  int code = -1;
  for (int a = 0; a < 2; a++) {
    if (!http.begin(client, url)) { err = "http.begin"; return false; }
    code = http.GET();
    if (code == HTTP_CODE_OK) break;
    http.end();
    if (code > 0) break;
    delay(400);
  }
  if (code != HTTP_CODE_OK) {
    http.end();
    err = (code < 0) ? "нет связи с Pirate Weather" : (String("HTTP ") + code);
    return false;
  }

  JsonDocument doc;
  DeserializationError je = deserializeJson(doc, http.getStream());
  http.end();
  if (je) { err = String("JSON: ") + je.c_str(); return false; }

  JsonObject c = doc["currently"];
  if (c.isNull()) { err = "нет блока currently"; return false; }

  const char* icon = c["icon"] | "cloudy";
  w.cur.temp     = c["temperature"] | 0.0f;
  w.cur.feels    = c["apparentTemperature"] | w.cur.temp;
  w.cur.humidity = (int)lroundf((c["humidity"] | 0.0f) * 100.0f);
  w.cur.pressureMmHg = (int)lroundf((c["pressure"] | 1013.0f) * 0.750062f);
  w.cur.wind     = c["windSpeed"] | 0.0f;
  w.cur.windGust = c["windGust"] | (w.cur.wind * 1.35f);
  w.cur.windDeg  = (int)lroundf(c["windBearing"] | 0.0f);
  w.cur.clouds   = (int)lroundf((c["cloudCover"] | 0.0f) * 100.0f);
  {
    const bool night = strstr(icon, "night") != nullptr;
    snprintf(w.cur.icon, sizeof(w.cur.icon), "%02d%c", pwToOwm(icon), night ? 'n' : 'd');
    strlcpy(w.cur.desc, c["summary"] | "Погода", sizeof(w.cur.desc));
  }

  {
    const time_t nowT = time(nullptr);
    struct tm nowTm; localtime_r(&nowT, &nowTm);
    int popRest = 0;
    w.hourCount = 0;
    int hStep = 0;
    for (JsonObject h : doc["hourly"]["data"].as<JsonArray>()) {
      const time_t ht = h["time"] | 0;
      if (ht < nowT - 1800) continue;
      const int pp = (int)lroundf((h["precipProbability"] | 0.0f) * 100.0f);
      if ((hStep % 3) == 0 && w.hourCount < 8) {
        w.hours[w.hourCount].ts   = ht;
        w.hours[w.hourCount].temp = h["temperature"] | w.cur.temp;
        w.hours[w.hourCount].pop  = pp;
        w.hours[w.hourCount].wind = h["windSpeed"] | w.cur.wind;
        w.hours[w.hourCount].gust = h["windGust"]  | w.cur.windGust;
        const char* hi = h["icon"] | "cloudy";
        snprintf(w.hours[w.hourCount].icon, 4, "%02d%c", pwToOwm(hi), strstr(hi, "night") ? 'n' : 'd');
        w.hourCount++;
      }
      hStep++;
      struct tm htm; localtime_r(&ht, &htm);
      if (htm.tm_yday != nowTm.tm_yday) continue;
      if (pp > popRest) popRest = pp;
    }
    w.popNow = popRest;
  }
  JsonArray days = doc["daily"]["data"];
  w.dayCount = 0;
  for (int i = 0; i < 5 && i < (int)days.size(); i++) {
    JsonObject d = days[i];
    DayWx& out = w.days[w.dayCount];
    out.ts   = d["time"] | (time_t)(w.updated + i * 86400);
    out.tmax = d["temperatureMax"] | 0.0f;
    out.tmin = d["temperatureMin"] | 0.0f;
    out.pop  = (int)lroundf((d["precipProbability"] | 0.0f) * 100.0f);
    snprintf(out.icon, sizeof(out.icon), "%02d" "d", pwToOwm(d["icon"] | "cloudy"));
    if (i == 0) {
      if (d["sunriseTime"].is<time_t>()) w.cur.sunrise = d["sunriseTime"].as<time_t>();
      if (d["sunsetTime"].is<time_t>())  w.cur.sunset  = d["sunsetTime"].as<time_t>();
    }
    w.dayCount++;
  }

  {
    char line[96]; int p = 0;
    p += snprintf(line + p, sizeof(line) - p, "Осадки по дням (Pirate):");
    for (int i = 0; i < w.dayCount && p < (int)sizeof(line) - 8; i++)
      p += snprintf(line + p, sizeof(line) - p, " %d%%", w.days[i].pop);
    Serial.println(line);
  }
  w.hasCur = true;
  w.updated = time(nullptr);
  err = "";
  return true;
}


// История давления из архива Open-Meteo: без ключа, по координатам из настроек.
int weatherFetchPressureHistory(float* out, int maxN) {
  if (!out || maxN <= 0) return 0;

  char path[300];
  snprintf(path, sizeof(path),
           "/v1/forecast?latitude=%.4f&longitude=%.4f"
           "&hourly=pressure_msl&past_hours=16&forecast_hours=1&timezone=auto",
           (double)g_set.lat, (double)g_set.lon);

  // HTTPS, а при обрыве рукопожатия - обычный HTTP: сервер отдаёт те же данные.
  for (int secure = 1; secure >= 0; secure--) {
    char url[340];
    snprintf(url, sizeof(url), "%s://api.open-meteo.com%s", secure ? "https" : "http", path);

    int code = -1;
    String payload;

    if (secure) {
      WiFiClientSecure client;
      client.setInsecure();
      client.setTimeout(15);
      HTTPClient http;
      http.setConnectTimeout(10000);
      http.setTimeout(15000);
      http.setReuse(false);
      for (int attempt = 0; attempt < 2; attempt++) {
        if (!http.begin(client, url)) break;
        code = http.GET();
        if (code == HTTP_CODE_OK) { payload = http.getString(); http.end(); break; }
        Serial.printf("История: HTTPS попытка %d, код %d (%s)\n", attempt + 1, code, http.errorToString(code).c_str());
        http.end();
        delay(400);
      }
    } else {
      WiFiClient client;
      HTTPClient http;
      http.setConnectTimeout(10000);
      http.setTimeout(15000);
      http.setReuse(false);
      for (int attempt = 0; attempt < 2; attempt++) {
        if (!http.begin(client, url)) break;
        code = http.GET();
        if (code == HTTP_CODE_OK) { payload = http.getString(); http.end(); break; }
        Serial.printf("История: HTTP попытка %d, код %d\n", attempt + 1, code);
        http.end();
        delay(400);
      }
    }

    if (code != HTTP_CODE_OK) continue;
    if (payload.length() < 20) {
      Serial.printf("История: %s, пустое тело (%u байт)\n", secure ? "HTTPS" : "HTTP", (unsigned)payload.length());
      continue;
    }

    JsonDocument doc;
    DeserializationError je = deserializeJson(doc, payload);
    if (je) {
      Serial.printf("История: JSON ошибка %s (тело %u байт, начало: %.40s)\n",
                    je.c_str(), (unsigned)payload.length(), payload.c_str());
      continue;
    }

    JsonArray arr = doc["hourly"]["pressure_msl"];
    const int n = (int)arr.size();
    int filled = 0;
    for (int i = n - 1; i >= 0 && filled < maxN; i--) {
      if (arr[i].is<float>() || arr[i].is<int>()) {
        out[filled++] = arr[i].as<float>() * 0.750062f;   // гПа -> мм рт. ст.
      }
    }
      return filled;
  }

  Serial.println("История: не удалось получить ни по HTTPS, ни по HTTP");
  return 0;
}



// ================= Погода с роутера (skycast-wx -> Open-Meteo) =================
static bool fetchRouterWeather(Weather& w, String& err) {
  const char* host = g_bus.host[0] ? g_bus.host : "192.168.1.1";
  const char* h2 = strncmp(host, "http://", 7) == 0 ? host + 7 : host;
  char url[256];
  snprintf(url, sizeof(url), "http://%s:%u/wx/wx?lat=%.4f&lon=%.4f",
           h2, (unsigned)g_bus.port, (double)g_set.lat, (double)g_set.lon);

  WiFiClient client;
  HTTPClient http;
  http.setConnectTimeout(6000);
  http.setTimeout(12000);
  if (!http.begin(client, url)) { err = "router begin"; return false; }
  int code = http.GET();
  if (code != HTTP_CODE_OK) {
    err = "router HTTP " + String(code);
    http.end();
    return false;
  }
  JsonDocument doc;
  DeserializationError je = deserializeJson(doc, http.getStream());
  http.end();
  if (je) { err = String("router JSON: ") + je.c_str(); return false; }
  if (!(doc["has"] | false)) { err = "router: has=false"; return false; }

  CurrentWx& c = w.cur;
  c.temp = doc["temp"] | 0.0f;
  c.feels = doc["feels"] | c.temp;
  c.humidity = doc["humidity"] | 0;
  c.pressureMmHg = doc["pressure_mmhg"] | 0;
  c.wind = doc["wind_ms"] | 0.0f;
  c.windGust = doc["wind_gust"] | (c.wind * 1.45f);
  c.windDeg = doc["wind_deg"] | 0;
  c.clouds = doc["clouds"] | 0;
  c.sunrise = (time_t)(doc["sunrise"] | 0L);
  c.sunset = (time_t)(doc["sunset"] | 0L);
  // Защита от двойного сдвига TZ: некоторые роутерные прокси отдают локальное время как UTC unixtime.
  // Если солнечный полдень (среднее между восходом и закатом) становится заметно ближе к 12:30 после вычета tzHours, корректируем.
  if (c.sunrise > 0 && c.sunset > c.sunrise && g_set.tzHours != 0) {
    time_t midRaw = (c.sunrise + c.sunset) / 2;
    time_t midFix = midRaw - (time_t)g_set.tzHours * 3600L;
    tm m1{}, m2{};
    localtime_r(&midRaw, &m1);
    localtime_r(&midFix, &m2);
    int d1 = abs((m1.tm_hour * 60 + m1.tm_min) - 750);
    int d2 = abs((m2.tm_hour * 60 + m2.tm_min) - 750);
    if (d1 > 110 && d2 + 60 < d1) {
      c.sunrise -= (time_t)g_set.tzHours * 3600L;
      c.sunset  -= (time_t)g_set.tzHours * 3600L;
    }
  }
  strlcpy(c.icon, doc["icon"] | "01d", sizeof(c.icon));
  strlcpy(c.desc, doc["desc"] | "", sizeof(c.desc));
  w.hasCur = true;
  w.popNow = doc["pop_now"] | 0;
  w.updated = (time_t)(doc["updated"] | (long)time(nullptr));

  w.dayCount = 0;
  JsonArray days = doc["days"].as<JsonArray>();
  for (JsonObject d : days) {
    if (w.dayCount >= 5) break;
    DayWx& out = w.days[w.dayCount];
    out.ts = (time_t)(d["ts"] | 0L);
    out.tmin = d["tmin"] | 0.0f;
    out.tmax = d["tmax"] | 0.0f;
    out.pop = d["pop"] | 0;
    strlcpy(out.icon, d["icon"] | "01d", sizeof(out.icon));
    w.dayCount++;
  }
  w.hourCount = 0;
  JsonArray hArr = doc["hourly"].as<JsonArray>();
  if (!hArr.isNull()) {
    for (JsonObject h : hArr) {
      if (w.hourCount >= 8) break;
      w.hours[w.hourCount].ts   = (time_t)(h["ts"] | 0L);
      w.hours[w.hourCount].temp = h["temp"] | c.temp;
      w.hours[w.hourCount].pop  = h["pop"] | w.popNow;
      w.hours[w.hourCount].wind = h["wind"] | c.wind;
      w.hours[w.hourCount].gust = h["gust"] | c.windGust;
      strlcpy(w.hours[w.hourCount].icon, h["icon"] | c.icon, 4);
      w.hourCount++;
    }
  }
  // Если роутер отдал только дневной прогноз, строим плавную суточную кривую на 24 ч (шаг 3 ч)
  if (w.hourCount < 4 && w.dayCount > 0) {
    time_t nowT = time(nullptr);
    if (nowT < 1600000000L) nowT = w.updated;
    float tLo = w.days[0].tmin, tHi = w.days[0].tmax;
    float tMid = (tLo + tHi) * 0.5f, tAmp = (tHi - tLo) * 0.5f;
    for (int i = 0; i < 8; i++) {
      time_t ts = nowT + i * 3 * 3600L;
      tm lt; localtime_r(&ts, &lt);
      // Максимум около 15:00, минимум около 03:00
      float ang = ((float)lt.tm_hour - 15.0f) * 0.261799f;
      float est = tMid + tAmp * cosf(ang);
      if (i == 0) est = c.temp;
      else if (i == 1) est = est * 0.65f + c.temp * 0.35f;
      int di = (dayKey(ts) == dayKey(nowT) || w.dayCount < 2) ? 0 : 1;
      w.hours[i].ts   = ts;
      w.hours[i].temp = est;
      w.hours[i].pop  = (i == 0) ? w.popNow : w.days[di].pop;
      w.hours[i].wind = c.wind;
      w.hours[i].gust = c.windGust;
      strlcpy(w.hours[i].icon, (i == 0) ? c.icon : w.days[di].icon, 4);
      if (lt.tm_hour < 7 || lt.tm_hour >= 21) w.hours[i].icon[2] = 'n';
    }
    w.hourCount = 8;
  }
  Serial.printf("Погода: роутер ok, дней %d, часов %d\n", w.dayCount, w.hourCount);
  return true;
}

// ================= Прямой Open-Meteo (бесплатно, без API-ключей) =================
static char g_lastWxSrc[40] = "";

const char* weatherLastSourceName() { return g_lastWxSrc; }

static void wmoToOwm(int code, bool isDay, char outIcon[4], char* outDesc, size_t descLen) {
  const char* base = "03";
  const char* desc = "облачно";
  if (code == 0) { base = "01"; desc = "ясно"; }
  else if (code == 1) { base = "02"; desc = "преимущественно ясно"; }
  else if (code == 2) { base = "03"; desc = "переменная облачность"; }
  else if (code == 3) { base = "04"; desc = "пасмурно"; }
  else if (code == 45 || code == 48) { base = "50"; desc = "туман"; }
  else if (code >= 51 && code <= 55) { base = "09"; desc = "морось"; }
  else if (code == 56 || code == 57) { base = "09"; desc = "ледяная морось"; }
  else if (code == 61) { base = "10"; desc = "небольшой дождь"; }
  else if (code == 63) { base = "10"; desc = "дождь"; }
  else if (code == 65) { base = "10"; desc = "сильный дождь"; }
  else if (code == 66 || code == 67) { base = "10"; desc = "ледяной дождь"; }
  else if (code == 71) { base = "13"; desc = "небольшой снег"; }
  else if (code == 73) { base = "13"; desc = "снег"; }
  else if (code == 75) { base = "13"; desc = "сильный снег"; }
  else if (code == 77) { base = "13"; desc = "снежная крупа"; }
  else if (code >= 80 && code <= 82) { base = "09"; desc = "ливень"; }
  else if (code == 85 || code == 86) { base = "13"; desc = "снегопад"; }
  else if (code == 95) { base = "11"; desc = "гроза"; }
  else if (code == 96 || code == 99) { base = "11"; desc = "гроза с градом"; }
  outIcon[0] = base[0];
  outIcon[1] = base[1];
  outIcon[2] = isDay ? 'd' : 'n';
  outIcon[3] = 0;
  if (outDesc && descLen) strlcpy(outDesc, desc, descLen);
}

static bool fetchOpenMeteo(Weather& w, String& err) {
  char path[600];
  snprintf(path, sizeof(path),
           "/v1/forecast?latitude=%.4f&longitude=%.4f"
           "&current=temperature_2m,relative_humidity_2m,apparent_temperature,is_day,weather_code,cloud_cover,pressure_msl,wind_speed_10m,wind_gusts_10m,wind_direction_10m"
           "&daily=weather_code,temperature_2m_max,temperature_2m_min,sunrise,sunset,precipitation_probability_max"
           "&hourly=temperature_2m,precipitation_probability,weather_code,wind_speed_10m,wind_gusts_10m,is_day"
           "&wind_speed_unit=ms&timeformat=unixtime&forecast_days=5&timezone=auto",
           (double)g_set.lat, (double)g_set.lon);

  JsonDocument doc;
  bool parsed = false;

  for (int secure = 1; secure >= 0 && !parsed; secure--) {
    char url[640];
    snprintf(url, sizeof(url), "%s://api.open-meteo.com%s", secure ? "https" : "http", path);

    int code = -1;
    if (secure) {
      WiFiClientSecure client;
      client.setInsecure();
      client.setTimeout(15);
      HTTPClient http;
      http.setConnectTimeout(10000);
      http.setTimeout(15000);
      http.useHTTP10(true);
      if (http.begin(client, url)) {
        code = http.GET();
        if (code == HTTP_CODE_OK) {
          DeserializationError je = deserializeJson(doc, http.getStream());
          if (!je) parsed = true;
          else err = String("OM JSON: ") + je.c_str();
        } else {
          err = "OM HTTP " + String(code);
        }
        http.end();
      }
    } else {
      WiFiClient client;
      HTTPClient http;
      http.setConnectTimeout(10000);
      http.setTimeout(15000);
      http.useHTTP10(true);
      if (http.begin(client, url)) {
        code = http.GET();
        if (code == HTTP_CODE_OK) {
          DeserializationError je = deserializeJson(doc, http.getStream());
          if (!je) parsed = true;
          else err = String("OM JSON: ") + je.c_str();
        } else {
          err = "OM HTTP " + String(code);
        }
        http.end();
      }
    }
  }
  if (!parsed) return false;

  JsonObject cur = doc["current"].as<JsonObject>();
  if (cur.isNull() || cur["temperature_2m"].isNull()) {
    err = "OM: пустой ответ";
    return false;
  }

  CurrentWx& c = w.cur;
  c.temp         = cur["temperature_2m"] | 0.0f;
  c.feels        = cur["apparent_temperature"] | c.temp;
  c.humidity     = cur["relative_humidity_2m"] | 0;
  c.pressureMmHg = (int)lroundf((cur["pressure_msl"] | 1013.0f) * 0.750062f);
  c.wind         = cur["wind_speed_10m"] | 0.0f;
  c.windGust     = cur["wind_gusts_10m"] | (c.wind * 1.4f);
  c.windDeg      = cur["wind_direction_10m"] | 0;
  c.clouds       = cur["cloud_cover"] | 0;
  bool isDay     = (cur["is_day"] | 1) != 0;
  int  wcode     = cur["weather_code"] | 0;
  wmoToOwm(wcode, isDay, c.icon, c.desc, sizeof(c.desc));

  JsonObject daily = doc["daily"].as<JsonObject>();
  JsonArray dTime = daily["time"].as<JsonArray>();
  JsonArray dMin  = daily["temperature_2m_min"].as<JsonArray>();
  JsonArray dMax  = daily["temperature_2m_max"].as<JsonArray>();
  JsonArray dCode = daily["weather_code"].as<JsonArray>();
  JsonArray dPop  = daily["precipitation_probability_max"].as<JsonArray>();
  JsonArray dSr   = daily["sunrise"].as<JsonArray>();
  JsonArray dSs   = daily["sunset"].as<JsonArray>();

  if (dSr.size() > 0) c.sunrise = (time_t)(dSr[0] | (long long)0);
  if (dSs.size() > 0) c.sunset  = (time_t)(dSs[0] | (long long)0);

  w.dayCount = 0;
  for (size_t i = 0; i < dTime.size() && w.dayCount < 5; i++) {
    DayWx& d = w.days[w.dayCount];
    d.ts   = (time_t)(dTime[i] | (long long)0) + 43200;  // середина суток, чтобы dayKey точно совпал
    d.tmin = dMin[i] | 0.0f;
    d.tmax = dMax[i] | 0.0f;
    d.pop  = dPop[i] | 0;
    char tmpDesc[32];
    wmoToOwm(dCode[i] | 0, true, d.icon, tmpDesc, sizeof(tmpDesc));
    w.dayCount++;
  }

  // popNow + 8 точек почасового прогноза (шаг 3 ч) для метеографа
  int popRest = 0;
  w.hourCount = 0;
  const time_t nowT = time(nullptr);
  const int todayKey = dayKey(nowT);
  JsonArray hTime = doc["hourly"]["time"].as<JsonArray>();
  JsonArray hTemp = doc["hourly"]["temperature_2m"].as<JsonArray>();
  JsonArray hPop  = doc["hourly"]["precipitation_probability"].as<JsonArray>();
  JsonArray hCode = doc["hourly"]["weather_code"].as<JsonArray>();
  JsonArray hWind = doc["hourly"]["wind_speed_10m"].as<JsonArray>();
  JsonArray hGust = doc["hourly"]["wind_gusts_10m"].as<JsonArray>();
  JsonArray hDay  = doc["hourly"]["is_day"].as<JsonArray>();
  int hStep = 0;
  for (size_t i = 0; i < hTime.size() && i < hPop.size(); i++) {
    time_t ht = (time_t)(hTime[i] | (long long)0);
    if (ht < nowT - 1800) continue;
    int p = hPop[i] | 0;
    if ((hStep % 3) == 0 && w.hourCount < 8) {
      HourWx& hw = w.hours[w.hourCount];
      hw.ts   = ht;
      hw.temp = (i < hTemp.size()) ? (hTemp[i] | c.temp) : c.temp;
      hw.pop  = p;
      hw.wind = (i < hWind.size()) ? (hWind[i] | c.wind) : c.wind;
      hw.gust = (i < hGust.size()) ? (hGust[i] | c.windGust) : c.windGust;
      bool hIsDay = (i < hDay.size()) ? ((hDay[i] | 1) != 0) : true;
      int  hc     = (i < hCode.size()) ? (hCode[i] | wcode) : wcode;
      wmoToOwm(hc, hIsDay, hw.icon, nullptr, 0);
      w.hourCount++;
    }
    hStep++;
    if (dayKey(ht) == todayKey && p > popRest) popRest = p;
  }
  w.popNow = (popRest == 0 && w.dayCount > 0) ? w.days[0].pop : popRest;
  w.hasCur = true;
  w.updated = time(nullptr);
  err = "";
  Serial.printf("Погода: Open-Meteo ok (%.1f°C, дней %d)\n", (double)c.temp, w.dayCount);
  return true;
}

static bool hasValidOwmKey() {
  return g_set.owmKey[0] != 0 && strcmp(g_set.owmKey, "your-openweathermap-key") != 0;
}

static void ensureAstroSunTimes(Weather& w) {
  if (!w.hasCur) return;
  if (w.cur.sunrise > 1600000000L && w.cur.sunset > w.cur.sunrise) return;
  time_t nowT = time(nullptr);
  if (nowT < 1600000000L) return;
  tm lt{}; localtime_r(&nowT, &lt);
  // UTC-полночь текущего локального дня
  tm midLoc = lt;
  midLoc.tm_hour = 0; midLoc.tm_min = 0; midLoc.tm_sec = 0; midLoc.tm_isdst = -1;
  time_t localMidnight = mktime(&midLoc);
  time_t utcMidnight   = localMidnight + (time_t)g_set.tzHours * 3600L;
  int yday = lt.tm_yday + 1;
  float latR  = constrain(g_set.lat, -65.0f, 65.0f) * 0.01745329f;
  float declR = 23.44f * 0.01745329f * sinf(6.2831853f * (float)(284 + yday) / 365.0f);
  float cosH  = (-0.01454f - sinf(latR) * sinf(declR)) / (cosf(latR) * cosf(declR));
  if (cosH <= -0.999f || cosH >= 0.999f) return;
  float halfMin = acosf(cosH) * (180.0f / 3.14159265f) * 4.0f;
  float B = 6.2831853f * (float)(yday - 81) / 365.0f;
  float eotMin = 9.87f * sinf(2.0f * B) - 7.53f * cosf(B) - 1.5f * sinf(B);
  float noonUtcMin = 720.0f - 4.0f * g_set.lon - eotMin;
  w.cur.sunrise = utcMidnight + (time_t)lroundf((noonUtcMin - halfMin) * 60.0f);
  w.cur.sunset  = utcMidnight + (time_t)lroundf((noonUtcMin + halfMin) * 60.0f);
}

bool weatherUpdate(Weather& w, String& err) {
  auto finish = [&](bool ok) -> bool {
    if (ok) ensureAstroSunTimes(w);
    return ok;
  };
  // 3 — прямой Open-Meteo (без ключа)
  if (g_set.wxSrc == 3) {
    bool ok = fetchOpenMeteo(w, err);
    if (ok) strlcpy(g_lastWxSrc, "Open-Meteo", sizeof(g_lastWxSrc));
    return finish(ok);
  }

  // 1 — Pirate Weather (+ фолбэк на Open-Meteo)
  if (g_set.wxSrc == 1) {
    if (g_set.pwKey[0]) {
      String e;
      if (fetchPirateWeather(w, e)) {
        strlcpy(g_lastWxSrc, "Pirate Weather", sizeof(g_lastWxSrc));
        err = "";
        return finish(true);
      }
      Serial.printf("Погода: Pirate Weather не ответил (%s) -> резерв Open-Meteo\n", e.c_str());
    }
    String omErr;
    if (fetchOpenMeteo(w, omErr)) {
      strlcpy(g_lastWxSrc, "Open-Meteo (резерв)", sizeof(g_lastWxSrc));
      err = "";
      return finish(true);
    }
    err = omErr;
    return false;
  }

  // 2 — Роутер (+ фолбэк на Open-Meteo)
  if (g_set.wxSrc == 2) {
    String e;
    if (fetchRouterWeather(w, e)) {
      strlcpy(g_lastWxSrc, "Роутер", sizeof(g_lastWxSrc));
      err = "";
      return finish(true);
    }
    Serial.printf("Погода: роутер не ответил (%s) -> резерв Open-Meteo\n", e.c_str());
    String omErr;
    if (fetchOpenMeteo(w, omErr)) {
      strlcpy(g_lastWxSrc, "Open-Meteo (резерв)", sizeof(g_lastWxSrc));
      err = "";
      return finish(true);
    }
    err = e.length() ? e : omErr;
    return false;
  }

  // 0 — OpenWeatherMap (+ фолбэк на Open-Meteo, если ключ не задан или OWM не ответил)
  String e1, e2;
  bool okCur = false, okFc = false;
  if (hasValidOwmKey()) {
    bool fatal = false;
    okCur = fetchCurrent(w.cur, e1, fatal);
    if (okCur) w.hasCur = true;
    okFc = fatal ? false : fetchForecast(w, e2, fatal);
    if (okCur || okFc) {
      w.updated = time(nullptr);
      strlcpy(g_lastWxSrc, "OpenWeatherMap", sizeof(g_lastWxSrc));
      err = e1.length() ? e1 : e2;
      return finish(true);
    }
    Serial.printf("Погода: OWM ошибка (%s) -> резерв Open-Meteo\n", e1.c_str());
  } else {
    Serial.println("Погода: ключ OWM не задан -> использую Open-Meteo");
  }

  String omErr;
  if (fetchOpenMeteo(w, omErr)) {
    strlcpy(g_lastWxSrc, "Open-Meteo (авто)", sizeof(g_lastWxSrc));
    err = "";
    return finish(true);
  }
  err = e1.length() ? e1 : omErr;
  return false;
}

// ================= Геомагнитный Kp-индекс (NOAA SWPC, ~4.6 КБ, без ключа) =================
bool weatherFetchKpIndex(float& curKp, float* hist8, int& histN) {
  WiFiClientSecure client;
  client.setInsecure();
  client.setTimeout(12);
  HTTPClient http;
  http.setConnectTimeout(8000);
  http.setTimeout(12000);
  http.useHTTP10(true);
  if (!http.begin(client, "https://services.swpc.noaa.gov/products/noaa-planetary-k-index.json")) {
    return false;
  }
  int code = http.GET();
  if (code != HTTP_CODE_OK) {
    http.end();
    return false;
  }
  JsonDocument doc;
  DeserializationError je = deserializeJson(doc, http.getStream());
  http.end();
  if (je) return false;

  JsonArray arr = doc.as<JsonArray>();
  int total = (int)arr.size();
  if (total <= 0) return false;

  int start = total > 8 ? (total - 8) : 0;
  int n = 0;
  float lastVal = 0.0f;
  for (int i = start; i < total && n < 8; i++) {
    JsonVariant item = arr[i];
    float kp = NAN;
    if (item.is<JsonObject>()) {
      if (!item["Kp"].isNull()) kp = item["Kp"].as<float>();
      else if (!item["kp_index"].isNull()) kp = item["kp_index"].as<float>();
    } else if (item.is<JsonArray>() && item.size() >= 2) {
      if (i == 0 && item[1].is<const char*>() && strcmp(item[1].as<const char*>(), "Kp") == 0) continue;
      kp = item[1].as<float>();
    }
    if (isfinite(kp) && kp >= 0.0f && kp <= 9.5f) {
      if (hist8) hist8[n] = kp;
      lastVal = kp;
      n++;
    }
  }
  if (n <= 0) return false;
  curKp = lastVal;
  histN = n;
  Serial.printf("NOAA Kp: %.2f (%d точек)\n", (double)curKp, histN);
  return true;
}

// ================= Умный совет по одежде и погоде =================
void weatherAdviceRu(const Weather& w, float effT, int effH, char* out, size_t n) {
  if (!out || n == 0) return;
  if (!w.hasCur && !isfinite(effT)) {
    strlcpy(out, "Ожидание данных о погоде", n);
    return;
  }
  float t = isfinite(effT) ? effT : w.cur.temp;
  float fl = w.hasCur ? w.cur.feels : t;
  float wind = w.hasCur ? w.cur.wind : 0.0f;
  float gust = w.hasCur ? w.cur.windGust : wind;
  int pop = w.popNow;
  const char* ic = w.hasCur ? w.cur.icon : "03d";

  const char* clothes = "";
  if (fl <= -18.0f)      clothes = "Сильный мороз · пуховик, шапка";
  else if (fl <= -8.0f)  clothes = "Морозно · тёплая куртка, шарф";
  else if (fl <= 0.5f)   clothes = "Около нуля · зимняя куртка";
  else if (fl <= 8.0f)   clothes = "Прохладно · демисез. куртка";
  else if (fl <= 16.0f)  clothes = "Свежо · ветровка или свитер";
  else if (fl <= 23.0f)  clothes = "Комфортно · лёгкая одежда";
  else                   clothes = "Жарко · лёгкая одежда и вода";

  const char* extra = "";
  if (strncmp(ic, "11", 2) == 0)                     extra = " · гроза!";
  else if (gust >= 14.0f || wind >= 10.0f)           extra = " · сильный ветер";
  else if (t >= -2.5f && t <= 1.5f && (pop >= 30 || effH >= 85)) extra = " · гололёд";
  else if (strncmp(ic, "09", 2) == 0 || strncmp(ic, "10", 2) == 0 || (t > 1.0f && pop >= 55))
                                                     extra = " · возьмите зонт";
  else if (strncmp(ic, "13", 2) == 0 || (t <= 1.0f && pop >= 55))
                                                     extra = " · ожидается снег";

  snprintf(out, n, "%s%s", clothes, extra);
}

// ================= Изменение долготы дня за сутки (минуты) =================
static float daylightMinutesFor(float latDeg, int yday) {
  // Склонение Солнца (формула Купера), широта ограничена ±65° чтобы без полярных NaN
  float lat = constrain(latDeg, -65.0f, 65.0f) * 0.0174533f;
  float decl = 23.44f * 0.0174533f * sinf(6.283185f * (float)(284 + (yday + 1)) / 365.0f);
  float cosH = -tanf(lat) * tanf(decl);
  if (cosH >= 1.0f) return 0.0f;
  if (cosH <= -1.0f) return 1440.0f;
  return 2.0f * acosf(cosH) * (180.0f / 3.14159265f) * 4.0f;  // 4 мин на градус
}

int weatherDaylightDeltaMin(float latDeg, int yday) {
  float today = daylightMinutesFor(latDeg, yday);
  float yest  = daylightMinutesFor(latDeg, (yday + 364) % 365);
  return (int)lroundf(today - yest);
}
