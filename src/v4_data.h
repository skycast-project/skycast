#pragma once
// ============================================================================
// SKYCAST v4.0.0 — PSRAM-ядро новых функций:
//  • Список покупок (16), «Кто дома» (6), Электричество и счётчики HA
//  • Обратный отсчёт (6), Регулярные платежи (8), Недельное расписание (Пн–Вс)
//  • Климат/термостат HA (2), Стикеры из Telegram с «Прочитано»
//  • Мировое время (4 города), «Сегодня vs Вчера» и рекорды (улица/дом/давление)
//  • Расписание экранов по времени суток, Красный ночной фильтр, DND, Защита от детей
//  • Умные алерты (давление, вечерние заморозки, окно в мороз, пиковая нагрузка)
//  • Кольцевой журнал событий 16 КБ в PSRAM (/logs), веб-менеджер SD-карты (/sd)
//  • Авто-бэкап настроек в Telegram (sendDocument)
// Все буферы выделяются строго в PSRAM — 0 байт нагрузки на внутреннюю DRAM!
// ============================================================================
#include <Arduino.h>
#include <ArduinoJson.h>
#include <time.h>

class AsyncWebServer;
struct Weather;

static const int V4_SHOP_MAX      = 16;
static const int V4_FAMILY_MAX    = 6;
static const int V4_COUNTDOWN_MAX = 6;
static const int V4_BILL_MAX      = 8;
static const int V4_CLIMATE_MAX   = 2;
static const int V4_WORLD_MAX     = 4;
static const int V4_SCHED_PERIODS = 3;   // 0=Утро, 1=День, 2=Ночь

struct V4ShopItem {
  bool used   = false;
  bool bought = false;
  char text[64] = "";
};

struct V4FamilyMember {
  char     name[24] = "";
  char     stateTopic[80] = "";
  char     battTopic[80] = "";
  char     state[28] = "";
  int16_t  battery = -1;       // 0..100, -1 = нет данных
  uint32_t updatedMs = 0;
};

struct V4EnergyCfg {
  char  powerTopic[80]     = "";
  char  kwhDayTopic[80]    = "";
  char  kwhMonTopic[80]    = "";
  char  coldWaterTopic[80] = "";
  char  hotWaterTopic[80]  = "";
  char  gasTopic[80]       = "";
  float tariffRub          = 5.50f;
  int   peakAlertW         = 0;       // 0 = выкл
};

struct V4EnergyLive {
  bool     hasPower = false;
  float    powerW   = 0.0f;
  bool     hasKwhDay = false;
  float    kwhDay   = 0.0f;
  bool     hasKwhMon = false;
  float    kwhMon   = 0.0f;
  bool     hasCold  = false;
  float    coldM3   = 0.0f;
  bool     hasHot   = false;
  float    hotM3    = 0.0f;
  bool     hasGas   = false;
  float    gasM3    = 0.0f;
  uint32_t updatedMs = 0;
};

struct V4Countdown {
  char     title[36] = "";
  uint16_t year  = 0;   // 0 = слот пуст
  uint8_t  month = 0;   // 1..12
  uint8_t  day   = 0;   // 1..31
};

struct V4Bill {
  char     title[32] = "";
  uint8_t  dueDay    = 0;       // 1..31, 0 = слот пуст
  uint32_t amountRub = 0;       // опциональная сумма
  uint32_t paidYm    = 0;       // YYYY*12 + MM последнего оплаченного месяца
};

struct V4Climate {
  char  name[24]         = "";
  char  curTempTopic[80] = "";
  char  targetTopic[80]  = "";
  char  modeTopic[80]    = "";
  char  cmdTempTopic[80] = "";
  char  cmdModeTopic[80] = "";
  float curTemp          = NAN;
  float targetTemp       = 22.0f;
  char  mode[16]         = "off";   // heat / cool / auto / off
  float minT             = 15.0f;
  float maxT             = 30.0f;
  bool  hasCur           = false;
  bool  hasTarget        = false;
  uint32_t updatedMs     = 0;
};

struct V4Sticker {
  bool active     = false;
  bool ackPending = false;
  char sender[28] = "";
  char text[140]  = "";
  char timeStr[16] = "";
};

