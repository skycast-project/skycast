#include "extra_data.h"
#include "web_psram.h"
#include "settings.h"
#include "weather.h"
#include "net_worker.h"
#include "integrations.h"
#include "wsensors.h"
#include "smart_home.h"
#include "telegram.h"
#include "audio_engine.h"
#include <SD.h>
#include <LittleFS.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ESPAsyncWebServer.h>
#include <esp_heap_caps.h>
#include <math.h>
#include <string.h>
#include <stdio.h>

static const char* V3_PATH = "/v3_state.json";
static const size_t CAM_BUF_MAX   = 96 * 1024;  // 96 КБ PSRAM под JPEG-кадр камеры
static const size_t RADAR_BUF_MAX = 24 * 1024;  // 24 КБ PSRAM на 1 PNG-тайл радара (x4 = 96 КБ)

struct V3State {
  TodoItem       todos[V3_TODO_MAX];
  char           pinnedNote[96];
  HabitItem      habits[V3_HABIT_MAX];
  CamCfg         cams[V3_CAM_MAX];
  NetHost        hosts[V3_HOST_MAX];
  AirData        air;
  FinanceData    fin;
  WeatherRecords rec;
  PlanRoom       plan[V3_PLAN_MAX];
  char           guestSsid[33];
  char           guestPass[65];
  char           peerHost[48];
  bool           peerSyncEn;
  bool           morningTgEn;
  uint8_t        morningH;
  uint8_t        morningM;
  bool           eveningTgEn;
  uint8_t        eveningH;
  uint8_t        eveningM;
  bool           morningAfterAlarm;
  bool           away;
  PomodoroState  pomo;
};

static V3State*          g_v3 = nullptr;
static SemaphoreHandle_t g_mux = nullptr;
static volatile uint32_t g_ver = 1;
static volatile bool     g_dirty = false;
static uint32_t          g_lastSaveMs = 0;

// Камера (буфер в PSRAM выделяется лениво при первом запросе)
static SemaphoreHandle_t g_camMux = nullptr;
static uint8_t*          g_camBuf = nullptr;
static size_t            g_camLen = 0;
static uint32_t          g_camSeq = 0;
static char              g_camErr[48] = "";
static volatile int      g_camIdx = 0;
static volatile bool     g_camScreenActive = false;
static volatile bool     g_camFetchForce = false;

// Радар RainViewer (4 PNG-тайла в PSRAM)
static SemaphoreHandle_t g_radMux = nullptr;
static uint8_t*          g_radBuf[V3_RADAR_MAX] = {};
static size_t            g_radLen[V3_RADAR_MAX] = {};
static time_t            g_radTs[V3_RADAR_MAX]  = {};
static int               g_radCount = 0;
static int               g_radCityPx = 128, g_radCityPy = 128;
static uint32_t          g_radSeq = 0;
static volatile bool     g_radScreenActive = false;
static volatile bool     g_radFetchForce = false;

// Очередь запросов
static volatile bool     g_netScanForce = false;
static volatile bool     g_peerTimerPending = false;
static volatile uint32_t g_peerTimerSec = 0;
static volatile bool     g_peerTimerStop = false;
static volatile bool     g_peerNightPending = false;
static volatile bool     g_peerNightVal = false;

// Контроль брифингов и алертов
static int               g_lastMorningYday = -1;
static int               g_lastEveningYday = -1;
static volatile bool     g_briefPending = false;
static volatile bool     g_briefEvening = false;
static uint32_t          g_lastCo2AlertMs = 0;
static uint32_t          g_lastBattCheckMs = 0;
static uint32_t          g_lowBattMask = 0;

static void bumpVer() { g_ver = g_ver + 1; }

struct V3Lock {
  V3Lock() { if (g_mux) xSemaphoreTake(g_mux, portMAX_DELAY); }
  ~V3Lock() { if (g_mux) xSemaphoreGive(g_mux); }
};

static void setDefaults(V3State& s) {
  memset(&s, 0, sizeof(s));

  // Дефолтные 6 бытовых привычек
  static const char* const kHabNames[V3_HABIT_MAX] = {
    "Покормить питомца", "Витамины", "Полить цветы", "Проветрить дом", "Фильтр воды", "Зарядка"
  };
  static const uint16_t kHabIv[V3_HABIT_MAX] = { 12, 24, 72, 6, 720, 24 };
  for (int i = 0; i < V3_HABIT_MAX; i++) {
    strlcpy(s.habits[i].name, kHabNames[i], sizeof(s.habits[i].name));
    s.habits[i].intervalH = kHabIv[i];
  }

  // Дефолтные 3 слота камер (пустые URL — настраиваются в /settings/v3)
  strlcpy(s.cams[0].name, "Вход / Двор", sizeof(s.cams[0].name));
  strlcpy(s.cams[1].name, "Подъезд", sizeof(s.cams[1].name));
  strlcpy(s.cams[2].name, "Парковка", sizeof(s.cams[2].name));

  // Дефолтные хосты для монитора сети
  strlcpy(s.hosts[0].name, "Роутер", sizeof(s.hosts[0].name));
  strlcpy(s.hosts[0].host, "192.168.1.1", sizeof(s.hosts[0].host));
  s.hosts[0].port = 80;
  strlcpy(s.hosts[1].name, "PixelHub75E", sizeof(s.hosts[1].name));
  strlcpy(s.hosts[1].host, "192.168.1.150", sizeof(s.hosts[1].host));
  s.hosts[1].port = 80;
  strlcpy(s.hosts[2].name, "Home Assistant", sizeof(s.hosts[2].name));
  strlcpy(s.hosts[2].host, "192.168.1.1", sizeof(s.hosts[2].host));
  s.hosts[2].port = 1883;
  strlcpy(s.hosts[3].name, "Интернет DNS", sizeof(s.hosts[3].name));
  strlcpy(s.hosts[3].host, "1.1.1.1", sizeof(s.hosts[3].host));
  s.hosts[3].port = 53;
  strlcpy(s.hosts[4].name, "Open-Meteo", sizeof(s.hosts[4].name));
  strlcpy(s.hosts[4].host, "api.open-meteo.com", sizeof(s.hosts[4].host));
  s.hosts[4].port = 80;
  strlcpy(s.hosts[5].name, "Telegram API", sizeof(s.hosts[5].name));
  strlcpy(s.hosts[5].host, "api.telegram.org", sizeof(s.hosts[5].host));
  s.hosts[5].port = 443;
  for (int i = 0; i < V3_HOST_MAX; i++) s.hosts[i].pingMs = -1;

  // Дефолтный план комнат (6 комнат)
  static const char* const kPlan[V3_PLAN_MAX] = {
    "Гостиная", "Кухня", "Спальня", "Детская", "Прихожая", "Улица"
  };
  for (int i = 0; i < V3_PLAN_MAX; i++) {
    strlcpy(s.plan[i].name, kPlan[i], sizeof(s.plan[i].name));
    s.plan[i].sensorIdx = (i == 0) ? -1 : (int8_t)(i - 1);
    s.plan[i].lightBtn  = (i < 4) ? (int8_t)i : -1;
  }

  s.air.pm25 = NAN; s.air.pm10 = NAN; s.air.uv = NAN;
  s.air.inPm25 = NAN; s.air.presDelta3h = NAN;
  strlcpy(s.air.baroText, "Ожидание данных давления", sizeof(s.air.baroText));

  s.rec.minTemp = 999.0f; s.rec.maxTemp = -999.0f;
  s.rec.minPres = 9999;   s.rec.maxPres = 0;
  s.rec.yestTemp = NAN;   s.rec.lastYday = -1;

  strlcpy(s.peerHost, "192.168.1.150", sizeof(s.peerHost));
  s.peerSyncEn = true;
  s.morningTgEn = false; s.morningH = 7;  s.morningM = 30;
  s.eveningTgEn = false; s.eveningH = 21; s.eveningM = 0;
  s.morningAfterAlarm = true;
  s.pomo.remSec = 25 * 60;
  s.pomo.totalSec = 25 * 60;
}

static void saveToFs() {
  if (!g_v3 || !g_dirty) return;
  if (!LittleFS.begin(false)) return;
  JsonDocument doc;
  {
    V3Lock l;
    extraExportJson(doc.to<JsonObject>());
    g_dirty = false;
  }
  File f = LittleFS.open(V3_PATH, "w");
  if (!f) return;
  serializeJson(doc, f);
  f.close();
  g_lastSaveMs = millis();
}

void extraFlushNow() {
  if (g_dirty) saveToFs();
}

void extraInit() {
  if (!g_mux)    g_mux = xSemaphoreCreateMutex();
  if (!g_camMux) g_camMux = xSemaphoreCreateMutex();
  if (!g_radMux) g_radMux = xSemaphoreCreateMutex();
  if (!g_v3) {
    g_v3 = (V3State*)heap_caps_calloc(1, sizeof(V3State), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!g_v3) g_v3 = (V3State*)calloc(1, sizeof(V3State));
    if (!g_v3) return;
    setDefaults(*g_v3);
  }
  if (LittleFS.begin(false) && LittleFS.exists(V3_PATH)) {
    File f = LittleFS.open(V3_PATH, "r");
    if (f) {
      JsonDocument doc;
      if (!deserializeJson(doc, f)) {
        extraImportJson(doc.as<JsonObjectConst>());
        g_dirty = false;
      }
      f.close();
    }
  }
}

