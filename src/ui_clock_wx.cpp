#include "ui_clock_wx.h"
#include "ui_v3.h"
#include "ui_style.h"
#include "ui_fonts.h"
#include "lgfx_crowpanel.h"
#include "ui_clock.h"
#include "settings.h"
#include <WiFi.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

// ============================================================================
// Экран «Часы + погода» (SKYCAST v4.1 — современный карточный стиль)
// Полный рендер в общий PSRAM-спрайт g_v3Spr + gfxPushSpriteDiff (0 мерцания,
// поддержка всех 3 глобальных тем оформления и Красного ночного фильтра).
// ============================================================================

static const char* const WD_FULL[]   = {"воскресенье", "понедельник", "вторник", "среда",
                                        "четверг", "пятница", "суббота"};
static const char* const WD_SHORT[]  = {"Вс", "Пн", "Вт", "Ср", "Чт", "Пт", "Сб"};
static const char* const MONTH_GEN[] = {"января", "февраля", "марта", "апреля", "мая", "июня",
                                        "июля", "августа", "сентября", "октября", "ноября", "декабря"};
static const char* const WIND_DIR[]  = {"С", "СВ", "В", "ЮВ", "Ю", "ЮЗ", "З", "СЗ"};

static uint32_t s_lastSig = 0xFFFFFFFFUL;
static bool     s_dirty   = true;

static uint16_t rgb16(uint32_t c) {
  return ST_RGB16((c >> 16) & 0xFF, (c >> 8) & 0xFF, c & 0xFF);
}

static void capitalizeRu(char* s) {
  uint8_t a = (uint8_t)s[0], b = (uint8_t)s[1];
  if (a == 0xD0 && b >= 0xB0 && b <= 0xBF) s[1] = (char)(b - 0x20);
  else if (a == 0xD1 && b >= 0x80 && b <= 0x8F) { s[0] = (char)0xD0; s[1] = (char)(b + 0x20); }
}

static void dayLabel(time_t ts, char* out, size_t n) {
  time_t now = time(nullptr);
  int k = dayKey(ts);
  if (k == dayKey(now))         { strlcpy(out, "Сегодня", n); return; }
  if (k == dayKey(now + 86400)) { strlcpy(out, "Завтра", n);  return; }
  tm lt{}; localtime_r(&ts, &lt);
  snprintf(out, n, "%s, %d", WD_SHORT[lt.tm_wday], lt.tm_mday);
}

static void fmtTemp1(float v, char* out, size_t n) {
  if (fabsf(v) < 0.05f) v = 0.0f;
  snprintf(out, n, v > 0.05f ? "+%.1f°" : "%.1f°", (double)v);
}

static void fmtTemp0(float v, char* out, size_t n) {
  int iv = (int)lroundf(v);
  snprintf(out, n, iv > 0 ? "+%d°" : "%d°", iv);
}

static uint32_t calcSig(const tm* t, const Weather& wx, const ClockWxExtra& ex) {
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
  mix(sfNavToastActive() ? 1U : 0U);
  return h;
}

