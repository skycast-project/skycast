#include "v4_data.h"
#include "config.h"
#include "settings.h"
#include "integrations.h"
#include "telegram.h"
#include "weather.h"
#include "wsensors.h"
#include "audio_engine.h"
#include "transport.h"
#include <LittleFS.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static const char* V4_STATE_PATH = "/v4_state.json";
static const size_t V4_LOG_CAP   = 16384;   // 16 КБ в PSRAM

struct V4State {
  V4ShopItem     shop[V4_SHOP_MAX];
  V4FamilyMember family[V4_FAMILY_MAX];
  V4EnergyCfg    energyCfg;
  V4EnergyLive   energyLive;
  V4Countdown    countdowns[V4_COUNTDOWN_MAX];
  V4Bill         bills[V4_BILL_MAX];
  char           week[7][96];
  V4Climate      climate[V4_CLIMATE_MAX];
  V4Sticker      sticker;
  V4WorldCity    world[V4_WORLD_MAX];
  V4DayRecords   rec;
  V4Flags        flags;

  // Внутренние состояния умных алертов (не сериализуются)
  bool     winOpen          = false;
  uint32_t winOpenedMs      = 0;
  bool     winAlertSent     = false;
  uint32_t lastPresAlertMs  = 0;
  uint32_t lastPeakAlertMs  = 0;
  int      lastFrostYday    = -1;
  int      lastBillRemYday  = -1;
  int      lastVoiceMornYd  = -1;
  int      lastVoiceEveYd   = -1;

  // Живые данные калибровки давления из Open-Meteo
  float    presInetMslHpa   = NAN;
  float    presInetSurfHpa  = NAN;
  float    presInetTempC    = 15.0f;
  uint32_t presUpdatedEpoch = 0;
  bool     presBusy         = false;
  char     presStatus[64]   = "Нажмите «Калибровать»";
};

static V4State*          s_st      = nullptr;
static char*             s_logBuf  = nullptr;
static size_t            s_logHead = 0;
static size_t            s_logLen  = 0;
static SemaphoreHandle_t s_mux     = nullptr;
static SemaphoreHandle_t s_logMux  = nullptr;
static uint32_t          s_ver     = 1;
static volatile bool     s_dirty   = false;
static uint32_t          s_dirtyAt = 0;
static volatile bool     s_weeklyBackupDue = false;
static volatile bool     s_presFetchReq    = false;
static volatile bool     s_voiceBriefDue   = false;
static volatile bool     s_voiceBriefEve   = false;
static uint32_t          s_nightWakeUntil  = 0;
static bool              s_iosNightManual  = false;

struct V4Lock {
  SemaphoreHandle_t m;
  explicit V4Lock(SemaphoreHandle_t mu) : m(mu) { if (m) xSemaphoreTake(m, portMAX_DELAY); }
  ~V4Lock() { if (m) xSemaphoreGive(m); }
};

static void v4MarkDirty() {
  s_ver++;
  s_dirty = true;
  s_dirtyAt = millis();
  if (s_dirtyAt == 0) s_dirtyAt = 1;
}

static void initDefaultsLocked(V4State& st) {
  memset(&st, 0, sizeof(st));
  // Дефолтные мировые города
  st.world[0].enabled = true;  strlcpy(st.world[0].name, "Москва", sizeof(st.world[0].name));       st.world[0].tzHalfHours = 6;
  st.world[1].enabled = true;  strlcpy(st.world[1].name, "Екатеринбург", sizeof(st.world[1].name)); st.world[1].tzHalfHours = 10;
  st.world[2].enabled = true;  strlcpy(st.world[2].name, "Владивосток", sizeof(st.world[2].name));  st.world[2].tzHalfHours = 20;
  st.world[3].enabled = true;  strlcpy(st.world[3].name, "Нью-Йорк", sizeof(st.world[3].name));     st.world[3].tzHalfHours = -10;

  // Дефолтные тарифы и климат
  st.energyCfg.tariffRub = 5.50f;
  st.energyCfg.peakAlertW = 0;

  for (int i = 0; i < V4_CLIMATE_MAX; i++) {
    st.climate[i].curTemp = NAN;
    st.climate[i].targetTemp = 22.0f;
    st.climate[i].minT = 15.0f;
    st.climate[i].maxT = 30.0f;
    strlcpy(st.climate[i].mode, "off", sizeof(st.climate[i].mode));
  }
  for (int i = 0; i < V4_FAMILY_MAX; i++) st.family[i].battery = -1;

  // Дефолтные рекорды
  st.rec.outMin = 999.0f; st.rec.outMax = -999.0f;
  st.rec.homeMin = 999.0f; st.rec.homeMax = -999.0f;
  st.rec.presMin = 9999; st.rec.presMax = 0;
  st.rec.lastYday = -1; st.rec.yestAvg = NAN; st.rec.lastOutT = NAN;

  // Дефолтные флаги и расписание экранов (Утро 7-11, День 11-22, Ночь 22-7)
  st.flags.dndStartMin = 23 * 60;
  st.flags.dndEndMin   = 7 * 60;
  st.flags.alertPresEn = true;
  st.flags.alertPresMm = 5;
  st.flags.alertFrostEn = true;
  st.flags.alertWinColdC = 5.0f;
  st.flags.alertWinMin = 10;
  st.flags.lastBackupYday = -1;

  st.flags.periods[0].startH = 7;  st.flags.periods[0].endH = 11;
  st.flags.periods[0].mask = (1ULL << SCR_MAIN) | (1ULL << SCR_HOURLY) | (1ULL << SCR_BUS) | (1ULL << SCR_SCHEDULE) | (1ULL << SCR_SHOP);
  st.flags.periods[1].startH = 11; st.flags.periods[1].endH = 22;
  st.flags.periods[1].mask = 0; // 0 = общая маска карусели
  st.flags.periods[2].startH = 22; st.flags.periods[2].endH = 7;
  st.flags.periods[2].mask = (1ULL << SCR_MAIN) | (1ULL << SCR_CLOCK) | (1ULL << SCR_HOME);

  st.lastFrostYday = -1;
  st.lastBillRemYday = -1;
  st.lastVoiceMornYd = -1;
  st.lastVoiceEveYd  = -1;
  st.flags.presElevM = NAN;
  st.presInetMslHpa = NAN;
  st.presInetSurfHpa = NAN;
  st.presInetTempC = 15.0f;
  strlcpy(st.presStatus, "Нажмите «Калибровать»", sizeof(st.presStatus));

  // Дефолты v4.2: iOS StandBy, Dynamic Island, голосовой брифинг, фейерверк
  st.flags.iosStyle        = 0;
  st.flags.iosNightAuto    = true;
  st.flags.iosNightAmber   = false;
  st.flags.dynamicIslandEn = true;
  st.flags.voiceMornEn     = true;
  st.flags.voiceMornH      = 8;
  st.flags.voiceMornM      = 0;
  st.flags.voiceEveEn      = false;
  st.flags.voiceEveH       = 21;
  st.flags.voiceEveM       = 0;
  st.flags.voiceAfterAlarm = true;
  st.flags.fwEn            = true;
  st.flags.fwMask          = 0x01FF;
  st.flags.fwTimeOn        = false;
  st.flags.fwFromMin       = 0;
  st.flags.fwTillMin       = 1439;
  st.flags.fwDurSec        = 45;
  strlcpy(st.flags.fwCaption, "С Новым годом!", sizeof(st.flags.fwCaption));
}

// ---------- Кольцевой журнал в PSRAM ----------
void v4Log(const char* cat, const char* fmt, ...) {
  if (!s_logBuf || !fmt) return;
  char msg[160];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(msg, sizeof(msg), fmt, ap);
  va_end(ap);

  // Заменяем переводы строк на пробелы для однострочного формата
  for (char* p = msg; *p; p++) {
    if (*p == '\n' || *p == '\r' || *p == '\t') *p = ' ';
  }

  char stamp[20];
  tm t{};
  if (localTimeNow(&t)) {
    snprintf(stamp, sizeof(stamp), "%02d:%02d:%02d", t.tm_hour, t.tm_min, t.tm_sec);
  } else {
    uint32_t s = millis() / 1000UL;
    snprintf(stamp, sizeof(stamp), "+%02u:%02u", (unsigned)(s / 60), (unsigned)(s % 60));
  }

  char line[210];
  int len = snprintf(line, sizeof(line), "%s|%s|%s\n", stamp, (cat && cat[0]) ? cat : "SYS", msg);
  if (len <= 0) return;
  if (len >= (int)sizeof(line)) len = sizeof(line) - 1;

  V4Lock lk(s_logMux);
  for (int i = 0; i < len; i++) {
    size_t pos = (s_logHead + s_logLen) % V4_LOG_CAP;
    s_logBuf[pos] = line[i];
    if (s_logLen < V4_LOG_CAP) {
      s_logLen++;
    } else {
      s_logHead = (s_logHead + 1) % V4_LOG_CAP;
    }
  }
}

void v4LogClear() {
  if (!s_logBuf) return;
  V4Lock lk(s_logMux);
  s_logHead = 0;
  s_logLen  = 0;
}

String v4LogsJson(const char* catFilter) {
  if (!s_logBuf) return "{\"lines\":[]}";
  String raw;
  {
    V4Lock lk(s_logMux);
    raw.reserve(s_logLen + 1);
    for (size_t i = 0; i < s_logLen; i++) {
      raw += s_logBuf[(s_logHead + i) % V4_LOG_CAP];
    }
  }
  // Если буфер переполнялся, отбрасываем первую обрезанную строку
  if (raw.length() >= V4_LOG_CAP - 2) {
    int nl = raw.indexOf('\n');
    if (nl >= 0) raw = raw.substring(nl + 1);
  }

  String out;
  out.reserve(min((size_t)24000, raw.length() + 1024));
  out += "{\"lines\":[";
  bool first = true;
  int p = 0;
  int n = (int)raw.length();
  while (p < n) {
    int nl = raw.indexOf('\n', p);
    if (nl < 0) nl = n;
    if (nl > p) {
      String ln = raw.substring(p, nl);
      int b1 = ln.indexOf('|');
      int b2 = (b1 >= 0) ? ln.indexOf('|', b1 + 1) : -1;
      if (b1 > 0 && b2 > b1) {
        String ts  = ln.substring(0, b1);
        String cat = ln.substring(b1 + 1, b2);
        String txt = ln.substring(b2 + 1);
        if (!catFilter || !catFilter[0] || cat.equalsIgnoreCase(catFilter)) {
          if (!first) out += ',';
          first = false;
          out += "{\"t\":\""; out += ts;
          out += "\",\"c\":\""; out += cat;
          out += "\",\"m\":\"";
          for (size_t k = 0; k < txt.length(); k++) {
            char c = txt[k];
            if (c == '"' || c == '\\') { out += '\\'; out += c; }
            else if ((unsigned char)c >= 0x20) out += c;
          }
          out += "\"}";
        }
      }
    }
    p = nl + 1;
  }
  out += "]}";
  return out;
}

