#include "ui_home.h"
#include "ui_fonts.h"
#include "ui_style.h"
#include "lgfx_crowpanel.h"
#include "settings.h"
#include "sensors.h"
#include "wsensors.h"
#include <LittleFS.h>
#include <esp_heap_caps.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

// ============================================================================
// Экран «Микроклимат дома» v4.2:
//  • Режим 1 («Сводка»): 3 карточки показателей (T/H/P), расчёт точки росы по Магнусу,
//    живой совет по проветриванию/влажности и сглаженный график за 3/6/12/24 часа.
//  • Режим 2 («Сравнение датчиков 24 ч»): до 6 датчиков (все Wi-Fi комнаты + улица + I2C)
//    на одном цветном графике с переключением видимости каждого датчика по касанию!
// Вся история хранится в PSRAM + периодически сохраняется на LittleFS (/home_hist.bin, /ms_hist.bin).
// ============================================================================

#define RGB16(r, g, b) ((uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3)))

static const uint16_t C_BG    = RGB16(6, 9, 16);
static const uint16_t C_TEXT  = RGB16(248, 250, 252);
static const uint16_t C_DIM   = RGB16(148, 163, 184);
static const uint16_t C_MUTE  = RGB16(92, 108, 132);
static const uint16_t C_LINE  = RGB16(36, 48, 68);
static const uint16_t C_CARD  = RGB16(15, 22, 36);
static const uint16_t C_CARDA = RGB16(20, 30, 48);
static const uint16_t C_METRIC[3] = {
  RGB16(251, 191, 36),  // Температура (янтарь)
  RGB16(56, 189, 248),  // Влажность (небесный)
  RGB16(52, 211, 153)   // Давление (изумруд)
};
static const uint16_t C_SENS[6] = {
  RGB16(251, 191, 36),  // Золотой
  RGB16(56, 189, 248),  // Небесный
  RGB16(52, 211, 153),  // Изумрудный
  RGB16(192, 132, 252), // Фиолетовый
  RGB16(251, 113, 133), // Коралловый
  RGB16(251, 146, 60)   // Оранжевый
};

// ---------- состояние ----------
static LGFX_Sprite spr(&gfx);
static bool        sprReady = false;
static uint32_t    lastDraw = 0;

enum { M_TEMP = 0, M_HUM = 1, M_PRES = 2 };
static int  metric        = M_TEMP;
static bool s_compareMode = false;
static uint8_t s_sensMask = 0x3F; // все 6 датчиков включены

static const char* METRIC_NAME[3]  = {"ТЕМПЕРАТУРА", "ВЛАЖНОСТЬ", "ДАВЛЕНИЕ"};
static const char* METRIC_SHORT[3] = {"Темп °C", "Влажн %", "Давл мм"};
static const int   PERIOD_COUNT    = 4;
static const int   PERIOD_HOURS[4] = {3, 6, 12, 24};
static int periodIdx = 2;  // 12 ч по умолчанию

// ---------- геометрия «Сводка» ----------
static const int CARD_Y = 68, CARD_H = 132, CARD_W = 240, CARD_GAP = 16, CARD_X0 = 24;
static const int ADV_Y  = 208, ADV_H  = 32;
static const int GR_BOX_Y = 248, GR_BOX_H = 198;
static const int GR_X = 68, GR_Y = 288, GR_W = 706, GR_H = 122;

// ---------- геометрия «Сравнение 24 ч» ----------
static const int CMP_X = 68, CMP_Y = 148, CMP_W = 688, CMP_H = 178;

static void drawMetricIcon(int m, int x, int y, uint16_t col, uint16_t bg) {
  if (m == M_TEMP) {
    spr.drawRoundRect(x + 5, y + 1, 10, 22, 5, col);
    spr.fillCircle(x + 10, y + 25, 7, col);
    spr.fillCircle(x + 10, y + 25, 3, bg);
    spr.fillRect(x + 8, y + 8, 4, 15, col);
  } else if (m == M_HUM) {
    spr.fillTriangle(x + 10, y + 2, x + 2, y + 19, x + 18, y + 19, col);
    spr.fillCircle(x + 10, y + 21, 8, col);
    spr.fillCircle(x + 8, y + 19, 3, bg);
  } else {
    spr.drawCircle(x + 12, y + 15, 13, col);
    spr.drawCircle(x + 12, y + 15, 12, col);
    spr.drawLine(x + 12, y + 15, x + 19, y + 8, col);
    spr.drawLine(x + 12, y + 15, x + 20, y + 9, col);
    spr.fillCircle(x + 12, y + 15, 3, col);
  }
}

static bool homeValue(int m, float& v) {
  float t = NAN, h = NAN, p = NAN;
  if (wsensorsPick(wsensorsSrc(m), t, h, p)) {
    v = (m == M_TEMP) ? t : (m == M_HUM) ? h : p;
    if (isfinite(v)) return true;
  }
  if (wsensorsHome(t, h, p)) {
    v = (m == M_TEMP) ? t : (m == M_HUM) ? h : p;
    if (isfinite(v)) return true;
  }
  if (detectedSensor != SensorType::NONE && sensorFresh()) {
    v = (m == M_TEMP) ? homeTemp : (m == M_HUM) ? homeHumidity : homePressure;
    if (isfinite(v) && !(m == M_HUM && detectedSensor == SensorType::BMP280)) return true;
  }
  return false;
}

static float calcDewPointMagnus(float tC, float rhPct) {
  if (rhPct < 1.0f) rhPct = 1.0f;
  const float a = 17.27f, b = 237.7f;
  const float alpha = ((a * tC) / (b + tC)) + logf(rhPct / 100.0f);
  return (b * alpha) / (a - alpha);
}

static void buildComfortAdvice(char* out, size_t n, uint16_t& col) {
  float t = NAN, h = NAN;
  bool okT = homeValue(M_TEMP, t);
  bool okH = homeValue(M_HUM, h);
  if (!okT || !okH) {
    strlcpy(out, "Подключите датчик T/Вл. для расчёта точки росы и советов", n);
    col = C_DIM;
    return;
  }
  float dp = calcDewPointMagnus(t, h);
  const char* tip = "Комфортный микроклимат";
  col = RGB16(52, 211, 153);
  if (h < 30.0f) {
    tip = "Сухой воздух — включите увлажнитель";
    col = RGB16(251, 191, 36);
  } else if (h > 65.0f) {
    tip = "Повышенная влажность — пора проветрить";
    col = RGB16(56, 189, 248);
  } else if (t > 26.0f) {
    tip = "Жарко дома — рекомендуется проветрить";
    col = RGB16(251, 146, 60);
  } else if (t < 19.0f) {
    tip = "Прохладно в помещении";
    col = RGB16(125, 211, 252);
  }
  snprintf(out, n, "Роса %+.1f° · %s", (double)dp, tip);
}

