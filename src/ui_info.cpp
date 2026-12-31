#include "ui_info.h"
#include "ui_v3.h"
#include "ui_style.h"
#include "ui_fonts.h"
#include "lgfx_crowpanel.h"
#include "settings.h"
#include "ui_clock.h"
#include "integrations.h"
#include "wsensors.h"
#include "sensors.h"
#include "moon.h"
#include <WiFi.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

// ============================================================================
// Экран «Сводка» (SKYCAST v4.1 — современный 3-колоночный карточный стиль)
// Полный рендер в общий PSRAM-спрайт g_v3Spr + gfxPushSpriteDiff (0 мерцания,
// поддержка 3 глобальных тем оформления и Красного ночного фильтра).
// ============================================================================

static Weather  wx;
static bool     hasWx = false;
static uint32_t s_lastSig = 0xFFFFFFFFUL;
static uint32_t s_lastCheckMs = 0;

static float    hist[16];
static int      histN = 0;

static const char* const WD_FULL[]    = {"воскресенье", "понедельник", "вторник", "среда",
                                         "четверг", "пятница", "суббота"};
static const char* const MONTH_GEN[]  = {"января", "февраля", "марта", "апреля", "мая", "июня",
                                         "июля", "августа", "сентября", "октября", "ноября", "декабря"};
static const char* const WIND_SHORT[] = {"С", "СВ", "В", "ЮВ", "Ю", "ЮЗ", "З", "СЗ"};

static uint16_t rgb24(uint32_t c) {
  return ST_RGB16((c >> 16) & 0xFF, (c >> 8) & 0xFF, c & 0xFF);
}

static void capitalizeRu(char* s) {
  uint8_t a = (uint8_t)s[0], b = (uint8_t)s[1];
  if (a == 0xD0 && b >= 0xB0 && b <= 0xBF) s[1] = (char)(b - 0x20);
  else if (a == 0xD1 && b >= 0x80 && b <= 0x8F) { s[0] = (char)0xD0; s[1] = (char)(b + 0x20); }
}

static const char* moonPhaseRu(double ph) {
  if (ph < 0.03 || ph >= 0.97) return "Новолуние";
  if (ph < 0.22) return "Растущий серп";
  if (ph < 0.28) return "Первая четверть";
  if (ph < 0.47) return "Растущая Луна";
  if (ph < 0.53) return "Полнолуние";
  if (ph < 0.72) return "Убывающая Луна";
  if (ph < 0.78) return "Последняя четверть";
  return "Стареющий серп";
}

// Считывает уличный датчик (Wi-Fi / MQTT), аналогично главному экрану погоды
static void readOutdoorSensor(bool& hasT, float& outT, bool& hasH, float& outH, bool& hasP, int& outPMm) {
  hasT = hasH = hasP = false;
  float wt = NAN, wh = NAN, wp = NAN;
  bool wOk = wsensorsMain(wt, wh, wp);

  int srcT = integrationsMainSource(MAIN_VAL_TEMP);
  if (srcT == MAIN_SRC_WIFI || srcT == 0) {
    if (wOk && isfinite(wt)) { outT = wt; hasT = true; }
  } else if (integrationsMainMqtt(MAIN_VAL_TEMP, outT)) {
    hasT = true;
  }

  int srcH = integrationsMainSource(MAIN_VAL_HUM);
  if (srcH == MAIN_SRC_WIFI || srcH == 0) {
    if (wOk && isfinite(wh)) { outH = wh; hasH = true; }
  } else if (integrationsMainMqtt(MAIN_VAL_HUM, outH)) {
    hasH = true;
  }

  int srcP = integrationsMainSource(MAIN_VAL_PRES);
  float mp = NAN;
  if (srcP == MAIN_SRC_WIFI || srcP == 0) {
    if (wOk && isfinite(wp)) { outPMm = (int)lroundf(wp * 0.750062f); hasP = true; }
  } else if (integrationsMainMqtt(MAIN_VAL_PRES, mp)) {
    outPMm = (int)lroundf(mp); hasP = true;
  }
}