// ---------- Сериализация / Десериализация JSON ----------
static void exportToJsonLocked(const V4State& st, JsonObject out) {
  // Список покупок
  JsonArray sh = out["shop"].to<JsonArray>();
  for (int i = 0; i < V4_SHOP_MAX; i++) {
    if (!st.shop[i].used || !st.shop[i].text[0]) continue;
    JsonObject o = sh.add<JsonObject>();
    o["t"] = st.shop[i].text;
    o["b"] = st.shop[i].bought;
  }
  // Семья
  JsonArray fm = out["family"].to<JsonArray>();
  for (int i = 0; i < V4_FAMILY_MAX; i++) {
    JsonObject o = fm.add<JsonObject>();
    o["n"] = st.family[i].name;
    o["s"] = st.family[i].stateTopic;
    o["b"] = st.family[i].battTopic;
  }
  // Энергия
  JsonObject en = out["energy"].to<JsonObject>();
  en["pt"]  = st.energyCfg.powerTopic;
  en["dt"]  = st.energyCfg.kwhDayTopic;
  en["mt"]  = st.energyCfg.kwhMonTopic;
  en["cw"]  = st.energyCfg.coldWaterTopic;
  en["hw"]  = st.energyCfg.hotWaterTopic;
  en["gs"]  = st.energyCfg.gasTopic;
  en["tr"]  = st.energyCfg.tariffRub;
  en["pk"]  = st.energyCfg.peakAlertW;

  // Обратный отсчёт
  JsonArray cd = out["countdowns"].to<JsonArray>();
  for (int i = 0; i < V4_COUNTDOWN_MAX; i++) {
    JsonObject o = cd.add<JsonObject>();
    o["t"] = st.countdowns[i].title;
    o["y"] = st.countdowns[i].year;
    o["m"] = st.countdowns[i].month;
    o["d"] = st.countdowns[i].day;
  }
  // Платежи
  JsonArray bl = out["bills"].to<JsonArray>();
  for (int i = 0; i < V4_BILL_MAX; i++) {
    JsonObject o = bl.add<JsonObject>();
    o["t"] = st.bills[i].title;
    o["d"] = st.bills[i].dueDay;
    o["a"] = st.bills[i].amountRub;
    o["p"] = st.bills[i].paidYm;
  }
  // Неделя Пн..Вс
  JsonArray wk = out["week"].to<JsonArray>();
  for (int i = 0; i < 7; i++) wk.add(st.week[i]);

  // Климат
  JsonArray cl = out["climate"].to<JsonArray>();
  for (int i = 0; i < V4_CLIMATE_MAX; i++) {
    JsonObject o = cl.add<JsonObject>();
    o["n"]  = st.climate[i].name;
    o["ct"] = st.climate[i].curTempTopic;
    o["tt"] = st.climate[i].targetTopic;
    o["mt"] = st.climate[i].modeTopic;
    o["st"] = st.climate[i].cmdTempTopic;
    o["sm"] = st.climate[i].cmdModeTopic;
    o["mn"] = st.climate[i].minT;
    o["mx"] = st.climate[i].maxT;
  }
  // Мировое время
  JsonArray wc = out["world"].to<JsonArray>();
  for (int i = 0; i < V4_WORLD_MAX; i++) {
    JsonObject o = wc.add<JsonObject>();
    o["e"] = st.world[i].enabled;
    o["n"] = st.world[i].name;
    o["z"] = st.world[i].tzHalfHours;
  }
  // Стикер
  if (st.sticker.active && st.sticker.text[0]) {
    JsonObject sk = out["sticker"].to<JsonObject>();
    sk["s"] = st.sticker.sender;
    sk["t"] = st.sticker.text;
    sk["tm"] = st.sticker.timeStr;
  }
  // Рекорды
  JsonObject rc = out["rec"].to<JsonObject>();
  rc["ho"] = st.rec.hasOut;
  if (st.rec.hasOut) {
    rc["omin"] = st.rec.outMin; rc["omax"] = st.rec.outMax;
    rc["omind"] = st.rec.outMinDate; rc["omaxd"] = st.rec.outMaxDate;
  }
  rc["hh"] = st.rec.hasHome;
  if (st.rec.hasHome) { rc["hmin"] = st.rec.homeMin; rc["hmax"] = st.rec.homeMax; }
  rc["hp"] = st.rec.hasPres;
  if (st.rec.hasPres) { rc["pmin"] = st.rec.presMin; rc["pmax"] = st.rec.presMax; }
  rc["ly"] = st.rec.lastYday;
  rc["hy"] = st.rec.hasYest;
  if (st.rec.hasYest && isfinite(st.rec.yestAvg)) rc["ya"] = st.rec.yestAvg;
  rc["ts"] = st.rec.todaySum; rc["tc"] = st.rec.todayCnt;

  // Флаги, расписание, DND, замок, красный фильтр, алерты, авто-бэкап
  JsonObject fl = out["flags"].to<JsonObject>();
  fl["dndM"]   = st.flags.dndManual;
  fl["dndS"]   = st.flags.dndSchedEn;
  fl["dndB"]   = st.flags.dndStartMin;
  fl["dndE"]   = st.flags.dndEndMin;
  fl["lock"]   = st.flags.childLock;
  fl["pin"]    = st.flags.childPin;
  fl["redM"]   = st.flags.redManual;
  fl["redN"]   = st.flags.redAutoNight;
  fl["schE"]   = st.flags.schedEn;
  JsonArray sp = fl["schP"].to<JsonArray>();
  for (int i = 0; i < V4_SCHED_PERIODS; i++) {
    JsonObject po = sp.add<JsonObject>();
    po["s"] = st.flags.periods[i].startH;
    po["e"] = st.flags.periods[i].endH;
    po["m"] = st.flags.periods[i].mask;
  }
  fl["apE"] = st.flags.alertPresEn;
  fl["apM"] = st.flags.alertPresMm;
  fl["afE"] = st.flags.alertFrostEn;
  fl["awE"] = st.flags.alertWinEn;
  fl["awT"] = st.flags.alertWinTopic;
  fl["awC"] = st.flags.alertWinColdC;
  fl["awM"] = st.flags.alertWinMin;
  fl["tgB"] = st.flags.tgAutoBackupEn;
  fl["tgD"] = st.flags.lastBackupYday;
  fl["pm"]  = st.flags.presCorrMode;
  fl["pfl"] = st.flags.presFloorM;
  fl["pmm"] = st.flags.presManualMm;
  if (isfinite(st.flags.presElevM)) fl["pel"] = st.flags.presElevM;
  fl["pao"] = st.flags.presAutoOffHpa;

  // v4.2 поля
  fl["iosSt"]  = st.flags.iosStyle;
  fl["iosNA"]  = st.flags.iosNightAuto;
  fl["iosAmb"] = st.flags.iosNightAmber;
  fl["diEn"]   = st.flags.dynamicIslandEn;
  fl["vmE"]    = st.flags.voiceMornEn;
  fl["vmH"]    = st.flags.voiceMornH;
  fl["vmM"]    = st.flags.voiceMornM;
  fl["veE"]    = st.flags.voiceEveEn;
  fl["veH"]    = st.flags.voiceEveH;
  fl["veM"]    = st.flags.voiceEveM;
  fl["vaE"]    = st.flags.voiceAfterAlarm;
  fl["fwE"]    = st.flags.fwEn;
  fl["fwM"]    = st.flags.fwMask;
  fl["fwTO"]   = st.flags.fwTimeOn;
  fl["fwF"]    = st.flags.fwFromMin;
  fl["fwT"]    = st.flags.fwTillMin;
  fl["fwD"]    = st.flags.fwDurSec;
  fl["fwC"]    = st.flags.fwCaption;
}

