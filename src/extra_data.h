#pragma once
#include <Arduino.h>
#include <ArduinoJson.h>
#include <time.h>

class AsyncWebServer;
struct Weather;

static const int V3_TODO_MAX  = 12;
static const int V3_HABIT_MAX = 6;
static const int V3_CAM_MAX   = 3;
static const int V3_HOST_MAX  = 6;
static const int V3_PLAN_MAX  = 6;
static const int V3_RADAR_MAX = 4;

struct TodoItem {
  bool used = false;
  bool done = false;
  char text[96] = "";
};

struct HabitItem {
  char     name[40] = "";
  uint16_t intervalH = 24;       // 0 = скрыт
  uint32_t lastDoneEpoch = 0;    // Unix timestamp последнего выполнения
};

struct CamCfg {
  char name[24] = "";
  char url[160] = "";
};

struct NetHost {
  char     name[24] = "";
  char     host[48] = "";
  uint16_t port = 80;
  bool     online = false;
  int16_t  pingMs = -1;
};

struct AirData {
  bool  hasOut = false;
  int   aqi = 0;
  float pm25 = NAN;
  float pm10 = NAN;
  float uv = NAN;
  bool  hasIn = false;
  int   co2 = 0;
  float inPm25 = NAN;
  uint32_t inUpdatedMs = 0;
  float presDelta3h = NAN;
  char  baroText[64] = "Ожидание тренда давления";
};

struct FinanceData {
  bool  hasCbr = false;
  float usd = 0, usdPrev = 0;
  float eur = 0, eurPrev = 0;
  float cny = 0, cnyPrev = 0;
  bool  hasBtc = false;
  float btcUsd = 0, btcPrev = 0;
  uint32_t updatedMs = 0;
};

struct WeatherRecords {
  bool  has = false;
  float minTemp = 999.0f;
  float maxTemp = -999.0f;
  int   minPres = 9999;
  int   maxPres = 0;
  char  minTempDate[12] = "";
  char  maxTempDate[12] = "";
  bool  hasYest = false;
  float yestTemp = NAN;
  int   lastYday = -1;
  float todaySum = 0.0f;
  int   todayCnt = 0;
};

struct PlanRoom {
  char   name[20] = "";
  int8_t sensorIdx = -1;    // -1 = авто/дом, 0..N = wsensors idx
  int8_t lightBtn  = -1;    // -1 = нет кнопки, 0..5 = smartBtn idx
};

struct PomodoroState {
  bool     running = false;
  bool     onBreak = false;
  uint32_t remSec  = 25 * 60;
  uint32_t totalSec = 25 * 60;
  uint8_t  cycles  = 0;
  bool     ambientOn = false;
};

// Инициализация (выделить PSRAM, загрузить /v3_state.json)
void extraInit();
// Безопасная отложенная запись /v3_state.json + секундный тик Помодоро/брифинга/батареек (вызывать в loop())
void extraTick(const Weather& wx, const tm* t);
// Принудительная немедленная запись /v3_state.json (перед перезагрузкой / после восстановления бэкапа)
void extraFlushNow();
// Фоновый сетевой опрос (вызывается из netWorkerTask на Core 0!)
void extraBackgroundPoll();
// Регистрация веб-маршрутов (/settings/v3, /api/v3, /api/todo, /api/habit, /api/away, /api/touch, /api/pomodoro)
void extraRegisterWeb(AsyncWebServer& srv);
// Экспорт / импорт в полный бэкап
void extraExportJson(JsonObject out);
void extraImportJson(JsonObjectConst in);

// Обновление погоды -> рекорды и тренд давления
void extraOnWeather(float tempC, int presMmHg, const float* presHist, int presHistN);
// Входящее MQTT-сообщение для v3 (<base>/air, <base>/todo, <base>/away, <base>/cam)
bool extraOnMqtt(const char* topic, const char* payload);

// Доступ к данным (потокобезопасные копии / счётчик версии для change-driven отрисовки)
uint32_t extraVersion();

// --- Todo / Заметки ---
int  extraTodoCount();
bool extraTodoGet(int idx, TodoItem& out);
bool extraTodoAdd(const char* text);
bool extraTodoToggle(int idx);
bool extraTodoDelete(int idx);
void extraTodoClearDone();
void extraGetPinnedNote(char* out, size_t n);
void extraSetPinnedNote(const char* text);
String extraTodoTextRu();

// --- Привычки ---
bool extraHabitGet(int idx, HabitItem& out);
void extraHabitMarkDone(int idx);

// --- Воздух / УФ / Барометр ---
void extraGetAir(AirData& out);
String extraAirTextRu();

// --- Курсы валют ---
void extraGetFinance(FinanceData& out);

// --- Рекорды ---
void extraGetRecords(WeatherRecords& out);

// --- Сеть / Пинг ---
bool extraHostGet(int idx, NetHost& out);
void extraRequestNetScan();

// --- План комнат ---
bool extraPlanGet(int idx, PlanRoom& out);

// --- Гостевой Wi-Fi QR ---
void extraGetGuestWifi(char* ssid, size_t sn, char* pass, size_t pn);

// --- Камера / Домофон ---
bool extraCamGetCfg(int idx, CamCfg& out);
int  extraCamActiveIdx();
void extraCamSetActive(int idx);
void extraCamRequestFetch(bool immediate = true);
void extraCamSetScreenActive(bool active);
// Копирует указатель на последний JPEG-кадр под мьютексом (вызывающий вызывает extraCamUnlock после отрисовки!)
const uint8_t* extraCamLockFrame(size_t& len, uint32_t& seq, char* errOut, size_t errN);
void extraCamUnlockFrame();

// --- Метео-радар RainViewer ---
void extraRadarSetScreenActive(bool active);
void extraRadarRequestFetch();
int  extraRadarFrameCount();
// Возвращает PNG-тайл кадра idx (0..count-1) под мьютексом
const uint8_t* extraRadarLockTile(int idx, size_t& len, time_t& ts, int& cityPx, int& cityPy, uint32_t& seq);
void extraRadarUnlockTile();

// --- Режим «Никого нет дома» ---
bool extraIsAway();
void extraSetAway(bool away, bool notifyPeer = true);

// --- Связка SKYCAST <-> PixelHub75E ---
void extraPeerSyncTimer(uint32_t sec, bool stop);
void extraPeerSyncNight(bool nightOrAway);
void extraGetPeerHost(char* out, size_t n, bool& en);

// --- Помодоро / Фокус ---
void extraGetPomodoro(PomodoroState& out);
void extraPomodoroStartStop();
void extraPomodoroReset();
void extraPomodoroToggleMode();
void extraPomodoroToggleAmbient();

// --- Утренний / вечерний брифинг ---
bool extraMorningAfterAlarm();
String extraBriefingTextRu(const Weather& wx, bool evening);
bool extraTakeScheduledBriefing(bool& isEvening);