void extraExportJson(JsonObject out) {
  if (!g_v3) return;
  out["pin"] = g_v3->pinnedNote;
  JsonArray td = out["todos"].to<JsonArray>();
  for (int i = 0; i < V3_TODO_MAX; i++) {
    if (!g_v3->todos[i].used) continue;
    JsonObject o = td.add<JsonObject>();
    o["t"] = g_v3->todos[i].text;
    o["d"] = g_v3->todos[i].done;
  }
  JsonArray hb = out["habits"].to<JsonArray>();
  for (int i = 0; i < V3_HABIT_MAX; i++) {
    JsonObject o = hb.add<JsonObject>();
    o["n"] = g_v3->habits[i].name;
    o["iv"] = g_v3->habits[i].intervalH;
    o["ts"] = g_v3->habits[i].lastDoneEpoch;
  }
  JsonArray cm = out["cams"].to<JsonArray>();
  for (int i = 0; i < V3_CAM_MAX; i++) {
    JsonObject o = cm.add<JsonObject>();
    o["n"] = g_v3->cams[i].name;
    o["u"] = g_v3->cams[i].url;
  }
  JsonArray hs = out["hosts"].to<JsonArray>();
  for (int i = 0; i < V3_HOST_MAX; i++) {
    JsonObject o = hs.add<JsonObject>();
    o["n"] = g_v3->hosts[i].name;
    o["h"] = g_v3->hosts[i].host;
    o["p"] = g_v3->hosts[i].port;
  }
  JsonArray pl = out["plan"].to<JsonArray>();
  for (int i = 0; i < V3_PLAN_MAX; i++) {
    JsonObject o = pl.add<JsonObject>();
    o["n"] = g_v3->plan[i].name;
    o["s"] = g_v3->plan[i].sensorIdx;
    o["b"] = g_v3->plan[i].lightBtn;
  }
  out["gSsid"] = g_v3->guestSsid;
  out["gPass"] = g_v3->guestPass;
  out["peer"]  = g_v3->peerHost;
  out["peerEn"] = g_v3->peerSyncEn;
  out["mEn"]   = g_v3->morningTgEn;
  out["mH"]    = g_v3->morningH;
  out["mM"]    = g_v3->morningM;
  out["eEn"]   = g_v3->eveningTgEn;
  out["eH"]    = g_v3->eveningH;
  out["eM"]    = g_v3->eveningM;
  out["mAlm"]  = g_v3->morningAfterAlarm;

  JsonObject rc = out["rec"].to<JsonObject>();
  rc["has"] = g_v3->rec.has;
  if (g_v3->rec.has) {
    rc["minT"] = g_v3->rec.minTemp; rc["maxT"] = g_v3->rec.maxTemp;
    rc["minP"] = g_v3->rec.minPres; rc["maxP"] = g_v3->rec.maxPres;
    rc["minD"] = g_v3->rec.minTempDate; rc["maxD"] = g_v3->rec.maxTempDate;
  }
  if (g_v3->rec.hasYest && isfinite(g_v3->rec.yestTemp)) rc["yest"] = g_v3->rec.yestTemp;
}

void extraImportJson(JsonObjectConst in) {
  if (!g_v3 || in.isNull()) return;
  if (!in["pin"].isNull()) strlcpy(g_v3->pinnedNote, in["pin"] | "", sizeof(g_v3->pinnedNote));
  if (in["todos"].is<JsonArrayConst>()) {
    memset(g_v3->todos, 0, sizeof(g_v3->todos));
    int i = 0;
    for (JsonObjectConst o : in["todos"].as<JsonArrayConst>()) {
      if (i >= V3_TODO_MAX) break;
      const char* txt = o["t"] | "";
      if (!txt[0]) continue;
      g_v3->todos[i].used = true;
      g_v3->todos[i].done = o["d"] | false;
      strlcpy(g_v3->todos[i].text, txt, sizeof(g_v3->todos[i].text));
      i++;
    }
  }
  if (in["habits"].is<JsonArrayConst>()) {
    int i = 0;
    for (JsonObjectConst o : in["habits"].as<JsonArrayConst>()) {
      if (i >= V3_HABIT_MAX) break;
      const char* hn = o["n"] | "";
      if (strcmp(hn, "Покормить пито") == 0) hn = "Покормить питомца";
      strlcpy(g_v3->habits[i].name, hn, sizeof(g_v3->habits[i].name));
      g_v3->habits[i].intervalH = (uint16_t)constrain((int)(o["iv"] | 24), 0, 2400);
      g_v3->habits[i].lastDoneEpoch = o["ts"] | 0UL;
      i++;
    }
  }
  if (in["cams"].is<JsonArrayConst>()) {
    int i = 0;
    for (JsonObjectConst o : in["cams"].as<JsonArrayConst>()) {
      if (i >= V3_CAM_MAX) break;
      strlcpy(g_v3->cams[i].name, o["n"] | "", sizeof(g_v3->cams[i].name));
      strlcpy(g_v3->cams[i].url,  o["u"] | "", sizeof(g_v3->cams[i].url));
      i++;
    }
  }
  if (in["hosts"].is<JsonArrayConst>()) {
    int i = 0;
    for (JsonObjectConst o : in["hosts"].as<JsonArrayConst>()) {
      if (i >= V3_HOST_MAX) break;
      strlcpy(g_v3->hosts[i].name, o["n"] | "", sizeof(g_v3->hosts[i].name));
      strlcpy(g_v3->hosts[i].host, o["h"] | "", sizeof(g_v3->hosts[i].host));
      g_v3->hosts[i].port = (uint16_t)constrain((int)(o["p"] | 80), 1, 65535);
      i++;
    }
  }
  if (in["plan"].is<JsonArrayConst>()) {
    int i = 0;
    for (JsonObjectConst o : in["plan"].as<JsonArrayConst>()) {
      if (i >= V3_PLAN_MAX) break;
      strlcpy(g_v3->plan[i].name, o["n"] | "", sizeof(g_v3->plan[i].name));
      g_v3->plan[i].sensorIdx = (int8_t)constrain((int)(o["s"] | -1), -1, 16);
      g_v3->plan[i].lightBtn  = (int8_t)constrain((int)(o["b"] | -1), -1, SMART_BTN_COUNT - 1);
      i++;
    }
  }
  if (!in["gSsid"].isNull()) strlcpy(g_v3->guestSsid, in["gSsid"] | "", sizeof(g_v3->guestSsid));
  if (!in["gPass"].isNull()) strlcpy(g_v3->guestPass, in["gPass"] | "", sizeof(g_v3->guestPass));
  if (!in["peer"].isNull())  strlcpy(g_v3->peerHost,  in["peer"]  | "", sizeof(g_v3->peerHost));
  if (!in["peerEn"].isNull()) g_v3->peerSyncEn = in["peerEn"].as<bool>();
  if (!in["mEn"].isNull())   g_v3->morningTgEn = in["mEn"].as<bool>();
  if (!in["mH"].isNull())    g_v3->morningH = (uint8_t)constrain((int)in["mH"].as<int>(), 0, 23);
  if (!in["mM"].isNull())    g_v3->morningM = (uint8_t)constrain((int)in["mM"].as<int>(), 0, 59);
  if (!in["eEn"].isNull())   g_v3->eveningTgEn = in["eEn"].as<bool>();
  if (!in["eH"].isNull())    g_v3->eveningH = (uint8_t)constrain((int)in["eH"].as<int>(), 0, 23);
  if (!in["eM"].isNull())    g_v3->eveningM = (uint8_t)constrain((int)in["eM"].as<int>(), 0, 59);
  if (!in["mAlm"].isNull())  g_v3->morningAfterAlarm = in["mAlm"].as<bool>();

  JsonObjectConst rc = in["rec"].as<JsonObjectConst>();
  if (!rc.isNull() && (rc["has"] | false)) {
    g_v3->rec.has = true;
    g_v3->rec.minTemp = rc["minT"] | 999.0f;
    g_v3->rec.maxTemp = rc["maxT"] | -999.0f;
    g_v3->rec.minPres = rc["minP"] | 9999;
    g_v3->rec.maxPres = rc["maxP"] | 0;
    strlcpy(g_v3->rec.minTempDate, rc["minD"] | "", sizeof(g_v3->rec.minTempDate));
    strlcpy(g_v3->rec.maxTempDate, rc["maxD"] | "", sizeof(g_v3->rec.maxTempDate));
    if (!rc["yest"].isNull()) { g_v3->rec.yestTemp = rc["yest"].as<float>(); g_v3->rec.hasYest = true; }
  }
  g_dirty = true;
  bumpVer();
}

uint32_t extraVersion() { return g_ver; }

// ================= Todo =================
int extraTodoCount() {
  if (!g_v3) return 0;
  V3Lock l;
  int n = 0;
  for (int i = 0; i < V3_TODO_MAX; i++) if (g_v3->todos[i].used) n++;
  return n;
}

bool extraTodoGet(int idx, TodoItem& out) {
  if (!g_v3 || idx < 0 || idx >= V3_TODO_MAX) return false;
  V3Lock l;
  int k = 0;
  for (int i = 0; i < V3_TODO_MAX; i++) {
    if (!g_v3->todos[i].used) continue;
    if (k == idx) { out = g_v3->todos[i]; return true; }
    k++;
  }
  return false;
}

bool extraTodoAdd(const char* text) {
  if (!g_v3 || !text || !text[0]) return false;
  V3Lock l;
  for (int i = 0; i < V3_TODO_MAX; i++) {
    if (!g_v3->todos[i].used) {
      g_v3->todos[i].used = true;
      g_v3->todos[i].done = false;
      strlcpy(g_v3->todos[i].text, text, sizeof(g_v3->todos[i].text));
      g_dirty = true;
      bumpVer();
      return true;
    }
  }
  return false;
}

bool extraTodoToggle(int idx) {
  if (!g_v3 || idx < 0) return false;
  V3Lock l;
  int k = 0;
  for (int i = 0; i < V3_TODO_MAX; i++) {
    if (!g_v3->todos[i].used) continue;
    if (k == idx) {
      g_v3->todos[i].done = !g_v3->todos[i].done;
      g_dirty = true;
      bumpVer();
      return true;
    }
    k++;
  }
  return false;
}