// ---------- история главного показателя (24 ч по 5 минут, /home_hist.bin) ----------
#define HIST_N 288
static const uint32_t SAMPLE_INTERVAL_MS = 5UL * 60UL * 1000UL;
static const uint32_t SAVE_INTERVAL_MS   = 30UL * 60UL * 1000UL;
static const uint32_t HIST_MAGIC         = 0x48485332UL;
static const char*    HIST_PATH          = "/home_hist.bin";

struct HistPt {
  uint32_t ts;
  float    v;
  uint8_t  ok;
  uint8_t  isEpoch;
  uint16_t pad;
};

struct HistFileHdr {
  uint32_t magic;
  uint16_t head[3];
  uint16_t count[3];
};

// ---------- история всех датчиков для сравнения (6 датчиков × 96 точек @ 15 мин = 24 ч) ----------
#define MS_MAX 6
#define MS_PTS 96
static const uint32_t MS_INTERVAL_MS = 15UL * 60UL * 1000UL;
static const uint32_t MS_MAGIC       = 0x4D534831UL;
static const char*    MS_PATH        = "/ms_hist.bin";

struct MsPt {
  uint32_t ts;
  int16_t  t10;     // INT16_MIN = нет
  int16_t  h10;     // INT16_MIN = нет
  int16_t  pMm10;   // мм рт. ст. * 10, INT16_MIN = нет
  uint8_t  isEpoch;
  uint8_t  pad;
};

struct MsSlot {
  char     key[24];
  char     name[24];
  uint16_t head;
  uint16_t count;
  MsPt     pts[MS_PTS];
};

struct MsFileHdr {
  uint32_t magic;
  uint8_t  slots;
  uint8_t  pad[3];
};

// Все буферы — строго в PSRAM!
static HistPt (*histBuf)[HIST_N] = nullptr;
static MsSlot*  msSlots          = nullptr;
static int*     g_grXs           = nullptr;
static int*     g_grYs           = nullptr;
static uint16_t histHead[3]      = {0, 0, 0};
static uint16_t histCount[3]     = {0, 0, 0};
static uint32_t lastSampleMs     = 0;
static uint32_t lastMsSampleMs   = 0;
static uint32_t lastSaveMs       = 0;
static bool     histDirty        = false;
static bool     msDirty          = false;