static void renderAll(const tm* t, const Weather& wx, const ClockWxExtra& ex) {
  if (!uiV3EnsureSprite()) return;
  LGFX_Sprite& s = g_v3Spr;

  uiStyleBg(s, ST_CYAN);

  // ==========================================================================
  // 1. ВЕРХ-ЛЕВО: Карточка крупных часов + дата + дома (14..538, y=12..276)
  // ==========================================================================
  const int LX = 14, LW = 524, LH = 264;
  uiStyleCard(s, LX, 12, LW, LH, 18);

  int hh = t ? t->tm_hour : 0;
  int mm = t ? t->tm_min  : 0;
  if (g_clockFont == 6) {
    char hStr[4], mStr[4];
    snprintf(hStr, sizeof(hStr), "%02d", hh);
    snprintf(mStr, sizeof(mStr), "%02d", mm);
    const int cw = 196, ch = 154, cy = 32;
    const int xL = LX + 42;
    const int xR = LX + LW - 42 - cw;
    uiStyleDrawFlipCard(s, xL, cy, cw, ch, hStr);
    uiStyleDrawFlipCard(s, xR, cy, cw, ch, mStr);
    const int midX = (xL + cw + xR) / 2;
    sfFillRadialGlow(s, midX, cy + 52, 12, ST_GOLD, 120);
    sfFillRadialGlow(s, midX, cy + 102, 12, ST_GOLD, 120);
    s.fillCircle(midX, cy + 52, 6, ST_GOLD);
    s.fillCircle(midX, cy + 102, 6, ST_GOLD);
  } else {
    int hUse = 176;
    int cw = uiClockMeasureTime(hUse, hh, mm);
    if (cw > LW - 44) {
      hUse = hUse * (LW - 44) / cw;
      cw = uiClockMeasureTime(hUse, hh, mm);
    }
    uiClockDrawTimeTo(s, LX + (LW - cw) / 2, 22 + (186 - hUse) / 2, hUse, hh, mm,
                      rgb16(g_clockColor), (g_clockFont <= 4), ST_RGB16(24, 34, 52));
  }

  // Тонкий стеклянный разделитель внутри карточки часов
  sfFillGlassRoundRect(s, LX + 18, 220, LW - 36, 1, 0, TFT_WHITE, 38, 0, 0);

  // Дата слева + Дома справа
  char dateBuf[64] = "Ожидание NTP...";
  if (t) {
    snprintf(dateBuf, sizeof(dateBuf), "%d %s, %s",
             t->tm_mday, MONTH_GEN[t->tm_mon], WD_FULL[t->tm_wday]);
  }
  sfDrawFit(s, dateBuf, LX + 20, 248, 305, rgb16(g_dateColor), SF_ML, SF20, SF15, SF12);

  if (ex.hasHome) {
    char htS[12], rb[36];
    fmtTemp1(ex.homeTemp, htS, sizeof(htS));
    if (ex.homeHum > 0) snprintf(rb, sizeof(rb), "%s  ·  %d%%", htS, ex.homeHum);
    else                strlcpy(rb, htS, sizeof(rb));
    int rw = sfDraw(s, SF20, rb, LX + LW - 20, 248, ST_CYAN, SF_MR);
    sfIconHouse(s, LX + LW - 20 - rw - 22, 241, 14, ST_CYAN);
  }

  // ==========================================================================
  // 2. ВЕРХ-ПРАВО: Карточка текущей погоды (550..786, y=12..276)
  // ==========================================================================
  const int RX = 550, RW = 236, RCX = RX + RW / 2;
  uiStyleCard(s, RX, 12, RW, LH, 18, ex.hasOut ? ST_OK : 0);

  // Бейдж источника по центру сверху
  {
    const char* srcLbl = ex.hasOut ? "ДАТЧИК" : "ИНТЕРНЕТ";
    int bw = sfTextWidth(SF12, srcLbl) + (ex.hasOut ? 32 : 34);
    uiStyleDrawSourceBadge(s, RCX - bw / 2, 20, ex.hasOut, srcLbl);
  }

  // Векторная иконка погоды
  const char* code = wx.hasCur ? wx.cur.icon : "03d";
  uiStyleDrawWxIcon(s, code, RCX, 74, 56);

  // Крупная температура улицы
  if (ex.hasOut || wx.hasCur) {
    float tVal = ex.hasOut ? ex.outTemp : wx.cur.temp;
    char tb[16]; fmtTemp1(tVal, tb, sizeof(tb));
    uint16_t tCol = (tVal < 0.0f) ? ST_COLD : ST_TEXT;
    SfFontId tf = (sfTextWidth(SF68, tb) <= RW - 24) ? SF68 : SF34;
    sfDraw(s, tf, tb, RCX, tf == SF68 ? 106 : 116, tCol, SF_TC);
  } else {
    sfDraw(s, SF34, "--.-°", RCX, 114, ST_MUTE, SF_TC);
  }

  // Описание погоды
  if (wx.hasCur && wx.cur.desc[0]) {
    char desc[64]; strlcpy(desc, wx.cur.desc, sizeof(desc)); capitalizeRu(desc);
    sfDrawFit(s, desc, RCX, 180, RW - 20, ST_GOLD, SF_MC, SF15, SF12, SF12);
  }

  // Параметры: влажность, ветер, давление, ощущается, восход/закат
  char b[36];
  const int effHum  = ex.hasOutHum  ? ex.outHum    : (wx.hasCur ? wx.cur.humidity : -1);
  const int effPres = ex.hasOutPres ? ex.outPresMm : (wx.hasCur ? wx.cur.pressureMmHg : 0);

  if (effHum >= 0) {
    sfIconDrop(s, RX + 20, 206, 12, ex.hasOutHum ? ST_OK : ST_CYAN);
    snprintf(b, sizeof(b), "%d%%", effHum);
    sfDraw(s, SF15, b, RX + 32, 206, ST_TEXT, SF_ML);
  }
  if (wx.hasCur) {
    const char* wdir = WIND_DIR[((wx.cur.windDeg + 22) / 45) % 8];
    snprintf(b, sizeof(b), "%.1f м/с %s", (double)wx.cur.wind, wdir);
    sfDraw(s, SF15, b, RX + RW - 14, 206, ST_SUB, SF_MR);
  }
  if (effPres > 0) {
    snprintf(b, sizeof(b), "%d мм", effPres);
    sfDraw(s, SF15, b, RX + 16, 232, ex.hasOutPres ? ST_OK : ST_DIM, SF_ML);
  }
  if (wx.hasCur) {
    char flS[12]; fmtTemp0(wx.cur.feels, flS, sizeof(flS));
    snprintf(b, sizeof(b), "Ощ. %s", flS);
    sfDraw(s, SF15, b, RX + RW - 14, 232, ST_DIM, SF_MR);
  }
  if (wx.hasCur && wx.cur.sunrise > 0 && wx.cur.sunset > 0) {
    tm sr{}, ss{}; localtime_r(&wx.cur.sunrise, &sr); localtime_r(&wx.cur.sunset, &ss);
    char s1[10], s2[10];
    snprintf(s1, sizeof(s1), "%02d:%02d", sr.tm_hour, sr.tm_min);
    snprintf(s2, sizeof(s2), "%02d:%02d", ss.tm_hour, ss.tm_min);
    sfIconSun(s, RX + 20, 257, 5, ST_GOLD);
    sfDraw(s, SF12, s1, RX + 30, 257, ST_SUB, SF_ML);
    sfIconMoon(s, RX + RW - 20, 257, 5, ST_RGB16(147, 197, 253));
    sfDraw(s, SF12, s2, RX + RW - 30, 257, ST_SUB, SF_MR);
  }

  // ==========================================================================
  // 3. НИЗ: 5 стеклянных карточек прогноза с температурной шкалой (y=286..452)
  // ==========================================================================
  if (wx.dayCount <= 0) {
    uiStyleCard(s, 14, 286, 772, 166, 16);
    sfDraw(s, SF20, "Ожидание прогноза погоды...", 400, 369, ST_DIM, SF_MC);
  } else {
    const int n = min(wx.dayCount, 5);
    const int todayK = dayKey(time(nullptr));
    float allLo = 999.0f, allHi = -999.0f;
    for (int i = 0; i < n; i++) {
      if (wx.days[i].tmin < allLo) allLo = wx.days[i].tmin;
      if (wx.days[i].tmax > allHi) allHi = wx.days[i].tmax;
    }
    float span = allHi - allLo;
    if (span < 1.0f) span = 1.0f;

    const int cw = 146, gap = 10, ch = 166, cy0 = 286;
    for (int i = 0; i < n; i++) {
      const DayWx& d = wx.days[i];
      const int x0 = 14 + i * (cw + gap);
      const int cx = x0 + cw / 2;
      const bool isToday = (dayKey(d.ts) == todayK);

      uiStyleCard(s, x0, cy0, cw, ch, 16, isToday ? ST_GOLD : 0);

      char lb[24]; dayLabel(d.ts, lb, sizeof(lb));
      sfDrawFit(s, lb, cx, cy0 + 18, cw - 12, isToday ? ST_GOLD : ST_SUB, SF_MC, SF20, SF15, SF12);

      uiStyleDrawWxIcon(s, d.icon, cx, cy0 + 58, 42);

      // Крупная пара день + ночь
      char hiB[12], loB[12];
      fmtTemp0(d.tmax, hiB, sizeof(hiB));
      fmtTemp0(d.tmin, loB, sizeof(loB));
      SfFontId fHi = SF26, fLo = SF20;
      int tgap = 7;
      int wHi = sfTextWidth(fHi, hiB), wLo = sfTextWidth(fLo, loB);
      if (wHi + tgap + wLo > cw - 12) {
        fHi = SF20; fLo = SF15; tgap = 5;
        wHi = sfTextWidth(fHi, hiB); wLo = sfTextWidth(fLo, loB);
      }
      int sxT = cx - (wHi + tgap + wLo) / 2;
      uint16_t hiCol = ((int)lroundf(d.tmax) < 0) ? ST_COLD : ST_TEXT;
      sfDraw(s, fHi, hiB, sxT, cy0 + 88, hiCol, SF_TL);
      sfDraw(s, fLo, loB, sxT + wHi + tgap, (fHi == SF26) ? (cy0 + 93) : (cy0 + 91), ST_DIM, SF_TL);

      // Градиентная полоса температурного диапазона
      int bx = x0 + 12, bw = cw - 24;
      s.fillRoundRect(bx, cy0 + 124, bw, 7, 3, ST_RGB16(24, 36, 56));
      int sx0 = (int)((d.tmin - allLo) / span * (float)bw);
      int sx1 = (int)((d.tmax - allLo) / span * (float)bw);
      if (sx1 - sx0 < 12) { sx1 = sx0 + 12; if (sx1 > bw) { sx1 = bw; sx0 = max(0, bw - 12); } }
      sfFillGradHBar(s, bx + sx0, cy0 + 124, sx1 - sx0, 7, 3, ST_CYAN, ST_GOLD);

      // Вероятность осадков
      if (d.pop > 0) {
        char popB[12]; snprintf(popB, sizeof(popB), "%d%%", d.pop);
        int pw = sfTextWidth(SF15, popB);
        int sx = cx - (14 + pw) / 2;
        uint16_t pc = (d.pop >= 40) ? ST_CYAN : ST_DIM;
        sfIconDrop(s, sx + 5, cy0 + 148, 12, pc);
        sfDraw(s, SF15, popB, sx + 14, cy0 + 148, pc, SF_ML);
      } else {
        sfDraw(s, SF15, "—", cx, cy0 + 148, ST_MUTE, SF_MC);
      }
    }
  }

  // Нижняя строка: время обновления и IP
  if (wx.updated > 0) {
    tm ut{}; localtime_r(&wx.updated, &ut);
    char ub[28]; snprintf(ub, sizeof(ub), "Обновлено %02d:%02d", ut.tm_hour, ut.tm_min);
    sfDraw(s, SF12, ub, 18, 463, ST_MUTE, SF_TL);
  }
  if (WiFi.status() == WL_CONNECTED) {
    char ipb[32]; snprintf(ipb, sizeof(ipb), "IP %s", WiFi.localIP().toString().c_str());
    sfDraw(s, SF12, ipb, 782, 463, ST_RGB16(134, 174, 214), SF_TR);
  }

  sfNavToastDrawSprite(s);
  gfxPushSpriteDiff(s);
}

void uiClockWxInvalidate() {
  s_dirty = true;
}

void uiClockWxOpen() {
  s_lastSig = 0xFFFFFFFFUL;
  s_dirty   = true;
}

void uiClockWxTick(const tm* t, const Weather& wx, const ClockWxExtra& extra) {
  uint32_t sig = calcSig(t, wx, extra);
  if (s_dirty || sig != s_lastSig) {
    s_dirty   = false;
    s_lastSig = sig;
    renderAll(t, wx, extra);
  }
}