bool extraTodoDelete(int idx) {
  if (!g_v3 || idx < 0) return false;
  V3Lock l;
  int k = 0;
  for (int i = 0; i < V3_TODO_MAX; i++) {
    if (!g_v3->todos[i].used) continue;
    if (k == idx) {
      for (int j = i; j < V3_TODO_MAX - 1; j++) g_v3->todos[j] = g_v3->todos[j + 1];
      g_v3->todos[V3_TODO_MAX - 1] = TodoItem{};
      g_dirty = true;
      bumpVer();
      return true;
    }
    k++;
  }
  return false;
}

void extraTodoClearDone() {
  if (!g_v3) return;
  V3Lock l;
  int w = 0;
  for (int i = 0; i < V3_TODO_MAX; i++) {
    if (g_v3->todos[i].used && !g_v3->todos[i].done) {
      if (w != i) g_v3->todos[w] = g_v3->todos[i];
      w++;
    }
  }
  for (int i = w; i < V3_TODO_MAX; i++) g_v3->todos[i] = TodoItem{};
  g_dirty = true;
  bumpVer();
}

void extraGetPinnedNote(char* out, size_t n) {
  if (!out || !n) return;
  if (!g_v3) { out[0] = 0; return; }
  V3Lock l;
  strlcpy(out, g_v3->pinnedNote, n);
}

void extraSetPinnedNote(const char* text) {
  if (!g_v3) return;
  V3Lock l;
  strlcpy(g_v3->pinnedNote, text ? text : "", sizeof(g_v3->pinnedNote));
  g_dirty = true;
  bumpVer();
}

String extraTodoTextRu() {
  if (!g_v3) return "Список дел пуст.";
  V3Lock l;
  String out;
  if (g_v3->pinnedNote[0]) out += "📌 " + String(g_v3->pinnedNote) + "\n\n";
  int n = 0;
  for (int i = 0; i < V3_TODO_MAX; i++) {
    if (!g_v3->todos[i].used) continue;
    n++;
    out += String(n) + ". " + (g_v3->todos[i].done ? "✅ " : "⬜ ") + g_v3->todos[i].text + "\n";
  }
  if (n == 0) out += "Список дел пуст.\nДобавьте: /todo Купить хлеб";
  return out;
}

// ================= Привычки =================
bool extraHabitGet(int idx, HabitItem& out) {
  if (!g_v3 || idx < 0 || idx >= V3_HABIT_MAX) return false;
  V3Lock l;
  out = g_v3->habits[idx];
  return true;
}

void extraHabitMarkDone(int idx) {
  if (!g_v3 || idx < 0 || idx >= V3_HABIT_MAX) return;
  char nm[28];
  {
    V3Lock l;
    time_t now = time(nullptr);
    g_v3->habits[idx].lastDoneEpoch = now > 1600000000L ? (uint32_t)now : (uint32_t)(millis() / 1000UL);
    strlcpy(nm, g_v3->habits[idx].name, sizeof(nm));
    g_dirty = true;
    bumpVer();
  }
  IntegrationsConfig ic = getIntegrationsConfig();
  if (ic.mqttEnabled) {
    String base = ic.mqttBase.length() ? ic.mqttBase : String("skycast");
    integrationsPublishMqtt((base + "/habit/done").c_str(), nm, false);
  }
}

// ================= Воздух / Рекорды / Курсы / План / Гостевой Wi-Fi =================
void extraGetAir(AirData& out) {
  if (!g_v3) { out = AirData{}; return; }
  V3Lock l;
  out = g_v3->air;
}

String extraAirTextRu() {
  AirData a;
  extraGetAir(a);
  String o = "🌬 Качество воздуха и барометр:\n";
  char b[96];
  if (a.hasOut) {
    const char* q = a.aqi <= 20 ? "Отлично" : a.aqi <= 40 ? "Хорошо" : a.aqi <= 60 ? "Умеренно" :
                    a.aqi <= 80 ? "Нездорово" : "Плохо";
    snprintf(b, sizeof(b), "• Улица AQI: %d (%s)\n• PM2.5: %.1f мкг/м³  PM10: %.1f\n• УФ-индекс: %.1f\n",
             a.aqi, q, (double)a.pm25, (double)a.pm10, (double)a.uv);
    o += b;
  } else {
    o += "• Улица: ожидание данных Open-Meteo\n";
  }
  if (a.hasIn) {
    if (a.co2 > 0) { snprintf(b, sizeof(b), "• Дом CO₂: %d ppm (%s)\n", a.co2, a.co2 > 1200 ? "пора проветрить!" : a.co2 > 850 ? "умеренно" : "свежо"); o += b; }
    if (isfinite(a.inPm25)) { snprintf(b, sizeof(b), "• Дом PM2.5: %.1f мкг/м³\n", (double)a.inPm25); o += b; }
  }
  o += "🧭 Барометр: " + String(a.baroText);
  if (isfinite(a.presDelta3h)) {
    snprintf(b, sizeof(b), " (%+.1f мм/3ч)", (double)a.presDelta3h);
    o += b;
  }
  return o;
}

void extraGetFinance(FinanceData& out) {
  if (!g_v3) { out = FinanceData{}; return; }
  V3Lock l;
  out = g_v3->fin;
}

void extraGetRecords(WeatherRecords& out) {
  if (!g_v3) { out = WeatherRecords{}; return; }
  V3Lock l;
  out = g_v3->rec;
}

bool extraHostGet(int idx, NetHost& out) {
  if (!g_v3 || idx < 0 || idx >= V3_HOST_MAX) return false;
  V3Lock l;
  out = g_v3->hosts[idx];
  return true;
}

void extraRequestNetScan() { g_netScanForce = true; }

bool extraPlanGet(int idx, PlanRoom& out) {
  if (!g_v3 || idx < 0 || idx >= V3_PLAN_MAX) return false;
  V3Lock l;
  out = g_v3->plan[idx];
  return true;
}

void extraGetGuestWifi(char* ssid, size_t sn, char* pass, size_t pn) {
  if (!g_v3) {
    strlcpy(ssid, g_set.wifiSsid, sn);
    strlcpy(pass, g_set.wifiPass, pn);
    return;
  }
  V3Lock l;
  strlcpy(ssid, g_v3->guestSsid[0] ? g_v3->guestSsid : g_set.wifiSsid, sn);
  strlcpy(pass, g_v3->guestSsid[0] ? g_v3->guestPass : g_set.wifiPass, pn);
}

// ================= Рекорды + Барометр =================
void extraOnWeather(float tempC, int presMmHg, const float* presHist, int presHistN) {
  if (!g_v3) return;
  V3Lock l;
  time_t now = time(nullptr);
  tm lt{};
  bool haveT = (now > 1600000000L && localtime_r(&now, &lt));
  char dStr[12] = "";
  if (haveT) snprintf(dStr, sizeof(dStr), "%02d.%02d", lt.tm_mday, lt.tm_mon + 1);

  if (isfinite(tempC) && tempC > -70.0f && tempC < 65.0f) {
    if (!g_v3->rec.has || tempC < g_v3->rec.minTemp) {
      g_v3->rec.minTemp = tempC;
      strlcpy(g_v3->rec.minTempDate, dStr, sizeof(g_v3->rec.minTempDate));
      g_dirty = true;
    }
    if (!g_v3->rec.has || tempC > g_v3->rec.maxTemp) {
      g_v3->rec.maxTemp = tempC;
      strlcpy(g_v3->rec.maxTempDate, dStr, sizeof(g_v3->rec.maxTempDate));
      g_dirty = true;
    }
    if (haveT) {
      if (g_v3->rec.lastYday >= 0 && g_v3->rec.lastYday != lt.tm_yday && g_v3->rec.todayCnt > 0) {
        g_v3->rec.yestTemp = g_v3->rec.todaySum / (float)g_v3->rec.todayCnt;
        g_v3->rec.hasYest = true;
        g_v3->rec.todaySum = 0.0f;
        g_v3->rec.todayCnt = 0;
        g_dirty = true;
      }
      g_v3->rec.lastYday = lt.tm_yday;
      g_v3->rec.todaySum += tempC;
      g_v3->rec.todayCnt++;
    }
    g_v3->rec.has = true;
  }
  if (presMmHg > 680 && presMmHg < 820) {
    if (presMmHg < g_v3->rec.minPres) { g_v3->rec.minPres = presMmHg; g_dirty = true; }
    if (presMmHg > g_v3->rec.maxPres) { g_v3->rec.maxPres = presMmHg; g_dirty = true; }
  }
  if (presHist && presHistN >= 4) {
    float d3 = presHist[0] - presHist[3];
    g_v3->air.presDelta3h = d3;
    const char* bt = "Давление стабильно — без перемен";
    if (d3 <= -3.5f)      bt = "Резкий спад — шторм / сильные осадки";
    else if (d3 <= -1.5f) bt = "Циклон — облачность и осадки через 6-12ч";
    else if (d3 >= 3.5f)  bt = "Резкий рост — прояснение, возможен ветер";
    else if (d3 >= 1.5f)  bt = "Антициклон — погода улучшается, ясно";
    else if (presMmHg >= 762) bt = "Высокое давление — ясно и спокойно";
    else if (presMmHg <= 740) bt = "Низкое давление — пасмурно / сыро";
    strlcpy(g_v3->air.baroText, bt, sizeof(g_v3->air.baroText));
  }
  bumpVer();
}

