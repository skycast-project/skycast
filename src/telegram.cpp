#include "telegram.h"
#include "web_psram.h"
#include "config.h"
#include "backup.h"
#include "extra_data.h"
#include "v4_data.h"
#include "integrations.h"
#include "lgfx_crowpanel.h"
#include "net_worker.h"
#include "sensors.h"
#include "settings.h"
#include "transport.h"
#include "wsensors.h"
#include <esp_heap_caps.h>

#include <Preferences.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <ESPAsyncWebServer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/idf_additions.h>   // xTaskCreatePinnedToCore
#include <math.h>
#include <time.h>

#define TG_NS         "telegram"     // пространство NVS (до 15 символов)
#define TG_QUEUE      6              // сообщений в очереди
#define TG_TEXT_MAX   3500           // лимит Telegram 4096, оставляем запас
#define TG_POLL_MS    1000UL         // пауза между long-poll запросами getUpdates (timeout=10 с)
#define TG_TASK_STACK 11264          // во внутренней DRAM (PSRAM-стек вызывает мерцание RGB-экрана!)

// ------------------------------------------------------------
// Состояние
// ------------------------------------------------------------
static TelegramConfig    g_cfg;
static SemaphoreHandle_t g_mux   = nullptr;   // настройки, очередь, счётчики
static SemaphoreHandle_t g_wxMux = nullptr;   // последняя погода

static Weather g_wx;
static bool    g_wxSet = false;

static String  g_q[TG_QUEUE];
static bool    g_qMenu[TG_QUEUE];   // к сообщению приложить кнопки управления
static int     g_qHead = 0, g_qCount = 0;

static uint32_t g_sent = 0, g_fail = 0;
static uint32_t g_sensorsSent = 0, g_lastSensorsMs = 0;
static uint32_t g_pollOk = 0, g_pollErr = 0;   // опрос getUpdates: удачных / с ошибкой
static uint32_t g_recvMsg = 0, g_recvCb = 0;   // принято: текстовых команд / нажатий кнопок
static char     g_banner[48] = "";             // что показать на экране станции
static bool     g_bannerNew = false;
static String   g_lastErr;
static String   g_lastSeenChat;   // чат, который писал боту (подсказка при настройке)
static int64_t  g_lastUpdate = 0;

// Диагностика: без неё "ничего не приходит" невозможно отличить от "ничего не отправлялось"
static bool     g_taskOk = false;      // задача создана
static bool     g_tgStackInDram = false; // стек в DRAM (без PSRAM-конфликта с RGB LCD)
static bool     g_needCommands = true; // нужно зарегистрировать список команд в Telegram
static int      g_lastCode = 0;        // последний HTTP-код от Telegram
static String   g_lastResp;            // начало последнего ответа
static String   g_botName;             // @имя бота после проверки getMe
static volatile bool g_checkBot = false;
static volatile bool g_shotPending = false;
static volatile bool g_backupPending = false;
static volatile bool g_tgSavePending = false;
static uint32_t g_rebootAskedAt = 0;   // когда запрошено подтверждение перезагрузки (millis)

// Мьютекс с автоматическим захватом/освобождением
struct Lock {
  explicit Lock(SemaphoreHandle_t m) : h(m) { if (h) xSemaphoreTake(h, portMAX_DELAY); }
  ~Lock() { if (h) xSemaphoreGive(h); }
  SemaphoreHandle_t h;
};

static void ensureMux() {
  if (!g_mux)   g_mux   = xSemaphoreCreateMutex();
  if (!g_wxMux) g_wxMux = xSemaphoreCreateMutex();
}

// ------------------------------------------------------------
// Настройки (NVS, отдельными ключами - структура может меняться)
// ------------------------------------------------------------
static void sanitizeCfg(TelegramConfig& c) {
  c.token.trim();
  c.chat.trim();
  if (c.statusMin < 0) c.statusMin = 0;
  if (c.statusMin > 1440) c.statusMin = 1440;
  if (c.sensorMin < 0) c.sensorMin = 0;
  if (c.sensorMin > 1440) c.sensorMin = 1440;
  c.sensorKeys.trim();
  if (c.sensorKeys.length() > 500) c.sensorKeys = c.sensorKeys.substring(0, 500);
  if (c.token.length() > 120) c.token = c.token.substring(0, 120);
  if (c.chat.length() > 40) c.chat = c.chat.substring(0, 40);
}

// Есть ли ключ датчика в списке выбранных (ключи разделены переводом строки)
static bool keySelected(const String& list, const String& key) {
  int p = 0;
  while (p <= (int)list.length()) {
    int e = list.indexOf('\n', p);
    if (e < 0) e = list.length();
    if (list.substring(p, e) == key) return true;
    if (e >= (int)list.length()) break;
    p = e + 1;
  }
  return false;
}

static void loadCfg() {
  Preferences p;
  if (!p.begin(TG_NS, true)) return;
  g_cfg.enabled   = p.getBool("en", false);
  g_cfg.onBoot    = p.getBool("boot", true);
  g_cfg.onAlarm   = p.getBool("alarm", true);
  g_cfg.commands  = p.getBool("cmd", true);
  g_cfg.statusMin = p.getInt("stmin", 0);
  g_cfg.token     = p.getString("token", "");
  g_cfg.chat      = p.getString("chat", "");
  g_cfg.sendSensors = p.getBool("sen", false);
  g_cfg.sensorMin   = p.getInt("senmin", 30);
  g_cfg.sensorKeys  = p.getString("senkeys", "");
  g_cfg.alertFrost       = p.getBool("afrost", false);
  g_cfg.alertPresDrop    = p.getBool("apres", false);
  g_cfg.alertSensOffline = p.getBool("aoff", false);
  g_cfg.alertTempLo      = p.getFloat("atlo", -99.0f);
  g_cfg.alertTempHi      = p.getFloat("athi", 99.0f);
  p.end();
  sanitizeCfg(g_cfg);
}

static void saveCfgNow(const TelegramConfig& c) {
  Preferences p;
  if (!p.begin(TG_NS, false)) return;
  p.putBool("en", c.enabled);
  p.putBool("boot", c.onBoot);
  p.putBool("alarm", c.onAlarm);
  p.putBool("cmd", c.commands);
  p.putInt("stmin", c.statusMin);
  p.putString("token", c.token);
  p.putString("chat", c.chat);
  p.putBool("sen", c.sendSensors);
  p.putInt("senmin", c.sensorMin);
  p.putString("senkeys", c.sensorKeys);
  p.putBool("afrost", c.alertFrost);
  p.putBool("apres", c.alertPresDrop);
  p.putBool("aoff", c.alertSensOffline);
  p.putFloat("atlo", c.alertTempLo);
  p.putFloat("athi", c.alertTempHi);
  p.end();
}

void telegramInit() {
  ensureMux();
  loadCfg();
}

TelegramConfig telegramGetConfig() {
  ensureMux();
  Lock l(g_mux);
  return g_cfg;
}

void telegramSetConfig(const TelegramConfig& in) {
  ensureMux();
  {
    Lock l(g_mux);
    g_cfg = in;
    sanitizeCfg(g_cfg);
  }
  g_tgSavePending = true;
  Serial.printf("Telegram: %s, чат '%s'\n", in.enabled ? "включён" : "выключен", in.chat.c_str());
}

void telegramFlushIfNeeded() {
  if (!g_tgSavePending) return;
  g_tgSavePending = false;
  TelegramConfig snap = telegramGetConfig();
  saveCfgNow(snap);
}

void telegramExportJson(JsonObject out) {
  TelegramConfig c = telegramGetConfig();
  out["enabled"] = c.enabled;
  out["onBoot"] = c.onBoot;
  out["onAlarm"] = c.onAlarm;
  out["commands"] = c.commands;
  out["statusMin"] = c.statusMin;
  out["token"] = c.token;
  out["chat"] = c.chat;
  out["sendSensors"] = c.sendSensors;
  out["sensorMin"] = c.sensorMin;
  out["sensorKeys"] = c.sensorKeys;
  out["alertFrost"] = c.alertFrost;
  out["alertPresDrop"] = c.alertPresDrop;
  out["alertSensOffline"] = c.alertSensOffline;
  out["alertTempLo"] = c.alertTempLo;
  out["alertTempHi"] = c.alertTempHi;
}

void telegramImportJson(JsonObjectConst in) {
  if (in.isNull()) return;
  TelegramConfig c = telegramGetConfig();
  if (!in["enabled"].isNull()) c.enabled = in["enabled"].as<bool>();
  if (!in["onBoot"].isNull()) c.onBoot = in["onBoot"].as<bool>();
  if (!in["onAlarm"].isNull()) c.onAlarm = in["onAlarm"].as<bool>();
  if (!in["commands"].isNull()) c.commands = in["commands"].as<bool>();
  if (!in["statusMin"].isNull()) c.statusMin = in["statusMin"].as<int>();
  if (!in["token"].isNull()) c.token = in["token"] | "";
  if (!in["chat"].isNull()) c.chat = in["chat"] | "";
  if (!in["sendSensors"].isNull()) c.sendSensors = in["sendSensors"].as<bool>();
  if (!in["sensorMin"].isNull()) c.sensorMin = in["sensorMin"].as<int>();
  if (!in["sensorKeys"].isNull()) c.sensorKeys = in["sensorKeys"] | "";
  if (!in["alertFrost"].isNull()) c.alertFrost = in["alertFrost"].as<bool>();
  if (!in["alertPresDrop"].isNull()) c.alertPresDrop = in["alertPresDrop"].as<bool>();
  if (!in["alertSensOffline"].isNull()) c.alertSensOffline = in["alertSensOffline"].as<bool>();
  if (!in["alertTempLo"].isNull()) c.alertTempLo = in["alertTempLo"].as<float>();
  if (!in["alertTempHi"].isNull()) c.alertTempHi = in["alertTempHi"].as<float>();
  telegramSetConfig(c);
}

void telegramSetWeather(const Weather& w) {
  ensureMux();
  Lock l(g_wxMux);
  g_wx = w;
  g_wxSet = true;
}

// ------------------------------------------------------------
// Очередь исходящих
// ------------------------------------------------------------
void telegramSend(const String& text, bool withMenu) {
  ensureMux();
  {
    Lock l(g_mux);
    if (!g_cfg.enabled || g_cfg.token.length() == 0 || g_cfg.chat.length() == 0) return;
  }
  String t = text;
  if (t.length() > TG_TEXT_MAX) t = t.substring(0, TG_TEXT_MAX) + "…";
  Lock l(g_mux);
  if (g_qCount == TG_QUEUE) {                     // очередь полна: выбрасываем самое старое
    g_qHead = (g_qHead + 1) % TG_QUEUE;
    g_qCount--;
  }
  const int slot = (g_qHead + g_qCount) % TG_QUEUE;
  g_q[slot] = t;
  g_qMenu[slot] = withMenu;
  g_qCount++;
}

void telegramRequestShot() {
  g_shotPending = true;
}

void telegramRequestBackup() {
  g_backupPending = true;
}

// ------------------------------------------------------------
// Тексты сообщений
// ------------------------------------------------------------
static String fmtNow() {
  tm t;
  if (!localTimeNow(&t)) return String("--:--");
  char b[40];
  strftime(b, sizeof(b), "%d.%m %H:%M", &t);
  return String(b);
}

static String uptimeText() {
  uint32_t s = millis() / 1000;
  char b[40];
  if (s < 3600)        snprintf(b, sizeof(b), "%u мин", (unsigned)(s / 60));
  else if (s < 86400)  snprintf(b, sizeof(b), "%u ч %u мин", (unsigned)(s / 3600), (unsigned)((s % 3600) / 60));
  else                 snprintf(b, sizeof(b), "%u сут %u ч", (unsigned)(s / 86400), (unsigned)((s % 86400) / 3600));
  return String(b);
}