static void importFromJsonLocked(V4State& st, JsonObjectConst in) {
  if (in.isNull()) return;
  JsonArrayConst sh = in["shop"].as<JsonArrayConst>();
  if (!sh.isNull()) {
    memset(st.shop, 0, sizeof(st.shop));
    int i = 0;
    for (JsonObjectConst o : sh) {
      if (i >= V4_SHOP_MAX) break;
      const char* txt = o["t"] | "";
      if (!txt[0]) continue;
      st.shop[i].used = true;
      st.shop[i].bought = o["b"] | false;
      strlcpy(st.shop[i].text, txt, sizeof(st.shop[i].text));
      i++;
    }
  }
  JsonArrayConst fm = in["family"].as<JsonArrayConst>();
  if (!fm.isNull()) {
    int i = 0;
    for (JsonObjectConst o : fm) {
      if (i >= V4_FAMILY_MAX) break;
      strlcpy(st.family[i].name,       o["n"] | "", sizeof(st.family[i].name));
      strlcpy(st.family[i].stateTopic, o["s"] | "", sizeof(st.family[i].stateTopic));
      strlcpy(st.family[i].battTopic,  o["b"] | "", sizeof(st.family[i].battTopic));
      i++;
    }
  }
  JsonObjectConst en = in["energy"].as<JsonObjectConst>();
  if (!en.isNull()) {
    strlcpy(st.energyCfg.powerTopic,     en["pt"] | "", sizeof(st.energyCfg.powerTopic));
    strlcpy(st.energyCfg.kwhDayTopic,    en["dt"] | "", sizeof(st.energyCfg.kwhDayTopic));
    strlcpy(st.energyCfg.kwhMonTopic,    en["mt"] | "", sizeof(st.energyCfg.kwhMonTopic));
    strlcpy(st.energyCfg.coldWaterTopic, en["cw"] | "", sizeof(st.energyCfg.coldWaterTopic));
    strlcpy(st.energyCfg.hotWaterTopic,  en["hw"] | "", sizeof(st.energyCfg.hotWaterTopic));
    strlcpy(st.energyCfg.gasTopic,       en["gs"] | "", sizeof(st.energyCfg.gasTopic));
    if (!en["tr"].isNull()) st.energyCfg.tariffRub  = en["tr"].as<float>();
    if (!en["pk"].isNull()) st.energyCfg.peakAlertW = en["pk"].as<int>();
  }
  JsonArrayConst cd = in["countdowns"].as<JsonArrayConst>();
  if (!cd.isNull()) {
    int i = 0;
    for (JsonObjectConst o : cd) {
      if (i >= V4_COUNTDOWN_MAX) break;
      strlcpy(st.countdowns[i].title, o["t"] | "", sizeof(st.countdowns[i].title));
      st.countdowns[i].year  = (uint16_t)(o["y"] | 0);
      st.countdowns[i].month = (uint8_t)(o["m"] | 0);
      st.countdowns[i].day   = (uint8_t)(o["d"] | 0);
      i++;
    }
  }
  JsonArrayConst bl = in["bills"].as<JsonArrayConst>();
  if (!bl.isNull()) {
    int i = 0;
    for (JsonObjectConst o : bl) {
      if (i >= V4_BILL_MAX) break;
      strlcpy(st.bills[i].title, o["t"] | "", sizeof(st.bills[i].title));
      st.bills[i].dueDay    = (uint8_t)constrain((int)(o["d"] | 0), 0, 31);
      st.bills[i].amountRub = (uint32_t)(o["a"] | 0);
      st.bills[i].paidYm    = (uint32_t)(o["p"] | 0);
      i++;
    }
  }
  JsonArrayConst wk = in["week"].as<JsonArrayConst>();
  if (!wk.isNull()) {
    int i = 0;
    for (JsonVariantConst v : wk) {
      if (i >= 7) break;
      strlcpy(st.week[i], v | "", sizeof(st.week[i]));
      i++;
    }
  }
  JsonArrayConst cl = in["climate"].as<JsonArrayConst>();
  if (!cl.isNull()) {
    int i = 0;
    for (JsonObjectConst o : cl) {
      if (i >= V4_CLIMATE_MAX) break;
      strlcpy(st.climate[i].name,         o["n"]  | "", sizeof(st.climate[i].name));
      strlcpy(st.climate[i].curTempTopic, o["ct"] | "", sizeof(st.climate[i].curTempTopic));
      strlcpy(st.climate[i].targetTopic,  o["tt"] | "", sizeof(st.climate[i].targetTopic));
      strlcpy(st.climate[i].modeTopic,    o["mt"] | "", sizeof(st.climate[i].modeTopic));
      strlcpy(st.climate[i].cmdTempTopic, o["st"] | "", sizeof(st.climate[i].cmdTempTopic));
      strlcpy(st.climate[i].cmdModeTopic, o["sm"] | "", sizeof(st.climate[i].cmdModeTopic));
      if (!o["mn"].isNull()) st.climate[i].minT = o["mn"].as<float>();
      if (!o["mx"].isNull()) st.climate[i].maxT = o["mx"].as<float>();
      i++;
    }
  }
  JsonArrayConst wc = in["world"].as<JsonArrayConst>();
  if (!wc.isNull()) {
    int i = 0;
    for (JsonObjectConst o : wc) {
      if (i >= V4_WORLD_MAX) break;
      st.world[i].enabled     = o["e"] | false;
      strlcpy(st.world[i].name, o["n"] | "", sizeof(st.world[i].name));
      st.world[i].tzHalfHours = (int8_t)constrain((int)(o["z"] | 6), -24, 28);
      i++;
    }
  }
  JsonObjectConst sk = in["sticker"].as<JsonObjectConst>();
  if (!sk.isNull()) {
    const char* tx = sk["t"] | "";
    if (tx[0]) {
      st.sticker.active = true;
      strlcpy(st.sticker.sender,  sk["s"]  | "Семья", sizeof(st.sticker.sender));
      strlcpy(st.sticker.text,    tx, sizeof(st.sticker.text));
      strlcpy(st.sticker.timeStr, sk["tm"] | "", sizeof(st.sticker.timeStr));
    }
  }
  JsonObjectConst rc = in["rec"].as<JsonObjectConst>();
  if (!rc.isNull()) {
    st.rec.hasOut = rc["ho"] | false;
    if (st.rec.hasOut) {
      st.rec.outMin = rc["omin"] | 999.0f; st.rec.outMax = rc["omax"] | -999.0f;
      strlcpy(st.rec.outMinDate, rc["omind"] | "", sizeof(st.rec.outMinDate));
      strlcpy(st.rec.outMaxDate, rc["omaxd"] | "", sizeof(st.rec.outMaxDate));
    }
    st.rec.hasHome = rc["hh"] | false;
    if (st.rec.hasHome) { st.rec.homeMin = rc["hmin"] | 999.0f; st.rec.homeMax = rc["hmax"] | -999.0f; }
    st.rec.hasPres = rc["hp"] | false;
    if (st.rec.hasPres) { st.rec.presMin = rc["pmin"] | 9999; st.rec.presMax = rc["pmax"] | 0; }
    st.rec.lastYday = rc["ly"] | -1;
    st.rec.hasYest  = rc["hy"] | false;
    if (st.rec.hasYest && !rc["ya"].isNull()) st.rec.yestAvg = rc["ya"].as<float>();
    st.rec.todaySum = rc["ts"] | 0.0f;
    st.rec.todayCnt = rc["tc"] | 0;
  }
  JsonObjectConst fl = in["flags"].as<JsonObjectConst>();
  if (!fl.isNull()) {
    st.flags.dndManual    = fl["dndM"] | false;
    st.flags.dndSchedEn   = fl["dndS"] | false;
    st.flags.dndStartMin  = (uint16_t)constrain((int)(fl["dndB"] | (23 * 60)), 0, 1439);
    st.flags.dndEndMin    = (uint16_t)constrain((int)(fl["dndE"] | (7 * 60)),  0, 1439);
    st.flags.childLock    = fl["lock"] | false;
    strlcpy(st.flags.childPin, fl["pin"] | "", sizeof(st.flags.childPin));
    st.flags.redManual    = fl["redM"] | false;
    st.flags.redAutoNight = fl["redN"] | false;
    st.flags.schedEn      = fl["schE"] | false;
    JsonArrayConst sp = fl["schP"].as<JsonArrayConst>();
    if (!sp.isNull()) {
      int i = 0;
      for (JsonObjectConst po : sp) {
        if (i >= V4_SCHED_PERIODS) break;
        st.flags.periods[i].startH = (uint8_t)constrain((int)(po["s"] | 0), 0, 23);
        st.flags.periods[i].endH   = (uint8_t)constrain((int)(po["e"] | 0), 0, 23);
        st.flags.periods[i].mask   = po["m"] | 0ULL;
        i++;
      }
    }
    st.flags.alertPresEn   = fl["apE"] | true;
    st.flags.alertPresMm   = (uint8_t)constrain((int)(fl["apM"] | 5), 2, 15);
    st.flags.alertFrostEn  = fl["afE"] | true;
    st.flags.alertWinEn    = fl["awE"] | false;
    strlcpy(st.flags.alertWinTopic, fl["awT"] | "", sizeof(st.flags.alertWinTopic));
    if (!fl["awC"].isNull()) st.flags.alertWinColdC = fl["awC"].as<float>();
    st.flags.alertWinMin   = (uint8_t)constrain((int)(fl["awM"] | 10), 1, 120);
    st.flags.tgAutoBackupEn = fl["tgB"] | false;
    st.flags.lastBackupYday = fl["tgD"] | -1;
    st.flags.presCorrMode   = (uint8_t)constrain((int)(fl["pm"] | 0), 0, 2);
    st.flags.presFloorM     = (int16_t)constrain((int)(fl["pfl"] | 0), -50, 300);
    if (!fl["pmm"].isNull()) st.flags.presManualMm = constrain(fl["pmm"].as<float>(), -30.0f, 30.0f);
    if (!fl["pel"].isNull()) st.flags.presElevM = fl["pel"].as<float>();
    if (!fl["pao"].isNull()) st.flags.presAutoOffHpa = constrain(fl["pao"].as<float>(), -60.0f, 60.0f);

    if (!fl["iosSt"].isNull())  st.flags.iosStyle        = (uint8_t)constrain(fl["iosSt"].as<int>(), 0, 2);
    if (!fl["iosNA"].isNull())  st.flags.iosNightAuto    = fl["iosNA"].as<bool>();
    if (!fl["iosAmb"].isNull()) st.flags.iosNightAmber   = fl["iosAmb"].as<bool>();
    if (!fl["diEn"].isNull())   st.flags.dynamicIslandEn = fl["diEn"].as<bool>();
    if (!fl["vmE"].isNull())    st.flags.voiceMornEn     = fl["vmE"].as<bool>();
    if (!fl["vmH"].isNull())    st.flags.voiceMornH      = (uint8_t)constrain(fl["vmH"].as<int>(), 0, 23);
    if (!fl["vmM"].isNull())    st.flags.voiceMornM      = (uint8_t)constrain(fl["vmM"].as<int>(), 0, 59);
    if (!fl["veE"].isNull())    st.flags.voiceEveEn      = fl["veE"].as<bool>();
    if (!fl["veH"].isNull())    st.flags.voiceEveH       = (uint8_t)constrain(fl["veH"].as<int>(), 0, 23);
    if (!fl["veM"].isNull())    st.flags.voiceEveM       = (uint8_t)constrain(fl["veM"].as<int>(), 0, 59);
    if (!fl["vaE"].isNull())    st.flags.voiceAfterAlarm = fl["vaE"].as<bool>();
    if (!fl["fwE"].isNull())    st.flags.fwEn            = fl["fwE"].as<bool>();
    if (!fl["fwM"].isNull())    st.flags.fwMask          = (uint16_t)(fl["fwM"].as<int>() & 0x03FF);
    if (!fl["fwTO"].isNull())   st.flags.fwTimeOn        = fl["fwTO"].as<bool>();
    if (!fl["fwF"].isNull())    st.flags.fwFromMin       = (uint16_t)constrain(fl["fwF"].as<int>(), 0, 1439);
    if (!fl["fwT"].isNull())    st.flags.fwTillMin       = (uint16_t)constrain(fl["fwT"].as<int>(), 0, 1439);
    if (!fl["fwD"].isNull())    st.flags.fwDurSec        = (uint8_t)constrain(fl["fwD"].as<int>(), 10, 180);
    if (!fl["fwC"].isNull())    strlcpy(st.flags.fwCaption, fl["fwC"] | "С Новым годом!", sizeof(st.flags.fwCaption));
  }
}

static void saveToFsNow() {
  if (!s_st) return;
  if (!LittleFS.begin(false)) return;
  JsonDocument doc;
  {
    V4Lock lk(s_mux);
    exportToJsonLocked(*s_st, doc.to<JsonObject>());
  }
  File f = LittleFS.open(V4_STATE_PATH, "w");
  if (!f) return;
  serializeJson(doc, f);
  f.close();
}

void v4Init() {
  if (!s_mux)    s_mux    = xSemaphoreCreateMutex();
  if (!s_logMux) s_logMux = xSemaphoreCreateMutex();

  if (!s_st) {
    s_st = (V4State*)heap_caps_calloc(1, sizeof(V4State), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_st) s_st = (V4State*)calloc(1, sizeof(V4State));
  }
  if (!s_logBuf) {
    s_logBuf = (char*)heap_caps_calloc(1, V4_LOG_CAP, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  }
  if (!s_st) return;

  {
    V4Lock lk(s_mux);
    initDefaultsLocked(*s_st);
  }

  if (LittleFS.begin(false) && LittleFS.exists(V4_STATE_PATH)) {
    File f = LittleFS.open(V4_STATE_PATH, "r");
    if (f) {
      JsonDocument doc;
      if (!deserializeJson(doc, f)) {
        V4Lock lk(s_mux);
        importFromJsonLocked(*s_st, doc.as<JsonObjectConst>());
      }
      f.close();
    }
  }
  s_ver++;
  Serial.printf("v4_data: инициализирован в PSRAM (%u байт + %u КБ лог)\n",
                (unsigned)sizeof(V4State), (unsigned)(V4_LOG_CAP / 1024));
  v4Log("BOOT", "SKYCAST v%s старт (PSRAM %u КБ, DRAM %u КБ)",
        FW_VERSION,
        (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024),
        (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) / 1024));
}

void v4FlushIfNeeded() {
  if (!s_dirty) return;
  if ((uint32_t)(millis() - s_dirtyAt) < 1200UL) return;
  s_dirty = false;
  saveToFsNow();
}

void v4FlushNow() {
  if (!s_dirty) return;
  s_dirty = false;
  saveToFsNow();
}

uint32_t v4Version() { return s_ver; }

void v4ExportJson(JsonObject out) {
  if (!s_st) return;
  V4Lock lk(s_mux);
  exportToJsonLocked(*s_st, out);
}

void v4ImportJson(JsonObjectConst in) {
  if (!s_st || in.isNull()) return;
  {
    V4Lock lk(s_mux);
    importFromJsonLocked(*s_st, in);
  }
  v4MarkDirty();
  integrationsResubscribeSmart();
}