struct V4WorldCity {
  bool   enabled = false;
  char   name[24] = "";
  int8_t tzHalfHours = 6;   // смещение от UTC в получасах (+6 = UTC+3, +11 = UTC+5:30)
};

struct V4DayRecords {
  bool  hasOut     = false;
  float outMin     = 999.0f;
  float outMax     = -999.0f;
  char  outMinDate[12] = "";
  char  outMaxDate[12] = "";

  bool  hasHome    = false;
  float homeMin    = 999.0f;
  float homeMax    = -999.0f;

  bool  hasPres    = false;
  int   presMin    = 9999;
  int   presMax    = 0;

  // «Сегодня vs Вчера»
  int   lastYday   = -1;
  float todaySum   = 0.0f;
  int   todayCnt   = 0;
  bool  hasYest    = false;
  float yestAvg    = NAN;
  float lastOutT   = NAN;
};

struct V4SchedPeriod {
  uint8_t  startH = 7;     // 0..23
  uint8_t  endH   = 11;    // 0..23
  uint64_t mask   = 0;     // битовая маска экранов (0 = использовать общую g_screenMask)
};

struct V4Flags {
  bool     dndManual      = false;
  bool     dndSchedEn     = false;
  uint16_t dndStartMin    = 23 * 60;
  uint16_t dndEndMin      = 7 * 60;

  bool     childLock      = false;
  char     childPin[8]    = "";      // пусто = разблокировка удержанием 3 сек; 4 цифры = PIN

  bool     redManual      = false;
  bool     redAutoNight   = false;

  bool     schedEn        = false;
  V4SchedPeriod periods[V4_SCHED_PERIODS];

  // Умные алерты
  bool     alertPresEn    = true;
  uint8_t  alertPresMm    = 5;       // порог скачка давления за 3ч, мм рт. ст.
  bool     alertFrostEn   = true;    // вечернее предупреждение о заморозках/гололёде
  bool     alertWinEn     = false;   // окно открыто в мороз (HA MQTT)
  char     alertWinTopic[80] = "";
  float    alertWinColdC  = 5.0f;
  uint8_t  alertWinMin    = 10;

  // Авто-бэкап в Telegram (раз в неделю по воскресеньям)
  bool     tgAutoBackupEn = false;
  int      lastBackupYday = -1;

  // Корректировка давления через интернет по высоте и координатам
  uint8_t  presCorrMode   = 0;       // 0=выкл, 1=по высоте (уровень моря), 2=по эталону интернета
  int16_t  presFloorM     = 0;       // высота этажа / добавка к рельефу, м (-50..+300)
  float    presManualMm   = 0.0f;    // доп. ручная поправка, мм рт. ст. (-30..+30)
  float    presElevM      = NAN;     // высота рельефа над уровнем моря из Open-Meteo, м
  float    presAutoOffHpa = 0.0f;    // вычисленный сдвиг по эталону интернета, гПа

  // SKYCAST v4.2: iOS StandBy, Ночная шторка, Dynamic Island, Голосовой брифинг, Фейерверк
  uint8_t  iosStyle        = 0;      // 0=StandBy Стекло, 1=Lock Screen, 2=StandBy Ночь
  bool     iosNightAuto    = true;   // автопереход в ночной iOS StandBy ночью (касание будит на 30 с)
  bool     iosNightAmber   = false;  // false=Красный iOS, true=Янтарный
  bool     dynamicIslandEn = true;   // живая капсула событий (таймер, автобус, стикер, речь)

  bool     voiceMornEn     = true;   // утренний голосовой брифинг через динамик
  uint8_t  voiceMornH      = 8;
  uint8_t  voiceMornM      = 0;
  bool     voiceEveEn      = false;  // вечерний голосовой брифинг через динамик
  uint8_t  voiceEveH       = 21;
  uint8_t  voiceEveM       = 0;
  bool     voiceAfterAlarm = true;   // озвучить сводку после выключения будильника