// ================= MQTT обработка для v3 =================
bool extraOnMqtt(const char* topic, const char* payload) {
  if (!g_v3 || !topic || !payload) return false;
  String tp(topic);
  String pl(payload);
  pl.trim();

  if (tp.endsWith("/air") || tp.indexOf("/air/") >= 0) {
    V3Lock l;
    if (pl.startsWith("{")) {
      JsonDocument d;
      if (!deserializeJson(d, pl)) {
        if (!d["co2"].isNull())  { g_v3->air.co2 = d["co2"].as<int>(); g_v3->air.hasIn = true; }
        if (!d["pm25"].isNull()) { g_v3->air.inPm25 = d["pm25"].as<float>(); g_v3->air.hasIn = true; }
        g_v3->air.inUpdatedMs = millis();
      }
    } else if (tp.endsWith("/air/co2")) {
      g_v3->air.co2 = pl.toInt(); g_v3->air.hasIn = true; g_v3->air.inUpdatedMs = millis();
    } else if (tp.endsWith("/air/pm25")) {
      g_v3->air.inPm25 = pl.toFloat(); g_v3->air.hasIn = true; g_v3->air.inUpdatedMs = millis();
    }
    bumpVer();
    return true;
  }
  if (tp.endsWith("/cmd/todo") && pl.length()) {
    if (pl.startsWith("pin:")) extraSetPinnedNote(pl.substring(4).c_str());
    else if (pl == "clear")    extraTodoClearDone();
    else                       extraTodoAdd(pl.c_str());
    return true;
  }
  if (tp.endsWith("/cmd/away")) {
    bool a = (pl == "1" || pl.equalsIgnoreCase("on") || pl.equalsIgnoreCase("true"));
    integrationsQueueCommand(IG_CMD_AWAY, a ? 1 : 0);
    return true;
  }
  if (tp.endsWith("/cmd/cam")) {
    int idx = pl.length() ? constrain(pl.toInt(), 0, V3_CAM_MAX - 1) : 0;
    integrationsQueueCommand(IG_CMD_CAM_POP, idx);
    return true;
  }
  return false;
}

// ================= Камера / Домофон =================
bool extraCamGetCfg(int idx, CamCfg& out) {
  if (!g_v3 || idx < 0 || idx >= V3_CAM_MAX) return false;
  V3Lock l;
  out = g_v3->cams[idx];
  return true;
}
int  extraCamActiveIdx() { return g_camIdx; }
void extraCamSetActive(int idx) {
  if (idx < 0 || idx >= V3_CAM_MAX) idx = 0;
  g_camIdx = idx;
  g_camFetchForce = true;
}
void extraCamRequestFetch(bool immediate) { if (immediate) g_camFetchForce = true; }
void extraCamSetScreenActive(bool active) {
  g_camScreenActive = active;
  if (active) g_camFetchForce = true;
}
const uint8_t* extraCamLockFrame(size_t& len, uint32_t& seq, char* errOut, size_t errN) {
  if (g_camMux) xSemaphoreTake(g_camMux, portMAX_DELAY);
  len = g_camLen;
  seq = g_camSeq;
  if (errOut && errN) strlcpy(errOut, g_camErr, errN);
  return g_camBuf;
}
void extraCamUnlockFrame() {
  if (g_camMux) xSemaphoreGive(g_camMux);
}

// ================= Радар RainViewer =================
void extraRadarSetScreenActive(bool active) {
  g_radScreenActive = active;
  if (active && g_radCount == 0) g_radFetchForce = true;
}
void extraRadarRequestFetch() { g_radFetchForce = true; }
int  extraRadarFrameCount() { return g_radCount; }
const uint8_t* extraRadarLockTile(int idx, size_t& len, time_t& ts, int& cityPx, int& cityPy, uint32_t& seq) {
  if (g_radMux) xSemaphoreTake(g_radMux, portMAX_DELAY);
  seq = g_radSeq;
  cityPx = g_radCityPx;
  cityPy = g_radCityPy;
  if (idx < 0 || idx >= g_radCount || !g_radBuf[idx] || g_radLen[idx] == 0) {
    len = 0; ts = 0;
    return nullptr;
  }
  len = g_radLen[idx];
  ts  = g_radTs[idx];
  return g_radBuf[idx];
}
void extraRadarUnlockTile() {
  if (g_radMux) xSemaphoreGive(g_radMux);
}

// ================= Режим «Никого нет дома» + Связка PixelHub75E =================
bool extraIsAway() { return g_v3 ? g_v3->away : false; }
void extraSetAway(bool away, bool notifyPeer) {
  if (!g_v3) return;
  {
    V3Lock l;
    g_v3->away = away;
    bumpVer();
  }
  brightnessSetOff(away);
  if (notifyPeer) extraPeerSyncNight(away);
}

void extraPeerSyncTimer(uint32_t sec, bool stop) {
  if (!g_v3 || !g_v3->peerSyncEn || !g_v3->peerHost[0]) return;
  g_peerTimerSec = sec;
  g_peerTimerStop = stop;
  g_peerTimerPending = true;
}

void extraPeerSyncNight(bool nightOrAway) {
  if (!g_v3 || !g_v3->peerSyncEn || !g_v3->peerHost[0]) return;
  g_peerNightVal = nightOrAway;
  g_peerNightPending = true;
}

void extraGetPeerHost(char* out, size_t n, bool& en) {
  if (!g_v3) { if (out && n) out[0] = 0; en = false; return; }
  V3Lock l;
  if (out && n) strlcpy(out, g_v3->peerHost, n);
  en = g_v3->peerSyncEn;
}

// ================= Помодоро / Фокус =================
void extraGetPomodoro(PomodoroState& out) {
  if (!g_v3) { out = PomodoroState{}; return; }
  V3Lock l;
  out = g_v3->pomo;
}
void extraPomodoroStartStop() {
  if (!g_v3) return;
  V3Lock l;
  g_v3->pomo.running = !g_v3->pomo.running;
  bumpVer();
}
void extraPomodoroReset() {
  if (!g_v3) return;
  V3Lock l;
  g_v3->pomo.running = false;
  g_v3->pomo.totalSec = g_v3->pomo.onBreak ? 5 * 60 : 25 * 60;
  g_v3->pomo.remSec = g_v3->pomo.totalSec;
  bumpVer();
}
void extraPomodoroToggleMode() {
  if (!g_v3) return;
  V3Lock l;
  g_v3->pomo.running = false;
  g_v3->pomo.onBreak = !g_v3->pomo.onBreak;
  g_v3->pomo.totalSec = g_v3->pomo.onBreak ? 5 * 60 : 25 * 60;
  g_v3->pomo.remSec = g_v3->pomo.totalSec;
  bumpVer();
}
void extraPomodoroToggleAmbient() {
  if (!g_v3) return;
  bool want = false;
  {
    V3Lock l;
    g_v3->pomo.ambientOn = !g_v3->pomo.ambientOn;
    want = g_v3->pomo.ambientOn;
    bumpVer();
  }
  if (!want) {
    stopAudio();
  } else if (audioSdReady()) {
    setAudioVolume(g_set.volChimeDay);
    if (SD.exists("/ambient/rain.mp3"))      playAudioFile("/ambient/rain.mp3");
    else if (SD.exists("/ambient/001.mp3"))  playAudioFile("/ambient/001.mp3");
    else if (SD.exists("/alarms/001.mp3"))   playAudioFile("/alarms/001.mp3");
  }
}

// ================= Брифинг =================
bool extraMorningAfterAlarm() { return g_v3 ? g_v3->morningAfterAlarm : true; }

String extraBriefingTextRu(const Weather& wx, bool evening) {
  String o = evening ? "🌙 Вечерний прогноз на завтра" : "☀ Доброе утро! Сводка дня";
  o += " • " + String(g_set.city) + "\n\n";
  char b[128];
  if (wx.hasCur) {
    snprintf(b, sizeof(b), "Сейчас: %+.0f °C (ощущ. %+.0f °C), ветер %.0f м/с, %d мм\n",
             (double)wx.cur.temp, (double)wx.cur.feels, (double)wx.cur.wind, wx.cur.pressureMmHg);
    o += b;
    char adv[128];
    weatherAdviceRu(wx, wx.cur.temp, wx.cur.humidity, adv, sizeof(adv));
    if (adv[0]) o += "💡 " + String(adv) + "\n";
  }
  if (wx.dayCount >= (evening ? 2 : 1)) {
    const DayWx& d = wx.days[evening ? 1 : 0];
    snprintf(b, sizeof(b), "%s: %+.0f…%+.0f °C, осадки %d%%\n",
             evening ? "Завтра" : "Днём", (double)d.tmin, (double)d.tmax, d.pop);
    o += b;
  }
  AirData a; extraGetAir(a);
  if (a.hasOut) {
    snprintf(b, sizeof(b), "🌬 Воздух AQI %d, PM2.5 %.0f, УФ %.1f\n", a.aqi, (double)a.pm25, (double)a.uv);
    o += b;
  }
  int activeTodos = 0;
  for (int i = 0; i < V3_TODO_MAX; i++) {
    TodoItem it;
    if (extraTodoGet(i, it) && !it.done) activeTodos++;
  }
  if (activeTodos > 0) {
    snprintf(b, sizeof(b), "📋 Невыполненных дел: %d\n", activeTodos);
    o += b;
  }
  char pin[96]; extraGetPinnedNote(pin, sizeof(pin));
  if (pin[0]) o += "📌 " + String(pin) + "\n";
  return o;
}

bool extraTakeScheduledBriefing(bool& isEvening) {
  if (!g_briefPending) return false;
  g_briefPending = false;
  isEvening = g_briefEvening;
  return true;
}