// ---------- MQTT ----------
static bool parseNum(const char* s, float& out) {
  if (!s || !*s) return false;
  char* end = nullptr;
  float v = strtof(s, &end);
  if (end == s || !isfinite(v)) return false;
  out = v;
  return true;
}

static bool isTruthy(const char* s) {
  if (!s) return false;
  String v(s); v.trim(); v.toLowerCase();
  return (v == "on" || v == "open" || v == "1" || v == "true" || v == "открыто" || v == "home");
}

void v4OnMqtt(const char* topic, const char* payload) {
  if (!s_st || !topic || !topic[0]) return;
  String val(payload ? payload : "");
  val.trim();
  const uint32_t now = millis();
  bool changed = false;

  V4Lock lk(s_mux);
  // 1) Семья
  for (int i = 0; i < V4_FAMILY_MAX; i++) {
    auto& fm = s_st->family[i];
    if (fm.stateTopic[0] && strcmp(topic, fm.stateTopic) == 0) {
      strlcpy(fm.state, val.c_str(), sizeof(fm.state));
      fm.updatedMs = now ? now : 1;
      changed = true;
    }
    if (fm.battTopic[0] && strcmp(topic, fm.battTopic) == 0) {
      float bv = 0;
      if (parseNum(val.c_str(), bv)) {
        fm.battery = (int16_t)constrain((int)lroundf(bv), 0, 100);
        fm.updatedMs = now ? now : 1;
        changed = true;
      }
    }
  }
  // 2) Энергия и счётчики
  float nv = 0;
  if (s_st->energyCfg.powerTopic[0] && strcmp(topic, s_st->energyCfg.powerTopic) == 0 && parseNum(val.c_str(), nv)) {
    s_st->energyLive.powerW = nv; s_st->energyLive.hasPower = true; s_st->energyLive.updatedMs = now; changed = true;
  }
  if (s_st->energyCfg.kwhDayTopic[0] && strcmp(topic, s_st->energyCfg.kwhDayTopic) == 0 && parseNum(val.c_str(), nv)) {
    s_st->energyLive.kwhDay = nv; s_st->energyLive.hasKwhDay = true; s_st->energyLive.updatedMs = now; changed = true;
  }
  if (s_st->energyCfg.kwhMonTopic[0] && strcmp(topic, s_st->energyCfg.kwhMonTopic) == 0 && parseNum(val.c_str(), nv)) {
    s_st->energyLive.kwhMon = nv; s_st->energyLive.hasKwhMon = true; s_st->energyLive.updatedMs = now; changed = true;
  }
  if (s_st->energyCfg.coldWaterTopic[0] && strcmp(topic, s_st->energyCfg.coldWaterTopic) == 0 && parseNum(val.c_str(), nv)) {
    s_st->energyLive.coldM3 = nv; s_st->energyLive.hasCold = true; s_st->energyLive.updatedMs = now; changed = true;
  }
  if (s_st->energyCfg.hotWaterTopic[0] && strcmp(topic, s_st->energyCfg.hotWaterTopic) == 0 && parseNum(val.c_str(), nv)) {
    s_st->energyLive.hotM3 = nv; s_st->energyLive.hasHot = true; s_st->energyLive.updatedMs = now; changed = true;
  }
  if (s_st->energyCfg.gasTopic[0] && strcmp(topic, s_st->energyCfg.gasTopic) == 0 && parseNum(val.c_str(), nv)) {
    s_st->energyLive.gasM3 = nv; s_st->energyLive.hasGas = true; s_st->energyLive.updatedMs = now; changed = true;
  }
  // 3) Климат HA
  for (int i = 0; i < V4_CLIMATE_MAX; i++) {
    auto& cl = s_st->climate[i];
    if (cl.curTempTopic[0] && strcmp(topic, cl.curTempTopic) == 0 && parseNum(val.c_str(), nv)) {
      cl.curTemp = nv; cl.hasCur = true; cl.updatedMs = now; changed = true;
    }
    if (cl.targetTopic[0] && strcmp(topic, cl.targetTopic) == 0 && parseNum(val.c_str(), nv)) {
      cl.targetTemp = nv; cl.hasTarget = true; cl.updatedMs = now; changed = true;
    }
    if (cl.modeTopic[0] && strcmp(topic, cl.modeTopic) == 0) {
      String ml = val; ml.toLowerCase();
      strlcpy(cl.mode, ml.c_str(), sizeof(cl.mode));
      cl.updatedMs = now; changed = true;
    }
  }
  // 4) Датчик открытого окна (для алерта «Окно в мороз»)
  if (s_st->flags.alertWinTopic[0] && strcmp(topic, s_st->flags.alertWinTopic) == 0) {
    bool openNow = isTruthy(val.c_str());
    if (openNow && !s_st->winOpen) {
      s_st->winOpen = true;
      s_st->winOpenedMs = now ? now : 1;
      s_st->winAlertSent = false;
      changed = true;
    } else if (!openNow && s_st->winOpen) {
      s_st->winOpen = false;
      s_st->winOpenedMs = 0;
      s_st->winAlertSent = false;
      changed = true;
    }
  }
  if (changed) s_ver++;
}

void v4CollectMqttTopics(void (*cb)(const char* topic, void* ctx), void* ctx) {
  if (!s_st || !cb) return;
  char topics[32][80];
  int cnt = 0;
  auto add = [&](const char* tp) {
    if (!tp || !tp[0] || cnt >= 32) return;
    for (int k = 0; k < cnt; k++) if (strcmp(topics[k], tp) == 0) return;
    strlcpy(topics[cnt++], tp, sizeof(topics[0]));
  };
  {
    V4Lock lk(s_mux);
    for (int i = 0; i < V4_FAMILY_MAX; i++) {
      add(s_st->family[i].stateTopic);
      add(s_st->family[i].battTopic);
    }
    add(s_st->energyCfg.powerTopic);
    add(s_st->energyCfg.kwhDayTopic);
    add(s_st->energyCfg.kwhMonTopic);
    add(s_st->energyCfg.coldWaterTopic);
    add(s_st->energyCfg.hotWaterTopic);
    add(s_st->energyCfg.gasTopic);
    for (int i = 0; i < V4_CLIMATE_MAX; i++) {
      add(s_st->climate[i].curTempTopic);
      add(s_st->climate[i].targetTopic);
      add(s_st->climate[i].modeTopic);
    }
    add(s_st->flags.alertWinTopic);
  }
  for (int i = 0; i < cnt; i++) cb(topics[i], ctx);
}

// ---------- Ежесекундный тик (рекорды, умные алерты, авто-бэкап) ----------
void v4Tick(const Weather& wx, const tm* t, float effOutT, float homeT, int effPresMm, float presDelta3h) {
  if (!s_st) return;
  static uint32_t lastCheckMs = 0;
  const uint32_t now = millis();
  if (lastCheckMs != 0 && (uint32_t)(now - lastCheckMs) < 10000UL) return;
  lastCheckMs = now;

  String alertTitle, alertBody, tgMsg;
  bool alertUrgent = false;

  {
    V4Lock lk(s_mux);

    // 1) Рекорды и «Сегодня vs Вчера»
    char dtStr[12] = "";
    if (t) snprintf(dtStr, sizeof(dtStr), "%02d.%02d", t->tm_mday, t->tm_mon + 1);

    if (isfinite(effOutT) && effOutT > -60.0f && effOutT < 60.0f) {
      s_st->rec.lastOutT = effOutT;
      bool recChg = false;
      if (!s_st->rec.hasOut || effOutT < s_st->rec.outMin) {
        s_st->rec.outMin = effOutT; strlcpy(s_st->rec.outMinDate, dtStr, sizeof(s_st->rec.outMinDate));
        s_st->rec.hasOut = true; recChg = true;
      }
      if (effOutT > s_st->rec.outMax) {
        s_st->rec.outMax = effOutT; strlcpy(s_st->rec.outMaxDate, dtStr, sizeof(s_st->rec.outMaxDate));
        s_st->rec.hasOut = true; recChg = true;
      }
      if (t) {
        if (s_st->rec.lastYday >= 0 && t->tm_yday != s_st->rec.lastYday) {
          if (s_st->rec.todayCnt > 0) {
            s_st->rec.yestAvg = s_st->rec.todaySum / (float)s_st->rec.todayCnt;
            s_st->rec.hasYest = true;
          }
          s_st->rec.todaySum = effOutT;
          s_st->rec.todayCnt = 1;
          s_st->rec.lastYday = t->tm_yday;
          recChg = true;
        } else {
          if (s_st->rec.lastYday < 0) s_st->rec.lastYday = t->tm_yday;
          // Копим среднее примерно раз в 10 мин (1/60 тиков по 10 с)
          static uint8_t sampleDiv = 0;
          if (++sampleDiv >= 60 || s_st->rec.todayCnt == 0) {
            sampleDiv = 0;
            s_st->rec.todaySum += effOutT;
            s_st->rec.todayCnt++;
            recChg = true;
          }
        }
      }
      if (recChg) v4MarkDirty();
    }
    if (isfinite(homeT) && homeT > -20.0f && homeT < 60.0f) {
      if (!s_st->rec.hasHome || homeT < s_st->rec.homeMin) { s_st->rec.homeMin = homeT; s_st->rec.hasHome = true; v4MarkDirty(); }
      if (homeT > s_st->rec.homeMax) { s_st->rec.homeMax = homeT; s_st->rec.hasHome = true; v4MarkDirty(); }
    }
    if (effPresMm >= 660 && effPresMm <= 820) {
      if (!s_st->rec.hasPres || effPresMm < s_st->rec.presMin) { s_st->rec.presMin = effPresMm; s_st->rec.hasPres = true; v4MarkDirty(); }
      if (effPresMm > s_st->rec.presMax) { s_st->rec.presMax = effPresMm; s_st->rec.hasPres = true; v4MarkDirty(); }
    }

    // 2) Умный алерт: резкий скачок давления за 3ч
    if (s_st->flags.alertPresEn && isfinite(presDelta3h) && fabsf(presDelta3h) >= (float)s_st->flags.alertPresMm) {
      if (s_st->lastPresAlertMs == 0 || (uint32_t)(now - s_st->lastPresAlertMs) >= 6UL * 3600000UL) {
        s_st->lastPresAlertMs = now;
        char b[128];
        snprintf(b, sizeof(b), "Давление изменилось на %+.0f мм за 3 ч (сейчас %d мм)", (double)presDelta3h, effPresMm);
        alertTitle = "Скачок давления"; alertBody = b; alertUrgent = false;
        tgMsg = String("📉 ") + b;
      }
    }

    // 3) Умный алерт: вечернее предупреждение о заморозках/гололёде (18:00..22:00)
    if (!alertBody.length() && s_st->flags.alertFrostEn && t && t->tm_hour >= 18 && t->tm_hour <= 22 &&
        s_st->lastFrostYday != t->tm_yday && wx.dayCount > 0) {
      float tmin = wx.days[0].tmin;
      if (wx.dayCount > 1 && wx.days[1].tmin < tmin) tmin = wx.days[1].tmin;
      if (tmin <= 0.0f) {
        s_st->lastFrostYday = t->tm_yday;
        char b[128];
        snprintf(b, sizeof(b), "Ночью ожидаются заморозки до %.0f°C — возможен гололёд", (double)tmin);
        alertTitle = "Заморозки ночью"; alertBody = b; alertUrgent = false;
        tgMsg = String("❄️ ") + b;
      }
    }

    // 4) Умный алерт: окно открыто в мороз (> N мин при улице < порога)
    if (!alertBody.length() && s_st->flags.alertWinEn && s_st->winOpen && !s_st->winAlertSent &&
        isfinite(effOutT) && effOutT < s_st->flags.alertWinColdC) {
      uint32_t openMs = (uint32_t)(now - s_st->winOpenedMs);
      if (openMs >= (uint32_t)s_st->flags.alertWinMin * 60000UL) {
        s_st->winAlertSent = true;
        char b[128];
        snprintf(b, sizeof(b), "Окно открыто уже %u мин, а на улице %+.1f°C!",
                 (unsigned)s_st->flags.alertWinMin, (double)effOutT);
        alertTitle = "Окно открыто в холод"; alertBody = b; alertUrgent = true;
        tgMsg = String("🪟 ") + b;
      }
    }

    // 5) Умный алерт: пиковая электронагрузка (Вт)
    if (!alertBody.length() && s_st->energyCfg.peakAlertW > 0 && s_st->energyLive.hasPower &&
        s_st->energyLive.powerW >= (float)s_st->energyCfg.peakAlertW) {
      if (s_st->lastPeakAlertMs == 0 || (uint32_t)(now - s_st->lastPeakAlertMs) >= 30UL * 60000UL) {
        s_st->lastPeakAlertMs = now;
        char b[128];
        snprintf(b, sizeof(b), "Высокая нагрузка сети: %.0f Вт (порог %d Вт)",
                 (double)s_st->energyLive.powerW, s_st->energyCfg.peakAlertW);
        alertTitle = "Пиковая нагрузка"; alertBody = b; alertUrgent = true;
        tgMsg = String("⚡ ") + b;
      }
    }

    // 6) Напоминание о скорых платежах (в 09:00..09:05 в Telegram)
    if (!tgMsg.length() && t && t->tm_hour == 9 && t->tm_min < 10 && s_st->lastBillRemYday != t->tm_yday) {
      s_st->lastBillRemYday = t->tm_yday;
      uint32_t curYm = (uint32_t)(t->tm_year + 1900) * 12U + (uint32_t)(t->tm_mon + 1);
      String dueList;
      for (int i = 0; i < V4_BILL_MAX; i++) {
        const auto& b = s_st->bills[i];
        if (!b.dueDay || !b.title[0] || b.paidYm == curYm) continue;
        int diff = (int)b.dueDay - t->tm_mday;
        if (diff >= -3 && diff <= 3) {
          if (dueList.length()) dueList += "\n";
          dueList += "• " + String(b.title) + " (" + String(b.dueDay) + "-го";
          if (b.amountRub > 0) dueList += ", " + String(b.amountRub) + " р.";
          dueList += (diff < 0 ? ", просрочено!)" : (diff == 0 ? ", сегодня!)" : ")"));
        }
      }
      if (dueList.length()) {
        tgMsg = "💳 Напоминание о платежах:\n" + dueList;
      }
    }

    // 7) Еженедельный авто-бэкап в Telegram (воскресенье 04:00..04:30)
    if (s_st->flags.tgAutoBackupEn && t && t->tm_wday == 0 && t->tm_hour == 4 &&
        s_st->flags.lastBackupYday != t->tm_yday) {
      s_st->flags.lastBackupYday = t->tm_yday;
      s_weeklyBackupDue = true;
      v4MarkDirty();
    }

    // 8) Расписание утреннего и вечернего голосового брифинга (через динамик)
    if (t) {
      if (s_st->flags.voiceMornEn && t->tm_hour == s_st->flags.voiceMornH &&
          t->tm_min == s_st->flags.voiceMornM && s_st->lastVoiceMornYd != t->tm_yday) {
        s_st->lastVoiceMornYd = t->tm_yday;
        s_voiceBriefEve = false;
        s_voiceBriefDue = true;
      }
      if (s_st->flags.voiceEveEn && t->tm_hour == s_st->flags.voiceEveH &&
          t->tm_min == s_st->flags.voiceEveM && s_st->lastVoiceEveYd != t->tm_yday) {
        s_st->lastVoiceEveYd = t->tm_yday;
        s_voiceBriefEve = true;
        s_voiceBriefDue = true;
      }
    }
  }

  if (alertBody.length()) {
    v4Log("ALERT", "%s: %s", alertTitle.c_str(), alertBody.c_str());
    integrationsPushAlert(alertTitle.c_str(), alertBody.c_str(), alertUrgent);
  }
  if (tgMsg.length()) {
    telegramSend(tgMsg);
  }
}