  bool     fwEn            = true;   // праздничный экран-заставка «Фейерверк»
  uint16_t fwMask          = 0x01FF; // биты 0..7=праздники, 8=календарь ДР, 9=своя надпись каждый день
  bool     fwTimeOn        = false;  // ограничить показ по времени суток
  uint16_t fwFromMin       = 0;      // 00:00
  uint16_t fwTillMin       = 1439;   // 23:59
  uint8_t  fwDurSec        = 45;     // длительность авто-запуска салюта (сек)
  char     fwCaption[48]   = "С Новым годом!";
};

struct V4PresCal {
  uint8_t  mode          = 0;
  int16_t  floorM        = 0;
  float    manualMm      = 0.0f;
  float    elevM         = NAN;
  float    inetMslHpa    = NAN;
  float    inetSurfHpa   = NAN;
  float    inetTempC     = 15.0f;
  float    autoOffHpa    = 0.0f;
  uint32_t updatedEpoch  = 0;
  bool     busy          = false;
  char     status[64]    = "Не откалибровано";
};

// ---------- Жизненный цикл ----------
void v4Init();
void v4Tick(const Weather& wx, const tm* t, float effOutT, float homeT, int effPresMm, float presDelta3h);
void v4FlushIfNeeded();
void v4FlushNow();
uint32_t v4Version();

// ---------- MQTT ----------
void v4OnMqtt(const char* topic, const char* payload);
void v4CollectMqttTopics(void (*cb)(const char* topic, void* ctx), void* ctx);

// ---------- Бэкап JSON ----------
void v4ExportJson(JsonObject out);
void v4ImportJson(JsonObjectConst in);

// ---------- Веб-интерфейс (/settings/v4, /sd, /logs, /api/v4/*, /api/logs, /api/sd/*) ----------
void v4RegisterWeb(AsyncWebServer& srv);

// ---------- Кольцевой журнал событий в PSRAM ----------
void   v4Log(const char* cat, const char* fmt, ...);
void   v4LogClear();
String v4LogsJson(const char* catFilter = nullptr);

// ---------- Список покупок ----------
int    v4ShopCount();
int    v4ShopActiveCount();
bool   v4ShopGet(int idx, V4ShopItem& out);
int    v4ShopAdd(const char* text);   // поддерживает несколько через запятую; возвращает кол-во добавленных
bool   v4ShopToggle(int idx);
bool   v4ShopDelete(int idx);
void   v4ShopClearBought();
String v4ShopTextRu();

// ---------- Семья «Кто дома» ----------
bool v4FamilyGet(int idx, V4FamilyMember& out);
void v4FamilySetCfg(int idx, const char* name, const char* stateTopic, const char* battTopic);
int  v4FamilyHomeCount();

// ---------- Электричество и счётчики ----------
void v4EnergyGet(V4EnergyCfg& cfg, V4EnergyLive& live);
void v4EnergySetCfg(const V4EnergyCfg& cfg);

// ---------- Обратный отсчёт ----------
bool v4CountdownGet(int idx, V4Countdown& out);
void v4CountdownSet(int idx, const char* title, uint16_t y, uint8_t m, uint8_t d);
int  v4CountdownDaysLeft(const V4Countdown& c, const tm* nowTm); // -9999 если пусто

// ---------- Регулярные платежи ----------
bool     v4BillGet(int idx, V4Bill& out);
void     v4BillSet(int idx, const char* title, uint8_t dueDay, uint32_t amountRub);
bool     v4BillIsPaidThisMonth(const V4Bill& b, const tm* nowTm);
void     v4BillTogglePaid(int idx, const tm* nowTm);
int      v4BillDueSoonCount(const tm* nowTm);

// ---------- Недельное расписание (0=Пн .. 6=Вс) ----------
void v4WeekGet(int dowMon0, char* out, size_t n);
void v4WeekSet(int dowMon0, const char* text);
int  v4TmWdayToMon0(int tmWday);

// ---------- Климат HA ----------
bool v4ClimateGet(int idx, V4Climate& out);
void v4ClimateSetCfg(int idx, const V4Climate& cfg);
void v4ClimateAdjustTemp(int idx, float delta);
void v4ClimateSetMode(int idx, const char* mode);

