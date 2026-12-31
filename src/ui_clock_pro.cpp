#include "ui_clock_pro.h"
#include "ui_v3.h"
#include "ui_style.h"
#include "ui_fonts.h"
#include "lgfx_crowpanel.h"
#include "ui_clock.h"
#include "moon.h"
#include "settings.h"
#include <WiFi.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

// ============================================================================
// Экран «Часы PRO / Метеостанция PRO» (SKYCAST v4.1 — 5 стеклянных карточек)
// Полный рендер в общий PSRAM-спрайт g_v3Spr + gfxPushSpriteDiff (0 мерцания,
// поддержка всех 3 глобальных тем оформления и Красного ночного фильтра).
// ============================================================================

static const char* const WD_FULL[]   = {"воскресенье", "понедельник", "вторник", "среда",
                                        "четверг", "пятница", "суббота"};
static const char* const MONTH_GEN[] = {"января", "февраля", "марта", "апреля", "мая", "июня",
                                        "июля", "августа", "сентября", "октября", "ноября", "декабря"};
static const char* const WIND_DIR[]  = {"С", "СВ", "В", "ЮВ", "Ю", "ЮЗ", "З", "СЗ"};

static constexpr int MAX_BARO_PTS = 24;
static int g_baroHist[MAX_BARO_PTS];
static int g_baroCount = 0;

static uint32_t s_lastSig = 0xFFFFFFFFUL;
static bool     s_dirty   = true;

static uint16_t rgb16(uint32_t c) {
  return ST_RGB16((c >> 16) & 0xFF, (c >> 8) & 0xFF, c & 0xFF);
}

static const char* moonPhaseRu(int idx, int total) {
  if (total <= 0) return "";
  double ph = fmod((double)idx / (double)total + 0.5, 1.0);
  if (ph < 0.06 || ph >= 0.94) return "Новолуние";
  if (ph < 0.22) return "Растущий серп";
  if (ph < 0.28) return "Первая четверть";
  if (ph < 0.44) return "Растущая Луна";
  if (ph < 0.56) return "Полнолуние";
  if (ph < 0.72) return "Убывающая Луна";
  if (ph < 0.78) return "Последняя четверть";
  return "Стареющий серп";
}

static uint32_t calcSig(const tm* t, const Weather& wx, const ClockProExtra& ex) {
  uint32_t h = 2166136261UL;
  auto mix = [&](uint32_t v) { h ^= v; h *= 16777619UL; };
  mix(uiStyleSig());
  mix(g_clockFont);
  mix(g_clockColor);
  mix(g_dateColor);
  mix(t ? (uint32_t)(t->tm_yday * 1440 + t->tm_hour * 60 + t->tm_min) : 0xFFFFU);
  mix((uint32_t)wx.updated);
  mix(ex.hasHome ? (uint32_t)lroundf(ex.homeTemp * 10.0f) : 0x7FFF0001UL);
  mix(ex.hasHome ? (uint32_t)ex.homeHum : 0x7FFF0002UL);
  mix(ex.hasOut ? (uint32_t)lroundf(ex.outTemp * 10.0f) : 0x7FFF0003UL);
  mix(ex.hasOutHum ? (uint32_t)ex.outHum : 0x7FFF0004UL);
  mix(ex.hasOutPres ? (uint32_t)ex.outPresMm : 0x7FFF0005UL);
  mix((uint32_t)g_baroCount);
  if (g_baroCount > 0) mix((uint32_t)g_baroHist[g_baroCount - 1]);
  mix(sfNavToastActive() ? 1U : 0U);
  return h;
}