static String weatherText(bool withForecast) {
  Weather w;
  bool have;
  {
    Lock l(g_wxMux);
    w = g_wx;
    have = g_wxSet;
  }
  if (!have || (!w.hasCur && w.dayCount == 0))
    return "Погода ещё не получена. Проверьте ключ OpenWeatherMap и подключение к Wi-Fi.";

  String o = "Погода, " + String(g_set.city) + ":";
  char b[200];
  if (w.hasCur) {
    const CurrentWx& c = w.cur;
    snprintf(b, sizeof(b), "%+.0f °C, ощущается %+.0f °C",
             (double)c.temp, (double)c.feels);
    o += "\n" + String(b);
    if (c.desc[0]) o += "\n" + String(c.desc);
    snprintf(b, sizeof(b), "Ветер %.1f м/с, влажность %d %%\nДавление %d мм рт. ст.",
             (double)c.wind, c.humidity, c.pressureMmHg);
    o += "\n" + String(b);
    if (c.windGust > c.wind + 2.0f) {
      snprintf(b, sizeof(b), "Порывы до %.1f м/с", (double)c.windGust);
      o += "\n" + String(b);
    }
    char adv[128];
    weatherAdviceRu(w, c.temp, c.humidity, adv, sizeof(adv));
    if (adv[0]) o += "\n💡 " + String(adv);
  }
  {
    float kp = 0.0f, kh[8]; int kn = 0;
    if (netWorkerGetKp(kp, kh, kn)) {
      const char* lvl = kp >= 7.0f ? "сильная буря G3+" :
                        kp >= 6.0f ? "буря G2" :
                        kp >= 5.0f ? "магнитная буря G1" :
                        kp >= 4.0f ? "возбуждённо" : "спокойно";
      snprintf(b, sizeof(b), "\n🧲 Геомагн. Kp %.1f (%s)", (double)kp, lvl);
      o += b;
    }
  }
  if (withForecast && w.dayCount > 0) {
    static const char* const WD[7] = {"Вс", "Пн", "Вт", "Ср", "Чт", "Пт", "Сб"};
    o += "\n\nПрогноз:";
    for (int i = 0; i < w.dayCount && i < 5; i++) {
      tm lt;
      localtime_r(&w.days[i].ts, &lt);
      snprintf(b, sizeof(b), "\n%s: %+.0f…%+.0f °C",
               WD[lt.tm_wday], (double)w.days[i].tmin, (double)w.days[i].tmax);
      o += b;
    }
  }
  return o;
}

static String sensorsText() {
  String o;
  String wl = wsensorsLineText();
  wl.trim();
  if (wl.length()) o += "\n\nДатчики по Wi-Fi:\n" + wl;
  return o;
}

// Показания выбранных внешних датчиков (по Wi-Fi). Пустая строка - слать нечего.
// Если в настройках не отмечен ни один - отправляются все известные.
static String externalSensorsText() {
  TelegramConfig c = telegramGetConfig();
  int staleMin = wsensorsStaleMin();
  uint32_t staleMs = staleMin > 0 ? (uint32_t)staleMin * 60000UL : 0;

  String out;
  int shown = 0;
  int total = wsensorsCount();
  bool hasMatchedKey = false;
  if (c.sensorKeys.length()) {
    for (int i = 0; i < total; i++) {
      String k, lbl;
      if (wsensorsInfo(i, k, lbl) && keySelected(c.sensorKeys, k)) { hasMatchedKey = true; break; }
    }
  }
  for (int i = 0; i < total; i++) {
    String key, label;
    if (!wsensorsInfo(i, key, label)) continue;
    if (hasMatchedKey && !keySelected(c.sensorKeys, key)) continue;

    float t = NAN, h = NAN, p = NAN;
    uint32_t age = 0;
    if (!wsensorsValues(i, t, h, p, age)) continue;
    if (age == 0) continue;                       // данных ещё не было
    if (staleMs && age > staleMs) continue;       // датчик молчит

    char b[160];
    String part = label.length() ? label : key;
    part += ":";
    if (!isnan(t)) { snprintf(b, sizeof(b), " %+.1f °C", (double)t); part += b; }
    if (!isnan(h)) { snprintf(b, sizeof(b), ", %d %%", (int)lroundf(h)); part += b; }
    if (!isnan(p)) { snprintf(b, sizeof(b), ", %d мм рт. ст.", (int)lroundf(p * 0.750062f)); part += b; }

    if (out.length()) out += "\n";
    out += part;
    shown++;
  }
  if (shown == 0) return "";
  return "Датчики • " + fmtNow() + "\n" + out;
}

static String roomsText() {
  String out = "🏠 Все комнаты и датчики • " + fmtNow();
  int shown = 0;
  char b[160];

  if (detectedSensor != SensorType::NONE && sensorFresh()) {
    out += "\n• Станция (локальный):";
    if (isfinite(homeTemp)) { snprintf(b, sizeof(b), " %+.1f °C", (double)homeTemp); out += b; }
    if (detectedSensor != SensorType::BMP280 && isfinite(homeHumidity)) {
      snprintf(b, sizeof(b), ", %d %%", (int)lroundf(homeHumidity)); out += b;
    }
    if (isfinite(homePressure)) {
      snprintf(b, sizeof(b), ", %d мм", (int)lroundf(homePressure * 0.750062f)); out += b;
    }
    shown++;
  }

  int staleMin = wsensorsStaleMin();
  uint32_t staleMs = staleMin > 0 ? (uint32_t)staleMin * 60000UL : 0;
  int total = wsensorsCount();
  for (int i = 0; i < total; i++) {
    String key, label;
    if (!wsensorsInfo(i, key, label)) continue;
    float t = NAN, h = NAN, p = NAN, battV = NAN;
    uint32_t age = 0;
    int rssi = 0;
    if (!wsensorsValues(i, t, h, p, age) || age == 0) continue;
    wsensorsExtra(i, battV, rssi);
    bool stale = (staleMs && age > staleMs);

    String part = "\n• " + (label.length() ? label : key) + ":";
    if (isfinite(t)) { snprintf(b, sizeof(b), " %+.1f °C", (double)t); part += b; }
    if (isfinite(h)) { snprintf(b, sizeof(b), ", %d %%", (int)lroundf(h)); part += b; }
    if (isfinite(p)) { snprintf(b, sizeof(b), ", %d мм", (int)lroundf(p * 0.750062f)); part += b; }
    if (isfinite(t)) {
      const char* cf = (t >= 26.0f) ? "жарко" : (t < 19.0f) ? "прохладно"
                     : (isfinite(h) && h < 30.0f) ? "сухо"
                     : (isfinite(h) && h > 68.0f) ? "влажно" : "комфорт";
      part += " ["; part += cf; part += "]";
    }
    if (isfinite(battV) && battV > 0.5f) { snprintf(b, sizeof(b), " 🔋%.2fV", (double)battV); part += b; }
    if (rssi < 0) { snprintf(b, sizeof(b), " %ddBm", rssi); part += b; }
    if (stale) { snprintf(b, sizeof(b), " ⚠ %luм", (unsigned long)(age / 60000UL)); part += b; }
    out += part;
    shown++;
  }

  if (shown == 0) return "Нет активных датчиков (локальных или Wi-Fi).";
  return out;
}

static String astroText() {
  Weather w;
  bool have;
  {
    Lock l(g_wxMux);
    w = g_wx;
    have = g_wxSet;
  }
  String o = "🌌 Астрономия и геомагнетизм • " + fmtNow();
  char b[160];

  time_t now = time(nullptr);
  if (now > 1600000000L) {
    const double synodic = 29.530588853;
    double days = (double)(now - 947182440L) / 86400.0;
    double phase = fmod(days / synodic, 1.0);
    if (phase < 0) phase += 1.0;
    int illum = (int)((1.0 - cos(2.0 * M_PI * phase)) * 50.0 + 0.5);
    const char* pn = (phase < 0.03 || phase > 0.97) ? "Новолуние"
                   : (phase < 0.22) ? "Растущий серп"
                   : (phase < 0.28) ? "Первая четверть"
                   : (phase < 0.47) ? "Растущая Луна"
                   : (phase < 0.53) ? "Полнолуние"
                   : (phase < 0.72) ? "Убывающая Луна"
                   : (phase < 0.78) ? "Последняя четверть" : "Убывающий серп";
    snprintf(b, sizeof(b), "\n🌙 Луна: %s (%d%%)", pn, illum);
    o += b;
  }

  if (have && w.hasCur && w.cur.sunrise > 0 && w.cur.sunset > w.cur.sunrise) {
    tm sr{}, ss{};
    localtime_r(&w.cur.sunrise, &sr);
    localtime_r(&w.cur.sunset, &ss);
    int dlMin = (int)((w.cur.sunset - w.cur.sunrise) / 60);
    snprintf(b, sizeof(b), "\n☀ Восход %02d:%02d • Закат %02d:%02d\n⏳ Световой день: %d ч %02d мин",
             sr.tm_hour, sr.tm_min, ss.tm_hour, ss.tm_min, dlMin / 60, dlMin % 60);
    o += b;
    int delta = weatherDaylightDeltaMin(g_set.lat, sr.tm_yday);
    if (delta != 0) {
      snprintf(b, sizeof(b), " (%+d мин к вчера)", delta);
      o += b;
    }
  }

  float kp = 0.0f, kh[8]; int kn = 0;
  if (netWorkerGetKp(kp, kh, kn)) {
    const char* lvl = kp >= 8.0f ? "экстремальная буря G4-G5" :
                      kp >= 7.0f ? "сильная буря G3" :
                      kp >= 6.0f ? "умеренная буря G2" :
                      kp >= 5.0f ? "слабая буря G1" :
                      kp >= 4.0f ? "возбуждённая магнитосфера" : "спокойно";
    snprintf(b, sizeof(b), "\n🧲 NOAA Kp-индекс: %.1f — %s", (double)kp, lvl);
    o += b;
  } else {
    o += "\n🧲 NOAA Kp-индекс: ожидается обновление";
  }

  if (have && w.hasCur) {
    char adv[128];
    weatherAdviceRu(w, w.cur.temp, w.cur.humidity, adv, sizeof(adv));
    if (adv[0]) o += "\n💡 " + String(adv);
  }
  return o;
}

static String netText() {
  char b[200];
  snprintf(b, sizeof(b), "IP: %s\nWi-Fi: %d дБм\nАптайм: %s\nСвободно памяти: %u КБ",
           WiFi.localIP().toString().c_str(), WiFi.RSSI(), uptimeText().c_str(),
           (unsigned)(ESP.getFreeHeap() / 1024));
  return String(b);
}

static String helpText() {
  return String("Станция SKYCAST v" FW_VERSION " на связи.\n\n"
                "/status — всё сразу: время, погода, датчики, сеть\n"
                "/weather — погода, совет и Kp-индекс\n"
                "/shot — живой скриншот экрана станции\n"
                "/brief — утренняя/дневная сводка (погода + воздух + дела)\n"
                "/todo [текст | done N | clear | pin текст] — дела и заметка\n"
                "/buy <товар1, товар2> — добавить в семейный список покупок\n"
                "/shop [clear] — показать/очистить список покупок\n"
                "/note <текст | clear> — повесить семейный стикер на экран\n"
                "/dnd [on|off] — режим «Не беспокоить»\n"
                "/lock [on|off] — защита от детей (блокировка тачскрина)\n"
                "/backup — получить полный JSON-бэкап всех настроек файлом\n"
                "/air — качество воздуха (AQI, PM2.5, УФ, CO2) и барометр\n"
                "/away [on|off] — режим «Никого нет дома» (гасит экран)\n"
                "/bright <5..100> — задать яркость экрана\n"
                "/rooms — все комнаты и датчики\n"
                "/astro — Луна, световой день и Kp-индекс\n"
                "/temp — датчики по Wi-Fi\n"
                "/sensors — подробная сводка датчиков\n"
                "/bus — ближайшие автобусы\n"
                "/screen [main|home|smart|rooms|hourly|calendar|alarms|media|photo|notes|air|cam|lamp|net|radar|plan|habits|finance|qr|doodle|focus|clock|clock_wx|clock_pro|bus|info]\n"
                "/say <текст> — показать крупное сообщение на экране станции\n"
                "/speak — озвучить голосовую сводку через динамик станции\n"
                "/fireworks — запустить праздничный экран-фейерверк\n"
                "/ios [0|1|2|night] — включить экран iOS StandBy (Стекло / Lock / Ночь)\n"
                "/timer <мин> — запустить кухонный таймер (0 — остановить)\n"
                "/alerts — состояние умных уведомлений\n"
                "/menu — кнопки управления\n"
                "/ip — адрес, Wi-Fi, аптайм, память\n"
                "/reboot — перезагрузить станцию (/reboot yes)\n"
                "/help — эта справка");
}