static void ensureHistBuf() {
  if (!histBuf) {
    histBuf = (HistPt (*)[HIST_N])heap_caps_calloc(3 * HIST_N, sizeof(HistPt), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!histBuf) histBuf = (HistPt (*)[HIST_N])calloc(3 * HIST_N, sizeof(HistPt));
  }
  if (!msSlots) {
    msSlots = (MsSlot*)heap_caps_calloc(MS_MAX, sizeof(MsSlot), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  }
  if (!g_grXs) g_grXs = (int*)heap_caps_malloc(sizeof(int) * HIST_N, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!g_grYs) g_grYs = (int*)heap_caps_malloc(sizeof(int) * HIST_N, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
}

static uint32_t currentTimeSec(bool& isEpoch) {
  time_t t = time(nullptr);
  if (t > 1600000000L) {
    isEpoch = true;
    return (uint32_t)t;
  }
  isEpoch = false;
  return (uint32_t)(millis() / 1000UL);
}

static int findOrAllocMsSlot(const char* key, const char* name) {
  if (!msSlots || !key || !key[0]) return -1;
  int emptyIdx = -1;
  for (int i = 0; i < MS_MAX; i++) {
    if (msSlots[i].key[0] == '\0') {
      if (emptyIdx < 0) emptyIdx = i;
      continue;
    }
    if (strcmp(msSlots[i].key, key) == 0) {
      if (name && name[0]) strlcpy(msSlots[i].name, name, sizeof(msSlots[i].name));
      return i;
    }
  }
  if (emptyIdx >= 0) {
    memset(&msSlots[emptyIdx], 0, sizeof(MsSlot));
    strlcpy(msSlots[emptyIdx].key, key, sizeof(msSlots[emptyIdx].key));
    strlcpy(msSlots[emptyIdx].name, (name && name[0]) ? name : key, sizeof(msSlots[emptyIdx].name));
    return emptyIdx;
  }
  return -1;
}

static void recordMsPoint(const char* key, const char* name, float t, float h, float pHpa,
                          uint32_t ts, bool isEp) {
  int idx = findOrAllocMsSlot(key, name);
  if (idx < 0) return;
  MsSlot& sl = msSlots[idx];
  MsPt& pt = sl.pts[sl.head];
  pt.ts      = ts;
  pt.t10     = isfinite(t) ? (int16_t)constrain((int)lroundf(t * 10.0f), -900, 900) : INT16_MIN;
  pt.h10     = (isfinite(h) && h > 0.0f) ? (int16_t)constrain((int)lroundf(h * 10.0f), 0, 1000) : INT16_MIN;
  pt.pMm10   = (isfinite(pHpa) && pHpa > 300.0f) ? (int16_t)constrain((int)lroundf(pHpa * 0.750062f * 10.0f), 5000, 9000) : INT16_MIN;
  pt.isEpoch = isEp ? 1 : 0;
  pt.pad     = 0;
  sl.head    = (sl.head + 1) % MS_PTS;
  if (sl.count < MS_PTS) sl.count++;
  msDirty = true;
}

static void saveHistoryToFs() {
  bool ep = false;
  currentTimeSec(ep);
  if (!ep) return;
  if (!LittleFS.begin(false)) return;

  if (histDirty && histBuf) {
    File f = LittleFS.open(HIST_PATH, "w");
    if (f) {
      HistFileHdr hdr;
      hdr.magic = HIST_MAGIC;
      for (int m = 0; m < 3; m++) {
        hdr.head[m]  = histHead[m];
        hdr.count[m] = histCount[m];
      }
      f.write((const uint8_t*)&hdr, sizeof(hdr));
      f.write((const uint8_t*)histBuf, sizeof(HistPt) * 3 * HIST_N);
      f.close();
      histDirty = false;
    }
  }
  if (msDirty && msSlots) {
    File f = LittleFS.open(MS_PATH, "w");
    if (f) {
      MsFileHdr hdr = {MS_MAGIC, MS_MAX, {0, 0, 0}};
      f.write((const uint8_t*)&hdr, sizeof(hdr));
      f.write((const uint8_t*)msSlots, sizeof(MsSlot) * MS_MAX);
      f.close();
      msDirty = false;
    }
  }
  lastSaveMs = millis();
}

void uiHomeInit() {
  ensureHistBuf();
  if (!LittleFS.begin(false)) return;
  if (histBuf && LittleFS.exists(HIST_PATH)) {
    File f = LittleFS.open(HIST_PATH, "r");
    if (f) {
      HistFileHdr hdr{};
      if (f.read((uint8_t*)&hdr, sizeof(hdr)) == sizeof(hdr) && hdr.magic == HIST_MAGIC) {
        if (f.read((uint8_t*)histBuf, sizeof(HistPt) * 3 * HIST_N) == sizeof(HistPt) * 3 * HIST_N) {
          for (int m = 0; m < 3; m++) {
            histHead[m]  = hdr.head[m]  % HIST_N;
            histCount[m] = hdr.count[m] > HIST_N ? HIST_N : hdr.count[m];
          }
          Serial.printf("home_hist: загружено точек (%u / %u / %u)\n", histCount[0], histCount[1], histCount[2]);
        }
      }
      f.close();
    }
  }
  if (msSlots && LittleFS.exists(MS_PATH)) {
    File f = LittleFS.open(MS_PATH, "r");
    if (f) {
      MsFileHdr hdr{};
      if (f.read((uint8_t*)&hdr, sizeof(hdr)) == sizeof(hdr) && hdr.magic == MS_MAGIC && hdr.slots == MS_MAX) {
        if (f.read((uint8_t*)msSlots, sizeof(MsSlot) * MS_MAX) == sizeof(MsSlot) * MS_MAX) {
          for (int i = 0; i < MS_MAX; i++) {
            msSlots[i].head  %= MS_PTS;
            if (msSlots[i].count > MS_PTS) msSlots[i].count = MS_PTS;
            msSlots[i].key[23] = '\0';
            msSlots[i].name[23] = '\0';
          }
        }
      }
      f.close();
    }
  }
}

void uiHomeSampleTick() {
  ensureHistBuf();
  const uint32_t now = millis();
  bool isEp = false;
  uint32_t ts = currentTimeSec(isEp);

  // 1) Основной 5-минутный график (3 метрики)
  if (histBuf) {
    bool anyRecorded = (histCount[0] > 0 || histCount[1] > 0 || histCount[2] > 0);
    uint32_t iv = (lastSampleMs == 0) ? 15000UL : SAMPLE_INTERVAL_MS;
    if (lastSampleMs == 0 || (uint32_t)(now - lastSampleMs) >= iv) {
      bool gotAny = false;
      for (int m = 0; m < 3; m++) {
        float v = NAN;
        if (!homeValue(m, v)) continue;
        gotAny = true;
        HistPt& p = histBuf[m][histHead[m]];
        p.ts      = ts;
        p.v       = v;
        p.ok      = 1;
        p.isEpoch = isEp ? 1 : 0;
        p.pad     = 0;
        histHead[m] = (histHead[m] + 1) % HIST_N;
        if (histCount[m] < HIST_N) histCount[m]++;
        histDirty = true;
      }
      if (gotAny || anyRecorded) lastSampleMs = now ? now : 1;
    }
  }

  // 2) Многодатчиковая история для «Сравнение 24 ч» (каждые 15 мин, первая точка через 15 с)
  if (msSlots) {
    uint32_t msIv = (lastMsSampleMs == 0) ? 15000UL : MS_INTERVAL_MS;
    if (lastMsSampleMs == 0 || (uint32_t)(now - lastMsSampleMs) >= msIv) {
      bool gotAnyMs = false;
      int wCnt = wsensorsCount();
      for (int i = 0; i < wCnt && i < MS_MAX; i++) {
        String k, lbl;
        if (!wsensorsInfo(i, k, lbl)) continue;
        float rt = NAN, rh = NAN, rp = NAN; uint32_t age = 0;
        if (!wsensorsValues(i, rt, rh, rp, age)) continue;
        if (!isfinite(rt) && !isfinite(rh) && !isfinite(rp)) continue;
        recordMsPoint(k.c_str(), lbl.length() ? lbl.c_str() : k.c_str(), rt, rh, rp, ts, isEp);
        gotAnyMs = true;
      }
      if (detectedSensor != SensorType::NONE && sensorFresh()) {
        float h = (detectedSensor == SensorType::BMP280) ? NAN : homeHumidity;
        recordMsPoint("local_i2c", "Станция", homeTemp, h, homePressure, ts, isEp);
        gotAnyMs = true;
      }
      if (gotAnyMs || lastMsSampleMs != 0) lastMsSampleMs = now ? now : 1;
    }
  }

  if ((histDirty || msDirty) && (lastSaveMs == 0 || (uint32_t)(now - lastSaveMs) >= SAVE_INTERVAL_MS)) {
    saveHistoryToFs();
  }
}

static float displayVal(int m, float raw) {
  return (m == M_PRES) ? (raw * 0.750062f) : raw;
}

// ---------- карточка «Сводка» ----------
static void drawCard(int i) {
  const int x = CARD_X0 + i * (CARD_W + CARD_GAP);
  const bool sel = (i == metric);
  const uint16_t bg = sel ? C_CARDA : C_CARD;

  uiStyleCard(spr, x, CARD_Y, CARD_W, CARD_H, 16, sel ? C_METRIC[i] : 0, sel ? C_CARDA : 0);
  if (sel) spr.drawRoundRect(x + 1, CARD_Y + 1, CARD_W - 2, CARD_H - 2, 15, C_METRIC[i]);

  spr.fillRoundRect(x + 16, CARD_Y + 8, sel ? 64 : 36, 4, 2, sel ? C_METRIC[i] : C_LINE);
  drawMetricIcon(i, x + 16, CARD_Y + 20, sel ? C_METRIC[i] : C_DIM, bg);
  sfDraw(spr, SF12, METRIC_NAME[i], x + 48, CARD_Y + 27, sel ? C_TEXT : C_DIM, SF_TL);

  float v = NAN;
  if (!homeValue(i, v)) {
    sfDraw(spr, SF34, "--", x + 18, CARD_Y + 66, C_MUTE, SF_TL);
    sfDraw(spr, SF12, "нет датчика", x + 18, CARD_Y + 106, C_MUTE, SF_TL);
    return;
  }

  char buf[20];
  if (i == M_TEMP) {
    if (fabsf(v) < 0.05f) v = 0.0f;
    snprintf(buf, sizeof(buf), "%.1f°", (double)v);
    int w = sfDrawFit(spr, buf, x + 14, CARD_Y + 56, CARD_W - 48, C_METRIC[i], SF_TL, SF68, SF34, SF26);
    sfDraw(spr, SF20, "C", x + 16 + w, CARD_Y + 64, C_DIM, SF_TL);
  } else if (i == M_HUM) {
    snprintf(buf, sizeof(buf), "%d", (int)lroundf(v));
    int w = sfDrawFit(spr, buf, x + 14, CARD_Y + 56, CARD_W - 60, C_METRIC[i], SF_TL, SF68, SF34, SF26);
    sfDraw(spr, SF26, "%", x + 20 + w, CARD_Y + 82, C_DIM, SF_TL);
  } else {
    snprintf(buf, sizeof(buf), "%d", (int)lroundf(v * 0.750062f));
    int w = sfDrawFit(spr, buf, x + 14, CARD_Y + 56, CARD_W - 68, C_METRIC[i], SF_TL, SF68, SF34, SF26);
    sfDraw(spr, SF15, "мм", x + 18 + w, CARD_Y + 88, C_DIM, SF_TL);
  }
}

// ---------- график «Сводка» ----------
static void drawGraph() {
  const int hrs = PERIOD_HOURS[periodIdx];
  uiStyleCard(spr, 24, GR_BOX_Y, 752, GR_BOX_H, 16);

  char title[64];
  const char* unit = (metric == M_TEMP) ? "°C" : (metric == M_HUM) ? "%" : "мм рт.ст.";
  snprintf(title, sizeof(title), "%s (%s) — %d ч", METRIC_NAME[metric], unit, hrs);
  sfDraw(spr, SF15, title, 40, GR_BOX_Y + 11, C_TEXT, SF_TL);

  for (int p = 0; p < PERIOD_COUNT; p++) {
    int bx = 562 + p * 50;
    bool act = (p == periodIdx);
    spr.fillRoundRect(bx, GR_BOX_Y + 8, 44, 24, 12, act ? C_METRIC[metric] : RGB16(24, 34, 52));
    char pb[10]; snprintf(pb, sizeof(pb), "%dч", PERIOD_HOURS[p]);
    sfDraw(spr, SF12, pb, bx + 22, GR_BOX_Y + 20, act ? RGB16(10, 14, 22) : C_DIM, SF_MC);
  }

  for (int g = 0; g <= 3; g++) {
    const int y = GR_Y + g * GR_H / 3;
    spr.drawFastHLine(GR_X, y, GR_W - 14, RGB16(28, 38, 56));
  }

  const int gW = GR_W - 14;
  char xl[16];
  snprintf(xl, sizeof(xl), "-%d ч", hrs);
  sfDraw(spr, SF12, xl, GR_X, GR_Y + GR_H + 10, C_MUTE, SF_TL);
  snprintf(xl, sizeof(xl), "-%d ч", hrs * 2 / 3);
  sfDraw(spr, SF12, xl, GR_X + gW / 3, GR_Y + GR_H + 10, C_MUTE, SF_TC);
  snprintf(xl, sizeof(xl), "-%d ч", hrs / 3);
  sfDraw(spr, SF12, xl, GR_X + 2 * gW / 3, GR_Y + GR_H + 10, C_MUTE, SF_TC);
  sfDraw(spr, SF12, "сейчас", GR_X + gW, GR_Y + GR_H + 10, C_DIM, SF_TR);

  ensureHistBuf();
  if (!histBuf || !g_grXs || !g_grYs) return;
  const int m = metric;
  const int cnt = histCount[m];
  bool nowEp = false;
  const uint32_t nowSec = currentTimeSec(nowEp);
  const uint32_t spanSec = (uint32_t)hrs * 3600UL;

  int* xs = g_grXs;
  int* ys = g_grYs;
  float rawMin = 1e9f, rawMax = -1e9f;
  int used = 0;

  for (int i = cnt - 1; i >= 0; i--) {
    const int idx = (histHead[m] - 1 - i + HIST_N * 2) % HIST_N;
    const HistPt& p = histBuf[m][idx];
    if (!p.ok || (p.isEpoch != 0) != nowEp || p.ts == 0 || p.ts > nowSec) continue;
    if ((nowSec - p.ts) > spanSec) continue;
    const float dv = displayVal(m, p.v);
    if (dv < rawMin) rawMin = dv;
    if (dv > rawMax) rawMax = dv;
    used++;
  }

  if (used < 2) {
    sfDraw(spr, SF15, "Накопление истории (шаг 5 мин)...", GR_X + gW / 2, GR_Y + GR_H / 2, C_DIM, SF_MC);
    return;
  }

  char mmb[40];
  if (m == M_TEMP) snprintf(mmb, sizeof(mmb), "мин %.1f° · макс %.1f°", (double)rawMin, (double)rawMax);
  else             snprintf(mmb, sizeof(mmb), "мин %d · макс %d", (int)lroundf(rawMin), (int)lroundf(rawMax));
  sfDraw(spr, SF12, mmb, 550, GR_BOX_Y + 13, C_DIM, SF_TR);

  float lo = rawMin, hi = rawMax;
  const float minSpan = (m == M_TEMP) ? 1.0f : 2.0f;
  if (hi - lo < minSpan) {
    float mid = (hi + lo) * 0.5f;
    lo = mid - minSpan * 0.5f;
    hi = mid + minSpan * 0.5f;
  }

  char vb[16];
  if (m == M_TEMP) {
    snprintf(vb, sizeof(vb), "%.1f", (double)hi);
    sfDraw(spr, SF12, vb, GR_X - 8, GR_Y, C_DIM, SF_MR);
    snprintf(vb, sizeof(vb), "%.1f", (double)((hi + lo) * 0.5f));
    sfDraw(spr, SF12, vb, GR_X - 8, GR_Y + GR_H / 2, C_MUTE, SF_MR);
    snprintf(vb, sizeof(vb), "%.1f", (double)lo);
    sfDraw(spr, SF12, vb, GR_X - 8, GR_Y + GR_H, C_DIM, SF_MR);
  } else {
    snprintf(vb, sizeof(vb), "%d", (int)lroundf(hi));
    sfDraw(spr, SF12, vb, GR_X - 8, GR_Y, C_DIM, SF_MR);
    snprintf(vb, sizeof(vb), "%d", (int)lroundf((hi + lo) * 0.5f));
    sfDraw(spr, SF12, vb, GR_X - 8, GR_Y + GR_H / 2, C_MUTE, SF_MR);
    snprintf(vb, sizeof(vb), "%d", (int)lroundf(lo));
    sfDraw(spr, SF12, vb, GR_X - 8, GR_Y + GR_H, C_DIM, SF_MR);
  }

  int nPts = 0;
  for (int i = cnt - 1; i >= 0 && nPts < HIST_N; i--) {
    const int idx = (histHead[m] - 1 - i + HIST_N * 2) % HIST_N;
    const HistPt& p = histBuf[m][idx];
    if (!p.ok || (p.isEpoch != 0) != nowEp || p.ts == 0 || p.ts > nowSec) continue;
    const uint32_t ago = nowSec - p.ts;
    if (ago > spanSec) continue;
    const float dv = displayVal(m, p.v);
    xs[nPts] = GR_X + gW - (int)((uint64_t)ago * (uint64_t)gW / spanSec);
    ys[nPts] = GR_Y + GR_H - (int)((dv - lo) / (hi - lo) * (float)GR_H);
    nPts++;
  }

  if (nPts >= 2) {
    sfFillAreaUnderCurve(spr, xs, ys, nPts, GR_Y + GR_H, C_METRIC[m], 78);
    for (int i = 1; i < nPts; i++) {
      spr.drawLine(xs[i - 1], ys[i - 1] - 1, xs[i], ys[i] - 1, C_METRIC[m]);
      spr.drawLine(xs[i - 1], ys[i - 1],     xs[i], ys[i],     C_METRIC[m]);
      spr.drawLine(xs[i - 1], ys[i - 1] + 1, xs[i], ys[i] + 1, C_METRIC[m]);
    }
    sfFillAlphaCircle(spr, xs[nPts - 1], ys[nPts - 1], 8, C_METRIC[m], 95);
    spr.fillCircle(xs[nPts - 1], ys[nPts - 1], 4, TFT_WHITE);
  }
}

// ---------- помощник получения живых датчиков для экрана «Сравнение 24 ч» ----------
struct LiveSensInfo {
  char  key[24];
  char  name[24];
  float t;
  float h;
  float pMm;
  int   histSlot; // -1 если ещё нет в msSlots
};

static int collectLiveSensors(LiveSensInfo out[MS_MAX]) {
  int n = 0;
  int wCnt = wsensorsCount();
  for (int i = 0; i < wCnt && n < MS_MAX; i++) {
    String k, lbl;
    if (!wsensorsInfo(i, k, lbl)) continue;
    float rt = NAN, rh = NAN, rp = NAN; uint32_t age = 0;
    bool ok = wsensorsValues(i, rt, rh, rp, age);
    strlcpy(out[n].key, k.c_str(), sizeof(out[n].key));
    strlcpy(out[n].name, lbl.length() ? lbl.c_str() : k.c_str(), sizeof(out[n].name));
    out[n].t   = ok ? rt : NAN;
    out[n].h   = (ok && isfinite(rh) && rh > 0.0f) ? rh : NAN;
    out[n].pMm = (ok && isfinite(rp) && rp > 300.0f) ? (rp * 0.750062f) : NAN;
    out[n].histSlot = -1;
    if (msSlots) {
      for (int s = 0; s < MS_MAX; s++) {
        if (msSlots[s].key[0] && strcmp(msSlots[s].key, out[n].key) == 0) { out[n].histSlot = s; break; }
      }
    }
    n++;
  }
  if (detectedSensor != SensorType::NONE && sensorFresh() && n < MS_MAX) {
    strlcpy(out[n].key, "local_i2c", sizeof(out[n].key));
    strlcpy(out[n].name, "Станция", sizeof(out[n].name));
    out[n].t   = homeTemp;
    out[n].h   = (detectedSensor == SensorType::BMP280) ? NAN : homeHumidity;
    out[n].pMm = isfinite(homePressure) ? (homePressure * 0.750062f) : NAN;
    out[n].histSlot = -1;
    if (msSlots) {
      for (int s = 0; s < MS_MAX; s++) {
        if (msSlots[s].key[0] && strcmp(msSlots[s].key, "local_i2c") == 0) { out[n].histSlot = s; break; }
      }
    }
    n++;
  }
  return n;
}

static bool extractMsVal(const MsPt& pt, int m, float& out) {
  int16_t raw = (m == M_TEMP) ? pt.t10 : (m == M_HUM) ? pt.h10 : pt.pMm10;
  if (raw == INT16_MIN) return false;
  out = (float)raw * 0.1f;
  return true;
}

static void drawCompareScreen() {
  uiStyleHeader(spr, "Сравнение датчиков", "< назад", ST_CYAN);

  // Верхняя панель управления (y=66..98)
  for (int i = 0; i < 3; i++) {
    int bx = 24 + i * 98;
    uiStyleBtn(spr, bx, 66, 92, 32, 12, i == metric, C_METRIC[i]);
    sfDraw(spr, SF12, METRIC_SHORT[i], bx + 46, 82, i == metric ? RGB16(10, 14, 22) : C_TEXT, SF_MC);
  }
  for (int p = 0; p < PERIOD_COUNT; p++) {
    int bx = 332 + p * 50;
    bool act = (p == periodIdx);
    uiStyleBtn(spr, bx, 66, 44, 32, 12, act, ST_CYAN);
    char pb[8]; snprintf(pb, sizeof(pb), "%dч", PERIOD_HOURS[p]);
    sfDraw(spr, SF12, pb, bx + 22, 82, act ? RGB16(10, 14, 22) : C_DIM, SF_MC);
  }
  // Кнопка возврата в «Сводку»
  uiStyleBtn(spr, 636, 66, 140, 32, 14, false, ST_GOLD);
  sfDraw(spr, SF12, "< Сводка дома", 706, 82, ST_GOLD, SF_MC);

  // Карточка сравнительного графика (x=24..776, y=106..356)
  uiStyleCard(spr, 24, 106, 752, 250, 16);

  char adv[96]; uint16_t advCol = C_DIM;
  buildComfortAdvice(adv, sizeof(adv), advCol);
  sfDrawFit(spr, adv, 40, 118, 560, advCol, SF_TL, SF12, SF12, SF12);
  char pTitle[24];
  snprintf(pTitle, sizeof(pTitle), "Период: %d ч", PERIOD_HOURS[periodIdx]);
  sfDraw(spr, SF12, pTitle, 760, 118, C_DIM, SF_TR);

  // Сетка
  for (int g = 0; g <= 3; g++) {
    int y = CMP_Y + g * CMP_H / 3;
    spr.drawFastHLine(CMP_X, y, CMP_W, RGB16(28, 38, 56));
  }
  const int hrs = PERIOD_HOURS[periodIdx];
  char xl[16];
  snprintf(xl, sizeof(xl), "-%d ч", hrs);
  sfDraw(spr, SF12, xl, CMP_X, CMP_Y + CMP_H + 10, C_MUTE, SF_TL);
  snprintf(xl, sizeof(xl), "-%d ч", hrs * 2 / 3);
  sfDraw(spr, SF12, xl, CMP_X + CMP_W / 3, CMP_Y + CMP_H + 10, C_MUTE, SF_TC);
  snprintf(xl, sizeof(xl), "-%d ч", hrs / 3);
  sfDraw(spr, SF12, xl, CMP_X + 2 * CMP_W / 3, CMP_Y + CMP_H + 10, C_MUTE, SF_TC);
  sfDraw(spr, SF12, "сейчас", CMP_X + CMP_W, CMP_Y + CMP_H + 10, C_DIM, SF_TR);

  LiveSensInfo sens[MS_MAX];
  int nSens = collectLiveSensors(sens);

  bool nowEp = false;
  const uint32_t nowSec  = currentTimeSec(nowEp);
  const uint32_t spanSec = (uint32_t)hrs * 3600UL;

  // Первый проход: вычисляем общий min/max по всем выбранным датчикам
  float rawMin = 1e9f, rawMax = -1e9f;
  int totalPts = 0;
  for (int s = 0; s < nSens; s++) {
    if (!(s_sensMask & (1U << s))) continue;
    float curV = (metric == M_TEMP) ? sens[s].t : (metric == M_HUM) ? sens[s].h : sens[s].pMm;
    if (isfinite(curV)) {
      if (curV < rawMin) rawMin = curV;
      if (curV > rawMax) rawMax = curV;
      totalPts++;
    }
    int hs = sens[s].histSlot;
    if (hs >= 0 && msSlots) {
      const MsSlot& sl = msSlots[hs];
      for (int i = (int)sl.count - 1; i >= 0; i--) {
        int idx = ((int)sl.head - 1 - i + MS_PTS * 2) % MS_PTS;
        const MsPt& pt = sl.pts[idx];
        if ((pt.isEpoch != 0) != nowEp || pt.ts == 0 || pt.ts > nowSec || (nowSec - pt.ts) > spanSec) continue;
        float dv = 0;
        if (!extractMsVal(pt, metric, dv)) continue;
        if (dv < rawMin) rawMin = dv;
        if (dv > rawMax) rawMax = dv;
        totalPts++;
      }
    }
  }

  if (nSens == 0) {
    sfDraw(spr, SF15, "Нет активных датчиков (настройте в /settings/sensors)",
           CMP_X + CMP_W / 2, CMP_Y + CMP_H / 2, C_DIM, SF_MC);
  } else if (totalPts == 0) {
    sfDraw(spr, SF15, "У выбранных датчиков нет этого показателя",
           CMP_X + CMP_W / 2, CMP_Y + CMP_H / 2, C_DIM, SF_MC);
  } else {
    float lo = rawMin, hi = rawMax;
    const float minSpan = (metric == M_TEMP) ? 2.0f : 4.0f;
    if (hi - lo < minSpan) {
      float mid = (hi + lo) * 0.5f;
      lo = mid - minSpan * 0.5f;
      hi = mid + minSpan * 0.5f;
    }

    char vb[16];
    if (metric == M_TEMP) {
      snprintf(vb, sizeof(vb), "%.1f", (double)hi);
      sfDraw(spr, SF12, vb, CMP_X - 8, CMP_Y, C_DIM, SF_MR);
      snprintf(vb, sizeof(vb), "%.1f", (double)((hi + lo) * 0.5f));
      sfDraw(spr, SF12, vb, CMP_X - 8, CMP_Y + CMP_H / 2, C_MUTE, SF_MR);
      snprintf(vb, sizeof(vb), "%.1f", (double)lo);
      sfDraw(spr, SF12, vb, CMP_X - 8, CMP_Y + CMP_H, C_DIM, SF_MR);
    } else {
      snprintf(vb, sizeof(vb), "%d", (int)lroundf(hi));
      sfDraw(spr, SF12, vb, CMP_X - 8, CMP_Y, C_DIM, SF_MR);
      snprintf(vb, sizeof(vb), "%d", (int)lroundf((hi + lo) * 0.5f));
      sfDraw(spr, SF12, vb, CMP_X - 8, CMP_Y + CMP_H / 2, C_MUTE, SF_MR);
      snprintf(vb, sizeof(vb), "%d", (int)lroundf(lo));
      sfDraw(spr, SF12, vb, CMP_X - 8, CMP_Y + CMP_H, C_DIM, SF_MR);
    }

    // Второй проход: рисуем цветные кривые каждого выбранного датчика
    int maxCurvePts = 0;
    for (int s = 0; s < nSens; s++) {
      if (!(s_sensMask & (1U << s))) continue;
      uint16_t col = C_SENS[s % 6];
      int nPts = 0;
      int hs = sens[s].histSlot;
      if (hs >= 0 && msSlots && g_grXs && g_grYs) {
        const MsSlot& sl = msSlots[hs];
        for (int i = (int)sl.count - 1; i >= 0 && nPts < MS_PTS; i--) {
          int idx = ((int)sl.head - 1 - i + MS_PTS * 2) % MS_PTS;
          const MsPt& pt = sl.pts[idx];
          if ((pt.isEpoch != 0) != nowEp || pt.ts == 0 || pt.ts > nowSec) continue;
          uint32_t ago = nowSec - pt.ts;
          if (ago > spanSec) continue;
          float dv = 0;
          if (!extractMsVal(pt, metric, dv)) continue;
          g_grXs[nPts] = CMP_X + CMP_W - (int)((uint64_t)ago * (uint64_t)CMP_W / spanSec);
          g_grYs[nPts] = CMP_Y + CMP_H - (int)((dv - lo) / (hi - lo) * (float)CMP_H);
          nPts++;
        }
      }
      // Добавляем текущую живую точку справа
      float curV = (metric == M_TEMP) ? sens[s].t : (metric == M_HUM) ? sens[s].h : sens[s].pMm;
      if (isfinite(curV) && g_grXs && g_grYs && nPts < MS_PTS + 2) {
        int cy = CMP_Y + CMP_H - (int)((curV - lo) / (hi - lo) * (float)CMP_H);
        if (nPts == 0 || g_grXs[nPts - 1] < CMP_X + CMP_W - 2) {
          g_grXs[nPts] = CMP_X + CMP_W;
          g_grYs[nPts] = cy;
          nPts++;
        }
      }
      if (nPts > maxCurvePts) maxCurvePts = nPts;
      if (nPts >= 2) {
        for (int i = 1; i < nPts; i++) {
          spr.drawLine(g_grXs[i - 1], g_grYs[i - 1] - 1, g_grXs[i], g_grYs[i] - 1, col);
          spr.drawLine(g_grXs[i - 1], g_grYs[i - 1],     g_grXs[i], g_grYs[i],     col);
          spr.drawLine(g_grXs[i - 1], g_grYs[i - 1] + 1, g_grXs[i], g_grYs[i] + 1, col);
        }
      }
      if (nPts >= 1) {
        int lx = g_grXs[nPts - 1], ly = g_grYs[nPts - 1];
        sfFillAlphaCircle(spr, lx, ly, 7, col, 95);
        spr.fillCircle(lx, ly, 4, col);
        spr.fillCircle(lx, ly, 2, TFT_WHITE);
      }
    }
    if (maxCurvePts < 2) {
      sfDraw(spr, SF12, "История датчиков накапливается (шаг 15 мин, справа — текущие точки)",
             CMP_X + CMP_W / 2, CMP_Y + CMP_H / 2, C_DIM, SF_MC);
    }
  }

  // Нижние интерактивные чипы датчиков (2 ряда × 3 чипа, y=364..446)
  const int chipW = 244, chipH = 38, chipGapX = 10, chipGapY = 8;
  for (int s = 0; s < nSens && s < MS_MAX; s++) {
    int colIdx = s % 3, rowIdx = s / 3;
    int cx = 24 + colIdx * (chipW + chipGapX);
    int cy = 364 + rowIdx * (chipH + chipGapY);
    bool on = (s_sensMask & (1U << s)) != 0;
    uint16_t col = C_SENS[s % 6];

    uiStyleCard(spr, cx, cy, chipW, chipH, 12, on ? col : 0, on ? RGB16(18, 28, 46) : RGB16(10, 15, 24));
    if (on) spr.fillCircle(cx + 15, cy + chipH / 2, 5, col);
    else    spr.drawCircle(cx + 15, cy + chipH / 2, 5, C_MUTE);

    char valB[24] = "--";
    if (metric == M_TEMP && isfinite(sens[s].t))       snprintf(valB, sizeof(valB), "%+.1f°", (double)sens[s].t);
    else if (metric == M_HUM && isfinite(sens[s].h))   snprintf(valB, sizeof(valB), "%d%%", (int)lroundf(sens[s].h));
    else if (metric == M_PRES && isfinite(sens[s].pMm)) snprintf(valB, sizeof(valB), "%d мм", (int)lroundf(sens[s].pMm));

    int vw = sfDraw(spr, SF15, valB, cx + chipW - 10, cy + chipH / 2, on ? col : C_MUTE, SF_MR);
    int nmMax = chipW - 44 - vw;
    if (nmMax > 24) {
      spr.setClipRect(cx + 26, cy + 4, nmMax, chipH - 8);
      sfDrawFit(spr, sens[s].name, cx + 28, cy + chipH / 2, nmMax,
                on ? C_TEXT : C_MUTE, SF_ML, SF15, SF12, SF12);
      spr.clearClipRect();
    }
  }

  sfDraw(spr, SF12, "Нажмите на карточку датчика — включить/скрыть линию на графике",
         400, 456, C_MUTE, SF_TC);
}

// ---------- экран ----------
static void drawAll() {
  if (!sprReady) return;
  if (s_compareMode) {
    drawCompareScreen();
  } else {
    uiStyleHeader(spr, "Микроклимат дома", "< назад", ST_GOLD);
    for (int i = 0; i < 3; i++) drawCard(i);

    // Полоса «Точка росы + Совет» и кнопка «Сравнить датчики»
    char adv[96]; uint16_t advCol = C_DIM;
    buildComfortAdvice(adv, sizeof(adv), advCol);
    uiStyleCard(spr, 24, ADV_Y, 536, ADV_H, 12, advCol, 0);
    spr.fillCircle(38, ADV_Y + ADV_H / 2, 4, advCol);
    sfDrawFit(spr, adv, 50, ADV_Y + ADV_H / 2, 500, advCol, SF_ML, SF15, SF12, SF12);

    uiStyleBtn(spr, 572, ADV_Y, 204, ADV_H, 12, true, ST_CYAN);
    sfDraw(spr, SF12, "Сравнить датчики >", 674, ADV_Y + ADV_H / 2, RGB16(6, 12, 22), SF_MC);

    drawGraph();

    sfDraw(spr, SF12, "Касание карточки — показатель  •  графика — период (3/6/12/24 ч)  •  Свайп — экраны",
           400, 456, C_MUTE, SF_TC);
  }
  sfNavToastDrawSprite(spr);
  gfxPushSpriteDiff(spr);
  lastDraw = millis();
}

static uint32_t lastHomeSig = 0;

static uint32_t calcHomeSig() {
  uint32_t h = 2166136261UL;
  auto mix = [&](uint32_t v) { h ^= v; h *= 16777619UL; };
  mix(uiStyleSig());
  tm t;
  mix(localTimeNow(&t) ? (uint32_t)(t.tm_hour * 60 + t.tm_min) : 0xFFFFU);
  mix((uint32_t)metric);
  mix((uint32_t)periodIdx);
  mix(s_compareMode ? 1U : 0U);
  mix(s_sensMask);
  mix(sfNavToastActive() ? 1U : 0U);
  for (int m = 0; m < 3; m++) {
    float v = NAN;
    if (homeValue(m, v)) mix((uint32_t)lroundf(v * 10.0f));
    else                 mix(0x7FFF0000UL + (uint32_t)m);
    mix(histCount[m]);
  }
  mix((uint32_t)wsensorsCount());
  return h;
}

void uiHomeOpen() {
  if (!sprReady) {
    spr.setPsram(true);
    spr.setColorDepth(16);
    sprReady = spr.createSprite(800, 480);
    if (!sprReady) return;
  }
  lastHomeSig = calcHomeSig();
  drawAll();
}

void uiHomeTick(const tm*) {
  if (!sprReady) return;
  if (millis() - lastDraw < 1000) return;
  uint32_t sig = calcHomeSig();
  if (sig != lastHomeSig) {
    lastHomeSig = sig;
    drawAll();
  }
}

bool uiHomeTouch(int x, int y) {
  if (!sprReady) return true;
  if (y < 62) return true;

  if (s_compareMode) {
    // Верхние кнопки (y=62..102)
    if (y >= 62 && y <= 104) {
      if (x >= 630 && x <= 780) { s_compareMode = false; drawAll(); return false; }
      for (int i = 0; i < 3; i++) {
        int bx = 24 + i * 98;
        if (x >= bx && x <= bx + 92) { metric = i; drawAll(); return false; }
      }
      for (int p = 0; p < PERIOD_COUNT; p++) {
        int bx = 332 + p * 50;
        if (x >= bx && x <= bx + 44) { periodIdx = p; drawAll(); return false; }
      }
    }
    // Чипы датчиков (y=360..452)
    if (y >= 360 && y <= 454) {
      int colIdx = (x - 24) / 254;
      int rowIdx = (y - 364) / 46;
      if (colIdx >= 0 && colIdx < 3 && rowIdx >= 0 && rowIdx < 2) {
        int s = rowIdx * 3 + colIdx;
        if (s >= 0 && s < MS_MAX) {
          uint8_t nextMask = s_sensMask ^ (uint8_t)(1U << s);
          if (nextMask == 0) nextMask = 0x3F; // если сняли последний — вернуть все
          s_sensMask = nextMask;
          drawAll();
          return false;
        }
      }
    } else if (y >= 106 && y <= 356) {
      periodIdx = (periodIdx + 1) % PERIOD_COUNT;
      drawAll();
      return false;
    }
    return false;
  }

  // Режим «Сводка»
  if (y >= CARD_Y && y < CARD_Y + CARD_H) {
    for (int i = 0; i < 3; i++) {
      const int cx = CARD_X0 + i * (CARD_W + CARD_GAP);
      if (x >= cx && x < cx + CARD_W) { metric = i; drawAll(); return false; }
    }
  } else if (y >= ADV_Y - 4 && y <= ADV_Y + ADV_H + 4 && x >= 564) {
    s_compareMode = true;
    drawAll();
    return false;
  } else if (y >= GR_BOX_Y && y <= GR_BOX_Y + 38 && x >= 556 && x <= 770) {
    int idx = (x - 562) / 50;
    if (idx >= 0 && idx < PERIOD_COUNT) {
      periodIdx = idx;
      drawAll();
      return false;
    }
  } else if (y >= GR_BOX_Y) {
    periodIdx = (periodIdx + 1) % PERIOD_COUNT;
    drawAll();
    return false;
  }
  return false;
}

void uiHomeClose() {
  if (sprReady) {
    spr.deleteSprite();
    sprReady = false;
  }
}

String uiHomeHistoryJson(int m, int hours) {
  if (m < 0 || m > 2) m = 0;
  if (hours < 1) hours = 1;
  if (hours > 24) hours = 24;
  ensureHistBuf();

  static const char* const UNIT[3] = {"°C", "%", "мм"};
  static const char* const NAME[3] = {"Температура", "Влажность", "Давление"};

  String out;
  out.reserve(2400);
  out += "{\"metric\":"; out += m;
  out += ",\"hours\":"; out += hours;
  out += ",\"unit\":\""; out += UNIT[m];
  out += "\",\"name\":\""; out += NAME[m];
  out += "\",\"cur\":";
  float curRaw = NAN;
  if (homeValue(m, curRaw)) {
    char cb[16];
    snprintf(cb, sizeof(cb), "%.1f", (double)displayVal(m, curRaw));
    out += cb;
  } else {
    out += "null";
  }

  out += ",\"points\":[";
  if (histBuf) {
    const uint16_t cnt  = histCount[m] <= HIST_N ? histCount[m] : HIST_N;
    const uint16_t head = histHead[m] % HIST_N;
    bool nowEp = false;
    const uint32_t nowSec  = currentTimeSec(nowEp);
    const uint32_t spanSec = (uint32_t)hours * 3600UL;
    bool first = true;
    for (int i = (int)cnt - 1; i >= 0; i--) {
      const int idx = ((int)head - 1 - i + HIST_N * 2) % HIST_N;
      const HistPt& p = histBuf[m][idx];
      if (!p.ok || (p.isEpoch != 0) != nowEp || p.ts == 0 || p.ts > nowSec) continue;
      if ((nowSec - p.ts) > spanSec) continue;
      const float dv = displayVal(m, p.v);
      if (!isfinite(dv)) continue;
      char pb[32];
      snprintf(pb, sizeof(pb), "%s[%lu,%.1f]", first ? "" : ",", (unsigned long)p.ts, (double)dv);
      out += pb;
      first = false;
    }
  }
  out += "]}";
  return out;
}