static void renderAll(const tm* t, const Weather& wx, const ClockProExtra& ex) {
  if (!uiV3EnsureSprite()) return;
  LGFX_Sprite& s = g_v3Spr;

  uiStyleBg(s, ST_CYAN);

  // ==========================================================================
  // 1. ВЕРХ-ЛЕВО: Крупные часы + Дата + IP (14..546, y=12..262)
  // ==========================================================================
  uiStyleCard(s, 14, 12, 532, 250, 18);

  int hh = t ? t->tm_hour : 0;
  int mm = t ? t->tm_min  : 0;
  if (g_clockFont == 6) {
    char hStr[4], mStr[4];
    snprintf(hStr, sizeof(hStr), "%02d", hh);
    snprintf(mStr, sizeof(mStr), "%02d", mm);
    const int cw = 188, ch = 144, cy = 24;
    const int xL = 14 + 54;
    const int xR = 14 + 532 - 54 - cw;
    uiStyleDrawFlipCard(s, xL, cy, cw, ch, hStr);
    uiStyleDrawFlipCard(s, xR, cy, cw, ch, mStr);
    const int midX = (xL + cw + xR) / 2;
    sfFillRadialGlow(s, midX, cy + 48, 12, ST_GOLD, 120);
    sfFillRadialGlow(s, midX, cy + 96, 12, ST_GOLD, 120);
    s.fillCircle(midX, cy + 48, 6, ST_GOLD);
    s.fillCircle(midX, cy + 96, 6, ST_GOLD);
  } else {
    int hUse = 152;
    int cw = uiClockMeasureTime(hUse, hh, mm);
    if (cw > 496) { hUse = hUse * 496 / cw; cw = uiClockMeasureTime(hUse, hh, mm); }
    uiClockDrawTimeTo(s, 14 + (532 - cw) / 2, 22 + (156 - hUse) / 2, hUse, hh, mm,
                      rgb16(g_clockColor), (g_clockFont <= 4), ST_RGB16(24, 34, 52));
  }

  char dateBuf[64] = "Ожидание NTP...";
  if (t) {
    snprintf(dateBuf, sizeof(dateBuf), "%d %s, %s",
             t->tm_mday, MONTH_GEN[t->tm_mon], WD_FULL[t->tm_wday]);
  }
  sfDrawFit(s, dateBuf, 280, 198, 500, rgb16(g_dateColor), SF_MC, SF26, SF20, SF15);

  sfFillGlassRoundRect(s, 32, 224, 496, 1, 0, TFT_WHITE, 36, 0, 0);

  char updBuf[48] = "Погода: ожидание";
  if (wx.updated > 0) {
    tm ut{}; localtime_r(&wx.updated, &ut);
    snprintf(updBuf, sizeof(updBuf), "Обновлено %02d:%02d", ut.tm_hour, ut.tm_min);
  }
  sfDraw(s, SF15, updBuf, 32, 243, ST_DIM, SF_ML);

  char ipBuf[40];
  if (ex.ipStr[0]) snprintf(ipBuf, sizeof(ipBuf), "IP %s", ex.ipStr);
  else if (WiFi.status() == WL_CONNECTED) snprintf(ipBuf, sizeof(ipBuf), "IP %s", WiFi.localIP().toString().c_str());
  else strlcpy(ipBuf, "IP —", sizeof(ipBuf));
  sfDraw(s, SF15, ipBuf, 528, 243, ST_RGB16(134, 174, 214), SF_MR);

  // ==========================================================================
  // 2. НИЗ-ЛЕВО: Улица + Дом (14..358, y=274..468)
  // ==========================================================================
  uiStyleCard(s, 14, 274, 344, 194, 18, ex.hasOut ? ST_OK : 0);
  sfDraw(s, SF12, "УЛИЦА", 30, 288, ex.hasOut ? ST_OK : ST_DIM, SF_TL);
  {
    const char* srcLbl = ex.hasOut ? "ДАТЧИК" : "ИНТЕРНЕТ";
    int bw = sfTextWidth(SF12, srcLbl) + (ex.hasOut ? 32 : 34);
    uiStyleDrawSourceBadge(s, 14 + 344 - 14 - bw, 282, ex.hasOut, srcLbl);
  }

  const char* icCode = wx.hasCur ? wx.cur.icon : "03d";
  uiStyleDrawWxIcon(s, icCode, 68, 354, 62);

  char buf[64];
  if (ex.hasOut || wx.hasCur) {
    float tVal = ex.hasOut ? ex.outTemp : wx.cur.temp;
    if (fabsf(tVal) < 0.05f) tVal = 0.0f;
    uint16_t tCol = (tVal < 0.0f) ? ST_COLD : ST_TEXT;
    snprintf(buf, sizeof(buf), tVal > 0.05f ? "+%.1f°" : "%.1f°", (double)tVal);
    SfFontId tf = (sfTextWidth(SF68, buf) <= 218) ? SF68 : SF34;
    sfDraw(s, tf, buf, 126, tf == SF68 ? 314 : 326, tCol, SF_TL);

    int effHum = ex.hasOutHum ? ex.outHum : (wx.hasCur ? wx.cur.humidity : -1);
    if (wx.hasCur && effHum >= 0) snprintf(buf, sizeof(buf), "Ощущ. %+.0f°  ·  %d%%", (double)wx.cur.feels, effHum);
    else if (effHum >= 0)         snprintf(buf, sizeof(buf), "Влажность %d%%", effHum);
    else if (wx.hasCur)           snprintf(buf, sizeof(buf), "Ощущ. %+.0f°", (double)wx.cur.feels);
    else                          buf[0] = 0;
    if (buf[0]) sfDrawFit(s, buf, 126, 382, 220, ST_DIM, SF_TL, SF15, SF12, SF12);
  } else {
    sfDraw(s, SF34, "--.-°", 126, 328, ST_MUTE, SF_TL);
  }

  // Внутренняя капсула «ДОМА» (y = 414..456)
  sfFillGlassRoundRect(s, 28, 414, 316, 42, 12, ST_CYAN, 28, ST_CYAN, 110);
  sfIconHouse(s, 42, 428, 14, ST_CYAN);
  if (ex.hasHome) {
    float ht = (fabsf(ex.homeTemp) < 0.05f) ? 0.0f : ex.homeTemp;
    if (ex.homeHum > 0) snprintf(buf, sizeof(buf), "ДОМА   %+.1f°  ·  %d%%", (double)ht, ex.homeHum);
    else                snprintf(buf, sizeof(buf), "ДОМА   %+.1f°", (double)ht);
    sfDrawFit(s, buf, 64, 435, 270, ST_TEXT, SF_ML, SF20, SF15, SF12);
  } else {
    sfDraw(s, SF15, "ДОМА   нет датчика", 64, 435, ST_DIM, SF_ML);
  }

  // ==========================================================================
  // 3. НИЗ-ЦЕНТР: Барометр + Барограф (370..546, y=274..468)
  // ==========================================================================
  const int effPres = ex.hasOutPres ? ex.outPresMm : (wx.hasCur ? wx.cur.pressureMmHg : 0);
  uiStyleCard(s, 370, 274, 176, 194, 18, ex.hasOutPres ? ST_OK : 0);
  sfDraw(s, SF12, "ДАВЛЕНИЕ", 384, 288, ex.hasOutPres ? ST_OK : ST_DIM, SF_TL);
  if (ex.hasOutPres) s.fillCircle(530, 293, 4, ST_OK);

  if (effPres > 0) snprintf(buf, sizeof(buf), "%d", effPres);
  else             strlcpy(buf, "---", sizeof(buf));
  int nw = sfDraw(s, SF34, buf, 384, 310, ST_TEXT, SF_TL);
  sfDraw(s, SF15, "мм", 390 + nw, 324, ST_DIM, SF_TL);

  if (g_baroCount >= 2 && effPres > 0) {
    int delta = effPres - g_baroHist[0];
    if (delta > 0)      snprintf(buf, sizeof(buf), "▲ +%d мм", delta);
    else if (delta < 0) snprintf(buf, sizeof(buf), "▼ %d мм", delta);
    else                strlcpy(buf, "стабильно", sizeof(buf));
    uint16_t dc = (delta > 0) ? ST_OK : (delta < 0 ? ST_ERR : ST_DIM);
    sfDraw(s, SF12, buf, 384, 354, dc, SF_TL);
  } else {
    sfDraw(s, SF12, "история", 384, 354, ST_MUTE, SF_TL);
  }

  // Барограф (x=384..532, y=380..452)
  const int cx0 = 384, cw0 = 148, cy0 = 380, ch0 = 70;
  if (g_baroCount > 0) {
    int minP = g_baroHist[0], maxP = g_baroHist[0];
    for (int i = 1; i < g_baroCount; i++) {
      if (g_baroHist[i] < minP) minP = g_baroHist[i];
      if (g_baroHist[i] > maxP) maxP = g_baroHist[i];
    }
    int range = max(4, maxP - minP);
    int gap = 2;
    int barW = (cw0 - gap * (g_baroCount - 1)) / g_baroCount;
    if (barW > 14) barW = 14;
    if (barW < 3)  barW = 3;
    for (int i = 0; i < g_baroCount; i++) {
      int hBar = 8 + ((g_baroHist[i] - minP) * (ch0 - 8)) / range;
      int bx = cx0 + i * (barW + gap);
      uint16_t col = (i == g_baroCount - 1) ? ST_CYAN : ST_RGB16(46, 74, 118);
      s.fillRoundRect(bx, cy0 + ch0 - hBar, barW, hBar, barW >= 5 ? 2 : 0, col);
    }
  }
  s.drawFastHLine(cx0, cy0 + ch0 + 2, cw0, ST_LINE);

  // ==========================================================================
  // 4. ВЕРХ-ПРАВО: Луна (558..786, y=12..262)
  // ==========================================================================
  uiStyleCard(s, 558, 12, 228, 250, 18);
  const uint16_t* mFrame = moonFrame(ex.moonPhaseIdx);
  if (mFrame) {
    uiStyleDrawMoon(s, mFrame, moonW(), moonH(), 558 + (228 - 170) / 2, 24, 170, true);
  }
  snprintf(buf, sizeof(buf), "Луна %d%%", ex.moonPct);
  sfDraw(s, SF20, buf, 672, 214, ST_TEXT, SF_MC);
  sfDrawFit(s, moonPhaseRu(ex.moonPhaseIdx, moonCount()), 672, 240, 210, ST_DIM, SF_MC, SF12, SF12, SF12);

  // ==========================================================================
  // 5. НИЗ-ПРАВО: Сплошная дуга Солнца + Ветер (558..786, y=274..468)
  // ==========================================================================
  uiStyleCard(s, 558, 274, 228, 194, 18);
  sfDraw(s, SF12, "СВЕТОДЕНЬ", 572, 286, ST_DIM, SF_TL);
  if (wx.hasCur && wx.cur.sunrise > 0 && wx.cur.sunset > wx.cur.sunrise) {
    int dm = (int)((wx.cur.sunset - wx.cur.sunrise) / 60);
    snprintf(buf, sizeof(buf), "%dч %02dм", dm / 60, dm % 60);
    sfDraw(s, SF12, buf, 772, 286, ST_GOLD, SF_TR);
  }
  uiStyleDrawSunArc(s, 566, 304, 212, 76,
                    wx.hasCur ? wx.cur.sunrise : 0,
                    wx.hasCur ? wx.cur.sunset  : 0);

  sfFillGlassRoundRect(s, 574, 392, 196, 1, 0, TFT_WHITE, 36, 0, 0);
  sfDraw(s, SF12, "ВЕТЕР", 672, 408, ST_DIM, SF_MC);
  if (wx.hasCur) {
    const char* dir = WIND_DIR[((wx.cur.windDeg + 22) / 45) % 8];
    snprintf(buf, sizeof(buf), "%.1f м/с %s", (double)wx.cur.wind, dir);
  } else {
    strlcpy(buf, "-- м/с", sizeof(buf));
  }
  sfDrawFit(s, buf, 672, 438, 206, ST_CYAN, SF_MC, SF26, SF20, SF15);

  sfNavToastDrawSprite(s);
  gfxPushSpriteDiff(s);
}

void uiClockProPushPressure(int pressureMmHg) {
  if (pressureMmHg < 650 || pressureMmHg > 820) return;
  if (g_baroCount > 0 && g_baroHist[g_baroCount - 1] == pressureMmHg) return;
  if (g_baroCount < MAX_BARO_PTS) {
    g_baroHist[g_baroCount++] = pressureMmHg;
  } else {
    memmove(g_baroHist, g_baroHist + 1, (MAX_BARO_PTS - 1) * sizeof(int));
    g_baroHist[MAX_BARO_PTS - 1] = pressureMmHg;
  }
  s_dirty = true;
}

void uiClockProInvalidate() {
  s_dirty = true;
}

void uiClockProOpen() {
  s_lastSig = 0xFFFFFFFFUL;
  s_dirty   = true;
}

void uiClockProTick(const tm* t, const Weather& wx, const ClockProExtra& extra) {
  uint32_t sig = calcSig(t, wx, extra);
  if (s_dirty || sig != s_lastSig) {
    s_dirty   = false;
    s_lastSig = sig;
    renderAll(t, wx, extra);
  }
}