bool v4TakeWeeklyBackupDue() {
  if (!s_weeklyBackupDue) return false;
  s_weeklyBackupDue = false;
  return true;
}

// ---------- Список покупок ----------
int v4ShopCount() {
  if (!s_st) return 0;
  V4Lock lk(s_mux);
  int c = 0;
  for (int i = 0; i < V4_SHOP_MAX; i++) if (s_st->shop[i].used) c++;
  return c;
}

int v4ShopActiveCount() {
  if (!s_st) return 0;
  V4Lock lk(s_mux);
  int c = 0;
  for (int i = 0; i < V4_SHOP_MAX; i++) if (s_st->shop[i].used && !s_st->shop[i].bought) c++;
  return c;
}

bool v4ShopGet(int idx, V4ShopItem& out) {
  if (!s_st || idx < 0 || idx >= V4_SHOP_MAX) return false;
  V4Lock lk(s_mux);
  int k = 0;
  for (int i = 0; i < V4_SHOP_MAX; i++) {
    if (!s_st->shop[i].used) continue;
    if (k == idx) { out = s_st->shop[i]; return true; }
    k++;
  }
  return false;
}

int v4ShopAdd(const char* text) {
  if (!s_st || !text || !text[0]) return 0;
  String s(text);
  int added = 0;
  {
    V4Lock lk(s_mux);
    int p = 0;
    while (p < (int)s.length()) {
      int sep = s.indexOf(',', p);
      if (sep < 0) sep = s.length();
      String part = s.substring(p, sep);
      part.trim();
      if (part.length()) {
        for (int i = 0; i < V4_SHOP_MAX; i++) {
          if (!s_st->shop[i].used) {
            s_st->shop[i].used = true;
            s_st->shop[i].bought = false;
            strlcpy(s_st->shop[i].text, part.c_str(), sizeof(s_st->shop[i].text));
            added++;
            break;
          }
        }
      }
      p = sep + 1;
    }
  }
  if (added > 0) {
    v4MarkDirty();
    v4Log("SHOP", "Добавлено позиций: %d (%s)", added, text);
  }
  return added;
}

bool v4ShopToggle(int idx) {
  if (!s_st || idx < 0) return false;
  bool ok = false;
  {
    V4Lock lk(s_mux);
    int k = 0;
    for (int i = 0; i < V4_SHOP_MAX; i++) {
      if (!s_st->shop[i].used) continue;
      if (k == idx) {
        s_st->shop[i].bought = !s_st->shop[i].bought;
        ok = true;
        break;
      }
      k++;
    }
  }
  if (ok) v4MarkDirty();
  return ok;
}

bool v4ShopDelete(int idx) {
  if (!s_st || idx < 0) return false;
  bool ok = false;
  {
    V4Lock lk(s_mux);
    int k = 0;
    for (int i = 0; i < V4_SHOP_MAX; i++) {
      if (!s_st->shop[i].used) continue;
      if (k == idx) {
        for (int j = i; j < V4_SHOP_MAX - 1; j++) s_st->shop[j] = s_st->shop[j + 1];
        memset(&s_st->shop[V4_SHOP_MAX - 1], 0, sizeof(V4ShopItem));
        ok = true;
        break;
      }
      k++;
    }
  }
  if (ok) v4MarkDirty();
  return ok;
}

void v4ShopClearBought() {
  if (!s_st) return;
  bool chg = false;
  {
    V4Lock lk(s_mux);
    V4ShopItem tmp[V4_SHOP_MAX];
    memset(tmp, 0, sizeof(tmp));
    int w = 0;
    for (int i = 0; i < V4_SHOP_MAX; i++) {
      if (s_st->shop[i].used && !s_st->shop[i].bought) tmp[w++] = s_st->shop[i];
      else if (s_st->shop[i].used && s_st->shop[i].bought) chg = true;
    }
    memcpy(s_st->shop, tmp, sizeof(tmp));
  }
  if (chg) {
    v4MarkDirty();
    v4Log("SHOP", "Очищены купленные товары");
  }
}

String v4ShopTextRu() {
  if (!s_st) return "Список покупок пуст.";
  V4Lock lk(s_mux);
  String o = "🛒 Список покупок:";
  int n = 0;
  for (int i = 0; i < V4_SHOP_MAX; i++) {
    if (!s_st->shop[i].used) continue;
    n++;
    o += "\n";
    o += String(n) + ". ";
    o += s_st->shop[i].bought ? "☑ " : "☐ ";
    o += s_st->shop[i].text;
  }
  if (n == 0) return "🛒 Список покупок пуст.\nДобавьте: /buy молоко, хлеб";
  return o;
}

// ---------- Семья «Кто дома» ----------
bool v4FamilyGet(int idx, V4FamilyMember& out) {
  if (!s_st || idx < 0 || idx >= V4_FAMILY_MAX) return false;
  V4Lock lk(s_mux);
  out = s_st->family[idx];
  return true;
}

void v4FamilySetCfg(int idx, const char* name, const char* stateTopic, const char* battTopic) {
  if (!s_st || idx < 0 || idx >= V4_FAMILY_MAX) return;
  {
    V4Lock lk(s_mux);
    strlcpy(s_st->family[idx].name,       name       ? name       : "", sizeof(s_st->family[idx].name));
    strlcpy(s_st->family[idx].stateTopic, stateTopic ? stateTopic : "", sizeof(s_st->family[idx].stateTopic));
    strlcpy(s_st->family[idx].battTopic,  battTopic  ? battTopic  : "", sizeof(s_st->family[idx].battTopic));
  }
  v4MarkDirty();
  integrationsResubscribeSmart();
}

int v4FamilyHomeCount() {
  if (!s_st) return 0;
  V4Lock lk(s_mux);
  int c = 0;
  for (int i = 0; i < V4_FAMILY_MAX; i++) {
    if (!s_st->family[i].name[0]) continue;
    String s(s_st->family[i].state); s.toLowerCase();
    if (s == "home" || s == "дома" || s == "on" || s == "1") c++;
  }
  return c;
}

// ---------- Энергия ----------
void v4EnergyGet(V4EnergyCfg& cfg, V4EnergyLive& live) {
  if (!s_st) return;
  V4Lock lk(s_mux);
  cfg  = s_st->energyCfg;
  live = s_st->energyLive;
}

void v4EnergySetCfg(const V4EnergyCfg& cfg) {
  if (!s_st) return;
  {
    V4Lock lk(s_mux);
    s_st->energyCfg = cfg;
  }
  v4MarkDirty();
  integrationsResubscribeSmart();
}

// ---------- Обратный отсчёт ----------
bool v4CountdownGet(int idx, V4Countdown& out) {
  if (!s_st || idx < 0 || idx >= V4_COUNTDOWN_MAX) return false;
  V4Lock lk(s_mux);
  out = s_st->countdowns[idx];
  return true;
}