// ================= Секундный тик из loop() =================
void extraTick(const Weather& wx, const tm* t) {
  if (!g_v3) return;
  uint32_t now = millis();
  if (g_dirty && (uint32_t)(now - g_lastSaveMs) >= 1500UL) saveToFs();

  // Тик Помодоро (раз в 1 с)
  static uint32_t lastPomoMs = 0;
  if (g_v3->pomo.running && (uint32_t)(now - lastPomoMs) >= 1000UL) {
    lastPomoMs = now;
    bool finished = false;
    bool wasBreak = false;
    {
      V3Lock l;
      if (g_v3->pomo.remSec > 0) {
        g_v3->pomo.remSec--;
        bumpVer();
      }
      if (g_v3->pomo.remSec == 0) {
        finished = true;
        wasBreak = g_v3->pomo.onBreak;
        if (!wasBreak) g_v3->pomo.cycles++;
        g_v3->pomo.onBreak = !wasBreak;
        g_v3->pomo.totalSec = g_v3->pomo.onBreak ? 5 * 60 : 25 * 60;
        g_v3->pomo.remSec = g_v3->pomo.totalSec;
        g_v3->pomo.running = false;
        bumpVer();
      }
    }
    if (finished) {
      integrationsPushAlert(wasBreak ? "Фокус: пора за дело!" : "Фокус: время отдыха!",
                            wasBreak ? "Перерыв 5 мин завершён" : "Цикл 25 мин завершён — отдохните 5 мин", false);
      if (audioSdReady()) {
        setAudioVolume(g_set.volChimeDay);
        playAudioFile("/alarms/001.mp3");
      }
    }
  }

  // Проверка расписания утреннего/вечернего брифинга в Telegram
  if (t) {
    if (g_v3->morningTgEn && t->tm_hour == g_v3->morningH && t->tm_min == g_v3->morningM && g_lastMorningYday != t->tm_yday) {
      g_lastMorningYday = t->tm_yday;
      g_briefEvening = false;
      g_briefPending = true;
    }
    if (g_v3->eveningTgEn && t->tm_hour == g_v3->eveningH && t->tm_min == g_v3->eveningM && g_lastEveningYday != t->tm_yday) {
      g_lastEveningYday = t->tm_yday;
      g_briefEvening = true;
      g_briefPending = true;
    }
  }

  // Алерт при высоком CO2 (> 1200 ppm, не чаще раза в 45 мин)
  if (g_v3->air.hasIn && g_v3->air.co2 >= 1200 &&
      (uint32_t)(now - g_v3->air.inUpdatedMs) < 600000UL &&
      (g_lastCo2AlertMs == 0 || (uint32_t)(now - g_lastCo2AlertMs) >= 45UL * 60000UL)) {
    g_lastCo2AlertMs = now;
    char msg[64]; snprintf(msg, sizeof(msg), "CO₂ достиг %d ppm — пора проветрить комнату", g_v3->air.co2);
    integrationsPushAlert("Высокий уровень CO₂", msg, false);
    telegramSend(String("🌬 ") + msg);
  }

  // Мониторинг низкого заряда батарейки Wi-Fi датчиков (< 3.45V, проверка раз в 5 мин)
  if (g_lastBattCheckMs == 0 || (uint32_t)(now - g_lastBattCheckMs) >= 5UL * 60000UL) {
    g_lastBattCheckMs = now;
    int cnt = wsensorsCount();
    for (int i = 0; i < cnt && i < 32; i++) {
      float bv = NAN; int rssi = 0;
      if (!wsensorsExtra(i, bv, rssi) || !isfinite(bv) || bv < 1.0f) continue;
      uint32_t bit = 1UL << i;
      if (bv < 3.45f && !(g_lowBattMask & bit)) {
        g_lowBattMask |= bit;
        String k, lbl;
        wsensorsInfo(i, k, lbl);
        char mb[80]; snprintf(mb, sizeof(mb), "🔋 Садится батарейка датчика «%s»: %.2f В", (lbl.length() ? lbl : k).c_str(), (double)bv);
        telegramSend(mb);
      } else if (bv >= 3.65f && (g_lowBattMask & bit)) {
        g_lowBattMask &= ~bit;
      }
    }
  }
}

// ================= Фоновые сетевые задачи (Core 0, внутри netWorkerTask) =================
static bool fetchAirQuality() {
  char url[220];
  snprintf(url, sizeof(url),
           "https://air-quality-api.open-meteo.com/v1/air-quality?latitude=%.4f&longitude=%.4f"
           "&current=european_aqi,pm2_5,pm10,uv_index", (double)g_set.lat, (double)g_set.lon);
  WiFiClientSecure cl;
  cl.setInsecure(); cl.setTimeout(10);
  HTTPClient http;
  http.setConnectTimeout(7000); http.setTimeout(10000); http.useHTTP10(true);
  if (!http.begin(cl, url)) return false;
  int code = http.GET();
  if (code != HTTP_CODE_OK) { http.end(); return false; }
  JsonDocument doc;
  DeserializationError je = deserializeJson(doc, http.getStream());
  http.end();
  if (je) return false;
  JsonObject cur = doc["current"].as<JsonObject>();
  if (cur.isNull()) return false;
  V3Lock l;
  g_v3->air.hasOut = true;
  g_v3->air.aqi    = cur["european_aqi"] | 0;
  g_v3->air.pm25   = cur["pm2_5"] | 0.0f;
  g_v3->air.pm10   = cur["pm10"]  | 0.0f;
  g_v3->air.uv     = cur["uv_index"] | 0.0f;
  bumpVer();
  return true;
}

static bool fetchFinance() {
  bool okAny = false;
  // 1) ЦБ РФ (фильтруем только USD, EUR, CNY — минимальный расход RAM)
  {
    WiFiClientSecure cl;
    cl.setInsecure(); cl.setTimeout(10);
    HTTPClient http;
    http.setConnectTimeout(7000); http.setTimeout(12000); http.useHTTP10(true);
    if (http.begin(cl, "https://www.cbr-xml-daily.ru/daily_json.js")) {
      int code = http.GET();
      if (code == HTTP_CODE_OK) {
        JsonDocument filter;
        filter["Valute"]["USD"]["Value"] = true; filter["Valute"]["USD"]["Previous"] = true;
        filter["Valute"]["EUR"]["Value"] = true; filter["Valute"]["EUR"]["Previous"] = true;
        filter["Valute"]["CNY"]["Value"] = true; filter["Valute"]["CNY"]["Previous"] = true;
        JsonDocument doc;
        if (!deserializeJson(doc, http.getStream(), DeserializationOption::Filter(filter))) {
          float usd = doc["Valute"]["USD"]["Value"] | 0.0f;
          if (usd > 10.0f) {
            V3Lock l;
            g_v3->fin.usd = usd; g_v3->fin.usdPrev = doc["Valute"]["USD"]["Previous"] | usd;
            g_v3->fin.eur = doc["Valute"]["EUR"]["Value"] | 0.0f; g_v3->fin.eurPrev = doc["Valute"]["EUR"]["Previous"] | g_v3->fin.eur;
            g_v3->fin.cny = doc["Valute"]["CNY"]["Value"] | 0.0f; g_v3->fin.cnyPrev = doc["Valute"]["CNY"]["Previous"] | g_v3->fin.cny;
            g_v3->fin.hasCbr = true;
            g_v3->fin.updatedMs = millis();
            bumpVer();
            okAny = true;
          }
        }
      }
      http.end();
    }
  }
  // 2) BTC/USD (Coinbase, ~60 байт JSON)
  {
    WiFiClientSecure cl;
    cl.setInsecure(); cl.setTimeout(8);
    HTTPClient http;
    http.setConnectTimeout(6000); http.setTimeout(8000); http.useHTTP10(true);
    if (http.begin(cl, "https://api.coinbase.com/v2/prices/BTC-USD/spot")) {
      int code = http.GET();
      if (code == HTTP_CODE_OK) {
        JsonDocument doc;
        if (!deserializeJson(doc, http.getStream())) {
          const char* am = doc["data"]["amount"] | "";
          float btc = atof(am);
          if (btc > 1000.0f) {
            V3Lock l;
            if (!g_v3->fin.hasBtc) g_v3->fin.btcPrev = btc;
            else if (fabsf(btc - g_v3->fin.btcUsd) > 1.0f) g_v3->fin.btcPrev = g_v3->fin.btcUsd;
            g_v3->fin.btcUsd = btc;
            g_v3->fin.hasBtc = true;
            g_v3->fin.updatedMs = millis();
            bumpVer();
            okAny = true;
          }
        }
      }
      http.end();
    }
  }
  return okAny;
}