static String statusText() {
  return "SKYCAST v" FW_VERSION " • " + fmtNow() + "\n\n" + weatherText(false) + sensorsText() + "\n\n" + netText() +
         "\nСборка: " + String(__DATE__) + " " + String(__TIME__);
}

// ------------------------------------------------------------
// Отправка
// ------------------------------------------------------------
static void notePollErr() { Lock l(g_mux); g_pollErr++; }

static void noteErr(const String& e) {
  Lock l(g_mux);
  g_fail++;
  g_lastErr = e;
  Serial.println("Telegram: " + e);
}

// Одно TLS-соединение на все запросы (keep-alive), как в примере на FastBot:
// меньше рукопожатий - меньше сбоев "connection refused" при одновременной погоде
static WiFiClientSecure g_tls;
static bool g_tlsReady = false;

static WiFiClientSecure& tlsClient() {
  if (!g_tlsReady) {
    g_tls.setInsecure();            // как в weather.cpp: сертификат не проверяем
    g_tls.setTimeout(10);
    g_tls.setHandshakeTimeout(10);
    g_tlsReady = true;
  }
  return g_tls;
}

static void tlsReset() {
  g_tls.stop();
  g_tlsReady = false;
}

static String apiUrl(const String& token, const char* method) {
  return String("https://api.telegram.org/bot") + token + "/" + method;
}

// Короткое описание ошибки из ответа Bot API
static String apiDesc(const String& resp) {
  if (!resp.length()) return String("пустой ответ");
  JsonDocument d;
  if (deserializeJson(d, resp)) return resp.substring(0, 80);
  String s = d["description"] | "";
  return s.length() ? s : resp.substring(0, 80);
}

// Кнопки под сообщением (inline_keyboard)
static String menuMarkup() {
  return String("{\"inline_keyboard\":["
                "[{\"text\":\"Статус\",\"callback_data\":\"st\"},{\"text\":\"Погода\",\"callback_data\":\"wx\"}],"
                "[{\"text\":\"📷 Скриншот\",\"callback_data\":\"shot\"},{\"text\":\"🛒 Покупки\",\"callback_data\":\"shop\"}],"
                "[{\"text\":\"📋 Дела\",\"callback_data\":\"todo\"},{\"text\":\"💾 Бэкап JSON\",\"callback_data\":\"bk\"}],"
                "[{\"text\":\"🌬 Воздух/УФ\",\"callback_data\":\"air\"},{\"text\":\"🌡 Комнаты\",\"callback_data\":\"rm\"}],"
                "[{\"text\":\"🌌 Астро / Kp\",\"callback_data\":\"ast\"},{\"text\":\"🚌 Автобусы\",\"callback_data\":\"bus\"}],"
                "[{\"text\":\"🏡 Умный дом\",\"callback_data\":\"scr_smart\"},{\"text\":\"🖼 След. экран\",\"callback_data\":\"scr_next\"}],"
                "[{\"text\":\"🌙 Никого нет\",\"callback_data\":\"away\"},{\"text\":\"☀ Сводка\",\"callback_data\":\"brief\"}],"
                "[{\"text\":\"🔊 Озвучить\",\"callback_data\":\"spk\"},{\"text\":\"🎆 Салют\",\"callback_data\":\"fw\"}],"
                "[{\"text\":\"Яркость -10%\",\"callback_data\":\"bl-\"},{\"text\":\"Яркость +10%\",\"callback_data\":\"bl+\"}],"
                "[{\"text\":\"Сеть и IP\",\"callback_data\":\"ip\"},{\"text\":\"Перезагрузить\",\"callback_data\":\"rb\"}]]}");
}
static String rebootMarkup() {
  return String("{\"inline_keyboard\":[[{\"text\":\"Да, перезагрузить\",\"callback_data\":\"rby\"},"
                "{\"text\":\"Отмена\",\"callback_data\":\"rbn\"}]]}");
}

static bool sendNow(const String& token, const String& chat, const String& text, const String& markup = String()) {
  JsonDocument doc;
  doc["chat_id"] = chat;                       // строкой: подходит и число, и @канал
  doc["text"] = text;
  doc["disable_web_page_preview"] = true;

  String body;
  serializeJson(doc, body);
  // Разметку кнопок добавляем к готовому JSON строкой: так не зависим от того,
  // как ArduinoJson копирует объект из другого документа
  if (markup.length() && body.endsWith("}")) {
    body.remove(body.length() - 1);
    body += ",\"reply_markup\":";
    body += markup;
    body += "}";
  }

  // Отправка с повторами: при занятой сети или одновременном TLS-запросе погоды
  // первая попытка может упасть с "connection refused" (-1), вторая обычно проходит.
  int code = 0;
  String resp;
  for (int attempt = 0; attempt < 3; attempt++) {
    netTlsLock();
    HTTPClient http;
    http.setConnectTimeout(8000);
    http.setTimeout(12000);
    http.setReuse(true);
    if (!http.begin(tlsClient(), apiUrl(token, "sendMessage"))) {
      tlsReset();
      netTlsUnlock();
      noteErr("не удалось начать запрос");
      return false;
    }
    http.addHeader("Content-Type", "application/json");

    code = http.POST(body);
    if (code > 0) resp = http.getString();
    http.end();
    if (code < 0) tlsReset();
    netTlsUnlock();
    if (code > 0) break;
    Serial.printf("Telegram: попытка %d не удалась (%d), повтор\n", attempt + 1, code);
    vTaskDelay(pdMS_TO_TICKS(500));
  }

  {
    Lock l(g_mux);
    g_lastCode = code;
    g_lastResp = resp.substring(0, 120);
  }

  if (code == 200) {
    {
      Lock l(g_mux);
      g_sent++;
      g_lastErr = "";
    }
    Serial.printf("Telegram: отправлено в чат %s (%u байт)\n", chat.c_str(), (unsigned)text.length());
    return true;
  }
  if (code == 401)      { noteErr("токен не принят (401) — проверьте токен бота"); return false; }
  if (code == 403)      { noteErr("бот заблокирован или не состоит в чате (403)"); return false; }
  if (code == 429)      { noteErr("слишком часто, Telegram просит подождать (429)"); return false; }
  if (code == 400)      { noteErr("запрос отклонён: " + apiDesc(resp) + " (проверьте id чата)"); return false; }
  if (code < 0)         { noteErr("нет связи с api.telegram.org: " + HTTPClient::errorToString(code) +
                                   " (проверьте интернет и блокировку Telegram в сети)"); return false; }
  noteErr("HTTP " + String(code) + ": " + apiDesc(resp));
  return false;
}