// ---------- Семейные стикеры из Telegram ----------
void v4StickerGet(V4Sticker& out);
void v4StickerSet(const char* sender, const char* text);
void v4StickerAck();               // нажата «Прочитано» -> снимает стикер и шлёт подтверждение в TG
bool v4StickerTakeAckForTg(char* outMsg, size_t n);

// ---------- Мировое время + «Сегодня vs Вчера» + Рекорды ----------
bool v4WorldGet(int idx, V4WorldCity& out);
void v4WorldSet(int idx, bool en, const char* name, int8_t tzHalfHours);
void v4RecordsGet(V4DayRecords& out);
void v4RecordsReset();
bool v4YesterdayDeltaText(char* out, size_t n);

// ---------- Флаги, DND, Защита от детей, Красный фильтр, Расписание экранов ----------
void     v4FlagsGet(V4Flags& out);
void     v4FlagsSet(const V4Flags& in);
bool     v4IsDndActive();
void     v4SetDndManual(bool on);
bool     v4IsChildLocked();
void     v4SetChildLock(bool on);
bool     v4CheckChildPin(const char* pin);
bool     v4HasChildPin();
bool     v4IsRedNightActive();
void     v4SetRedManual(bool on);
uint64_t v4EffectiveScreenMask(uint64_t baseMask, const tm* t);
bool     v4WindowIsOpen();
bool     v4TakeWeeklyBackupDue();

// ---------- Корректировка давления через интернет по высоте и координатам ----------
void  v4PresGet(V4PresCal& out);
void  v4PresSetCfg(uint8_t mode, int16_t floorM, float manualMm);
void  v4PresRequestFetch();
bool  v4PresTakeFetchReq();
void  v4PresBackgroundFetch();          // вызывать из net_worker под netTlsLock()!
float v4PresAdjustHpa(float rawHpa);    // применить поправку к сырому давлению датчика (гПа)
float v4PresExpectedDeltaMm(float rawHpa); // текущая суммарная поправка, мм рт. ст.

// ---------- SKYCAST v4.2: iOS StandBy, Ночная шторка, Голосовой брифинг, Фейерверк ----------
struct V4HolidayPreset {
  const char* label;
  const char* greeting;
};
static constexpr int V4_HOLIDAY_PRESET_COUNT = 10;
static constexpr V4HolidayPreset V4_HOLIDAY_PRESETS[V4_HOLIDAY_PRESET_COUNT] = {
  {"Новый год (1–3 янв с 00:00, 13–14 янв)", "С Новым годом!"},
  {"Рождество (6–7 января)",                 "С Рождеством!"},
  {"23 Февраля",                             "С 23 Февраля!"},
  {"8 Марта",                                "С 8 Марта!"},
  {"1 Мая",                                  "С 1 Мая!"},
  {"День Победы (9 Мая)",                    "С Днём Победы!"},
  {"День России (12 Июня)",                  "С Днём России!"},
  {"День народного единства (4 Ноября)",     "С Днём единства!"},
  {"Свои события / ДР из календаря",         ""},
  {"Своя надпись (показывать каждый день)",  ""},
};

uint8_t v4IosGetStyle();
void    v4IosSetStyle(uint8_t style);
bool    v4IosIsNightAmber();
bool    v4DynamicIslandEnabled();

// Умная ночная шторка iOS StandBy Ночь + пробуждение касанием на 30 сек
void    v4NightWakeTrigger(uint32_t wakeMs = 30000UL);
bool    v4NightIsAwake();
bool    v4IsIosNightActive();
void    v4IosNightSetManual(bool on);
bool    v4IosNightGetManual();

// Голосовой брифинг (утро / вечер / после будильника / вручную)
bool    v4TakeVoiceBriefingDue(bool& isEvening);
bool    v4VoiceAfterAlarmEnabled();
void    v4SpeakBriefing(const Weather& wx, const tm* t, bool evening,
                        bool hasOutSensor, float outT, bool hasHome, float homeT, float homeH,
                        bool forceManual = false);

// Праздничный фейерверк (проверка даты, окна времени и текста поздравления)
bool    v4HolidayTimeAllowed(const tm& ti);
String  v4HolidayGreetingForDate(const tm& ti);
bool    v4HolidayAutoEligible();