static bool fetchRadarTiles() {
  String host;
  String paths[V3_RADAR_MAX];
  time_t times[V3_RADAR_MAX] = {};
  int gotMeta = 0;

  {
    WiFiClientSecure cl;
    cl.setInsecure(); cl.setTimeout(10);
    HTTPClient http;
    http.setConnectTimeout(7000); http.setTimeout(10000); http.useHTTP10(true);
    if (!http.begin(cl, "https://api.rainviewer.com/public/weather-maps.json")) return false;
    int code = http.GET();
    if (code != HTTP_CODE_OK) { http.end(); return false; }
    JsonDocument filter;
    filter["host"] = true;
    filter["radar"]["past"][0]["time"] = true;
    filter["radar"]["past"][0]["path"] = true;
    JsonDocument doc;
    DeserializationError je = deserializeJson(doc, http.getStream(), DeserializationOption::Filter(filter));
    http.end();
    if (je) return false;
    host = String(doc["host"] | "https://tilecache.rainviewer.com");
    JsonArray past = doc["radar"]["past"].as<JsonArray>();
    int total = (int)past.size();
    if (total <= 0) return false;
    int start = total > V3_RADAR_MAX ? (total - V3_RADAR_MAX) : 0;
    for (int i = start; i < total && gotMeta < V3_RADAR_MAX; i++) {
      paths[gotMeta] = String(past[i]["path"] | "");
      times[gotMeta] = (time_t)(past[i]["time"] | 0L);
      if (paths[gotMeta].length()) gotMeta++;
    }
  }
  if (gotMeta == 0) return false;

  // Координаты тайла Web Mercator (zoom 6, ~250 км обзор вокруг города)
  const int z = 6;
  const double n = (double)(1 << z);
  const double fx = ((double)g_set.lon + 180.0) / 360.0 * n;
  const double latRad = (double)g_set.lat * 3.14159265358979 / 180.0;
  const double fy = (1.0 - log(tan(latRad) + 1.0 / cos(latRad)) / 3.14159265358979) / 2.0 * n;
  const int tx = (int)floor(fx);
  const int ty = (int)floor(fy);
  const int cityPx = constrain((int)((fx - tx) * 256.0), 8, 248);
  const int cityPy = constrain((int)((fy - ty) * 256.0), 8, 248);

  int loaded = 0;
  for (int i = 0; i < gotMeta; i++) {
    if (!g_radBuf[i]) {
      g_radBuf[i] = (uint8_t*)heap_caps_malloc(RADAR_BUF_MAX, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
      if (!g_radBuf[i]) break;
    }
    char url[220];
    snprintf(url, sizeof(url), "%s%s/256/%d/%d/%d/2/1_1.png", host.c_str(), paths[i].c_str(), z, tx, ty);
    WiFiClientSecure cl;
    cl.setInsecure(); cl.setTimeout(8);
    HTTPClient http;
    http.setConnectTimeout(6000); http.setTimeout(8000); http.useHTTP10(true);
    if (!http.begin(cl, url)) continue;
    int code = http.GET();
    if (code == HTTP_CODE_OK) {
      int clen = http.getSize();
      if (clen > 0 && (size_t)clen <= RADAR_BUF_MAX) {
        WiFiClient* st = http.getStreamPtr();
        size_t got = 0;
        uint32_t t0 = millis();
        if (g_radMux) xSemaphoreTake(g_radMux, portMAX_DELAY);
        while (got < (size_t)clen && (uint32_t)(millis() - t0) < 5000UL) {
          int avail = st->available();
          if (avail > 0) {
            size_t want = (size_t)clen - got;
            if ((size_t)avail < want) want = (size_t)avail;
            int r = st->read(g_radBuf[loaded] + got, want);
            if (r > 0) got += (size_t)r;
          } else {
            vTaskDelay(pdMS_TO_TICKS(5));
          }
        }
        if (got >= 32) {
          g_radLen[loaded] = got;
          g_radTs[loaded]  = times[i];
          loaded++;
        }
        if (g_radMux) xSemaphoreGive(g_radMux);
      }
    }
    http.end();
  }
  if (loaded > 0) {
    if (g_radMux) xSemaphoreTake(g_radMux, portMAX_DELAY);
    g_radCount  = loaded;
    g_radCityPx = cityPx;
    g_radCityPy = cityPy;
    g_radSeq++;
    if (g_radMux) xSemaphoreGive(g_radMux);
    bumpVer();
    return true;
  }
  return false;
}

static void fetchCameraFrame() {
  if (!g_v3) return;
  int idx = g_camIdx;
  if (idx < 0 || idx >= V3_CAM_MAX) idx = 0;
  char url[160];
  {
    V3Lock l;
    strlcpy(url, g_v3->cams[idx].url, sizeof(url));
  }
  if (!url[0]) {
    if (g_camMux) xSemaphoreTake(g_camMux, portMAX_DELAY);
    g_camLen = 0;
    strlcpy(g_camErr, "URL камеры не задан (/settings/v3)", sizeof(g_camErr));
    g_camSeq++;
    if (g_camMux) xSemaphoreGive(g_camMux);
    return;
  }
  if (!g_camBuf) {
    g_camBuf = (uint8_t*)heap_caps_malloc(CAM_BUF_MAX, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!g_camBuf) return;
  }

  WiFiClient cl;
  HTTPClient http;
  http.setConnectTimeout(3000); http.setTimeout(5000); http.useHTTP10(true);
  if (!http.begin(cl, url)) return;
  int code = http.GET();
  if (code == HTTP_CODE_OK) {
    int clen = http.getSize();
    WiFiClient* st = http.getStreamPtr();
    size_t got = 0;
    uint32_t t0 = millis();
    if (g_camMux) xSemaphoreTake(g_camMux, portMAX_DELAY);
    while (got < CAM_BUF_MAX && (uint32_t)(millis() - t0) < 4000UL) {
      if (clen > 0 && got >= (size_t)clen) break;
      int avail = st->available();
      if (avail > 0) {
        size_t want = CAM_BUF_MAX - got;
        if (clen > 0 && (size_t)clen - got < want) want = (size_t)clen - got;
        if ((size_t)avail < want) want = (size_t)avail;
        int r = st->read(g_camBuf + got, want);
        if (r > 0) got += (size_t)r;
      } else if (!cl.connected()) {
        break;
      } else {
        vTaskDelay(pdMS_TO_TICKS(5));
      }
    }
    if (got >= 128 && g_camBuf[0] == 0xFF && g_camBuf[1] == 0xD8) {
      g_camLen = got;
      g_camErr[0] = 0;
    } else {
      g_camLen = 0;
      snprintf(g_camErr, sizeof(g_camErr), "Не JPEG или >96 КБ (%u Б)", (unsigned)got);
    }
    g_camSeq++;
    if (g_camMux) xSemaphoreGive(g_camMux);
  } else {
    if (g_camMux) xSemaphoreTake(g_camMux, portMAX_DELAY);
    g_camLen = 0;
    snprintf(g_camErr, sizeof(g_camErr), "HTTP %d", code);
    g_camSeq++;
    if (g_camMux) xSemaphoreGive(g_camMux);
  }
  http.end();
}

static void pollNetHosts() {
  if (!g_v3) return;
  for (int i = 0; i < V3_HOST_MAX; i++) {
    char host[48]; uint16_t port = 80;
    {
      V3Lock l;
      strlcpy(host, g_v3->hosts[i].host, sizeof(host));
      port = g_v3->hosts[i].port ? g_v3->hosts[i].port : 80;
    }
    if (!host[0]) continue;
    WiFiClient cl;
    uint32_t t0 = millis();
    bool ok = cl.connect(host, port, 700);
    int dt = (int)(millis() - t0);
    cl.stop();
    {
      V3Lock l;
      g_v3->hosts[i].online = ok;
      g_v3->hosts[i].pingMs = ok ? dt : -1;
    }
    vTaskDelay(pdMS_TO_TICKS(150)); // пауза между сокетами, чтобы не создавать всплеск Wi-Fi
  }
  bumpVer();
}

static void flushPeerSync() {
  if (!g_v3 || (!g_peerTimerPending && !g_peerNightPending)) return;
  char host[48]; bool en = false;
  {
    V3Lock l;
    strlcpy(host, g_v3->peerHost, sizeof(host));
    en = g_v3->peerSyncEn;
  }
  if (!en || !host[0]) { g_peerTimerPending = false; g_peerNightPending = false; return; }

  if (g_peerTimerPending) {
    g_peerTimerPending = false;
    WiFiClient cl; HTTPClient http;
    http.setConnectTimeout(1500); http.setTimeout(2000);
    char url[128];
    if (g_peerTimerStop) snprintf(url, sizeof(url), "http://%s/api/timer?act=stop", host);
    else snprintf(url, sizeof(url), "http://%s/api/timer?act=start&sec=%lu", host, (unsigned long)g_peerTimerSec);
    if (http.begin(cl, url)) { http.POST(""); http.end(); }
  }
  if (g_peerNightPending) {
    g_peerNightPending = false;
    WiFiClient cl; HTTPClient http;
    http.setConnectTimeout(1500); http.setTimeout(2000);
    char url[128];
    snprintf(url, sizeof(url), "http://%s/api/night?v=%d", host, g_peerNightVal ? 1 : 0);
    if (http.begin(cl, url)) { http.POST(""); http.end(); }
  }
}

void extraBackgroundPoll() {
  if (!g_v3) return;
  const uint32_t now = millis();

  // 1) Мгновенная синхронизация с PixelHub75E
  flushPeerSync();

  // 2) Камера (только когда экран камеры открыт — раз в 3.5 с, без TLS!)
  static uint32_t nextCamMs = 0;
  if (g_camScreenActive && (g_camFetchForce || (int32_t)(now - nextCamMs) >= 0)) {
    g_camFetchForce = false;
    fetchCameraFrame();
    nextCamMs = millis() + 3500UL;
  }

  // 3) Воздух + УФ (Open-Meteo Air Quality, раз в 30 мин, ~340 Б)
  static uint32_t nextAirMs = 0;
  if (nextAirMs == 0 || (int32_t)(now - nextAirMs) >= 0) {
    netTlsLock();
    bool ok = fetchAirQuality();
    netTlsUnlock();
    nextAirMs = millis() + (ok ? 30UL * 60000UL : 5UL * 60000UL);
  }

  // 4) Курсы валют ЦБ РФ + BTC (раз в 60 мин)
  static uint32_t nextFinMs = 0;
  if (nextFinMs == 0 || (int32_t)(now - nextFinMs) >= 0) {
    netTlsLock();
    bool ok = fetchFinance();
    netTlsUnlock();
    nextFinMs = millis() + (ok ? 60UL * 60000UL : 10UL * 60000UL);
  }

  // 5) Метео-радар RainViewer (когда экран открыт или раз в 20 мин)
  static uint32_t nextRadMs = 0;
  if (g_radFetchForce || (g_radScreenActive && (nextRadMs == 0 || (int32_t)(now - nextRadMs) >= 0)) ||
      (nextRadMs == 0 && now > 25000UL)) {
    g_radFetchForce = false;
    netTlsLock();
    bool ok = fetchRadarTiles();
    netTlsUnlock();
    nextRadMs = millis() + (ok ? 20UL * 60000UL : 5UL * 60000UL);
  }

  // 6) Монитор сети (в фоне раз в 5 мин; при открытии экрана или кнопке «Проверить сеть» — сразу!)
  static uint32_t nextNetMs = 0;
  if (g_netScanForce || nextNetMs == 0 || (int32_t)(now - nextNetMs) >= 0) {
    g_netScanForce = false;
    pollNetHosts();
    nextNetMs = millis() + 300000UL;
  }
}

// ================= Веб-интерфейс и API v3 (/settings/v3, /api/v3, /api/todo, /api/touch...) =================
static String v3Esc(const char* s) {
  String o;
  if (!s) return o;
  while (*s) {
    char c = *s++;
    if (c == '&') o += "&amp;";
    else if (c == '<') o += "&lt;";
    else if (c == '>') o += "&gt;";
    else if (c == '"') o += "&quot;";
    else if (c == '\'') o += "&#39;";
    else o += c;
  }
  return o;
}

static String buildV3Page(bool okNotice) {
  String h;
  h.reserve(10000);
  h += F("<!DOCTYPE html><html lang='ru'><head><meta charset='utf-8'><meta name='viewport' content='width=device-width,initial-scale=1'>"
         "<title>SKYCAST v3 — Модули</title><link rel='icon' href='/logo.png'><link rel='stylesheet' href='/style.css'>"
         "<style>fieldset{border:1px solid var(--bd);border-radius:14px;margin:12px 0;padding:12px;background:var(--card)}"
         "legend{color:var(--acc);font-weight:700;padding:0 6px}table{width:100%;border-collapse:collapse}td{padding:4px 3px}"
         ".ok{background:rgba(52,211,153,.18);border:1px solid rgba(52,211,153,.4);border-radius:10px;padding:10px;margin:10px 0}</style></head><body><div class='wrap'>"
         "<nav class='nav'><a href='/'>🏠 Дашборд</a><a href='/settings'>⚙ Настройки</a><a href='/settings/smart'>🏡 Умный дом</a>"
         "<a href='/settings/v3' class='active'>✨ Модули v3</a><a href='/settings/telegram'>✉ Telegram</a><a href='/update'>🔄 Прошивка</a></nav>"
         "<h1>✨ Модули SKYCAST v3.0</h1>");
  if (okNotice) h += F("<div class='ok'>✓ Настройки сохранены</div>");
  h += F("<form method='POST' action='/settings/v3'>");

  V3Lock l;
  // 1) Закреплённая заметка + Гостевой Wi-Fi + Связка PixelHub75E
  h += F("<fieldset><legend>📌 Заметка, Гостевой Wi-Fi и Связка с PixelHub75E</legend>");
  h += "<div class='field'><label class='lbl'>Закреплённая заметка дня (внизу главного экрана)</label><input type='text' name='pin' maxlength='95' value='" + v3Esc(g_v3->pinnedNote) + "' placeholder='Например: Не забыть документы!'></div>";
  h += "<div class='field'><label class='lbl'>Гостевой Wi-Fi SSID для QR-кода (пусто = основной Wi-Fi)</label><input type='text' name='gSsid' maxlength='32' value='" + v3Esc(g_v3->guestSsid) + "'></div>";
  h += "<div class='field'><label class='lbl'>Пароль гостевого Wi-Fi</label><input type='password' name='gPass' maxlength='64' placeholder='не менять'></div>";
  h += "<div class='field'><label class='lbl'>IP часов PixelHub75E для синхронизации таймера/ночи</label><input type='text' name='peer' maxlength='47' value='" + v3Esc(g_v3->peerHost) + "' placeholder='192.168.1.150'></div>";
  h += "<label class='chk'><span>Синхронизировать таймер и ночной режим с PixelHub75E</span><input type='checkbox' name='peerEn'" + String(g_v3->peerSyncEn ? " checked" : "") + "><span class='sw'></span></label>";
  h += F("</fieldset>");

  // 2) Авто-дайджест Telegram и Карточка утра
  h += F("<fieldset><legend>☀ Утренний и вечерний брифинг</legend>");
  h += "<label class='chk'><span>Показывать «Карточку утра» на экране после будильника</span><input type='checkbox' name='mAlm'" + String(g_v3->morningAfterAlarm ? " checked" : "") + "><span class='sw'></span></label>";
  h += "<label class='chk'><span>Утренний дайджест в Telegram</span><input type='checkbox' name='mEn'" + String(g_v3->morningTgEn ? " checked" : "") + "><span class='sw'></span></label>";
  char tb[8]; snprintf(tb, sizeof(tb), "%02d:%02d", g_v3->morningH, g_v3->morningM);
  h += "<div class='field'><label class='lbl'>Время утреннего дайджеста</label><input type='time' name='mTm' value='" + String(tb) + "'></div>";
  h += "<label class='chk'><span>Вечерний прогноз на завтра в Telegram</span><input type='checkbox' name='eEn'" + String(g_v3->eveningTgEn ? " checked" : "") + "><span class='sw'></span></label>";
  snprintf(tb, sizeof(tb), "%02d:%02d", g_v3->eveningH, g_v3->eveningM);
  h += "<div class='field'><label class='lbl'>Время вечернего прогноза</label><input type='time' name='eTm' value='" + String(tb) + "'></div>";
  h += F("</fieldset>");

  // 3) Привычки и бытовые дела (6 карточек)
  h += F("<fieldset><legend>🐾 Трекер привычек и дел дома (6 карточек)</legend><table><tr><td>Название</td><td>Интервал, ч</td></tr>");
  for (int i = 0; i < V3_HABIT_MAX; i++) {
    h += "<tr><td><input type='text' name='hn" + String(i) + "' maxlength='39' value='" + v3Esc(g_v3->habits[i].name) + "'></td>"
         "<td style='width:95px'><input type='number' name='hi" + String(i) + "' min='0' max='2400' value='" + String(g_v3->habits[i].intervalH) + "'></td></tr>";
  }
  h += F("</table><p class='hint'>Интервал = 0 скрывает карточку. Например: 12 ч — питомец, 24 ч — витамины, 72 ч — полив.</p></fieldset>");

  // 4) Камеры / Домофон (3 JPEG URL)
  h += F("<fieldset><legend>📹 Камеры / Домофон (локальные JPEG-снапшоты HTTP)</legend>");
  for (int i = 0; i < V3_CAM_MAX; i++) {
    h += "<div class='field'><label class='lbl'>Камера " + String(i + 1) + " — название</label><input type='text' name='cn" + String(i) + "' maxlength='23' value='" + v3Esc(g_v3->cams[i].name) + "'></div>";
    h += "<div class='field'><label class='lbl'>Камера " + String(i + 1) + " — HTTP JPEG URL</label><input type='text' name='cu" + String(i) + "' maxlength='159' value='" + v3Esc(g_v3->cams[i].url) + "' placeholder='http://192.168.1.50/capture'></div>";
  }
  h += F("<p class='hint'>Для авто-показа по звонку отправьте в MQTT топик <code>skycast/cmd/cam</code> номер камеры <code>0</code>, <code>1</code> или <code>2</code>.</p></fieldset>");

  // 5) Монитор сети (6 хостов)
  h += F("<fieldset><legend>🌐 Монитор домашней сети (до 6 хостов)</legend><table><tr><td>Имя</td><td>IP / Хост</td><td>Порт</td></tr>");
  for (int i = 0; i < V3_HOST_MAX; i++) {
    h += "<tr><td><input type='text' name='nn" + String(i) + "' maxlength='23' value='" + v3Esc(g_v3->hosts[i].name) + "'></td>"
         "<td><input type='text' name='nh" + String(i) + "' maxlength='47' value='" + v3Esc(g_v3->hosts[i].host) + "'></td>"
         "<td style='width:78px'><input type='number' name='np" + String(i) + "' min='1' max='65535' value='" + String(g_v3->hosts[i].port) + "'></td></tr>";
  }
  h += F("</table></fieldset>");

  // 6) План комнат (6 комнат -> индекс датчика и кнопки света)
  h += F("<fieldset><legend>🗺 План комнат (привязка к датчикам и свету HA)</legend><table><tr><td>Комната</td><td>Датчик (-1=Дом)</td><td>Кнопка света (-1=нет)</td></tr>");
  for (int i = 0; i < V3_PLAN_MAX; i++) {
    h += "<tr><td><input type='text' name='pn" + String(i) + "' maxlength='19' value='" + v3Esc(g_v3->plan[i].name) + "'></td>"
         "<td style='width:90px'><input type='number' name='ps" + String(i) + "' min='-1' max='16' value='" + String(g_v3->plan[i].sensorIdx) + "'></td>"
         "<td style='width:90px'><input type='number' name='pb" + String(i) + "' min='-1' max='5' value='" + String(g_v3->plan[i].lightBtn) + "'></td></tr>";
  }
  h += F("</table></fieldset>");

  h += F("<button type='submit' class='primary'>💾 Сохранить настройки v3</button></form></div></body></html>");
  return h;
}

void extraRegisterWeb(AsyncWebServer& srv) {
  srv.on("/settings/v3", HTTP_GET, [](AsyncWebServerRequest* r) {
    if (!integrationsAuth(r)) return;
    webSendPsram(r, 200, "text/html; charset=utf-8", buildV3Page(r->hasParam("ok")));
  });

  srv.on("/settings/v3", HTTP_POST, [](AsyncWebServerRequest* r) {
    if (!integrationsAuth(r)) return;
    if (!g_v3) { r->redirect("/settings/v3"); return; }
    auto P = [&](const String& n) -> String { return r->hasParam(n, true) ? r->getParam(n, true)->value() : String(); };
    auto parseHM = [](const String& s, uint8_t& hh, uint8_t& mm) {
      int c = s.indexOf(':');
      if (c > 0) {
        int h = s.substring(0, c).toInt(), m = s.substring(c + 1).toInt();
        if (h >= 0 && h <= 23 && m >= 0 && m <= 59) { hh = (uint8_t)h; mm = (uint8_t)m; }
      }
    };
    {
      V3Lock l;
      strlcpy(g_v3->pinnedNote, P("pin").c_str(), sizeof(g_v3->pinnedNote));
      strlcpy(g_v3->guestSsid,  P("gSsid").c_str(), sizeof(g_v3->guestSsid));
      String gp = P("gPass");
      if (gp.length()) strlcpy(g_v3->guestPass, gp.c_str(), sizeof(g_v3->guestPass));
      String pr = P("peer"); pr.trim();
      strlcpy(g_v3->peerHost, pr.c_str(), sizeof(g_v3->peerHost));
      g_v3->peerSyncEn = r->hasParam("peerEn", true);
      g_v3->morningAfterAlarm = r->hasParam("mAlm", true);
      g_v3->morningTgEn = r->hasParam("mEn", true);
      g_v3->eveningTgEn = r->hasParam("eEn", true);
      parseHM(P("mTm"), g_v3->morningH, g_v3->morningM);
      parseHM(P("eTm"), g_v3->eveningH, g_v3->eveningM);
      for (int i = 0; i < V3_HABIT_MAX; i++) {
        strlcpy(g_v3->habits[i].name, P("hn" + String(i)).c_str(), sizeof(g_v3->habits[i].name));
        g_v3->habits[i].intervalH = (uint16_t)constrain(P("hi" + String(i)).toInt(), 0, 2400);
      }
      for (int i = 0; i < V3_CAM_MAX; i++) {
        strlcpy(g_v3->cams[i].name, P("cn" + String(i)).c_str(), sizeof(g_v3->cams[i].name));
        String cu = P("cu" + String(i)); cu.trim();
        strlcpy(g_v3->cams[i].url, cu.c_str(), sizeof(g_v3->cams[i].url));
      }
      for (int i = 0; i < V3_HOST_MAX; i++) {
        strlcpy(g_v3->hosts[i].name, P("nn" + String(i)).c_str(), sizeof(g_v3->hosts[i].name));
        String nh = P("nh" + String(i)); nh.trim();
        strlcpy(g_v3->hosts[i].host, nh.c_str(), sizeof(g_v3->hosts[i].host));
        g_v3->hosts[i].port = (uint16_t)constrain(P("np" + String(i)).toInt(), 1, 65535);
      }
      for (int i = 0; i < V3_PLAN_MAX; i++) {
        strlcpy(g_v3->plan[i].name, P("pn" + String(i)).c_str(), sizeof(g_v3->plan[i].name));
        g_v3->plan[i].sensorIdx = (int8_t)constrain(P("ps" + String(i)).toInt(), -1, 16);
        g_v3->plan[i].lightBtn  = (int8_t)constrain(P("pb" + String(i)).toInt(), -1, SMART_BTN_COUNT - 1);
      }
      g_dirty = true;
      bumpVer();
    }
    g_netScanForce = true;
    r->redirect("/settings/v3?ok=1");
  });

  srv.on("/api/v3", HTTP_GET, [](AsyncWebServerRequest* r) {
    if (!integrationsAuth(r)) return;
    JsonDocument d;
    if (g_v3) {
      V3Lock l;
      d["away"] = g_v3->away;
      d["pin"]  = g_v3->pinnedNote;
      JsonArray td = d["todos"].to<JsonArray>();
      for (int i = 0; i < V3_TODO_MAX; i++) {
        if (!g_v3->todos[i].used) continue;
        JsonObject o = td.add<JsonObject>();
        o["t"] = g_v3->todos[i].text;
        o["d"] = g_v3->todos[i].done;
      }
      JsonArray hb = d["habits"].to<JsonArray>();
      for (int i = 0; i < V3_HABIT_MAX; i++) {
        if (!g_v3->habits[i].name[0] || g_v3->habits[i].intervalH == 0) continue;
        JsonObject o = hb.add<JsonObject>();
        o["i"]  = i;
        o["n"]  = g_v3->habits[i].name;
        o["iv"] = g_v3->habits[i].intervalH;
        o["ts"] = g_v3->habits[i].lastDoneEpoch;
      }
      JsonObject air = d["air"].to<JsonObject>();
      air["has_out"] = g_v3->air.hasOut;
      if (g_v3->air.hasOut) {
        air["aqi"] = g_v3->air.aqi; air["pm25"] = g_v3->air.pm25;
        air["pm10"] = g_v3->air.pm10; air["uv"] = g_v3->air.uv;
      }
      air["has_in"] = g_v3->air.hasIn;
      if (g_v3->air.hasIn) { air["co2"] = g_v3->air.co2; if (isfinite(g_v3->air.inPm25)) air["in_pm25"] = g_v3->air.inPm25; }
      air["baro"] = g_v3->air.baroText;

      JsonObject fin = d["finance"].to<JsonObject>();
      fin["has_cbr"] = g_v3->fin.hasCbr;
      if (g_v3->fin.hasCbr) {
        fin["usd"] = g_v3->fin.usd; fin["eur"] = g_v3->fin.eur; fin["cny"] = g_v3->fin.cny;
      }
      fin["has_btc"] = g_v3->fin.hasBtc;
      if (g_v3->fin.hasBtc) fin["btc"] = g_v3->fin.btcUsd;

      JsonArray hs = d["hosts"].to<JsonArray>();
      for (int i = 0; i < V3_HOST_MAX; i++) {
        if (!g_v3->hosts[i].name[0]) continue;
        JsonObject o = hs.add<JsonObject>();
        o["n"] = g_v3->hosts[i].name; o["ok"] = g_v3->hosts[i].online; o["ms"] = g_v3->hosts[i].pingMs;
      }
      d["radar_frames"] = g_radCount;
      JsonObject pm = d["pomo"].to<JsonObject>();
      pm["run"] = g_v3->pomo.running; pm["brk"] = g_v3->pomo.onBreak;
      pm["rem"] = g_v3->pomo.remSec;  pm["cyc"] = g_v3->pomo.cycles;
    }
    String out; serializeJson(d, out);
    webSendPsram(r, 200, "application/json", out);
  });

  srv.on("/api/todo", HTTP_POST, [](AsyncWebServerRequest* r) {
    if (!integrationsAuth(r)) return;
    auto P = [&](const char* k) -> String {
      if (r->hasParam(k, true)) return r->getParam(k, true)->value();
      if (r->hasParam(k)) return r->getParam(k)->value();
      return String();
    };
    String act = P("act");
    String txt = P("t"); txt.trim();
    int idx = P("i").toInt();
    if (act == "add" && txt.length()) extraTodoAdd(txt.c_str());
    else if (act == "toggle")         extraTodoToggle(idx);
    else if (act == "del")            extraTodoDelete(idx);
    else if (act == "clear")          extraTodoClearDone();
    else if (act == "pin")            extraSetPinnedNote(txt.c_str());
    r->send(200, "application/json", "{\"ok\":true}");
  });

  srv.on("/api/habit", HTTP_POST, [](AsyncWebServerRequest* r) {
    if (!integrationsAuth(r)) return;
    int idx = r->hasParam("i", true) ? r->getParam("i", true)->value().toInt()
            : (r->hasParam("i") ? r->getParam("i")->value().toInt() : -1);
    extraHabitMarkDone(idx);
    r->send(200, "application/json", "{\"ok\":true}");
  });

  srv.on("/api/away", HTTP_POST, [](AsyncWebServerRequest* r) {
    if (!integrationsAuth(r)) return;
    int v = r->hasParam("v", true) ? r->getParam("v", true)->value().toInt()
          : (r->hasParam("v") ? r->getParam("v")->value().toInt() : (extraIsAway() ? 0 : 1));
    integrationsQueueCommand(IG_CMD_AWAY, v ? 1 : 0);
    r->send(200, "application/json", "{\"ok\":true}");
  });

  srv.on("/api/touch", HTTP_POST, [](AsyncWebServerRequest* r) {
    if (!integrationsAuth(r)) return;
    int x = r->hasParam("x", true) ? r->getParam("x", true)->value().toInt()
          : (r->hasParam("x") ? r->getParam("x")->value().toInt() : -1);
    int y = r->hasParam("y", true) ? r->getParam("y", true)->value().toInt()
          : (r->hasParam("y") ? r->getParam("y")->value().toInt() : -1);
    if (x < 0 || x >= 800 || y < 0 || y >= 480) {
      r->send(400, "application/json", "{\"ok\":false}");
      return;
    }
    integrationsQueueTouch(x, y);
    r->send(200, "application/json", "{\"ok\":true}");
  });

  srv.on("/api/pomodoro", HTTP_POST, [](AsyncWebServerRequest* r) {
    if (!integrationsAuth(r)) return;
    String act = r->hasParam("act", true) ? r->getParam("act", true)->value()
               : (r->hasParam("act") ? r->getParam("act")->value() : String("toggle"));
    if (act == "reset") extraPomodoroReset();
    else if (act == "mode") extraPomodoroToggleMode();
    else if (act == "ambient") extraPomodoroToggleAmbient();
    else extraPomodoroStartStop();
    r->send(200, "application/json", "{\"ok\":true}");
  });
}