void v4CountdownSet(int idx, const char* title, uint16_t y, uint8_t m, uint8_t d) {
  if (!s_st || idx < 0 || idx >= V4_COUNTDOWN_MAX) return;
  {
    V4Lock lk(s_mux);
    strlcpy(s_st->countdowns[idx].title, title ? title : "", sizeof(s_st->countdowns[idx].title));
    s_st->countdowns[idx].year  = y;
    s_st->countdowns[idx].month = m;
    s_st->countdowns[idx].day   = d;
  }
  v4MarkDirty();
}

static long civilDays(int y, int m, int d) {
  // Алгоритм Howard Hinnant: точное число дней от 1970-01-01
  y -= (m <= 2) ? 1 : 0;
  int era = (y >= 0 ? y : y - 399) / 400;
  unsigned yoe = (unsigned)(y - era * 400);
  unsigned doy = (153U * (unsigned)(m + (m > 2 ? -3 : 9)) + 2U) / 5U + (unsigned)d - 1U;
  unsigned doe = yoe * 365U + yoe / 4U - yoe / 100U + doy;
  return (long)era * 146097L + (long)doe - 719468L;
}

int v4CountdownDaysLeft(const V4Countdown& c, const tm* nowTm) {
  if (!c.year || !c.month || !c.day || !c.title[0] || !nowTm) return -9999;
  long cur = civilDays(nowTm->tm_year + 1900, nowTm->tm_mon + 1, nowTm->tm_mday);
  long tgt = civilDays(c.year, c.month, c.day);
  return (int)(tgt - cur);
}

// ---------- Платежи ----------
bool v4BillGet(int idx, V4Bill& out) {
  if (!s_st || idx < 0 || idx >= V4_BILL_MAX) return false;
  V4Lock lk(s_mux);
  out = s_st->bills[idx];
  return true;
}

void v4BillSet(int idx, const char* title, uint8_t dueDay, uint32_t amountRub) {
  if (!s_st || idx < 0 || idx >= V4_BILL_MAX) return;
  {
    V4Lock lk(s_mux);
    strlcpy(s_st->bills[idx].title, title ? title : "", sizeof(s_st->bills[idx].title));
    s_st->bills[idx].dueDay    = dueDay <= 31 ? dueDay : 31;
    s_st->bills[idx].amountRub = amountRub;
  }
  v4MarkDirty();
}

bool v4BillIsPaidThisMonth(const V4Bill& b, const tm* nowTm) {
  if (!nowTm) return false;
  uint32_t curYm = (uint32_t)(nowTm->tm_year + 1900) * 12U + (uint32_t)(nowTm->tm_mon + 1);
  return b.paidYm == curYm;
}

void v4BillTogglePaid(int idx, const tm* nowTm) {
  if (!s_st || idx < 0 || idx >= V4_BILL_MAX || !nowTm) return;
  uint32_t curYm = (uint32_t)(nowTm->tm_year + 1900) * 12U + (uint32_t)(nowTm->tm_mon + 1);
  {
    V4Lock lk(s_mux);
    s_st->bills[idx].paidYm = (s_st->bills[idx].paidYm == curYm) ? 0 : curYm;
  }
  v4MarkDirty();
}

int v4BillDueSoonCount(const tm* nowTm) {
  if (!s_st || !nowTm) return 0;
  V4Lock lk(s_mux);
  uint32_t curYm = (uint32_t)(nowTm->tm_year + 1900) * 12U + (uint32_t)(nowTm->tm_mon + 1);
  int c = 0;
  for (int i = 0; i < V4_BILL_MAX; i++) {
    const auto& b = s_st->bills[i];
    if (!b.dueDay || !b.title[0] || b.paidYm == curYm) continue;
    int diff = (int)b.dueDay - nowTm->tm_mday;
    if (diff <= 3) c++;
  }
  return c;
}

// ---------- Неделя ----------
int v4TmWdayToMon0(int tmWday) {
  // tm_wday: 0=Вс, 1=Пн .. 6=Сб -> 0=Пн .. 6=Вс
  return (tmWday == 0) ? 6 : (tmWday - 1);
}

void v4WeekGet(int dowMon0, char* out, size_t n) {
  if (!out || !n) return;
  out[0] = 0;
  if (!s_st || dowMon0 < 0 || dowMon0 >= 7) return;
  V4Lock lk(s_mux);
  strlcpy(out, s_st->week[dowMon0], n);
}

void v4WeekSet(int dowMon0, const char* text) {
  if (!s_st || dowMon0 < 0 || dowMon0 >= 7) return;
  {
    V4Lock lk(s_mux);
    strlcpy(s_st->week[dowMon0], text ? text : "", sizeof(s_st->week[dowMon0]));
  }
  v4MarkDirty();
}

// ---------- Климат HA ----------
bool v4ClimateGet(int idx, V4Climate& out) {
  if (!s_st || idx < 0 || idx >= V4_CLIMATE_MAX) return false;
  V4Lock lk(s_mux);
  out = s_st->climate[idx];
  return true;
}

void v4ClimateSetCfg(int idx, const V4Climate& cfg) {
  if (!s_st || idx < 0 || idx >= V4_CLIMATE_MAX) return;
  {
    V4Lock lk(s_mux);
    strlcpy(s_st->climate[idx].name,         cfg.name,         sizeof(s_st->climate[idx].name));
    strlcpy(s_st->climate[idx].curTempTopic, cfg.curTempTopic, sizeof(s_st->climate[idx].curTempTopic));
    strlcpy(s_st->climate[idx].targetTopic,  cfg.targetTopic,  sizeof(s_st->climate[idx].targetTopic));
    strlcpy(s_st->climate[idx].modeTopic,    cfg.modeTopic,    sizeof(s_st->climate[idx].modeTopic));
    strlcpy(s_st->climate[idx].cmdTempTopic, cfg.cmdTempTopic, sizeof(s_st->climate[idx].cmdTempTopic));
    strlcpy(s_st->climate[idx].cmdModeTopic, cfg.cmdModeTopic, sizeof(s_st->climate[idx].cmdModeTopic));
    s_st->climate[idx].minT = constrain(cfg.minT, 5.0f, 35.0f);
    s_st->climate[idx].maxT = constrain(cfg.maxT, s_st->climate[idx].minT + 1.0f, 40.0f);
  }
  v4MarkDirty();
  integrationsResubscribeSmart();
}

void v4ClimateAdjustTemp(int idx, float delta) {
  if (!s_st || idx < 0 || idx >= V4_CLIMATE_MAX) return;
  char topic[80] = "";
  float newT = 22.0f;
  {
    V4Lock lk(s_mux);
    auto& cl = s_st->climate[idx];
    newT = cl.targetTemp + delta;
    if (newT < cl.minT) newT = cl.minT;
    if (newT > cl.maxT) newT = cl.maxT;
    cl.targetTemp = newT;
    cl.hasTarget = true;
    strlcpy(topic, cl.cmdTempTopic, sizeof(topic));
  }
  s_ver++;
  if (topic[0]) {
    char pl[16]; snprintf(pl, sizeof(pl), "%.1f", (double)newT);
    integrationsPublishMqtt(topic, pl, false);
    v4Log("MQTT", "Климат #%d уставка -> %s°C", idx + 1, pl);
  }
}

void v4ClimateSetMode(int idx, const char* mode) {
  if (!s_st || idx < 0 || idx >= V4_CLIMATE_MAX || !mode || !mode[0]) return;
  char topic[80] = "";
  {
    V4Lock lk(s_mux);
    auto& cl = s_st->climate[idx];
    strlcpy(cl.mode, mode, sizeof(cl.mode));
    strlcpy(topic, cl.cmdModeTopic, sizeof(topic));
  }
  s_ver++;
  if (topic[0]) {
    integrationsPublishMqtt(topic, mode, false);
    v4Log("MQTT", "Климат #%d режим -> %s", idx + 1, mode);
  }
}

// ---------- Стикеры из Telegram ----------
void v4StickerGet(V4Sticker& out) {
  if (!s_st) { out = V4Sticker{}; return; }
  V4Lock lk(s_mux);
  out = s_st->sticker;
}

void v4StickerSet(const char* sender, const char* text) {
  if (!s_st) return;
  char ts[16] = "";
  tm t{};
  if (localTimeNow(&t)) snprintf(ts, sizeof(ts), "%02d:%02d", t.tm_hour, t.tm_min);
  {
    V4Lock lk(s_mux);
    if (!text || !text[0]) {
      s_st->sticker.active = false;
      s_st->sticker.text[0] = 0;
    } else {
      s_st->sticker.active = true;
      s_st->sticker.ackPending = false;
      strlcpy(s_st->sticker.sender, (sender && sender[0]) ? sender : "Семья", sizeof(s_st->sticker.sender));
      strlcpy(s_st->sticker.text, text, sizeof(s_st->sticker.text));
      strlcpy(s_st->sticker.timeStr, ts, sizeof(s_st->sticker.timeStr));
    }
  }
  v4MarkDirty();
  if (text && text[0]) v4Log("TG", "Стикер от %s: %s", (sender && sender[0]) ? sender : "Семья", text);
}

void v4StickerAck() {
  if (!s_st) return;
  bool wasActive = false;
  char sender[28] = "";
  char text[64] = "";
  {
    V4Lock lk(s_mux);
    if (s_st->sticker.active) {
      wasActive = true;
      strlcpy(sender, s_st->sticker.sender, sizeof(sender));
      strlcpy(text, s_st->sticker.text, sizeof(text));
      s_st->sticker.active = false;
      s_st->sticker.ackPending = true;
    }
  }
  if (wasActive) {
    v4MarkDirty();
    v4Log("UI", "Стикер прочитан (%s)", sender);
    String rep = String("✅ Стикер прочитан на станции SKYCAST!\n«") + text + "»";
    telegramSend(rep);
  }
}

bool v4StickerTakeAckForTg(char* outMsg, size_t n) {
  if (!s_st || !outMsg || !n) return false;
  V4Lock lk(s_mux);
  if (!s_st->sticker.ackPending) return false;
  s_st->sticker.ackPending = false;
  snprintf(outMsg, n, "✅ Стикер от %s прочитан на станции.", s_st->sticker.sender);
  return true;
}

// ---------- Мировое время + Рекорды ----------
bool v4WorldGet(int idx, V4WorldCity& out) {
  if (!s_st || idx < 0 || idx >= V4_WORLD_MAX) return false;
  V4Lock lk(s_mux);
  out = s_st->world[idx];
  return true;
}

void v4WorldSet(int idx, bool en, const char* name, int8_t tzHalfHours) {
  if (!s_st || idx < 0 || idx >= V4_WORLD_MAX) return;
  {
    V4Lock lk(s_mux);
    s_st->world[idx].enabled     = en;
    strlcpy(s_st->world[idx].name, name ? name : "", sizeof(s_st->world[idx].name));
    s_st->world[idx].tzHalfHours = (int8_t)constrain((int)tzHalfHours, -24, 28);
  }
  v4MarkDirty();
}

void v4RecordsGet(V4DayRecords& out) {
  if (!s_st) { out = V4DayRecords{}; return; }
  V4Lock lk(s_mux);
  out = s_st->rec;
}