static void readHomeSensor(float& ht, float& hh) {
  ht = NAN; hh = NAN;
  float t0 = NAN, h0 = NAN, p0 = NAN;
  if (wsensorsPick(wsensorsSrc(0), t0, h0, p0)) ht = t0;
  float t1 = NAN, h1 = NAN, p1 = NAN;
  if (wsensorsPick(wsensorsSrc(1), t1, h1, p1)) hh = h1;
  if (isnan(ht) || isnan(hh)) {
    float a = NAN, b = NAN, c = NAN;
    if (wsensorsHome(a, b, c)) {
      if (isnan(ht)) ht = a;
      if (isnan(hh)) hh = b;
    }
  }
  if (isnan(ht) && detectedSensor != SensorType::NONE && sensorFresh()) {
    ht = homeTemp;
    hh = homeHumidity;
  }
}

static uint32_t calcSig(const tm* t) {
  uint32_t h = 2166136261UL;
  auto mix = [&](uint32_t v) { h ^= v; h *= 16777619UL; };
  mix(uiStyleSig());
  mix(g_clockFont);
  mix(g_clockColor);
  mix(t ? (uint32_t)(t->tm_yday * 1440 + t->tm_hour * 60 + t->tm_min) : 0xFFFFU);
  mix(sfNavToastActive() ? 1U : 0U);
  mix((uint32_t)wx.updated);

  bool outHasT = false, outHasH = false, outHasP = false;
  float outT = NAN, outH = NAN;
  int outPMm = 0;
  readOutdoorSensor(outHasT, outT, outHasH, outH, outHasP, outPMm);
  mix(outHasT ? (uint32_t)lroundf(outT * 10.0f) : 0x7FFF0001UL);
  mix(outHasH ? (uint32_t)lroundf(outH) : 0x7FFF0002UL);
  mix(outHasP ? (uint32_t)outPMm : 0x7FFF0003UL);
  mix((uint32_t)histN);
  if (histN > 0) mix((uint32_t)lroundf(hist[0] * 10.0f));

  float ht = NAN, hh = NAN;
  readHomeSensor(ht, hh);
  mix(isnan(ht) ? 0x7FFF0004UL : (uint32_t)lroundf(ht * 10.0f));
  mix((isnan(hh) || hh <= 0) ? 0x7FFF0005UL : (uint32_t)lroundf(hh));
  return h;
}

