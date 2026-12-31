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
#include <string.h>
#include <time.h>

// Экран «Дома»: три карточки показателей (температура, влажность, давление),
// источник по каждому задаётся в веб-интерфейсе, ниже — плавный график за 3/6/12/24 часа.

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

// ---------- состояние ----------
static LGFX_Sprite spr(&gfx);
static bool        sprReady = false;
static uint32_t    lastDraw = 0;

enum { M_TEMP = 0, M_HUM = 1, M_PRES = 2 };
static int metric = M_TEMP;

static const char* METRIC_NAME[3]  = {"ТЕМПЕРАТУРА", "ВЛАЖНОСТЬ", "ДАВЛЕНИЕ"};
static const int   PERIOD_COUNT    = 4;
static const int   PERIOD_HOURS[4] = {3, 6, 12, 24};
static int periodIdx = 2;  // 12 ч по умолчанию

// ---------- геометрия ----------
static const int CARD_Y = 74, CARD_H = 148, CARD_W = 240, CARD_GAP = 16, CARD_X0 = 24;
static const int GR_X = 68, GR_Y = 278, GR_W = 706, GR_H = 132;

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

// ---------- карточка ----------
static void drawCard(int i) {
  const int x = CARD_X0 + i * (CARD_W + CARD_GAP);
  const bool sel = (i == metric);
  const uint16_t bg = sel ? C_CARDA : C_CARD;

  uiStyleCard(spr, x, CARD_Y, CARD_W, CARD_H, 16, sel ? C_METRIC[i] : 0, sel ? C_CARDA : 0);
  if (sel) spr.drawRoundRect(x + 1, CARD_Y + 1, CARD_W - 2, CARD_H - 2, 15, C_METRIC[i]);

  // Акцентная полоска сверху
  spr.fillRoundRect(x + 16, CARD_Y + 10, sel ? 64 : 36, 4, 2, sel ? C_METRIC[i] : C_LINE);

  drawMetricIcon(i, x + 16, CARD_Y + 24, sel ? C_METRIC[i] : C_DIM, bg);
  sfDraw(spr, SF12, METRIC_NAME[i], x + 48, CARD_Y + 32, sel ? C_TEXT : C_DIM, SF_TL);

  float v = NAN;
  if (!homeValue(i, v)) {
    sfDraw(spr, SF34, "--", x + 18, CARD_Y + 78, C_MUTE, SF_TL);
    sfDraw(spr, SF12, "нет датчика", x + 18, CARD_Y + 120, C_MUTE, SF_TL);
    return;
  }

  char buf[20];
  if (i == M_TEMP) {
    if (fabsf(v) < 0.05f) v = 0.0f;
    snprintf(buf, sizeof(buf), "%.1f°", (double)v);
    int w = sfDrawFit(spr, buf, x + 14, CARD_Y + 68, CARD_W - 48, C_METRIC[i], SF_TL, SF68, SF34, SF26);
    sfDraw(spr, SF20, "C", x + 16 + w, CARD_Y + 76, C_DIM, SF_TL);
  } else if (i == M_HUM) {
    snprintf(buf, sizeof(buf), "%d", (int)lroundf(v));
    int w = sfDrawFit(spr, buf, x + 14, CARD_Y + 68, CARD_W - 60, C_METRIC[i], SF_TL, SF68, SF34, SF26);
    sfDraw(spr, SF26, "%", x + 20 + w, CARD_Y + 94, C_DIM, SF_TL);
  } else {
    snprintf(buf, sizeof(buf), "%d", (int)lroundf(v * 0.750062f));
    int w = sfDrawFit(spr, buf, x + 14, CARD_Y + 68, CARD_W - 68, C_METRIC[i], SF_TL, SF68, SF34, SF26);
    sfDraw(spr, SF15, "мм", x + 18 + w, CARD_Y + 100, C_DIM, SF_TL);
  }
}

// ---------- история показаний (24 ч по 5 минут, хранится и на LittleFS) ----------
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