void v4RecordsReset() {
  if (!s_st) return;
  {
    V4Lock lk(s_mux);
    s_st->rec = V4DayRecords{};
  }
  v4MarkDirty();
  v4Log("UI", "Рекорды сброшены");
}

bool v4YesterdayDeltaText(char* out, size_t n) {
  if (!s_st || !out || !n) return false;
  out[0] = 0;
  V4Lock lk(s_mux);
  if (!s_st->rec.hasYest || !isfinite(s_st->rec.yestAvg) || !isfinite(s_st->rec.lastOutT)) return false;
  float diff = s_st->rec.lastOutT - s_st->rec.yestAvg;
  if (fabsf(diff) < 0.4f) {
    snprintf(out, n, "Почти как вчера (%+.1f°)", (double)s_st->rec.yestAvg);
  } else if (diff > 0) {
    snprintf(out, n, "На +%.1f° теплее, чем вчера", (double)diff);
  } else {
    snprintf(out, n, "На %.1f° холоднее, чем вчера", (double)fabsf(diff));
  }
  return true;
}

// ---------- Флаги: DND, Защита от детей, Красный фильтр, Расписание экранов ----------
void v4FlagsGet(V4Flags& out) {
  if (!s_st) { out = V4Flags{}; return; }
  V4Lock lk(s_mux);
  out = s_st->flags;
}

void v4FlagsSet(const V4Flags& in) {
  if (!s_st) return;
  {
    V4Lock lk(s_mux);
    s_st->flags = in;
  }
  v4MarkDirty();
  integrationsResubscribeSmart();
}

static bool inMinWindow(int cur, int startM, int endM) {
  if (startM == endM) return false;
  if (startM < endM) return cur >= startM && cur < endM;
  return cur >= startM || cur < endM;
}

bool v4IsDndActive() {
  if (!s_st) return false;
  V4Lock lk(s_mux);
  if (s_st->flags.dndManual) return true;
  if (!s_st->flags.dndSchedEn) return false;
  tm t{};
  if (!localTimeNow(&t)) return false;
  return inMinWindow(t.tm_hour * 60 + t.tm_min, s_st->flags.dndStartMin, s_st->flags.dndEndMin);
}

void v4SetDndManual(bool on) {
  if (!s_st) return;
  {
    V4Lock lk(s_mux);
    s_st->flags.dndManual = on;
  }
  v4MarkDirty();
  v4Log("UI", "Режим Не беспокоить: %s", on ? "ВКЛ" : "ВЫКЛ");
}

bool v4IsChildLocked() {
  if (!s_st) return false;
  V4Lock lk(s_mux);
  return s_st->flags.childLock;
}

void v4SetChildLock(bool on) {
  if (!s_st) return;
  {
    V4Lock lk(s_mux);
    s_st->flags.childLock = on;
  }
  v4MarkDirty();
  v4Log("UI", "Защита от детей: %s", on ? "ВКЛ" : "ВЫКЛ");
}

bool v4HasChildPin() {
  if (!s_st) return false;
  V4Lock lk(s_mux);
  return strlen(s_st->flags.childPin) >= 4;
}

bool v4CheckChildPin(const char* pin) {
  if (!s_st || !pin) return false;
  V4Lock lk(s_mux);
  if (!s_st->flags.childPin[0]) return true;
  return strcmp(s_st->flags.childPin, pin) == 0;
}

bool v4IsRedNightActive() {
  if (!s_st) return false;
  V4Lock lk(s_mux);
  if (s_st->flags.redManual) return true;
  if (s_st->flags.redAutoNight && nightNow()) return true;
  return false;
}

void v4SetRedManual(bool on) {
  if (!s_st) return;
  {
    V4Lock lk(s_mux);
    s_st->flags.redManual = on;
  }
  v4MarkDirty();
  v4Log("UI", "Красный ночной фильтр: %s", on ? "ВКЛ" : "ВЫКЛ");
}

uint64_t v4EffectiveScreenMask(uint64_t baseMask, const tm* t) {
  if (!s_st || !t) return baseMask | 1ULL;
  V4Lock lk(s_mux);
  if (!s_st->flags.schedEn) return baseMask | 1ULL;
  int h = t->tm_hour;
  for (int i = 0; i < V4_SCHED_PERIODS; i++) {
    int s = s_st->flags.periods[i].startH;
    int e = s_st->flags.periods[i].endH;
    bool hit = (s == e) ? false : (s < e ? (h >= s && h < e) : (h >= s || h < e));
    if (hit) {
      uint64_t m = s_st->flags.periods[i].mask;
      return (m != 0) ? (m | 1ULL) : (baseMask | 1ULL);
    }
  }
  return baseMask | 1ULL;
}

bool v4WindowIsOpen() {
  if (!s_st) return false;
  V4Lock lk(s_mux);
  return s_st->winOpen;
}

// ---------- Корректировка давления через интернет по высоте и координатам ----------
static float baroSeaLevelFromStation(float stationHpa, float heightM, float tempC) {
  if (!isfinite(stationHpa) || !isfinite(heightM) || fabsf(heightM) < 0.5f) return stationHpa;
  float tk = (isfinite(tempC) && tempC > -50.0f && tempC < 55.0f) ? (tempC + 273.15f) : 288.15f;
  float denom = tk + 0.0065f * heightM;
  if (denom < 180.0f) denom = 180.0f;
  float base = 1.0f - (0.0065f * heightM) / denom;
  if (base <= 0.1f) return stationHpa;
  return stationHpa * powf(base, -5.257f);
}

void v4PresGet(V4PresCal& out) {
  out = V4PresCal{};
  if (!s_st) return;
  V4Lock lk(s_mux);
  out.mode         = s_st->flags.presCorrMode;
  out.floorM       = s_st->flags.presFloorM;
  out.manualMm     = s_st->flags.presManualMm;
  out.elevM        = s_st->flags.presElevM;
  out.inetMslHpa   = s_st->presInetMslHpa;
  out.inetSurfHpa  = s_st->presInetSurfHpa;
  out.inetTempC    = s_st->presInetTempC;
  out.autoOffHpa   = s_st->flags.presAutoOffHpa;
  out.updatedEpoch = s_st->presUpdatedEpoch;
  out.busy         = s_st->presBusy;
  strlcpy(out.status, s_st->presStatus, sizeof(out.status));
}

void v4PresSetCfg(uint8_t mode, int16_t floorM, float manualMm) {
  if (!s_st) return;
  {
    V4Lock lk(s_mux);
    s_st->flags.presCorrMode = mode <= 2 ? mode : 0;
    s_st->flags.presFloorM   = constrain(floorM, (int16_t)-50, (int16_t)300);
    s_st->flags.presManualMm = constrain(manualMm, -30.0f, 30.0f);
  }
  v4MarkDirty();
  if (mode > 0) s_presFetchReq = true;
}

void v4PresRequestFetch() {
  if (s_st) {
    V4Lock lk(s_mux);
    s_st->presBusy = true;
    strlcpy(s_st->presStatus, "Запрос Open-Meteo...", sizeof(s_st->presStatus));
  }
  s_ver++;
  s_presFetchReq = true;
}

bool v4PresTakeFetchReq() {
  if (!s_presFetchReq) return false;
  s_presFetchReq = false;
  return true;
}

float v4PresAdjustHpa(float rawHpa) {
  if (!isfinite(rawHpa) || !s_st) return rawHpa;
  uint8_t mode; int16_t floorM; float manualMm, elevM, tempC, autoOffHpa;
  {
    V4Lock lk(s_mux);
    mode       = s_st->flags.presCorrMode;
    floorM     = s_st->flags.presFloorM;
    manualMm   = s_st->flags.presManualMm;
    elevM      = s_st->flags.presElevM;
    tempC      = s_st->presInetTempC;
    autoOffHpa = s_st->flags.presAutoOffHpa;
  }
  float res = rawHpa;
  if (mode == 1) {
    float totalH = (isfinite(elevM) ? elevM : 0.0f) + (float)floorM;
    res = baroSeaLevelFromStation(rawHpa, totalH, tempC);
  } else if (mode == 2) {
    res = rawHpa + autoOffHpa;
  }
  res += manualMm * 1.3332237f;
  return res;
}

float v4PresExpectedDeltaMm(float rawHpa) {
  float ref = isfinite(rawHpa) ? rawHpa : 1000.0f;
  return (v4PresAdjustHpa(ref) - ref) * 0.750062f;
}

void v4PresBackgroundFetch() {
  if (!s_st) return;
  {
    V4Lock lk(s_mux);
    s_st->presBusy = true;
  }
  char url[220];
  snprintf(url, sizeof(url),
           "https://api.open-meteo.com/v1/forecast?latitude=%.4f&longitude=%.4f"
           "&current=pressure_msl,surface_pressure,temperature_2m",
           (double)g_set.lat, (double)g_set.lon);

  WiFiClientSecure cl;
  cl.setInsecure();
  cl.setTimeout(10);
  cl.setHandshakeTimeout(10);
  HTTPClient http;
  http.setConnectTimeout(8000);
  http.setTimeout(10000);
  int code = -1;
  String body;
  if (http.begin(cl, url)) {
    code = http.GET();
    if (code == 200) body = http.getString();
    http.end();
  }

  if (code != 200 || !body.length()) {
    V4Lock lk(s_mux);
    s_st->presBusy = false;
    snprintf(s_st->presStatus, sizeof(s_st->presStatus), "Ошибка Open-Meteo (HTTP %d)", code);
    s_ver++;
    return;
  }

  JsonDocument doc;
  if (deserializeJson(doc, body)) {
    V4Lock lk(s_mux);
    s_st->presBusy = false;
    strlcpy(s_st->presStatus, "Ошибка разбора ответа", sizeof(s_st->presStatus));
    s_ver++;
    return;
  }

  float elev = doc["elevation"] | NAN;
  float msl  = doc["current"]["pressure_msl"] | NAN;
  float surf = doc["current"]["surface_pressure"] | NAN;
  float tc   = doc["current"]["temperature_2m"] | 15.0f;

  // Берём сырое давление датчика Wi-Fi (если есть), чтобы точно откалибровать режим 2
  float rawSensorHpa = NAN;
  bool hasRaw = wsensorsRawPressureHpa(rawSensorHpa);

  {
    V4Lock lk(s_mux);
    s_st->presBusy = false;
    if (isfinite(elev)) s_st->flags.presElevM = elev;
    if (isfinite(msl))  s_st->presInetMslHpa  = msl;
    if (isfinite(surf)) s_st->presInetSurfHpa = surf;
    if (isfinite(tc))   s_st->presInetTempC   = tc;
    s_st->presUpdatedEpoch = (uint32_t)time(nullptr);

    if (hasRaw && isfinite(msl)) {
      float off = msl - rawSensorHpa;
      if (off >= -60.0f && off <= 60.0f) s_st->flags.presAutoOffHpa = off;
      snprintf(s_st->presStatus, sizeof(s_st->presStatus),
               "OK: %.0f м • эталон %.1f мм • сдвиг %+.1f мм",
               isfinite(elev) ? (double)elev : 0.0,
               (double)(msl * 0.750062f),
               (double)(s_st->flags.presAutoOffHpa * 0.750062f));
    } else if (isfinite(elev) && isfinite(msl)) {
      // Если датчика пока нет, берём теоретическую разницу (msl - surf) + этаж
      float totalH = elev + (float)s_st->flags.presFloorM;
      float estStation = isfinite(surf) ? surf : (msl - totalH * 0.12f);
      float off = baroSeaLevelFromStation(estStation, totalH, tc) - estStation;
      s_st->flags.presAutoOffHpa = constrain(off, -60.0f, 60.0f);
      snprintf(s_st->presStatus, sizeof(s_st->presStatus),
               "OK: высота %.0f м • море %.1f мм",
               (double)elev, (double)(msl * 0.750062f));
    } else {
      strlcpy(s_st->presStatus, "Получено (нет данных датчика)", sizeof(s_st->presStatus));
    }
  }
  v4MarkDirty();
  v4Log("PRES", "Open-Meteo: высота %.0f м, море %.1f гПа, поверхн. %.1f гПа, авто-сдвиг %+.1f гПа",
        isfinite(elev) ? (double)elev : 0.0,
        isfinite(msl) ? (double)msl : 0.0,
        isfinite(surf) ? (double)surf : 0.0,
        (double)s_st->flags.presAutoOffHpa);
}