// Потоковая отправка живого 400×240 BMP-скриншота экрана в Telegram через sendDocument (288 КБ, ~2 КБ буфер)
static bool sendScreenshotNow(const String& token, const String& chat) {
  static constexpr int kW = 400, kH = 240;
  static constexpr uint32_t kRowBytes = kW * 3; // 1200 (кратно 4)
  static constexpr uint32_t kImgBytes = kRowBytes * kH;
  static constexpr uint32_t kBmpSize  = 54 + kImgBytes;

  lgfx::rgb565_t* line565 = (lgfx::rgb565_t*)heap_caps_malloc(800 * sizeof(lgfx::rgb565_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  uint8_t*        rowBgr  = (uint8_t*)heap_caps_malloc(kRowBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!line565) line565 = (lgfx::rgb565_t*)malloc(800 * sizeof(lgfx::rgb565_t));
  if (!rowBgr)  rowBgr  = (uint8_t*)malloc(kRowBytes);
  if (!line565 || !rowBgr) {
    if (line565) free(line565);
    if (rowBgr)  free(rowBgr);
    noteErr("shot: мало памяти");
    return false;
  }

  uint8_t hdr[54] = {0};
  auto put16 = [](uint8_t* p, uint16_t v) { p[0] = v & 0xFF; p[1] = (v >> 8) & 0xFF; };
  auto put32 = [](uint8_t* p, uint32_t v) {
    p[0] = v & 0xFF; p[1] = (v >> 8) & 0xFF; p[2] = (v >> 16) & 0xFF; p[3] = (v >> 24) & 0xFF;
  };
  hdr[0] = 'B'; hdr[1] = 'M';
  put32(hdr + 2,  kBmpSize);
  put32(hdr + 10, 54);
  put32(hdr + 14, 40);
  put32(hdr + 18, kW);
  put32(hdr + 22, kH);
  put16(hdr + 26, 1);
  put16(hdr + 28, 24);
  put32(hdr + 34, kImgBytes);
  put32(hdr + 38, 2835);
  put32(hdr + 42, 2835);

  const char* bnd = "----SkyCastShotBnd75";
  String head;
  head.reserve(400);
  head += "--"; head += bnd; head += "\r\n";
  head += "Content-Disposition: form-data; name=\"chat_id\"\r\n\r\n";
  head += chat; head += "\r\n";
  head += "--"; head += bnd; head += "\r\n";
  head += "Content-Disposition: form-data; name=\"caption\"\r\n\r\n";
  head += "SKYCAST • " + fmtNow() + "\r\n";
  head += "--"; head += bnd; head += "\r\n";
  head += "Content-Disposition: form-data; name=\"document\"; filename=\"skycast_screen.bmp\"\r\n";
  head += "Content-Type: image/bmp\r\n\r\n";
  String tail = "\r\n--"; tail += bnd; tail += "--\r\n";
  uint32_t totalLen = (uint32_t)head.length() + kBmpSize + (uint32_t)tail.length();

  bool ok = false;
  int httpCode = 0;
  netTlsLock();
  tlsReset();
  WiFiClientSecure& cl = tlsClient();
  cl.setTimeout(15);
  if (cl.connect("api.telegram.org", 443)) {
    cl.printf("POST /bot%s/sendDocument HTTP/1.1\r\n"
              "Host: api.telegram.org\r\n"
              "Content-Type: multipart/form-data; boundary=%s\r\n"
              "Content-Length: %lu\r\n"
              "Connection: close\r\n\r\n",
              token.c_str(), bnd, (unsigned long)totalLen);
    cl.write((const uint8_t*)head.c_str(), head.length());
    cl.write(hdr, sizeof(hdr));
    bool writeOk = true;
    for (int r = 0; r < kH && writeOk; r++) {
      int srcY = (kH - 1 - r) * 2;
      gfx.readRect(0, srcY, 800, 1, line565);
      for (int x = 0; x < kW; x++) {
        const lgfx::rgb565_t& px = line565[x * 2];
        rowBgr[x * 3 + 0] = px.B8();
        rowBgr[x * 3 + 1] = px.G8();
        rowBgr[x * 3 + 2] = px.R8();
      }
      if (cl.write(rowBgr, kRowBytes) != kRowBytes) writeOk = false;
      if ((r & 15) == 15) vTaskDelay(pdMS_TO_TICKS(1));
    }
    if (writeOk) {
      cl.write((const uint8_t*)tail.c_str(), tail.length());
      uint32_t t0 = millis();
      while (!cl.available() && cl.connected() && (uint32_t)(millis() - t0) < 12000UL) {
        vTaskDelay(pdMS_TO_TICKS(20));
      }
      if (cl.available()) {
        String st = cl.readStringUntil('\n');
        int sp = st.indexOf(' ');
        if (sp > 0) httpCode = st.substring(sp + 1).toInt();
        ok = (httpCode == 200);
      }
    }
    cl.stop();
  }
  tlsReset();
  netTlsUnlock();
  free(line565);
  free(rowBgr);

  {
    Lock l(g_mux);
    g_lastCode = httpCode;
    if (ok) { g_sent++; g_lastErr = ""; }
    else    { g_fail++; g_lastErr = "shot HTTP " + String(httpCode); }
  }
  Serial.printf("Telegram /shot: %s (HTTP %d)\n", ok ? "OK" : "FAIL", httpCode);
  return ok;
}

// Отправка полного JSON-бэкапа всех настроек в Telegram как реальный файл (sendDocument)
static bool sendBackupDocumentNow(const String& token, const String& chat) {
  String json = backupBuildJson();
  if (!json.length()) { noteErr("backup: пустой JSON"); return false; }

  char fname[48] = "skycast-backup.json";
  tm t{};
  if (localTimeNow(&t)) {
    snprintf(fname, sizeof(fname), "skycast-backup-%04d%02d%02d.json",
             t.tm_year + 1900, t.tm_mon + 1, t.tm_mday);
  }

  const char* bnd = "----SkyCastBkBnd40";
  String head;
  head.reserve(420);
  head += "--"; head += bnd; head += "\r\n";
  head += "Content-Disposition: form-data; name=\"chat_id\"\r\n\r\n";
  head += chat; head += "\r\n";
  head += "--"; head += bnd; head += "\r\n";
  head += "Content-Disposition: form-data; name=\"caption\"\r\n\r\n";
  head += "💾 Полный бэкап SKYCAST v" FW_VERSION " • " + fmtNow() + "\r\n";
  head += "--"; head += bnd; head += "\r\n";
  head += "Content-Disposition: form-data; name=\"document\"; filename=\"";
  head += fname; head += "\"\r\n";
  head += "Content-Type: application/json\r\n\r\n";
  String tail = "\r\n--"; tail += bnd; tail += "--\r\n";
  uint32_t totalLen = (uint32_t)head.length() + (uint32_t)json.length() + (uint32_t)tail.length();

  bool ok = false;
  int httpCode = 0;
  netTlsLock();
  tlsReset();
  WiFiClientSecure& cl = tlsClient();
  cl.setTimeout(15);
  if (cl.connect("api.telegram.org", 443)) {
    cl.printf("POST /bot%s/sendDocument HTTP/1.1\r\n"
              "Host: api.telegram.org\r\n"
              "Content-Type: multipart/form-data; boundary=%s\r\n"
              "Content-Length: %lu\r\n"
              "Connection: close\r\n\r\n",
              token.c_str(), bnd, (unsigned long)totalLen);
    cl.write((const uint8_t*)head.c_str(), head.length());
    const uint8_t* ptr = (const uint8_t*)json.c_str();
    size_t rem = json.length();
    bool writeOk = true;
    while (rem > 0 && writeOk) {
      size_t chunk = rem > 1024 ? 1024 : rem;
      if (cl.write(ptr, chunk) != chunk) writeOk = false;
      ptr += chunk; rem -= chunk;
      vTaskDelay(pdMS_TO_TICKS(1));
    }
    if (writeOk) {
      cl.write((const uint8_t*)tail.c_str(), tail.length());
      uint32_t t0 = millis();
      while (!cl.available() && cl.connected() && (uint32_t)(millis() - t0) < 12000UL) {
        vTaskDelay(pdMS_TO_TICKS(20));
      }
      if (cl.available()) {
        String st = cl.readStringUntil('\n');
        int sp = st.indexOf(' ');
        if (sp > 0) httpCode = st.substring(sp + 1).toInt();
        ok = (httpCode == 200);
      }
    }
    cl.stop();
  }
  tlsReset();
  netTlsUnlock();
  {
    Lock l(g_mux);
    g_lastCode = httpCode;
    if (ok) { g_sent++; g_lastErr = ""; }
    else    { g_fail++; g_lastErr = "backup HTTP " + String(httpCode); }
  }
  v4Log("BACKUP", "Отправка JSON в Telegram: %s (HTTP %d, %u байт)", ok ? "OK" : "FAIL", httpCode, (unsigned)json.length());
  return ok;
}

// getMe: проверяет токен и заодно узнаёт имя бота. Это первый вопрос при настройке -
// "токен верный, но сообщения не идут" и "токен неверный" лечатся по-разному.
static void checkBotNow(const String& token) {
  netTlsLock();
  tlsReset();
  HTTPClient http;
  http.setConnectTimeout(8000);
  http.setTimeout(15000);
  http.setReuse(true);
  if (!http.begin(tlsClient(), apiUrl(token, "getMe"))) {
    tlsReset();
    netTlsUnlock();
    noteErr("getMe: не удалось начать запрос");
    return;
  }

  int code = http.GET();
  String resp;
  if (code > 0) resp = http.getString();
  http.end();
  if (code < 0) tlsReset();
  netTlsUnlock();

  {
    Lock l(g_mux);
    g_lastCode = code;
    g_lastResp = resp.substring(0, 120);
  }

  if (code != 200) {
    noteErr(code < 0 ? ("getMe: нет связи: " + HTTPClient::errorToString(code))
                     : ("getMe: " + apiDesc(resp)));
    return;
  }
  JsonDocument d;
  if (deserializeJson(d, resp)) { noteErr("getMe: ответ не разобран"); return; }
  String u = d["result"]["username"] | "";
  String nm = d["result"]["first_name"] | "";
  Lock l(g_mux);
  g_botName = u.length() ? ("@" + u) : (nm.length() ? nm : String("без имени"));
  g_lastErr = "";
  Serial.println("Telegram: бот " + g_botName);
}

// ------------------------------------------------------------
// Приём команд
// ------------------------------------------------------------
// id чата числом, либо @имя канала/группы
static bool chatMatches(const String& cfgChat, int64_t id, const String& user) {
  if (!cfgChat.length()) return false;
  if (cfgChat[0] == '@') return user.length() && cfgChat.substring(1).equalsIgnoreCase(user);
  return strtoll(cfgChat.c_str(), nullptr, 10) == (long long)id;
}

static void handleCommand(const String& token, const String& chat, String text, const String& senderName = String()) {
  text.trim();
  if (!text.startsWith("/")) return;

  int sp = text.indexOf(' ');
  String cmd = sp < 0 ? text : text.substring(0, sp);
  String argRaw = sp < 0 ? String() : text.substring(sp + 1);
  argRaw.trim();
  String arg = argRaw;
  arg.toLowerCase();
  int at = cmd.indexOf('@');
  if (at > 0) cmd = cmd.substring(0, at);      // /status@MyBot -> /status
  cmd.toLowerCase();

  Serial.println("Telegram: команда " + cmd);
  if (cmd == "/start" || cmd == "/help")        sendNow(token, chat, helpText(), menuMarkup());
  else if (cmd == "/menu")                      sendNow(token, chat, "Меню управления:", menuMarkup());
  else if (cmd == "/status")                    sendNow(token, chat, statusText());
  else if (cmd == "/weather")                   sendNow(token, chat, weatherText(true));
  else if (cmd == "/rooms")                     sendNow(token, chat, roomsText());
  else if (cmd == "/astro")                     sendNow(token, chat, astroText());
  else if (cmd == "/temp")                      sendNow(token, chat, sensorsText().length() ? sensorsText() : String("Нет свежих показаний датчиков."));
  else if (cmd == "/sensors") {
    String s = externalSensorsText();
    sendNow(token, chat, s.length() ? s : String("Нет свежих показаний выбранных датчиков."));
  }
  else if (cmd == "/bus")                       sendNow(token, chat, transportSummaryText());
  else if (cmd == "/shot" || cmd == "/screen_shot") {
    if (!sendScreenshotNow(token, chat)) sendNow(token, chat, "Не удалось отправить скриншот экрана.");
  }
  else if (cmd == "/air")                       sendNow(token, chat, extraAirTextRu());
  else if (cmd == "/brief") {
    Weather w; { Lock l(g_wxMux); w = g_wx; }
    sendNow(token, chat, extraBriefingTextRu(w, false));
  }
  else if (cmd == "/away") {
    int av = -1;
    if (arg == "on" || arg == "1" || arg == "да") av = 1;
    else if (arg == "off" || arg == "0" || arg == "нет") av = 0;
    integrationsQueueCommand(IG_CMD_AWAY, av);
    bool target = (av < 0) ? !extraIsAway() : (av != 0);
    sendNow(token, chat, target ? "🌙 Режим «Никого нет дома» включён — экран погашен."
                                : "☀ Режим «Никого нет дома» выключен — экран включён.");
  }
  else if (cmd == "/bright") {
    int v = arg.toInt();
    if (!arg.length() || v < 5 || v > 100) {
      sendNow(token, chat, "Использование: /bright <5..100>");
    } else {
      integrationsQueueCommand(IG_CMD_BRIGHT, v);
      sendNow(token, chat, "☀ Яркость установлена: " + String(v) + "%");
    }
  }
  else if (cmd == "/todo") {
    if (!argRaw.length()) {
      sendNow(token, chat, extraTodoTextRu());
    } else if (arg == "clear" || arg == "очистить") {
      extraTodoClearDone();
      sendNow(token, chat, "Выполненные дела очищены.\n\n" + extraTodoTextRu());
    } else if (arg.startsWith("done ")) {
      int n = arg.substring(5).toInt();
      if (n >= 1 && extraTodoToggle(n - 1)) sendNow(token, chat, "Отметка изменена.\n\n" + extraTodoTextRu());
      else sendNow(token, chat, "Неверный номер дела. Используйте /todo done 1");
    } else if (arg.startsWith("pin ")) {
      extraSetPinnedNote(argRaw.substring(4).c_str());
      sendNow(token, chat, "📌 Заметка на главном экране обновлена.");
    } else {
      if (extraTodoAdd(argRaw.c_str())) sendNow(token, chat, "✅ Добавлено в список дел.\n\n" + extraTodoTextRu());
      else sendNow(token, chat, "Список дел полон (макс. 12). Очистите выполненные: /todo clear");
    }
  }
  else if (cmd == "/buy") {
    if (!argRaw.length()) {
      sendNow(token, chat, "Использование: /buy молоко, хлеб, сыр");
    } else {
      int n = v4ShopAdd(argRaw.c_str());
      if (n > 0) sendNow(token, chat, "🛒 Добавлено (" + String(n) + ").\n\n" + v4ShopTextRu());
      else       sendNow(token, chat, "Список покупок полон (макс. 16). Очистите купленное: /shop clear");
    }
  }
  else if (cmd == "/shop") {
    if (arg == "clear" || arg == "очистить") {
      v4ShopClearBought();
      sendNow(token, chat, "Купленные позиции очищены.\n\n" + v4ShopTextRu());
    } else {
      sendNow(token, chat, v4ShopTextRu());
    }
  }
  else if (cmd == "/note") {
    if (!argRaw.length()) {
      V4Sticker sk; v4StickerGet(sk);
      if (sk.active && sk.text[0]) sendNow(token, chat, "📌 Активный стикер на экране:\n«" + String(sk.text) + "»");
      else sendNow(token, chat, "Стикеров нет. Отправьте: /note Суп на плите! (или /note clear)");
    } else if (arg == "clear" || arg == "убрать" || arg == "0") {
      v4StickerSet("", "");
      sendNow(token, chat, "Стикер убран с экрана.");
    } else {
      v4StickerSet(senderName.length() ? senderName.c_str() : "Семья", argRaw.c_str());
      sendNow(token, chat, "📌 Стикер повешен на экран станции. Когда нажмут «Прочитано», я напишу вам сюда!");
    }
  }
  else if (cmd == "/dnd") {
    int dv = -1;
    if (arg == "on" || arg == "1" || arg == "да") dv = 1;
    else if (arg == "off" || arg == "0" || arg == "нет") dv = 0;
    integrationsQueueCommand(IG_CMD_DND, dv);
    bool target = (dv < 0) ? !v4IsDndActive() : (dv != 0);
    sendNow(token, chat, target ? "🔕 Режим «Не беспокоить» включён." : "🔔 Режим «Не беспокоить» выключен.");
  }
  else if (cmd == "/lock") {
    int lv = -1;
    if (arg == "on" || arg == "1" || arg == "да") lv = 1;
    else if (arg == "off" || arg == "0" || arg == "нет") lv = 0;
    integrationsQueueCommand(IG_CMD_LOCK, lv);
    bool target = (lv < 0) ? !v4IsChildLocked() : (lv != 0);
    sendNow(token, chat, target ? "🔒 Защита от детей включена — тачскрин заблокирован." : "🔓 Защита от детей снята.");
  }
  else if (cmd == "/backup") {
    if (!sendBackupDocumentNow(token, chat)) sendNow(token, chat, "Не удалось отправить файл бэкапа.");
  }
  else if (cmd == "/say") {
    if (!argRaw.length()) {
      sendNow(token, chat, "Использование: /say <сообщение для экрана>");
    } else {
      integrationsPushAlert("Сообщение из Telegram", argRaw.c_str(), false);
      sendNow(token, chat, "Показано на экране станции.");
    }
  }
  else if (cmd == "/speak" || cmd == "/voice") {
    integrationsQueueCommand(IG_CMD_SPEAK, 0);
    sendNow(token, chat, "🔊 Запускаю голосовой брифинг через динамик станции.");
  }
  else if (cmd == "/fireworks" || cmd == "/salute") {
    int sec = arg.toInt();
    integrationsQueueCommand(IG_CMD_FIREWORKS, (sec >= 5 && sec <= 600) ? sec : 0);
    sendNow(token, chat, "🎆 Праздничный фейерверк запущен на экране станции!");
  }
  else if (cmd == "/ios") {
    if (arg == "night" || arg == "ночь") {
      integrationsQueueCommand(IG_CMD_IOS_NIGHT, -1);
      sendNow(token, chat, "🍎 Переключаю ночной режим iOS StandBy.");
    } else if (arg == "0" || arg == "1" || arg == "2") {
      integrationsQueueCommand(IG_CMD_IOS_STYLE, arg.toInt());
      sendNow(token, chat, "🍎 Включён стиль iOS StandBy #" + arg);
    } else {
      integrationsQueueCommand(IG_CMD_WXTHEME, 5);
      integrationsQueueCommand(IG_CMD_MAIN, 0);
      sendNow(token, chat, "🍎 Включён главный экран «iOS StandBy»!");
    }
  }
  else if (cmd == "/timer") {
    if (!arg.length()) {
      sendNow(token, chat, "Использование: /timer 10 (минуты) или /timer 0 (остановить)");
    } else if (arg == "0" || arg == "stop" || arg == "стоп") {
      integrationsQueueCommand(IG_CMD_TIMER, 0);
      sendNow(token, chat, "Таймер остановлен.");
    } else {
      int m = arg.toInt();
      if (m < 1 || m > 720) sendNow(token, chat, "Укажите время от 1 до 720 минут.");
      else {
        integrationsQueueCommand(IG_CMD_TIMER, m * 60);
        sendNow(token, chat, "⏱ Кухонный таймер запущен на " + String(m) + " мин.");
      }
    }
  }
  else if (cmd == "/screen") {
    int igCmd = IG_CMD_SCREEN;
    if (arg == "main") igCmd = IG_CMD_MAIN;
    else if (arg == "home") igCmd = IG_CMD_HOME;
    else if (arg == "smart") igCmd = IG_CMD_SMART;
    else if (arg == "clock") igCmd = IG_CMD_CLOCK;
    else if (arg == "clock_wx") igCmd = IG_CMD_CLOCK_WX;
    else if (arg == "clock_pro") igCmd = IG_CMD_CLOCK_PRO;
    else if (arg == "bus") igCmd = IG_CMD_BUS;
    else if (arg == "info") igCmd = IG_CMD_INFO;
    else if (arg == "rooms") igCmd = IG_CMD_ROOMS;
    else if (arg == "hourly") igCmd = IG_CMD_HOURLY;
    else if (arg == "calendar") igCmd = IG_CMD_CALENDAR;
    else if (arg == "alarms") igCmd = IG_CMD_ALARMS;
    else if (arg == "media") igCmd = IG_CMD_MEDIA;
    else if (arg == "photo") igCmd = IG_CMD_PHOTO;
    else if (arg == "notes") igCmd = IG_CMD_NOTES;
    else if (arg == "air") igCmd = IG_CMD_AIR;
    else if (arg == "cam") igCmd = IG_CMD_CAM;
    else if (arg == "lamp") igCmd = IG_CMD_LAMP;
    else if (arg == "net") igCmd = IG_CMD_NET;
    else if (arg == "radar") igCmd = IG_CMD_RADAR;
    else if (arg == "plan") igCmd = IG_CMD_PLAN;
    else if (arg == "habits") igCmd = IG_CMD_HABITS;
    else if (arg == "finance") igCmd = IG_CMD_FINANCE;
    else if (arg == "qr") igCmd = IG_CMD_QR;
    else if (arg == "doodle") igCmd = IG_CMD_DOODLE;
    else if (arg == "focus") igCmd = IG_CMD_FOCUS;
    else if (arg == "shop") igCmd = IG_CMD_SHOP;
    else if (arg == "family") igCmd = IG_CMD_FAMILY;
    else if (arg == "energy") igCmd = IG_CMD_ENERGY;
    else if (arg == "schedule") igCmd = IG_CMD_SCHEDULE;
    else if (arg == "climate") igCmd = IG_CMD_CLIMATE;
    else if (arg == "world") igCmd = IG_CMD_WORLD;
    else if (arg == "diag") igCmd = IG_CMD_DIAG;
    integrationsQueueCommand(igCmd, 0);
    sendNow(token, chat, arg.length() ? ("Экран переключён: " + arg) : String("Переключил экран на следующий."));
  }
  else if (cmd == "/alerts") {
    TelegramConfig c = telegramGetConfig();
    String s = "Умные уведомления:\n";
    s += String("• Заморозки (≤0 °C): ") + (c.alertFrost ? "вкл" : "выкл") + "\n";
    s += String("• Скачок давления (≥4 мм/3ч): ") + (c.alertPresDrop ? "вкл" : "выкл") + "\n";
    s += String("• Пропажа датчика Wi-Fi: ") + (c.alertSensOffline ? "вкл" : "выкл") + "\n";
    s += String("• Порог T датчика: ");
    if (c.alertTempLo > -90.0f || c.alertTempHi < 90.0f) {
      s += (c.alertTempLo > -90.0f ? String(c.alertTempLo, 1) : String("—")) + " .. " +
           (c.alertTempHi < 90.0f ? String(c.alertTempHi, 1) : String("—")) + " °C";
    } else s += "выкл";
    s += "\nНастройка — в веб-интерфейсе (/settings/telegram).";
    sendNow(token, chat, s);
  }
  else if (cmd == "/ip")                        sendNow(token, chat, netText());
  else if (cmd == "/reboot" || cmd == "/restart") {
    if (arg == "yes" || arg == "да") {
      // подтверждение живёт минуту, чтобы случайная команда не перезагрузила станцию
      if (g_rebootAskedAt && (uint32_t)(millis() - g_rebootAskedAt) < 60000UL) {
        g_rebootAskedAt = 0;
        sendNow(token, chat, "Перезагружаюсь. Через полминуты буду на связи.");
        vTaskDelay(pdMS_TO_TICKS(500));
        integrationsQueueCommand(IG_CMD_REBOOT, 0);
      } else {
        sendNow(token, chat, "Подтверждение устарело. Отправьте /reboot, затем /reboot yes.");
      }
    } else {
      g_rebootAskedAt = millis() ? millis() : 1;
      sendNow(token, chat, "Перезагрузить станцию?\nОтправьте /reboot yes в течение 60 секунд.");
    }
  }
  else                                          sendNow(token, chat, "Не знаю такую команду.\n\n" + helpText());
}

// Ответ на нажатие кнопки: убирает "часики" в клиенте Telegram
static void answerCallback(const String& token, const String& cbId, const String& text) {
  JsonDocument doc;
  doc["callback_query_id"] = cbId;
  if (text.length()) doc["text"] = text;
  String body;
  serializeJson(doc, body);

  netTlsLock();
  HTTPClient http;
  http.setConnectTimeout(8000);
  http.setTimeout(10000);
  http.setReuse(true);
  if (!http.begin(tlsClient(), apiUrl(token, "answerCallbackQuery"))) { tlsReset(); netTlsUnlock(); return; }
  http.addHeader("Content-Type", "application/json");
  int code = http.POST(body);
  http.end();
  if (code < 0) tlsReset();
  netTlsUnlock();
}

// Баннер на экране станции (забирает main.cpp)
static void setBanner(const char* s) {
  Lock l(g_mux);
  strlcpy(g_banner, s, sizeof(g_banner));
  g_bannerNew = true;
}

bool telegramTakeBanner(char* out, size_t n) {
  Lock l(g_mux);
  if (!g_bannerNew) return false;
  g_bannerNew = false;
  strlcpy(out, g_banner, n);
  return true;
}

// Регистрирует список команд в Telegram (кнопка «Меню» в клиенте и подсказка по «/»)
static void setCommandsNow(const String& token) {
  const char* body =
    "{\"commands\":["
    "{\"command\":\"status\",\"description\":\"Статус станции\"},"
    "{\"command\":\"weather\",\"description\":\"Погода, совет и Kp\"},"
    "{\"command\":\"shot\",\"description\":\"Живой скриншот экрана\"},"
    "{\"command\":\"brief\",\"description\":\"Утренняя/дневная сводка\"},"
    "{\"command\":\"todo\",\"description\":\"Список дел и заметка\"},"
    "{\"command\":\"buy\",\"description\":\"Добавить в покупки\"},"
    "{\"command\":\"shop\",\"description\":\"Список покупок\"},"
    "{\"command\":\"note\",\"description\":\"Семейный стикер на экран\"},"
    "{\"command\":\"dnd\",\"description\":\"Режим Не беспокоить\"},"
    "{\"command\":\"lock\",\"description\":\"Защита от детей\"},"
    "{\"command\":\"backup\",\"description\":\"Полный JSON-бэкап настроек\"},"
    "{\"command\":\"air\",\"description\":\"Воздух AQI, УФ, CO2 и барометр\"},"
    "{\"command\":\"away\",\"description\":\"Режим Никого нет дома\"},"
    "{\"command\":\"bright\",\"description\":\"Яркость экрана (5..100)\"},"
    "{\"command\":\"rooms\",\"description\":\"Все комнаты и датчики\"},"
    "{\"command\":\"astro\",\"description\":\"Луна, световой день и Kp\"},"
    "{\"command\":\"temp\",\"description\":\"Датчики по Wi-Fi\"},"
    "{\"command\":\"sensors\",\"description\":\"Подробно о датчиках\"},"
    "{\"command\":\"bus\",\"description\":\"Ближайшие автобусы\"},"
    "{\"command\":\"screen\",\"description\":\"Переключить экран\"},"
    "{\"command\":\"say\",\"description\":\"Сообщение на экран станции\"},"
    "{\"command\":\"speak\",\"description\":\"Голосовой брифинг через динамик\"},"
    "{\"command\":\"fireworks\",\"description\":\"Праздничный экран Фейерверк\"},"
    "{\"command\":\"ios\",\"description\":\"Экран iOS StandBy (0/1/2/night)\"},"
    "{\"command\":\"timer\",\"description\":\"Кухонный таймер (мин)\"},"
    "{\"command\":\"alerts\",\"description\":\"Умные уведомления\"},"
    "{\"command\":\"menu\",\"description\":\"Меню с кнопками\"},"
    "{\"command\":\"ip\",\"description\":\"Сеть и IP\"},"
    "{\"command\":\"reboot\",\"description\":\"Перезагрузка\"},"
    "{\"command\":\"help\",\"description\":\"Справка\"}"
    "]}";
  netTlsLock();
  HTTPClient http;
  http.setConnectTimeout(8000);
  http.setTimeout(10000);
  http.setReuse(true);
  if (!http.begin(tlsClient(), apiUrl(token, "setMyCommands"))) { tlsReset(); netTlsUnlock(); return; }
  http.addHeader("Content-Type", "application/json");
  int code = http.POST((uint8_t*)body, strlen(body));
  http.end();
  if (code < 0) tlsReset();
  netTlsUnlock();
  Serial.printf("Telegram: список команд %s (%d)\n", code == 200 ? "обновлён" : "не обновлён", code);
}

// Нажатие кнопки в меню
static void handleCallback(const String& token, const String& chat, const String& cbId, const String& data) {
  Serial.println("Telegram: кнопка " + data);
  if (data == "st") {
    setBanner("Telegram: статус");
    answerCallback(token, cbId, "Статус");
    sendNow(token, chat, statusText(), menuMarkup());
  } else if (data == "wx") {
    setBanner("Telegram: погода");
    answerCallback(token, cbId, "Погода");
    sendNow(token, chat, weatherText(true), menuMarkup());
  } else if (data == "rm") {
    setBanner("Telegram: комнаты");
    answerCallback(token, cbId, "Комнаты");
    sendNow(token, chat, roomsText(), menuMarkup());
  } else if (data == "ast") {
    setBanner("Telegram: астрономия");
    answerCallback(token, cbId, "Астро и Kp");
    sendNow(token, chat, astroText(), menuMarkup());
  } else if (data == "sn") {
    setBanner("Telegram: датчики");
    answerCallback(token, cbId, "Датчики");
    String s = externalSensorsText();
    sendNow(token, chat, s.length() ? s : String("Нет свежих показаний выбранных датчиков."), menuMarkup());
  } else if (data == "bus") {
    setBanner("Telegram: автобусы");
    answerCallback(token, cbId, "Транспорт");
    sendNow(token, chat, transportSummaryText(), menuMarkup());
  } else if (data == "shot") {
    answerCallback(token, cbId, "Снимаю экран...");
    if (!sendScreenshotNow(token, chat)) sendNow(token, chat, "Ошибка отправки скриншота.", menuMarkup());
  } else if (data == "todo") {
    answerCallback(token, cbId, "Дела");
    sendNow(token, chat, extraTodoTextRu(), menuMarkup());
  } else if (data == "shop") {
    answerCallback(token, cbId, "Покупки");
    sendNow(token, chat, v4ShopTextRu(), menuMarkup());
  } else if (data == "bk") {
    answerCallback(token, cbId, "Готовлю бэкап...");
    if (!sendBackupDocumentNow(token, chat)) sendNow(token, chat, "Ошибка отправки бэкапа.", menuMarkup());
  } else if (data == "air") {
    answerCallback(token, cbId, "Воздух и УФ");
    sendNow(token, chat, extraAirTextRu(), menuMarkup());
  } else if (data == "brief") {
    answerCallback(token, cbId, "Сводка дня");
    Weather w; { Lock l(g_wxMux); w = g_wx; }
    sendNow(token, chat, extraBriefingTextRu(w, false), menuMarkup());
  } else if (data == "spk") {
    integrationsQueueCommand(IG_CMD_SPEAK, 0);
    answerCallback(token, cbId, "Озвучиваю сводку...");
  } else if (data == "fw") {
    integrationsQueueCommand(IG_CMD_FIREWORKS, 0);
    answerCallback(token, cbId, "Фейерверк запущен!");
  } else if (data == "away") {
    bool target = !extraIsAway();
    integrationsQueueCommand(IG_CMD_AWAY, target ? 1 : 0);
    answerCallback(token, cbId, target ? "Экран выключен" : "Экран включён");
    sendNow(token, chat, target ? "🌙 Режим «Никого нет дома» включён." : "☀ Режим «Никого нет дома» выключен.", menuMarkup());
  } else if (data == "scr_smart") {
    integrationsQueueCommand(IG_CMD_SMART, 0);
    answerCallback(token, cbId, "Экран Умный дом");
  } else if (data == "scr_next") {
    integrationsQueueCommand(IG_CMD_SCREEN, 0);
    answerCallback(token, cbId, "Следующий экран");
  } else if (data == "ip") {
    setBanner("Telegram: сеть и IP");
    answerCallback(token, cbId, "Сеть");
    sendNow(token, chat, netText(), menuMarkup());
  } else if (data == "bl+" || data == "bl-") {
    setBanner(data == "bl+" ? "Telegram: яркость +10%" : "Telegram: яркость -10%");
    int v = (int)g_set.brDay + (data == "bl+" ? 10 : -10);
    if (v < 5) v = 5;
    if (v > 100) v = 100;
    integrationsQueueCommand(IG_CMD_BRIGHT, v);   // безопасное применение и сохранение в loop()!
    char b[64];
    snprintf(b, sizeof(b), "Яркость днём: %d %%", v);
    answerCallback(token, cbId, b);
    sendNow(token, chat, String(b) + "\n(ночью действует отдельная яркость)", menuMarkup());
  } else if (data == "rb") {
    setBanner("Telegram: перезагрузка?");
    answerCallback(token, cbId, "Подтвердите");
    sendNow(token, chat, "Перезагрузить станцию?", rebootMarkup());
  } else if (data == "rby") {
    // как кнопка «Перезагрузить станцию» в веб-интерфейсе: сообщение, пауза, перезапуск
    setBanner("Перезагрузка...");
    answerCallback(token, cbId, "Перезагружаюсь");
    sendNow(token, chat, "Перезагружаюсь. Через полминуты буду на связи.");
    vTaskDelay(pdMS_TO_TICKS(500));
    integrationsQueueCommand(IG_CMD_REBOOT, 0);
  } else if (data == "rbn") {
    answerCallback(token, cbId, "Отменено");
  } else {
    answerCallback(token, cbId, "Не понял кнопку");
  }
}

static void pollUpdates(const String& token, const String& chat, bool allowCommands) {
  // Long-polling timeout=15 с: команды приходят мгновенно, а TLS-блокировка и исходящие не ждут подолгу
  String url = apiUrl(token, "getUpdates") + "?timeout=15&limit=10&offset=" +
               String((long long)g_lastUpdate + 1);

  netTlsLock();
  HTTPClient http;
  http.setConnectTimeout(8000);
  http.setTimeout(22000);
  http.setReuse(true);
  if (!http.begin(tlsClient(), url)) {
    tlsReset();
    netTlsUnlock();
    noteErr("getUpdates: не удалось начать запрос");
    notePollErr();
    return;
  }

  int code = http.GET();
  String resp;
  if (code > 0) resp = http.getString();
  http.end();
  if (code < 0) tlsReset();
  netTlsUnlock();

  {
    Lock l(g_mux);
    g_lastCode = code;
    if (code > 0) g_lastResp = resp.substring(0, 120);
  }

  if (code != 200) {
    if (code < 0) {
      size_t dramKb = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) / 1024;
      noteErr("getUpdates: " + HTTPClient::errorToString(code) + " (DRAM " + String((unsigned)dramKb) + " КБ)");
    } else {
      String d = apiDesc(resp);
      if (d.indexOf("webhook") >= 0) noteErr("у бота включён вебхук — команды принимать нельзя, отключите его в @BotFather");
      else noteErr("getUpdates: " + d);
    }
    notePollErr();
    return;
  }

  JsonDocument doc;
  if (deserializeJson(doc, resp)) { noteErr("ответ getUpdates не разобран"); return; }
  if (!(doc["ok"] | false)) { noteErr("Telegram: " + apiDesc(resp)); notePollErr(); return; }
  { Lock l(g_mux); g_pollOk++; }

  for (JsonObject m : doc["result"].as<JsonArray>()) {
    int64_t up = m["update_id"].as<int64_t>();
    if (up > g_lastUpdate) g_lastUpdate = up;

    JsonObject cb = m["callback_query"].as<JsonObject>();
    if (!cb.isNull()) {                         // нажатие кнопки в меню
      int64_t cid = cb["message"]["chat"]["id"].as<int64_t>();
      String  from = cb["message"]["chat"]["username"] | "";
      if (!chatMatches(chat, cid, from)) continue;
      { Lock l(g_mux); g_recvCb++; }
      handleCallback(token, chat, cb["id"] | "", cb["data"] | "");
      continue;
    }

    JsonObject msg = m["message"].as<JsonObject>();
    if (msg.isNull()) continue;                 // правки сообщений и прочие типы пропускаем

    int64_t cid = msg["chat"]["id"].as<int64_t>();
    String  from = msg["chat"]["username"] | "";

    if (!chatMatches(chat, cid, from)) {
      // Подсказка при первой настройке: чужому не отвечаем, но id запоминаем для страницы
      Lock l(g_mux);
      g_lastSeenChat = String((long long)cid) + (from.length() ? " @" + from : String(""));
      continue;
    }
    { Lock l(g_mux); g_recvMsg++; }
    String fn = msg["from"]["first_name"] | "";
    if (allowCommands) handleCommand(token, chat, msg["text"] | "", fn);
  }
}

// ------------------------------------------------------------
// Автоматические умные уведомления (вызывается раз в минуту из telegramTask)
// ------------------------------------------------------------
static void checkSmartAlerts(const TelegramConfig& c) {
  if (!c.enabled || !c.token.length() || !c.chat.length()) return;
  const uint32_t now = millis();

  // 1) Заморозки (по прогнозу на сегодня/завтра <= 0°C, не чаще 1 раза в сутки)
  static int lastFrostDay = -1;
  if (c.alertFrost) {
    Weather w; bool have = false;
    { Lock l(g_wxMux); w = g_wx; have = g_wxSet; }
    if (have && w.dayCount > 0) {
      tm lt;
      if (localTimeNow(&lt) && lt.tm_yday != lastFrostDay) {
        float tMin = w.days[0].tmin;
        if (w.dayCount > 1 && w.days[1].tmin < tMin) tMin = w.days[1].tmin;
        if (tMin <= 0.0f) {
          lastFrostDay = lt.tm_yday;
          char b[128];
          snprintf(b, sizeof(b), "❄️ Предупреждение о заморозках: ожидается до %.1f °C.", (double)tMin);
          telegramSend(b);
        }
      }
    }
  }

  // 2) Резкое изменение давления (>= 4 мм рт. ст. за 3 часа)
  static int presHist[18] = {0};
  static int presCnt = 0;
  static uint32_t lastPresSample = 0;
  static uint32_t lastPresAlert = 0;
  if (c.alertPresDrop && (lastPresSample == 0 || (uint32_t)(now - lastPresSample) >= 600000UL)) {
    lastPresSample = now;
    int curP = 0;
    float t, h, p;
    if (wsensorsHome(t, h, p) && isfinite(p)) curP = (int)lroundf(p * 0.750062f);
    else {
      Lock l(g_wxMux);
      if (g_wxSet && g_wx.hasCur) curP = g_wx.cur.pressureMmHg;
    }
    if (curP >= 650 && curP <= 820) {
      if (presCnt < 18) presHist[presCnt++] = curP;
      else {
        memmove(presHist, presHist + 1, sizeof(int) * 17);
        presHist[17] = curP;
      }
      if (presCnt >= 12 && (lastPresAlert == 0 || (uint32_t)(now - lastPresAlert) >= 6UL * 3600000UL)) {
        int diff = curP - presHist[0];
        if (abs(diff) >= 4) {
          lastPresAlert = now;
          char b[128];
          snprintf(b, sizeof(b), "📉 Резкое изменение давления: %+d мм рт. ст. (сейчас %d мм).", diff, curP);
          telegramSend(b);
        }
      }
    }
  }

  // 3) Пропажа датчика Wi-Fi и выход температуры за пороги
  static uint32_t sensOffMask = 0;
  static uint32_t sensRngMask = 0;
  int staleMin = wsensorsStaleMin();
  uint32_t staleMs = staleMin > 0 ? (uint32_t)staleMin * 60000UL : 35UL * 60000UL;
  int total = wsensorsCount();
  for (int i = 0; i < total && i < 16; i++) {
    String key, label;
    if (!wsensorsInfo(i, key, label)) continue;
    float t = NAN, h = NAN, p = NAN;
    uint32_t age = 0;
    if (!wsensorsValues(i, t, h, p, age) || age == 0) continue;
    String nm = label.length() ? label : key;

    if (c.alertSensOffline) {
      bool isOff = (age > staleMs);
      bool wasOff = (sensOffMask & (1u << i)) != 0;
      if (isOff && !wasOff) {
        sensOffMask |= (1u << i);
        telegramSend("⚠️ Датчик «" + nm + "» не выходит на связь уже " + String(age / 60000UL) + " мин.");
      } else if (!isOff && wasOff) {
        sensOffMask &= ~(1u << i);
        telegramSend("✅ Датчик «" + nm + "» снова на связи.");
      }
    }

    if (!isnan(t) && age <= staleMs && (c.alertTempLo > -90.0f || c.alertTempHi < 90.0f)) {
      bool bad = (c.alertTempLo > -90.0f && t < c.alertTempLo) ||
                 (c.alertTempHi < 90.0f && t > c.alertTempHi);
      bool wasBad = (sensRngMask & (1u << i)) != 0;
      if (bad && !wasBad) {
        sensRngMask |= (1u << i);
        char b[128];
        snprintf(b, sizeof(b), "🌡 Тревога температуры! «%s»: %+.1f °C.", nm.c_str(), (double)t);
        telegramSend(b);
      } else if (!bad && wasBad) {
        sensRngMask &= ~(1u << i);
      }
    }
  }
}

// ------------------------------------------------------------
// Фоновая задача
// ------------------------------------------------------------
static void telegramTask(void*) {
  uint32_t lastPoll = 0, lastStatus = millis(), lastSensors = millis(), lastAlertChk = millis();
  { Lock l(g_mux); g_lastSensorsMs = lastSensors; }
  uint32_t pollEvery = TG_POLL_MS;          // растёт при ошибках связи, чтобы не долбить сеть

  for (;;) {
    vTaskDelay(pdMS_TO_TICKS(1000));
    if (WiFi.status() != WL_CONNECTED) continue;

    TelegramConfig c;
    {
      Lock l(g_mux);
      c = g_cfg;
    }
    // чат может быть ещё не задан: тогда опрашиваем команды, чтобы узнать id
    // (подсказка показывается на странице настроек), но ничего не отправляем
    if (!c.enabled || c.token.length() == 0) continue;

    uint32_t now = millis();

    // 0) Периодические задачи и умные алерты — ДО очереди отправки и ДО long-polling,
    // чтобы длинный getUpdates (timeout=15 с) никогда не блокировал таймеры!
    if (c.chat.length() > 0) {
      if (c.statusMin > 0 && (uint32_t)(now - lastStatus) >= (uint32_t)c.statusMin * 60000UL) {
        lastStatus = now;
        telegramSend(statusText());
        v4Log("TG", "Плановая сводка (раз в %d мин)", c.statusMin);
      }

      if (c.sendSensors && c.sensorMin > 0 &&
          (uint32_t)(now - lastSensors) >= (uint32_t)c.sensorMin * 60000UL) {
        lastSensors = now;
        { Lock l(g_mux); g_lastSensorsMs = now; }
        String rep = externalSensorsText();
        if (rep.length()) {
          telegramSend(rep);
          { Lock l(g_mux); g_sensorsSent++; }
          v4Log("TG", "Показания датчиков в очередь (раз в %d мин)", c.sensorMin);
        } else {
          v4Log("TG", "Пропуск отправки датчиков: нет свежих данных");
        }
      }

      if ((uint32_t)(now - lastAlertChk) >= 60000UL) {
        lastAlertChk = now;
        checkSmartAlerts(c);
      }
    }

    // проверка бота по кнопке (getMe): работает и без чата
    if (g_checkBot) {
      g_checkBot = false;
      checkBotNow(c.token);
      continue;
    }

    // отложенная отправка живого скриншота (например, с доски рисования «В Telegram»)
    if (g_shotPending && c.chat.length() > 0) {
      g_shotPending = false;
      sendScreenshotNow(c.token, c.chat);
      continue;
    }

    // отложенная отправка JSON-бэкапа (по кнопке на экране Диагностики, /update или раз в неделю)
    if ((g_backupPending || v4TakeWeeklyBackupDue()) && c.chat.length() > 0) {
      g_backupPending = false;
      sendBackupDocumentNow(c.token, c.chat);
      continue;
    }

    // 1) одно сообщение из очереди (по одному за проход, чтобы не держать задачу подолгу)
    String msg;
    bool have = false, withMenu = false;
    {
      Lock l(g_mux);
      if (g_qCount > 0 && c.chat.length() > 0) {
        msg = g_q[g_qHead];
        withMenu = g_qMenu[g_qHead];
        g_qHead = (g_qHead + 1) % TG_QUEUE;
        g_qCount--;
        have = true;
      }
    }
    if (have) {
      sendNow(c.token, c.chat, msg, withMenu ? menuMarkup() : String());
      continue;
    }

    // 1.5) один раз регистрируем список команд в Telegram
    if (g_needCommands) {
      g_needCommands = false;
      setCommandsNow(c.token);
      continue;
    }

    // 2) опрос Telegram: кнопки (callback_query) работают всегда, текстовые команды - по галочке
    if ((c.chat.length() > 0 || c.commands) && (uint32_t)(now - lastPoll) >= pollEvery) {
      uint32_t failsBefore;
      { Lock l(g_mux); failsBefore = g_fail; }
      pollUpdates(c.token, c.chat, c.commands);
      lastPoll = millis();
      uint32_t failsAfter;
      { Lock l(g_mux); failsAfter = g_fail; }
      if (failsAfter > failsBefore) {                       // связи нет - ждём дольше
        pollEvery = pollEvery < 20000UL ? pollEvery * 2 : 20000UL;
        if (pollEvery > 20000UL) pollEvery = 20000UL;
      } else {
        pollEvery = TG_POLL_MS;
      }
    }
  }
}

void telegramStart() {
  ensureMux();
  // Стек во внутренней DRAM (PSRAM-стек задач на Core 0 конфликтует с RGB LCD DMA и вызывает мерцание экрана)
  BaseType_t ok = xTaskCreatePinnedToCore(telegramTask, "telegram", TG_TASK_STACK, nullptr, 1, nullptr, 0);
  g_tgStackInDram = (ok == pdPASS);
  if (ok != pdPASS) {
    ok = xTaskCreatePinnedToCoreWithCaps(
        telegramTask, "telegram", 14336, nullptr, 1, nullptr, 0,
        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  }
  {
    Lock l(g_mux);
    g_taskOk = (ok == pdPASS);
  }
  Serial.printf("Задача Telegram: %s (%s)\n",
                ok == pdPASS ? "запущена" : "НЕ СОЗДАНА (мало памяти)",
                g_tgStackInDram ? "DRAM стек" : "PSRAM стек");
}

bool telegramStackInDram() { return g_tgStackInDram; }

// ------------------------------------------------------------
// Уведомления
// ------------------------------------------------------------
void telegramNotifyBoot(const char* ip, int rssi) {
  ensureMux();
  {
    Lock l(g_mux);
    if (!g_cfg.enabled || !g_cfg.onBoot) return;
  }
  char b[220];
  snprintf(b, sizeof(b), "Станция включена.\nIP: %s\nWi-Fi: %d дБм\nВремя: %s",
           ip ? ip : "—", rssi, fmtNow().c_str());
  telegramSend(b);
}

void telegramNotifyAlarm(int hour, int minute) {
  ensureMux();
  {
    Lock l(g_mux);
    if (!g_cfg.enabled || !g_cfg.onAlarm) return;
  }
  char b[120];
  snprintf(b, sizeof(b), "⏰ Будильник %02d:%02d — сработал.", hour, minute);
  telegramSend(b);
}

void telegramNotifyTimer(const char* label) {
  ensureMux();
  {
    Lock l(g_mux);
    if (!g_cfg.enabled || !g_cfg.onAlarm) return;
  }
  telegramSend(String("⏱ Таймер завершён: ") + (label && label[0] ? label : "Кухонный таймер"));
}

String telegramStatus() {
  ensureMux();
  Lock l(g_mux);
  String s;
  s += g_taskOk ? "Задача работает." : "Задача НЕ запущена (не хватило памяти при старте).";
  s += " Отправлено: " + String(g_sent) + ", ошибок: " + String(g_fail);
  s += " Опрос команд: удачно " + String(g_pollOk) + ", ошибок " + String(g_pollErr) + ".";
  s += " Принято: команд " + String(g_recvMsg) + ", нажатий кнопок " + String(g_recvCb) + ".";
  if (g_cfg.sendSensors && g_cfg.sensorMin > 0) {
    uint32_t periodMs = (uint32_t)g_cfg.sensorMin * 60000UL;
    uint32_t elapsed = (uint32_t)(millis() - g_lastSensorsMs);
    uint32_t remMin = elapsed >= periodMs ? 0 : (periodMs - elapsed + 59999UL) / 60000UL;
    s += " Датчики (раз в " + String(g_cfg.sensorMin) + " мин): отправлено " +
         String(g_sensorsSent) + ", след. через " + String(remMin) + " мин.";
  }
  if (g_qCount > 0) s += ", в очереди: " + String(g_qCount);
  if (g_botName.length()) s += ". Бот: " + g_botName;
  if (g_lastCode) s += ". Последний ответ: HTTP " + String(g_lastCode);
  if (g_lastResp.length()) s += " " + g_lastResp;
  if (g_lastErr.length()) s += ". Ошибка: " + g_lastErr;
  if (g_lastSeenChat.length()) s += ". Писал боту чат: " + g_lastSeenChat;
  return s;
}

// ------------------------------------------------------------
// Веб-интерфейс
// ------------------------------------------------------------
static String esc(const String& s) {
  String o;
  o.reserve(s.length() + 8);
  for (unsigned i = 0; i < s.length(); i++) {
    char c = s[i];
    if (c == '&') o += "&amp;";
    else if (c == '<') o += "&lt;";
    else if (c == '>') o += "&gt;";
    else if (c == '"') o += "&quot;";
    else o += c;
  }
  return o;
}

static String chkBox(const char* id, const char* name, bool on, const char* label) {
  return String("<div class=\"cb\"><input type=\"checkbox\" id=\"") + id + "\" name=\"" + name + "\"" +
         (on ? " checked" : "") + "><label for=\"" + id + "\" style=\"margin:0\">" + label + "</label></div>";
}

static String buildPage(const String& notice, bool isErr) {
  TelegramConfig c = telegramGetConfig();
  String st = telegramStatus();

  String h;
  h.reserve(8000);
  h += "<!DOCTYPE html><html lang=\"ru\"><head><meta charset=\"utf-8\"><link rel=\"icon\" type=\"image/png\" href=\"/logo.png\">"
       "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">"
       "<title>Telegram</title><style>"
       "body{font-family:sans-serif;background:#111;color:#eee;margin:0;padding:12px}.wrap{max-width:600px;margin:0 auto}h1{font-size:20px}"
       "a{color:#5ac8fa}.card{border:1px solid #333;border-radius:10px;margin:14px 0;padding:10px 14px;background:#1a1a1a}"
       ".t{color:#fcd05a;font-weight:bold;margin:6px 0}label{display:block;margin:8px 0 3px}"
       "input[type=text],input[type=password],input[type=number]{width:100%;background:#222;color:#eee;border:1px solid #444;"
       "border-radius:6px;padding:8px;font-size:15px;box-sizing:border-box}"
       ".cb{display:flex;align-items:center;gap:10px;margin:8px 0}input[type=checkbox]{width:22px;height:22px}"
       "button{width:100%;padding:14px;border:0;border-radius:8px;background:#0ac;color:#fff;font-size:17px;margin:10px 0}"
       "button.alt{background:#333}"
       ".hint{color:#999;font-size:13px}.ok{background:#1d4d2b;border-radius:8px;padding:10px;margin:10px 0}"
       ".err{background:#5a1d1d;border-radius:8px;padding:10px;margin:10px 0}"
       "code{background:#222;padding:2px 5px;border-radius:4px}</style><link rel='stylesheet' href='/style.css'></head><body><div class=\"wrap\">"
       "<p><a href=\"/\">Главная</a> &nbsp; <a href=\"/settings/integrations\">Интеграции</a> &nbsp; "
       "<a href=\"/settings/sensors\">Датчики</a></p><h1><img src='/logo.png' alt='' style='height:34px;vertical-align:middle;margin-right:10px;border-radius:6px'>Telegram</h1>";
  if (notice.length()) h += String("<div class=\"") + (isErr ? "err" : "ok") + "\">" + notice + "</div>";

  h += "<form method=\"POST\" action=\"/settings/telegram\">";
  h += "<div class=\"card\"><div class=\"t\">Бот</div>";
  h += chkBox("enabled", "enabled", c.enabled, "Включить Telegram");
  h += "<label>Токен бота (от @BotFather)</label><input type=\"text\" name=\"token\" maxlength=\"119\" value=\"" +
       esc(c.token) + "\" placeholder=\"123456789:AAH...\" autocomplete=\"off\">";
  h += "<label>ID чата</label><input type=\"text\" name=\"chat\" maxlength=\"39\" value=\"" + esc(c.chat) +
       "\" placeholder=\"123456789 или -1001234567890\">";
  h += "<p class=\"hint\">Токен: @BotFather → /newbot. ID чата: напишите @userinfobot или своему боту — "
       "он покажет id. Группам id начинается с минуса.</p></div>";

  h += "<div class=\"card\"><div class=\"t\">Что присылать и умные уведомления</div>";
  h += chkBox("boot", "boot", c.onBoot, "Сообщение при запуске станции (IP-адрес)");
  h += chkBox("alarm", "alarm", c.onAlarm, "Сработал будильник или кухонный таймер");
  h += chkBox("cmd", "cmd", c.commands, "Отвечать на команды (/status, /weather, /bus, /screen, /say, /timer)");
  h += chkBox("afrost", "afrost", c.alertFrost, "Предупреждать о заморозках (≤ 0 °C)");
  h += chkBox("apres", "apres", c.alertPresDrop, "Сообщать о скачке давления (≥ 4 мм за 3 ч)");
  h += chkBox("aoff", "aoff", c.alertSensOffline, "Сообщать, если Wi-Fi датчик пропал со связи");
  h += "<label>Порог низкой T датчика, °C (-99 = выкл)</label>"
       "<input type=\"number\" step=\"0.5\" name=\"atlo\" value=\"" + String(c.alertTempLo, 1) + "\">";
  h += "<label>Порог высокой T датчика, °C (99 = выкл)</label>"
       "<input type=\"number\" step=\"0.5\" name=\"athi\" value=\"" + String(c.alertTempHi, 1) + "\">";
  h += "<label>Периодическая сводка, минут (0 — не присылать)</label>"
       "<input type=\"number\" name=\"stmin\" min=\"0\" max=\"1440\" value=\"" + String(c.statusMin) + "\">";
  h += "</div>";

  // --- внешние датчики (по Wi-Fi) ---
  h += "<div class=\"card\"><div class=\"t\">Внешние датчики (по Wi-Fi)</div>";
  h += chkBox("sen", "sen", c.sendSensors, "Присылать показания датчиков");
  h += "<label>Как часто, минут (0 — выключено)</label>"
       "<input type=\"number\" name=\"senmin\" min=\"0\" max=\"1440\" value=\"" + String(c.sensorMin) + "\">";
  {
    int wsTotal = wsensorsCount();
    if (wsTotal == 0) {
      h += "<p class=\"hint\">Датчиков пока нет — они появятся здесь после первого приёма "
           "на странице «Датчики по Wi-Fi».</p>";
    } else {
      h += "<p class=\"hint\">С каких датчиков присылать. Если не отмечен ни один — присылаются все.</p>";
      for (int i = 0; i < wsTotal; i++) {
        String key, label;
        if (!wsensorsInfo(i, key, label)) continue;
        float t = NAN, hh = NAN, p = NAN;
        uint32_t age = 0;
        wsensorsValues(i, t, hh, p, age);

        String val = "нет данных";
        if (age > 0) {
          char b[96];
          String v;
          if (!isnan(t))  { snprintf(b, sizeof(b), "%+.1f°", (double)t); v += b; }
          if (!isnan(hh)) { snprintf(b, sizeof(b), " %d%%", (int)lroundf(hh)); v += b; }
          if (!isnan(p))  { snprintf(b, sizeof(b), " %d мм", (int)lroundf(p * 0.750062f)); v += b; }
          if (age < 90000UL) v += " • только что";
          else v += " • " + String(age / 60000UL) + " мин назад";
          val = v;
        }
        String num = String(i);
        String title = label.length() ? label : key;
        h += "<input type=\"hidden\" name=\"key" + num + "\" value=\"" + esc(key) + "\">";
        h += "<div class=\"cb\"><input type=\"checkbox\" id=\"sg" + num + "\" name=\"sg" + num + "\"" +
             (keySelected(c.sensorKeys, key) ? " checked" : "") +
             "><label for=\"sg" + num + "\" style=\"margin:0\">" + esc(title) +
             " <span class=\"hint\">" + esc(val) + "</span></label></div>";
      }
    }
  }
  h += "</div>";

  h += "<button type=\"submit\" name=\"action\" value=\"save\">Сохранить</button>";
  h += "<button type=\"submit\" name=\"action\" value=\"test\" class=\"alt\">Сохранить и прислать проверочное сообщение</button>";
  h += "<button type=\"submit\" name=\"action\" value=\"stest\" class=\"alt\">Прислать показания датчиков сейчас</button>";
  h += "<button type=\"submit\" name=\"action\" value=\"menu\" class=\"alt\">Прислать меню с кнопками</button>";
  h += "<button type=\"submit\" name=\"action\" value=\"cmds\" class=\"alt\">Обновить список команд в боте</button>";
  h += "<button type=\"submit\" name=\"action\" value=\"check\" class=\"alt\">Проверить бота (токен и связь)</button>";
  h += "</form>";

  h += "<div class=\"card\"><div class=\"t\">Состояние</div><p class=\"hint\">" + esc(st) + "</p>";
  if (!c.enabled) h += "<p class=\"hint\">Выключено.</p>";
  else if (c.token.length() == 0 || c.chat.length() == 0)
    h += "<p class=\"hint\">Заполните токен и ID чата — без них отправка не работает.</p>";
  else h += "<p class=\"hint\">Станция принимает команды в реальном времени (long-polling).</p>";
  h += "<p class=\"hint\">Проверочное сообщение уходит в очередь: если ошибка — она появится здесь "
       "через несколько секунд после обновления страницы.</p></div>";
  h += "</div><script>(function(){var cs=document.querySelectorAll('.card,fieldset');for(var i=0;i<cs.length;i++){var c=cs[i];if(!c.querySelector('input,select,textarea'))continue;var b=document.createElement('button');b.type='submit';b.textContent='Сохранить';b.style.cssText='width:auto;margin-top:10px;padding:5px 12px;font-size:12px;border-radius:6px;border:0;background:#2b6cb0;color:#fff;cursor:pointer';b.onclick=function(ev){var fr=this.closest('form');if(fr&&!fr.id){ev.preventDefault();fr.submit();}};c.appendChild(b);}})();</script></body></html>";
  return h;
}

void telegramRegisterWeb(AsyncWebServer& srv) {
  srv.on("/settings/telegram", HTTP_GET, [](AsyncWebServerRequest* r) {
    if (!integrationsAuth(r)) return;
    bool err = r->hasParam("err") || r->hasParam("notask");
    String notice;
    if (r->hasParam("notask"))
      notice = "Задача Telegram не запущена: станция не подключилась к Wi-Fi и работает как точка доступа. "
               "Сначала настройте сеть, после перезапуска Telegram заработает.";
    else if (r->hasParam("nodata"))
      notice = "Свежих показаний нет: либо не отмечен ни один датчик и датчиков вообще нет, "
               "либо они молчат дольше времени «убирать значение» на странице «Датчики по Wi-Fi».";
    else if (err) notice = "Не отправлено: включите Telegram и заполните токен с ID чата.";
    else if (r->hasParam("check")) notice = "Проверяю бота — обновите страницу через пару секунд, результат будет в «Состоянии».";
    else if (r->hasParam("stest")) notice = "Показания датчиков отправлены в очередь — проверьте чат.";
    else if (r->hasParam("test")) notice = "Проверочное сообщение в очереди — проверьте чат.";
    else if (r->hasParam("ok")) notice = "Сохранено";
    webSendPsram(r, 200, "text/html; charset=utf-8", buildPage(notice, err));
  });

  srv.on("/settings/telegram", HTTP_POST, [](AsyncWebServerRequest* r) {
    if (!integrationsAuth(r)) return;
    auto P = [&](const char* n) -> String {
      return r->hasParam(n, true) ? r->getParam(n, true)->value() : String();
    };

    TelegramConfig c = telegramGetConfig();
    c.enabled   = r->hasParam("enabled", true);
    c.onBoot    = r->hasParam("boot", true);
    c.onAlarm   = r->hasParam("alarm", true);
    c.commands  = r->hasParam("cmd", true);
    c.alertFrost       = r->hasParam("afrost", true);
    c.alertPresDrop    = r->hasParam("apres", true);
    c.alertSensOffline = r->hasParam("aoff", true);
    if (P("atlo").length()) c.alertTempLo = P("atlo").toFloat();
    if (P("athi").length()) c.alertTempHi = P("athi").toFloat();
    c.statusMin = P("stmin").toInt();
    c.sendSensors = r->hasParam("sen", true);
    c.sensorMin = P("senmin").toInt();
    {
      // список выбранных датчиков собираем заново из формы (ключи приходят скрытыми полями)
      String keys;
      for (int i = 0; i < 32; i++) {
        String kn = String("key") + i;
        if (!r->hasParam(kn.c_str(), true)) continue;
        String sn = String("sg") + i;
        if (!r->hasParam(sn.c_str(), true)) continue;
        String k = r->getParam(kn.c_str(), true)->value();
        k.trim();
        if (!k.length()) continue;
        if (keys.length()) keys += "\n";
        keys += k;
      }
      c.sensorKeys = keys;
    }
    c.token     = P("token");
    c.chat      = P("chat");
    telegramSetConfig(c);

    String action = P("action");

    bool running;
    {
      Lock l(g_mux);
      running = g_taskOk;
    }
    if (!running && (action == "test" || action == "check")) {
      // Станция не дошла до запуска задач: обычно это режим настройки Wi-Fi (нет сети)
      r->redirect("/settings/telegram?notask=1");
      return;
    }

    if (action == "check") {
      g_checkBot = true;                       // задачу разбудит ближайший тик
      r->redirect("/settings/telegram?check=1");
      return;
    }
    bool can = c.enabled && c.token.length() > 0 && c.chat.length() > 0;

    if (action == "cmds") {
    g_needCommands = true;
    r->redirect("/settings/telegram?ok=1");
    return;
  }
  if (action == "menu") {
    if (can) telegramSend("Меню управления станцией:", true);
    r->redirect(can ? "/settings/telegram?ok=1&menu=1" : "/settings/telegram?err=1");
    return;
  }
  if (action == "test") {
      if (can) telegramSend("Проверка связи: станция SKYCAST на связи.\nКнопки ниже - управление станцией.", true);
      r->redirect(can ? "/settings/telegram?ok=1&test=1" : "/settings/telegram?err=1");
      return;
    }
    if (action == "stest") {
      String rep = can ? externalSensorsText() : String();
      if (rep.length()) {
        telegramSend(rep);
        r->redirect("/settings/telegram?ok=1&stest=1");
      } else {
        r->redirect("/settings/telegram?nodata=1");
      }
      return;
    }
    r->redirect("/settings/telegram?ok=1");
  });
}