// Буфер истории 24ч в PSRAM (освобождает ~10.4 КБ внутренней DRAM под TLS!)
static HistPt (*histBuf)[HIST_N] = nullptr;
static int*     g_grXs = nullptr;
static int*     g_grYs = nullptr;
static uint16_t histHead[3]  = {0, 0, 0};
static uint16_t histCount[3] = {0, 0, 0};
static uint32_t lastSampleMs = 0;
static uint32_t lastSaveMs   = 0;
static bool     histDirty    = false;

static void ensureHistBuf() {
  if (!histBuf) {
    histBuf = (HistPt (*)[HIST_N])heap_caps_calloc(3 * HIST_N, sizeof(HistPt), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!histBuf) histBuf = (HistPt (*)[HIST_N])calloc(3 * HIST_N, sizeof(HistPt));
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

static void saveHistoryToFs() {
  if (!histDirty || !histBuf) return;
  bool ep = false;
  currentTimeSec(ep);
  if (!ep) return;
  if (!LittleFS.begin(false)) return;
  File f = LittleFS.open(HIST_PATH, "w");
  if (!f) return;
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
  lastSaveMs = millis();
}

void uiHomeInit() {
  ensureHistBuf();
  if (!histBuf) return;
  if (!LittleFS.begin(false)) return;
  if (!LittleFS.exists(HIST_PATH)) return;
  File f = LittleFS.open(HIST_PATH, "r");
  if (!f) return;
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

void uiHomeSampleTick() {
  ensureHistBuf();
  if (!histBuf) return;
  const uint32_t now = millis();
  bool anyRecorded = (histCount[0] > 0 || histCount[1] > 0 || histCount[2] > 0);
  uint32_t iv = (lastSampleMs == 0) ? 15000UL : SAMPLE_INTERVAL_MS;
  if (lastSampleMs != 0 && (uint32_t)(now - lastSampleMs) < iv) {
    if (histDirty && (uint32_t)(now - lastSaveMs) >= SAVE_INTERVAL_MS) saveHistoryToFs();
    return;
  }

  bool isEp = false;
  uint32_t ts = currentTimeSec(isEp);
  bool gotAny = false;
  for (int m = 0; m < 3; m++) {
    float v = NAN;
    const bool ok = homeValue(m, v);
    if (!ok) continue;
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

  if (histDirty && (lastSaveMs == 0 || (uint32_t)(now - lastSaveMs) >= SAVE_INTERVAL_MS)) {
    saveHistoryToFs();
  }
}

static float displayVal(int m, float raw) {
  return (m == M_PRES) ? (raw * 0.750062f) : raw;
}

// ---------- график ----------
static void drawGraph() {
  const int hrs = PERIOD_HOURS[periodIdx];

  // Карточка контейнера графика
  uiStyleCard(spr, 24, 236, 752, 206, 16);

  char title[64];
  const char* unit = (metric == M_TEMP) ? "°C" : (metric == M_HUM) ? "%" : "мм рт.ст.";
  snprintf(title, sizeof(title), "%s (%s) — %d ч", METRIC_NAME[metric], unit, hrs);
  sfDraw(spr, SF15, title, 40, 248, C_TEXT, SF_TL);

  // Пилюли выбора периода справа вверху карточки графика
  for (int p = 0; p < PERIOD_COUNT; p++) {
    int bx = 562 + p * 50;
    bool act = (p == periodIdx);
    spr.fillRoundRect(bx, 244, 44, 24, 12, act ? C_METRIC[metric] : RGB16(24, 34, 52));
    char pb[10]; snprintf(pb, sizeof(pb), "%dч", PERIOD_HOURS[p]);
    sfDraw(spr, SF12, pb, bx + 22, 256, act ? RGB16(10, 14, 22) : C_DIM, SF_MC);
  }

  // Линии сетки
  for (int g = 0; g <= 3; g++) {
    const int y = GR_Y + g * GR_H / 3;
    spr.drawFastHLine(GR_X, y, GR_W - 14, RGB16(28, 38, 56));
  }

  const int gW = GR_W - 14;
  // Подписи оси X
  char xl[16];
  snprintf(xl, sizeof(xl), "-%d ч", hrs);
  sfDraw(spr, SF12, xl, GR_X, GR_Y + GR_H + 10, C_MUTE, SF_TL);
  snprintf(xl, sizeof(xl), "-%d ч", hrs * 2 / 3);
  sfDraw(spr, SF12, xl, GR_X + gW / 3, GR_Y + GR_H + 10, C_MUTE, SF_TC);
  snprintf(xl, sizeof(xl), "-%d ч", hrs / 3);
  sfDraw(spr, SF12, xl, GR_X + 2 * gW / 3, GR_Y + GR_H + 10, C_MUTE, SF_TC);
  sfDraw(spr, SF12, "сейчас", GR_X + gW, GR_Y + GR_H + 10, C_DIM, SF_TR);

  // Собираем валидные точки за выбранный период (в хронологическом порядке слева направо)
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

  // Min / Max бейдж справа от заголовка
  char mmb[40];
  if (m == M_TEMP) snprintf(mmb, sizeof(mmb), "мин %.1f° · макс %.1f°", (double)rawMin, (double)rawMax);
  else             snprintf(mmb, sizeof(mmb), "мин %d · макс %d", (int)lroundf(rawMin), (int)lroundf(rawMax));
  sfDraw(spr, SF12, mmb, 550, 250, C_DIM, SF_TR);

  float lo = rawMin, hi = rawMax;
  const float minSpan = (m == M_TEMP) ? 1.0f : 2.0f;
  if (hi - lo < minSpan) {
    float mid = (hi + lo) * 0.5f;
    lo = mid - minSpan * 0.5f;
    hi = mid + minSpan * 0.5f;
  }

  // Подписи шкалы Y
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
    // Плавная полупрозрачная заливка под графиком
    sfFillAreaUnderCurve(spr, xs, ys, nPts, GR_Y + GR_H, C_METRIC[m], 78);
    // Толстая сглаженная кривая (3 px)
    for (int i = 1; i < nPts; i++) {
      spr.drawLine(xs[i - 1], ys[i - 1] - 1, xs[i], ys[i] - 1, C_METRIC[m]);
      spr.drawLine(xs[i - 1], ys[i - 1],     xs[i], ys[i],     C_METRIC[m]);
      spr.drawLine(xs[i - 1], ys[i - 1] + 1, xs[i], ys[i] + 1, C_METRIC[m]);
    }
    // Светящаяся текущая точка
    sfFillAlphaCircle(spr, xs[nPts - 1], ys[nPts - 1], 8, C_METRIC[m], 95);
    spr.fillCircle(xs[nPts - 1], ys[nPts - 1], 4, TFT_WHITE);
  }
}

// ---------- экран ----------
static void drawAll() {
  if (!sprReady) return;
  uiStyleHeader(spr, "Микроклимат дома", "< назад", ST_GOLD);

  for (int i = 0; i < 3; i++) drawCard(i);
  drawGraph();

  sfDraw(spr, SF12, "Касание карточки — показатель  •  графика — период (3/6/12/24 ч)  •  Свайп — экраны",
         400, 456, C_MUTE, SF_TC);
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
  mix(sfNavToastActive() ? 1U : 0U);
  for (int m = 0; m < 3; m++) {
    float v = NAN;
    if (homeValue(m, v)) mix((uint32_t)lroundf(v * 10.0f));
    else                 mix(0x7FFF0000UL + (uint32_t)m);
    mix(histCount[m]);
  }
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
  if (y >= CARD_Y && y < CARD_Y + CARD_H) {
    for (int i = 0; i < 3; i++) {
      const int cx = CARD_X0 + i * (CARD_W + CARD_GAP);
      if (x >= cx && x < cx + CARD_W) { metric = i; drawAll(); return false; }
    }
  } else if (y >= 236 && y <= 274 && x >= 556 && x <= 770) {
    // Прямое нажатие на кнопку периода 3ч/6ч/12ч/24ч
    int idx = (x - 562) / 50;
    if (idx >= 0 && idx < PERIOD_COUNT) {
      periodIdx = idx;
      drawAll();
      return false;
    }
  } else if (y >= 236) {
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