static void renderAll(const tm* t) {
  if (!uiV3EnsureSprite()) return;
  LGFX_Sprite& s = g_v3Spr;

  uiStyleBg(s, ST_CYAN);

  bool outHasT = false, outHasH = false, outHasP = false;
  float outT = NAN, outH = NAN;
  int outPMm = 0;
  readOutdoorSensor(outHasT, outT, outHasH, outH, outHasP, outPMm);

  int pressMm = 0;
  bool pressSens = false;
  if (outHasP && outPMm > 650) { pressMm = outPMm; pressSens = true; }
  else if (detectedSensor != SensorType::NONE && sensorFresh()) {
    pressMm = (int)lroundf(homePressure * 0.750062f); pressSens = true;
  } else if (hasWx && wx.hasCur) {
    pressMm = wx.cur.pressureMmHg;
  }

  float ht = NAN, hh = NAN;
  readHomeSensor(ht, hh);

  // ==========================================================================
  // КОЛОНКА 1 (x = 14..230, w = 216): Погода + Барометр + Осадки
  // ==========================================================================
  const int C1X = 14, C1W = 216;

  // 1A: Карточка погоды (y = 12..178)
  uiStyleCard(s, C1X, 12, C1W, 166, 16);
  const char* wcode = (hasWx && wx.hasCur) ? wx.cur.icon : "03d";
  uiStyleDrawWxIcon(s, wcode, C1X + C1W / 2, 66, 76);
  if (hasWx && wx.hasCur && wx.cur.desc[0]) {
    char d[64]; strlcpy(d, wx.cur.desc, sizeof(d)); capitalizeRu(d);
    sfDrawFit(s, d, C1X + C1W / 2, 120, C1W - 18, ST_SUB, SF_MC, SF15, SF12, SF12);
  }
  if (hasWx && wx.dayCount > 0) {
    char b[32];
    int tMin = (int)lroundf(wx.days[0].tmin);
    int tMax = (int)lroundf(wx.days[0].tmax);
    snprintf(b, sizeof(b), "%+d° … %+d°", tMin, tMax);
    sfDrawFit(s, b, C1X + C1W / 2, 152, C1W - 18, ST_TEXT, SF_MC, SF20, SF15, SF12);
  }

  // 1B: Карточка давления + барограф (y = 188..350)
  uiStyleCard(s, C1X, 188, C1W, 162, 16, pressSens ? ST_OK : 0);
  sfDraw(s, SF12, "ДАВЛЕНИЕ", C1X + 14, 200, pressSens ? ST_OK : ST_DIM, SF_TL);
  if (pressSens) s.fillCircle(C1X + 94, 205, 4, ST_OK);
  if (histN >= 2 && pressMm > 0) {
    int diff = (int)lroundf(hist[0] - hist[min(histN - 1, 3)]);
    if (diff != 0) {
      char db[20]; snprintf(db, sizeof(db), "%+d мм", diff);
      sfDraw(s, SF12, db, C1X + C1W - 14, 200, diff > 0 ? ST_OK : ST_ERR, SF_TR);
    }
  }
  if (pressMm > 0) {
    char pb[16]; snprintf(pb, sizeof(pb), "%d", pressMm);
    int tw = sfDraw(s, SF34, pb, C1X + 14, 222, ST_TEXT, SF_TL);
    sfDraw(s, SF15, "мм рт.ст.", C1X + 20 + tw, 236, ST_DIM, SF_TL);
  } else {
    sfDraw(s, SF26, "--- мм", C1X + 14, 226, ST_MUTE, SF_TL);
  }

  // Столбиковый барограф (y = 276..334)
  const int bx0 = C1X + 14, by0 = 276, bw = C1W - 28, bh = 56;
  if (histN >= 2) {
    float lo = hist[0], hi = hist[0];
    for (int i = 0; i < histN; i++) {
      if (hist[i] < lo) lo = hist[i];
      if (hist[i] > hi) hi = hist[i];
    }
    if (hi - lo < 2.0f) { lo -= 1.0f; hi += 1.0f; }
    const int step = bw / 16;
    const int barW = max(4, step - 3);
    for (int i = 0; i < histN && i < 16; i++) {
      const int si = histN - 1 - i;
      const int hBar = 6 + (int)((hist[si] - lo) / (hi - lo) * (float)(bh - 8));
      const int bx = bx0 + i * step;
      uint16_t bc = (i == histN - 1) ? ST_CYAN : ST_RGB16(46, 68, 98);
      s.fillRoundRect(bx, by0 + bh - hBar, barW, hBar, 2, bc);
    }
  } else {
    sfDraw(s, SF12, "накопление истории...", C1X + C1W / 2, by0 + bh / 2, ST_MUTE, SF_MC);
  }
  s.drawFastHLine(bx0, by0 + bh + 2, bw, ST_LINE);

  // 1C: Карточка осадков сегодня (y = 360..468)
  int pop = (hasWx && wx.dayCount > 0) ? (wx.popNow ? wx.popNow : wx.days[0].pop) : 0;
  uiStyleCard(s, C1X, 360, C1W, 108, 16, pop >= 50 ? ST_CYAN : 0);
  sfDraw(s, SF12, "ОСАДКИ СЕГОДНЯ", C1X + 14, 372, ST_DIM, SF_TL);
  sfIconDrop(s, C1X + C1W - 22, 378, 14, pop >= 40 ? ST_CYAN : ST_DIM);
  {
    char pb[16]; snprintf(pb, sizeof(pb), "%d", pop);
    int pw = sfDraw(s, SF34, pb, C1X + 14, 395, pop >= 40 ? ST_CYAN : ST_TEXT, SF_TL);
    sfDraw(s, SF20, "%", C1X + 20 + pw, 405, ST_DIM, SF_TL);
  }
  s.fillRoundRect(C1X + 14, 444, C1W - 28, 10, 5, ST_RGB16(20, 30, 48));
  int fw = (C1W - 28) * constrain(pop, 0, 100) / 100;
  if (fw > 6) sfFillGradHBar(s, C1X + 14, 444, fw, 10, 5, ST_CYAN, ST_RGB16(96, 165, 250));

  // ==========================================================================
  // КОЛОНКА 2 (x = 242..546, w = 304): Крупные часы + Дом + Улица + Ветер/IP
  // ==========================================================================
  const int C2X = 242, C2W = 304;

  // 2A: Часы (y = 12..136)
  if (t && g_clockFont == 6) {
    char hStr[4], mStr[4];
    snprintf(hStr, sizeof(hStr), "%02d", t->tm_hour);
    snprintf(mStr, sizeof(mStr), "%02d", t->tm_min);
    const int cw = 138, ch = 114, cy = 17;
    const int xL = C2X;
    const int xR = C2X + C2W - cw;
    uiStyleDrawFlipCard(s, xL, cy, cw, ch, hStr);
    uiStyleDrawFlipCard(s, xR, cy, cw, ch, mStr);
    const int midX = (xL + cw + xR) / 2;
    sfFillRadialGlow(s, midX, cy + 38, 10, ST_GOLD, 110);
    sfFillRadialGlow(s, midX, cy + 76, 10, ST_GOLD, 110);
    s.fillCircle(midX, cy + 38, 5, ST_GOLD);
    s.fillCircle(midX, cy + 76, 5, ST_GOLD);
  } else {
    uiStyleCard(s, C2X, 12, C2W, 124, 16);
    if (t) {
      int h = 98;
      int cw = uiClockMeasureTime(h, t->tm_hour, t->tm_min);
      if (cw > C2W - 18) { h = h * (C2W - 18) / cw; cw = uiClockMeasureTime(h, t->tm_hour, t->tm_min); }
      uiClockDrawTimeTo(s, C2X + (C2W - cw) / 2, 12 + (124 - h) / 2, h, t->tm_hour, t->tm_min,
                        rgb24(g_clockColor), (g_clockFont <= 4), ST_RGB16(24, 34, 52));
    }
  }

  // 2B: Карточка «ДОМА» (y = 146..250)
  uiStyleCard(s, C2X, 146, C2W, 104, 16, !isnan(ht) ? ST_CYAN : 0);
  sfIconHouse(s, C2X + 16, 157, 13, ST_CYAN);
  sfDraw(s, SF12, "ДОМА", C2X + 34, 158, ST_CYAN, SF_TL);
  if (!isnan(ht)) {
    char tb[20];
    float tv = fabsf(ht) < 0.05f ? 0.0f : ht;
    snprintf(tb, sizeof(tb), tv > 0.05f ? "+%.1f°" : "%.1f°", (double)tv);
    SfFontId tf = (sfTextWidth(SF68, tb) <= C2W - 96) ? SF68 : SF34;
    sfDraw(s, tf, tb, C2X + 16, tf == SF68 ? 178 : 192, ST_TEXT, SF_TL);
    if (!isnan(hh) && hh > 0) {
      char hb[16]; snprintf(hb, sizeof(hb), "%d%%", (int)lroundf(hh));
      sfDraw(s, SF26, hb, C2X + C2W - 16, 200, ST_CYAN, SF_TR);
    }
  } else {
    sfDraw(s, SF20, "нет датчика", C2X + 16, 198, ST_MUTE, SF_TL);
  }

  // 2C: Карточка «УЛИЦА» (y = 260..384)
  uiStyleCard(s, C2X, 260, C2W, 124, 16, outHasT ? ST_OK : 0);
  sfDraw(s, SF12, "УЛИЦА", C2X + 16, 273, outHasT ? ST_OK : ST_DIM, SF_TL);
  {
    const char* srcLbl = outHasT ? "ДАТЧИК" : "ИНТЕРНЕТ";
    int bw = sfTextWidth(SF12, srcLbl) + (outHasT ? 32 : 34);
    uiStyleDrawSourceBadge(s, C2X + C2W - 14 - bw, 267, outHasT, srcLbl);
  }

  if (outHasT || (hasWx && wx.hasCur)) {
    float effT = outHasT ? outT : wx.cur.temp;
    float effH = outHasH ? outH : ((hasWx && wx.hasCur) ? (float)wx.cur.humidity : NAN);
    float tv = fabsf(effT) < 0.05f ? 0.0f : effT;
    char tb[20]; snprintf(tb, sizeof(tb), tv > 0.05f ? "+%.1f°" : "%.1f°", (double)tv);
    uint16_t tCol = (tv < 0.0f) ? ST_COLD : (outHasT ? ST_OK : ST_TEXT);
    SfFontId tf = (sfTextWidth(SF68, tb) <= C2W - 96) ? SF68 : SF34;
    sfDraw(s, tf, tb, C2X + 16, tf == SF68 ? 295 : 306, tCol, SF_TL);
    if (!isnan(effH) && effH > 0) {
      char hb[16]; snprintf(hb, sizeof(hb), "%d%%", (int)lroundf(effH));
      sfDraw(s, SF26, hb, C2X + C2W - 16, 314, ST_SUB, SF_TR);
    }
    if (hasWx && wx.hasCur) {
      char fb[48]; snprintf(fb, sizeof(fb), "Ощущается %+.1f°", (double)wx.cur.feels);
      sfDraw(s, SF15, fb, C2X + 16, 358, ST_DIM, SF_TL);
    }
  } else {
    sfDraw(s, SF20, "нет данных", C2X + 16, 314, ST_MUTE, SF_TL);
  }

  // 2D: Карточка «Ветер, Облачность и IP» (y = 394..468)
  uiStyleCard(s, C2X, 394, C2W, 74, 16);
  if (hasWx && wx.hasCur) {
    char wb[48], cb[32];
    snprintf(wb, sizeof(wb), "Ветер %.1f м/с %s", (double)wx.cur.wind, WIND_SHORT[((wx.cur.windDeg + 22) / 45) % 8]);
    snprintf(cb, sizeof(cb), "Обл. %d%%", wx.cur.clouds);
    sfDraw(s, SF15, wb, C2X + 16, 412, ST_TEXT, SF_ML);
    sfDraw(s, SF15, cb, C2X + C2W - 16, 412, ST_DIM, SF_MR);
  }
  if (WiFi.status() == WL_CONNECTED) {
    char ipb[32]; snprintf(ipb, sizeof(ipb), "IP %s", WiFi.localIP().toString().c_str());
    sfDraw(s, SF12, ipb, C2X + 16, 446, ST_RGB16(134, 174, 214), SF_ML);
  }
  if (hasWx && wx.updated > 0) {
    tm ut{}; localtime_r(&wx.updated, &ut);
    char ub[24]; snprintf(ub, sizeof(ub), "Обн. %02d:%02d", ut.tm_hour, ut.tm_min);
    sfDraw(s, SF12, ub, C2X + C2W - 16, 446, ST_MUTE, SF_MR);
  }

  // ==========================================================================
  // КОЛОНКА 3 (x = 558..786, w = 228): Дата + Луна + Дуга Солнца
  // ==========================================================================
  const int C3X = 558, C3W = 228;

  // 3A: Карточка даты (y = 12..106)
  uiStyleCard(s, C3X, 12, C3W, 94, 16, ST_GOLD);
  if (t) {
    char db[8]; snprintf(db, sizeof(db), "%d", t->tm_mday);
    int nw = sfDraw(s, SF34, db, C3X + 16, 22, ST_GOLD, SF_TL);
    sfDrawFit(s, MONTH_GEN[t->tm_mon], C3X + 24 + nw, 30, C3W - nw - 36, ST_GOLD, SF_TL, SF20, SF15, SF12);
    char wd[32]; strlcpy(wd, WD_FULL[t->tm_wday], sizeof(wd)); capitalizeRu(wd);
    sfDrawFit(s, wd, C3X + 16, 68, C3W - 32, ST_SUB, SF_TL, SF20, SF15, SF12);
  }

  // 3B: Карточка Луны (y = 116..356)
  uiStyleCard(s, C3X, 116, C3W, 240, 16);
  {
    const time_t ts2 = time(nullptr);
    const double syn2 = 29.530588853;
    double ph2 = fmod(((double)ts2 - 947182440.0) / 86400.0 / syn2, 1.0);
    if (ph2 < 0) ph2 += 1.0;
    const int SZ = 176;
    if (moonCount() > 0) {
      int idx2 = (int)lroundf((ph2 + 0.5f) * (float)moonCount()) % moonCount();
      if (idx2 < 0) idx2 += moonCount();
      uiStyleDrawMoon(s, moonFrame(idx2), moonW(), moonH(), C3X + (C3W - SZ) / 2, 128, SZ, true);
    }
    int pct = (int)lroundf((1.0f - cosf((float)ph2 * 2.0f * (float)M_PI)) * 50.0f);
    char pb[24]; snprintf(pb, sizeof(pb), "Луна %d%%", pct);
    sfDraw(s, SF15, pb, C3X + C3W / 2, 317, ST_TEXT, SF_MC);
    sfDrawFit(s, moonPhaseRu(ph2), C3X + C3W / 2, 338, C3W - 18, ST_DIM, SF_MC, SF12, SF12, SF12);
  }

  // 3C: Карточка Восход / Закат со сплошной дугой Солнца (y = 366..468)
  uiStyleCard(s, C3X, 366, C3W, 102, 16);
  sfDraw(s, SF12, "СВЕТОДЕНЬ", C3X + 14, 376, ST_DIM, SF_TL);
  if (hasWx && wx.hasCur && wx.cur.sunrise > 0 && wx.cur.sunset > wx.cur.sunrise) {
    int dm = (int)((wx.cur.sunset - wx.cur.sunrise) / 60);
    char dl[20]; snprintf(dl, sizeof(dl), "%dч %02dм", dm / 60, dm % 60);
    sfDraw(s, SF12, dl, C3X + C3W - 14, 376, ST_GOLD, SF_TR);
  }
  uiStyleDrawSunArc(s, C3X + 6, 392, C3W - 12, 70,
                    (hasWx && wx.hasCur) ? wx.cur.sunrise : 0,
                    (hasWx && wx.hasCur) ? wx.cur.sunset  : 0);

  sfNavToastDrawSprite(s);
  gfxPushSpriteDiff(s);
}