// ============================================================================
// SKYCAST v4.2: iOS StandBy, Ночная шторка, Голосовой брифинг, Фейерверк
// ============================================================================
uint8_t v4IosGetStyle() {
  if (!s_st) return 0;
  V4Lock lk(s_mux);
  return s_st->flags.iosStyle <= 2 ? s_st->flags.iosStyle : 0;
}

void v4IosSetStyle(uint8_t style) {
  if (!s_st) return;
  {
    V4Lock lk(s_mux);
    s_st->flags.iosStyle = style % 3;
  }
  v4MarkDirty();
}

bool v4IosIsNightAmber() {
  if (!s_st) return false;
  V4Lock lk(s_mux);
  return s_st->flags.iosNightAmber;
}

bool v4DynamicIslandEnabled() {
  if (!s_st) return true;
  V4Lock lk(s_mux);
  return s_st->flags.dynamicIslandEn;
}

void v4NightWakeTrigger(uint32_t wakeMs) {
  uint32_t until = millis() + wakeMs;
  s_nightWakeUntil = until ? until : 1;
}

bool v4NightIsAwake() {
  return s_nightWakeUntil != 0 && (int32_t)(millis() - s_nightWakeUntil) < 0;
}

void v4IosNightSetManual(bool on) {
  s_iosNightManual = on;
  if (on) s_nightWakeUntil = 0;
  s_ver++;
  v4Log("UI", "iOS StandBy Ночь (вручную): %s", on ? "ВКЛ" : "ВЫКЛ");
}

bool v4IosNightGetManual() {
  return s_iosNightManual;
}

bool v4IsIosNightActive() {
  if (s_iosNightManual) return !v4NightIsAwake();
  if (!s_st) return false;
  bool autoEn = false;
  {
    V4Lock lk(s_mux);
    autoEn = s_st->flags.iosNightAuto;
  }
  if (!autoEn) return false;
  if (!nightNow()) return false;
  return !v4NightIsAwake();
}

bool v4TakeVoiceBriefingDue(bool& isEvening) {
  if (!s_voiceBriefDue) return false;
  s_voiceBriefDue = false;
  isEvening = s_voiceBriefEve;
  return true;
}

bool v4VoiceAfterAlarmEnabled() {
  if (!s_st) return true;
  V4Lock lk(s_mux);
  return s_st->flags.voiceAfterAlarm;
}

static const char* ruWord(int n, const char* w1, const char* w2, const char* w5) {
  int a = abs(n) % 100;
  int b = a % 10;
  if (a >= 11 && a <= 19) return w5;
  if (b == 1) return w1;
  if (b >= 2 && b <= 4) return w2;
  return w5;
}

void v4SpeakBriefing(const Weather& wx, const tm* t, bool evening,
                     bool hasOutSensor, float outT, bool hasHome, float homeT, float homeH,
                     bool forceManual) {
  if (!forceManual && v4IsDndActive()) {
    v4Log("VOICE", "Голосовой брифинг пропущен (режим DND)");
    return;
  }
  audioSpeakClear();

  // Фраза 1: приветствие, время и текущая температура улицы
  char p1[190];
  int hh = t ? t->tm_hour : 0;
  int mm = t ? t->tm_min  : 0;
  const char* greet = evening ? "Добрый вечер!" : (hh < 12 ? "Доброе утро!" : (hh < 18 ? "Добрый день!" : "Добрый вечер!"));
  float effT = hasOutSensor ? outT : (wx.hasCur ? wx.cur.temp : NAN);
  if (isfinite(effT)) {
    int ti = (int)lroundf(effT);
    const char* sign = ti > 0 ? "плюс " : (ti < 0 ? "минус " : "");
    char condBuf[56] = "";
    if (wx.hasCur && wx.cur.desc[0]) snprintf(condBuf, sizeof(condBuf), ", %s", wx.cur.desc);
    snprintf(p1, sizeof(p1), "%s Сейчас %d %s %d %s. На улице %s%d %s%s.",
             greet, hh, ruWord(hh, "час", "часа", "часов"),
             mm, ruWord(mm, "минута", "минуты", "минут"),
             sign, abs(ti), ruWord(ti, "градус", "градуса", "градусов"), condBuf);
  } else {
    snprintf(p1, sizeof(p1), "%s Сейчас %d %s %d %s.",
             greet, hh, ruWord(hh, "час", "часа", "часов"),
             mm, ruWord(mm, "минута", "минуты", "минут"));
  }
  audioSpeakQueue(p1);

  // Фраза 2: прогноз на день/завтра и совет по одежде
  if (wx.dayCount >= (evening ? 2 : 1)) {
    const DayWx& d = wx.days[evening ? 1 : 0];
    int tmin = (int)lroundf(d.tmin), tmax = (int)lroundf(d.tmax);
    char p2[190];
    char popBuf[48] = "";
    if (d.pop >= 25) snprintf(popBuf, sizeof(popBuf), ", вероятность осадков %d процентов", d.pop);
    snprintf(p2, sizeof(p2), "%s от %s%d до %s%d %s%s.",
             evening ? "Завтра ожидается" : "Сегодня днём",
             tmin > 0 ? "плюс " : (tmin < 0 ? "минус " : ""), abs(tmin),
             tmax > 0 ? "плюс " : (tmax < 0 ? "минус " : ""), abs(tmax),
             ruWord(tmax, "градус", "градуса", "градусов"), popBuf);
    audioSpeakQueue(p2);
  }

  // Фраза 3: микроклимат дома + совет
  if (hasHome && isfinite(homeT)) {
    int ht = (int)lroundf(homeT);
    char p3[190];
    if (isfinite(homeH) && homeH > 0) {
      int rh = (int)lroundf(homeH);
      const char* airHint = (rh < 30) ? " Воздух сухой, включите увлажнитель." :
                            (rh > 68) ? " Повышенная влажность, пора проветрить." : "";
      snprintf(p3, sizeof(p3), "Дома %d %s, влажность %d процентов.%s",
               ht, ruWord(ht, "градус", "градуса", "градусов"), rh, airHint);
    } else {
      snprintf(p3, sizeof(p3), "Дома %d %s.", ht, ruWord(ht, "градус", "градуса", "градусов"));
    }
    audioSpeakQueue(p3);
  }

  // Фраза 4: ближайший автобус (если есть данные транспорта и не вечер)
  if (!evening) {
    char bNum[16] = "", bStop[48] = "";
    int bMin = -1;
    if (transportNextBus(bNum, sizeof(bNum), bStop, sizeof(bStop), bMin) && bMin >= 0 && bMin <= 45) {
      char p4[160];
      if (bMin == 0) snprintf(p4, sizeof(p4), "Ближайший автобус номер %s прибывает прямо сейчас.", bNum);
      else snprintf(p4, sizeof(p4), "Ближайший автобус номер %s через %d %s.",
                    bNum, bMin, ruWord(bMin, "минуту", "минуты", "минут"));
      audioSpeakQueue(p4);
    }
  }

  uint8_t vol = nightNow() ? g_set.volChimeNight : g_set.volChimeDay;
  if (vol < 8) vol = 14;
  audioSpeakStart(vol);
  v4Log("VOICE", "Запущен голосовой брифинг (%s, громкость %u)", evening ? "вечер" : "утро", (unsigned)vol);
}

bool v4HolidayTimeAllowed(const tm& ti) {
  if (!s_st) return true;
  bool timeOn; uint16_t fromM, tillM;
  {
    V4Lock lk(s_mux);
    timeOn = s_st->flags.fwTimeOn;
    fromM  = s_st->flags.fwFromMin % 1440;
    tillM  = s_st->flags.fwTillMin % 1440;
  }
  if (!timeOn || fromM == tillM) return true;
  int now = ti.tm_hour * 60 + ti.tm_min;
  return fromM < tillM ? (now >= fromM && now < tillM) : (now >= fromM || now < tillM);
}

String v4HolidayGreetingForDate(const tm& ti) {
  uint16_t mask = 0x01FF;
  char cap[48] = "С Новым годом!";
  if (s_st) {
    V4Lock lk(s_mux);
    mask = s_st->flags.fwMask;
    strlcpy(cap, s_st->flags.fwCaption, sizeof(cap));
  }
  int m = ti.tm_mon + 1, d = ti.tm_mday;
  if ((mask & (1u << 9)) && cap[0]) return String(cap);
  if ((mask & (1u << 0)) && (m == 1 && (d <= 3 || d == 13 || d == 14)))
    return cap[0] ? String(cap) : String(V4_HOLIDAY_PRESETS[0].greeting);
  if ((mask & (1u << 1)) && m == 1 && (d == 6 || d == 7)) return String(V4_HOLIDAY_PRESETS[1].greeting);
  if ((mask & (1u << 2)) && m == 2 && d == 23) return String(V4_HOLIDAY_PRESETS[2].greeting);
  if ((mask & (1u << 3)) && m == 3 && d == 8)  return String(V4_HOLIDAY_PRESETS[3].greeting);
  if ((mask & (1u << 4)) && m == 5 && d == 1)  return String(V4_HOLIDAY_PRESETS[4].greeting);
  if ((mask & (1u << 5)) && m == 5 && d == 9)  return String(V4_HOLIDAY_PRESETS[5].greeting);
  if ((mask & (1u << 6)) && m == 6 && d == 12) return String(V4_HOLIDAY_PRESETS[6].greeting);
  if ((mask & (1u << 7)) && m == 11 && d == 4) return String(V4_HOLIDAY_PRESETS[7].greeting);
  if (mask & (1u << 8)) {
    for (int i = 0; i < CAL_EVENT_MAX; i++) {
      if (g_calEvents[i].day == d && g_calEvents[i].month == m && g_calEvents[i].title[0]) {
        return String(g_calEvents[i].title);
      }
    }
  }
  if (mask & (1u << 9)) return String("С Новым годом!");
  return String();
}

bool v4HolidayAutoEligible() {
  if (!s_st) return false;
  bool en = false;
  {
    V4Lock lk(s_mux);
    en = s_st->flags.fwEn;
  }
  if (!en) return false;
  tm ti{};
  if (!localTimeNow(&ti)) return false;
  return v4HolidayTimeAllowed(ti) && v4HolidayGreetingForDate(ti).length() > 0;
}