void uiInfoOpen() {
  s_lastSig = 0xFFFFFFFFUL;
  s_lastCheckMs = 0;
  tm now{};
  bool ok = localTimeNow(&now);
  s_lastSig = calcSig(ok ? &now : nullptr);
  renderAll(ok ? &now : nullptr);
}

void uiInfoTick(const tm* t) {
  const uint32_t nowMs = millis();
  if ((uint32_t)(nowMs - s_lastCheckMs) < 1000UL) return;
  s_lastCheckMs = nowMs;
  uint32_t sig = calcSig(t);
  if (sig != s_lastSig) {
    s_lastSig = sig;
    renderAll(t);
  }
}

void uiInfoSeedPressure(const float* newestFirst, int count) {
  if (!newestFirst || count <= 0) return;
  int n = count > 16 ? 16 : count;
  for (int i = 0; i < n; i++) hist[i] = newestFirst[i];
  histN = n;
  s_lastSig = 0xFFFFFFFFUL;
}

void uiInfoSetWeather(const Weather& w) {
  wx = w;
  hasWx = w.hasCur || w.dayCount > 0;
  if (w.hasCur && w.cur.pressureMmHg > 650) {
    const float p = (float)w.cur.pressureMmHg;
    if (histN == 0 || fabsf(p - hist[0]) > 0.3f) {
      for (int i = 15; i > 0; i--) hist[i] = hist[i - 1];
      hist[0] = p;
      if (histN < 16) histN++;
    }
  }
  s_lastSig = 0xFFFFFFFFUL;
}

void uiInfoAnimTick() {
  // В новом стиле векторная иконка рендерится прямо в спрайт без прямого мерцающего блита
}
