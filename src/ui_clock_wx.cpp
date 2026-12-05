#include "ui_clock_wx.h"
#include "lgfx_crowpanel.h"
#include "ui.h"
#include "ui_anim.h"
#include "ui_clock.h"
#include "icons.h"
#include "settings.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

using lgfx::textdatum_t;

static const lgfx::IFont* const F_J16 = &lgfx::fonts::lgfxJapanGothic_16;
static const lgfx::IFont* const F_J20 = &lgfx::fonts::lgfxJapanGothic_20;
static const lgfx::IFont* const F_J24 = &lgfx::fonts::lgfxJapanGothic_24;
static const lgfx::IFont* const F_D24 = &lgfx::fonts::DejaVu24;
static const lgfx::IFont* const F_D40 = &lgfx::fonts::DejaVu40;
static const lgfx::IFont* const F_D56 = &lgfx::fonts::DejaVu56;

static const char* const WD_FULL[]   = {"воскресенье", "понедельник", "вторник", "среда",
                                        "четверг", "пятница", "суббота"};
static const char* const WD_SHORT[]  = {"Вс", "Пн", "Вт", "Ср", "Чт", "Пт", "Сб"};
static const char* const MONTH_GEN[] = {"января", "февраля", "марта", "апреля", "мая", "июня",
                                        "июля", "августа", "сентября", "октября", "ноября", "декабря"};
static const char* const WIND_DIR[]  = {"С", "СВ", "В", "ЮВ", "Ю", "ЮЗ", "З", "СЗ"};

// Кэш состояния для частичной перерисовки без мерцания
static int      s_lastMin    = -1;
static int      s_lastYday   = -1;
static uint8_t  s_lastFont   = 255;
static uint32_t s_lastColor  = 0;
static uint32_t s_lastDateC  = 0;
static uint8_t  s_lastIconSt = 255;
static int      s_lastHomeT  = -9999;
static int      s_lastHomeH  = -1;
static int      s_lastOutT   = -9999;
static bool     s_lastHasOut = false;
static bool     s_dirtyData  = true;

// Таймеры анимации иконок (при g_iconStyle == 0)
static uint32_t s_lastCurAnimMs = 0;
static int      s_lastCurFrame  = -1;
static uint32_t s_lastFcAnimMs  = 0;

static uint16_t rgb16(uint32_t c) {
  return (uint16_t)((((c >> 16) & 0xF8) << 8) | (((c >> 8) & 0xFC) << 3) | ((c & 0xFF) >> 3));
}

static void capitalizeRu(char* s) {
  uint8_t a = (uint8_t)s[0], b = (uint8_t)s[1];
  if (a == 0xD0 && b >= 0xB0 && b <= 0xBF) s[1] = (char)(b - 0x20);
  else if (a == 0xD1 && b >= 0x80 && b <= 0x8F) { s[0] = (char)0xD0; s[1] = (char)(b + 0x20); }
}

// ---------- компактные векторные мини-иконки ----------
static void drawMiniHouse(int x, int y, uint16_t col) {
  gfx.drawLine(x, y + 8, x + 7, y + 1, col);
  gfx.drawLine(x + 7, y + 1, x + 14, y + 8, col);
  gfx.drawRect(x + 2, y + 8, 11, 9, col);
  gfx.fillRect(x + 6, y + 12, 3, 5, col);
}

static void drawMiniDrop(int x, int y, uint16_t col) {
  gfx.fillTriangle(x + 4, y, x, y + 8, x + 8, y + 8, col);
  gfx.fillCircle(x + 4, y + 9, 4, col);
}

static void drawMiniWind(int x, int y, uint16_t col) {
  gfx.drawFastHLine(x, y + 3, 12, col);
  gfx.drawFastHLine(x + 2, y + 7, 13, col);
  gfx.drawFastHLine(x, y + 11, 10, col);
  gfx.drawPixel(x + 12, y + 2, col);
  gfx.drawPixel(x + 15, y + 6, col);
}

static void drawMiniGauge(int x, int y, uint16_t col) {
  gfx.drawCircle(x + 6, y + 7, 6, col);
  gfx.drawLine(x + 6, y + 7, x + 10, y + 4, col);
}

static void drawMiniSunArrow(int x, int y, bool up, uint16_t col) {
  gfx.drawFastHLine(x, y + 11, 12, col);
  gfx.fillArc(x + 6, y + 11, 4, 0, 180, 360, col);
  gfx.drawFastVLine(x + 6, y + 1, 5, col);
  if (up) {
    gfx.drawPixel(x + 5, y + 2, col);
    gfx.drawPixel(x + 7, y + 2, col);
  } else {
    gfx.drawPixel(x + 5, y + 4, col);
    gfx.drawPixel(x + 7, y + 4, col);
  }
}

// Температура с рисованным кольцом градуса (для шрифтов DejaVu без символа °)
static int drawTempRing(int x, int y, const char* numStr, const lgfx::IFont* f,
                        uint16_t col, int ringR, bool dry = false) {
  gfx.setFont(f);
  int tw = gfx.textWidth(numStr);
  int total = tw + ringR * 2 + 4;
  if (dry) return total;

  gfx.setTextColor(col, ClockWxLayout::COL_BG);
  gfx.setTextDatum(textdatum_t::top_left);
  gfx.drawString(numStr, x, y);

  int rx = x + tw + ringR + 2;
  int ry = y + ringR + 2 + gfx.fontHeight() / 12;
  gfx.fillCircle(rx, ry, ringR, col);
  gfx.fillCircle(rx, ry, ringR > 4 ? ringR - 2 : ringR - 1, ClockWxLayout::COL_BG);
  return total;
}

static void drawTempCenter(int cx, int y, const char* numStr, const lgfx::IFont* f,
                           uint16_t col, int ringR) {
  int w = drawTempRing(0, y, numStr, f, col, ringR, true);
  drawTempRing(cx - w / 2, y, numStr, f, col, ringR, false);
}

// Ширина ЧЧ:ММ для центрирования uiClockDrawTime (все 7 стилей имеют пропорцию цифры 1:2)
static int calcClockWidth(int h) {
  const int dw  = h / 2;
  const int gap = h / 12;
  const int cw  = h / 8;
  return 4 * dw + 3 * gap + cw;
}

static void dayLabel(time_t ts, char* out, size_t n) {
  time_t now = time(nullptr);
  int k = dayKey(ts);
  if (k == dayKey(now))         { strlcpy(out, "Сегодня", n); return; }
  if (k == dayKey(now + 86400)) { strlcpy(out, "Завтра", n);  return; }
  tm lt;
  localtime_r(&ts, &lt);
  snprintf(out, n, "%s, %d", WD_SHORT[lt.tm_wday], lt.tm_mday);
}

static void fmtTemp1(float v, char* out, size_t n) {
  if (fabsf(v) < 0.05f) v = 0.0f;
  snprintf(out, n, v > 0.05f ? "+%.1f" : "%.1f", v);
}

static void fmtTemp0(float v, char* out, size_t n) {
  int iv = (int)lroundf(v);
  snprintf(out, n, iv > 0 ? "+%d" : "%d", iv);
}

// 1. Статическая сетка
static void drawFrame() {
  using namespace ClockWxLayout;
  gfx.fillScreen(COL_BG);
  gfx.drawFastVLine(X_SPLIT, 12, Y_SPLIT - 22, COL_LINE);
  gfx.drawFastHLine(12, Y_SPLIT, W - 24, COL_LINE);
}

// 2. Крупные часы
static void drawClockDigits(int hh, int mm) {
  using namespace ClockWxLayout;
  gfx.fillRect(CLOCK_X, CLOCK_Y, CLOCK_W, CLOCK_H, COL_BG);
  int cw = calcClockWidth(CLOCK_H);
  int cx = CLOCK_X + (CLOCK_W - cw) / 2;
  if (cx < CLOCK_X) cx = CLOCK_X;
  uiClockDrawTime(cx, CLOCK_Y, CLOCK_H, hh, mm, rgb16(g_clockColor), -1);
}

// 3. Строка даты и комнатного датчика под часами
static void drawDateAndHome(const tm* t, const Weather& wx, const ClockWxExtra& extra) {
  using namespace ClockWxLayout;
  gfx.fillRect(10, DATE_Y - 2, X_SPLIT - 16, 32, COL_BG);

  char dateBuf[64] = "Ожидание NTP...";
  if (t) {
    snprintf(dateBuf, sizeof(dateBuf), "%d %s, %s",
             t->tm_mday, MONTH_GEN[t->tm_mon], WD_FULL[t->tm_wday]);
  }

  // Дата слева (при длинной строке переключаемся на F_J20)
  const lgfx::IFont* df = F_J24;
  gfx.setFont(df);
  if (gfx.textWidth(dateBuf) > 330) { df = F_J20; gfx.setFont(df); }
  gfx.setTextDatum(textdatum_t::top_left);
  gfx.setTextColor(rgb16(g_dateColor), COL_BG);
  gfx.drawString(dateBuf, 18, DATE_Y + (df == F_J20 ? 2 : 0));

  // Справа под часами: комнатный датчик (значок домика + показания)
  char rightBuf[32];
  if (extra.hasHome) {
    char htS[12];
    fmtTemp1(extra.homeTemp, htS, sizeof(htS));
    if (extra.homeHum > 0) snprintf(rightBuf, sizeof(rightBuf), "%s° %d%%", htS, extra.homeHum);
    else                   snprintf(rightBuf, sizeof(rightBuf), "%s°", htS);

    gfx.setFont(F_J24);
    int rw = gfx.textWidth(rightBuf);
    int rx = X_SPLIT - 16;
    gfx.setTextDatum(textdatum_t::top_right);
    gfx.setTextColor(COL_CYAN, COL_BG);
    gfx.drawString(rightBuf, rx, DATE_Y);
    drawMiniHouse(rx - rw - 22, DATE_Y + 4, COL_CYAN);
  } else if (wx.updated > 0) {
    tm ut;
    localtime_r(&wx.updated, &ut);
    snprintf(rightBuf, sizeof(rightBuf), "Обн. %02d:%02d", ut.tm_hour, ut.tm_min);
    gfx.setFont(F_J16);
    gfx.setTextDatum(textdatum_t::top_right);
    gfx.setTextColor(COL_MUTED, COL_BG);
    gfx.drawString(rightBuf, X_SPLIT - 16, DATE_Y + 5);
  }
}

// 4. Правый верхний блок: текущая погода
static void drawCurrentWeather(const Weather& wx, const ClockWxExtra& extra) {
  using namespace ClockWxLayout;
  gfx.fillRect(RIGHT_X, 0, RIGHT_W + 4, Y_SPLIT - 1, COL_BG);

  const char* code = wx.hasCur ? wx.cur.icon : "01d";
  const char* animNm = uiAnimNameFor(code);
  const bool useAnim = (g_iconStyle == 0 && uiAnimFrames(animNm) > 0);
  if (useAnim) {
    uiAnimDraw(animNm, RIGHT_CX - 64, 6, 128, 92);
    s_lastCurFrame = -1;
  } else {
    uiDrawWeatherIconScaled(code, RIGHT_CX - 69, 14, 138, 80);
  }

  // Крупная температура (с десятыми, без округления до целых)
  if (extra.hasOut || wx.hasCur) {
    float tVal = extra.hasOut ? extra.outTemp : wx.cur.temp;
    char tb[16];
    fmtTemp1(tVal, tb, sizeof(tb));
    uint16_t tCol = (tVal < 0.0f) ? COL_COLD : COL_TEXT;

    const lgfx::IFont* tf = F_D56;
    int ringR = 6;
    if (drawTempRing(0, 0, tb, tf, tCol, ringR, true) > RIGHT_W - 14) {
      tf = F_D40;
      ringR = 5;
    }
    int w = drawTempRing(0, 0, tb, tf, tCol, ringR, true);
    int tx = RIGHT_CX - w / 2;
    drawTempRing(tx, 104, tb, tf, tCol, ringR, false);
    if (extra.hasOut) {
      gfx.fillCircle(tx + w + 6, 112, 4, COL_DOT);
    }
  } else {
    gfx.setFont(F_D40);
    gfx.setTextDatum(textdatum_t::top_center);
    gfx.setTextColor(COL_MUTED, COL_BG);
    gfx.drawString("--.-", RIGHT_CX, 112);
  }

  if (!wx.hasCur) return;

  // Краткое описание погоды
  char desc[64];
  strlcpy(desc, wx.cur.desc, sizeof(desc));
  capitalizeRu(desc);
  gfx.setClipRect(RIGHT_X + 2, 162, RIGHT_W - 4, 24);
  gfx.setFont(F_J16);
  gfx.setTextDatum(textdatum_t::top_center);
  gfx.setTextColor(COL_MUTED, COL_BG);
  gfx.drawString(desc, RIGHT_CX, 165);
  gfx.clearClipRect();

  char b[32];

  // Строка 1: влажность и ветер
  drawMiniDrop(RIGHT_X + 6, 193, COL_CYAN);
  snprintf(b, sizeof(b), "%d%%", wx.cur.humidity);
  gfx.setFont(F_J20);
  gfx.setTextDatum(textdatum_t::top_left);
  gfx.setTextColor(COL_TEXT, COL_BG);
  gfx.drawString(b, RIGHT_X + 20, 191);

  const char* wdir = WIND_DIR[((wx.cur.windDeg + 22) / 45) % 8];
  snprintf(b, sizeof(b), "%.1f %s", wx.cur.wind, wdir);
  gfx.setTextDatum(textdatum_t::top_right);
  gfx.drawString(b, W - 8, 191);
  int ww = gfx.textWidth(b);
  drawMiniWind(W - 8 - ww - 20, 193, COL_MUTED);

  // Строка 2: давление и ощущается
  drawMiniGauge(RIGHT_X + 4, 222, COL_MUTED);
  snprintf(b, sizeof(b), "%d мм", wx.cur.pressureMmHg);
  gfx.setFont(F_J16);
  gfx.setTextDatum(textdatum_t::top_left);
  gfx.setTextColor(COL_MUTED, COL_BG);
  gfx.drawString(b, RIGHT_X + 22, 221);

  char flS[12];
  fmtTemp0(wx.cur.feels, flS, sizeof(flS));
  snprintf(b, sizeof(b), "Ощ. %s°", flS);
  gfx.setTextDatum(textdatum_t::top_right);
  gfx.drawString(b, W - 8, 221);

  // Строка 3: восход и закат
  if (wx.cur.sunrise > 0 && wx.cur.sunset > 0) {
    tm sr, ss;
    localtime_r(&wx.cur.sunrise, &sr);
    localtime_r(&wx.cur.sunset, &ss);
    char srS[8], ssS[8];
    snprintf(srS, sizeof(srS), "%02d:%02d", sr.tm_hour, sr.tm_min);
    snprintf(ssS, sizeof(ssS), "%02d:%02d", ss.tm_hour, ss.tm_min);

    gfx.setFont(F_J16);
    gfx.setTextDatum(textdatum_t::top_left);
    gfx.setTextColor(COL_MUTED, COL_BG);
    drawMiniSunArrow(RIGHT_X + 18, 250, true, COL_WARN);
    gfx.drawString(srS, RIGHT_X + 35, 249);
    drawMiniSunArrow(RIGHT_CX + 14, 250, false, COL_OR);
    gfx.drawString(ssS, RIGHT_CX + 31, 249);
  }
}

// 5. Нижняя полоса: прогноз на 5 дней
static void drawForecastStrip(const Weather& wx) {
  using namespace ClockWxLayout;
  gfx.fillRect(0, Y_SPLIT + 1, W, H - Y_SPLIT - 1, COL_BG);

  if (wx.dayCount <= 0) {
    gfx.setFont(F_J20);
    gfx.setTextDatum(textdatum_t::middle_center);
    gfx.setTextColor(COL_MUTED, COL_BG);
    gfx.drawString("Ожидание прогноза погоды...", W / 2, Y_SPLIT + (H - Y_SPLIT) / 2);
    return;
  }

  const int n = wx.dayCount < 5 ? wx.dayCount : 5;
  const int todayKey = dayKey(time(nullptr));

  for (int i = 0; i < n; ++i) {
    const DayWx& d = wx.days[i];
    const int x0 = FC_X0 + i * FC_COL_W;
    const int cx = x0 + FC_COL_W / 2;

    if (i > 0) {
      gfx.drawFastVLine(x0, FC_Y0 + 6, H - FC_Y0 - 16, COL_LINE);
    }

    // День недели / дата
    char lb[24];
    dayLabel(d.ts, lb, sizeof(lb));
    const bool isToday = (dayKey(d.ts) == todayKey);
    gfx.setFont(F_J20);
    gfx.setTextDatum(textdatum_t::top_center);
    gfx.setTextColor(isToday ? COL_WARN : COL_MUTED, COL_BG);
    gfx.drawString(lb, cx, FC_Y0 + 4);

    // Иконка дня
    const char* nm = uiAnimNameFor(d.icon);
    if (g_iconStyle == 0 && uiAnimFrames(nm) > 0) {
      uiAnimDraw(nm, cx - 55, FC_Y0 + 30, 110, 79);
    } else {
      uiDrawWeatherIcon1x(d.icon, cx - 55, FC_Y0 + 38);
    }

    // Дневная температура (крупно)
    char tMaxS[12];
    fmtTemp0(d.tmax, tMaxS, sizeof(tMaxS));
    int imax = (int)lroundf(d.tmax);
    drawTempCenter(cx, FC_Y0 + 114, tMaxS, F_D40,
                   imax < 0 ? COL_COLD : COL_TEXT, 4);

    // Ночная температура + вероятность осадков
    char tMinS[12];
    fmtTemp0(d.tmin, tMinS, sizeof(tMinS));

    if (d.pop > 0) {
      char popS[10];
      snprintf(popS, sizeof(popS), "%d%%", d.pop);
      gfx.setFont(F_J20);
      int pw = gfx.textWidth(popS);
      char minFull[16];
      snprintf(minFull, sizeof(minFull), "%s°", tMinS);
      gfx.setFont(F_J24);
      int mw = gfx.textWidth(minFull);
      int gap = 10;
      int dropW = 12;
      int totalW = mw + gap + dropW + pw;
      int sx = cx - totalW / 2;

      gfx.setTextDatum(textdatum_t::top_left);
      gfx.setTextColor(COL_MUTED, COL_BG);
      gfx.drawString(minFull, sx, FC_Y0 + 156);

      drawMiniDrop(sx + mw + gap, FC_Y0 + 160, COL_CYAN);
      gfx.setFont(F_J20);
      gfx.setTextColor(COL_CYAN, COL_BG);
      gfx.drawString(popS, sx + mw + gap + dropW, FC_Y0 + 158);
    } else {
      drawTempCenter(cx, FC_Y0 + 156, tMinS, F_D24, COL_MUTED, 3);
    }
  }
}

// 6. Анимация иконок при g_iconStyle == 0
static void tickAnimations(const Weather& wx) {
  using namespace ClockWxLayout;
  if (g_iconStyle != 0) return;

  const uint32_t now = millis();

  if (wx.hasCur && now - s_lastCurAnimMs >= 160) {
    s_lastCurAnimMs = now;
    const char* nm = uiAnimNameFor(wx.cur.icon);
    const int frames = uiAnimFrames(nm);
    if (frames > 0) {
      const int f = (int)((now / 160) % (uint32_t)frames);
      if (f != s_lastCurFrame) {
        s_lastCurFrame = f;
        uiAnimDraw(nm, RIGHT_CX - 64, 6, 128, 92);
      }
    }
  }

  if (wx.dayCount > 0 && now - s_lastFcAnimMs >= 400) {
    s_lastFcAnimMs = now;
    const int n = wx.dayCount < 5 ? wx.dayCount : 5;
    for (int i = 0; i < n; ++i) {
      const char* nm = uiAnimNameFor(wx.days[i].icon);
      if (uiAnimFrames(nm) <= 0) continue;
      const int cx = FC_X0 + i * FC_COL_W + FC_COL_W / 2;
      uiAnimDraw(nm, cx - 55, FC_Y0 + 30, 110, 79);
    }
  }
}

// ---------- публичный API ----------
void uiClockWxInvalidate() {
  s_dirtyData = true;
}

void uiClockWxOpen() {
  drawFrame();
  s_lastMin      = -1;
  s_lastYday     = -1;
  s_lastFont     = 255;
  s_lastColor    = 0;
  s_lastDateC    = 0;
  s_lastIconSt   = 255;
  s_lastHomeT    = -9999;
  s_lastHomeH    = -1;
  s_lastOutT     = -9999;
  s_lastHasOut   = false;
  s_lastCurFrame = -1;
  s_dirtyData    = true;
}

void uiClockWxTick(const tm* t, const Weather& wx, const ClockWxExtra& extra) {
  const int hh   = t ? t->tm_hour : 0;
  const int mm   = t ? t->tm_min  : 0;
  const int yday = t ? t->tm_yday : -1;

  const bool styleChanged = (s_lastFont != g_clockFont ||
                             s_lastColor != g_clockColor ||
                             s_lastDateC != g_dateColor ||
                             s_lastIconSt != g_iconStyle);

  const int homeT10 = extra.hasHome ? (int)lroundf(extra.homeTemp * 10.0f) : -9999;
  const int homeH   = extra.hasHome ? extra.homeHum : -1;
  const bool homeChanged = (homeT10 != s_lastHomeT || homeH != s_lastHomeH);

  const int outT10 = extra.hasOut ? (int)lroundf(extra.outTemp * 10.0f) : -9999;
  const bool outChanged = (extra.hasOut != s_lastHasOut || outT10 != s_lastOutT);

  if (styleChanged || mm != s_lastMin || s_dirtyData) {
    drawClockDigits(hh, mm);
    s_lastMin   = mm;
    s_lastFont  = g_clockFont;
    s_lastColor = g_clockColor;
  }

  if (styleChanged || yday != s_lastYday || homeChanged || s_dirtyData) {
    drawDateAndHome(t, wx, extra);
    s_lastYday  = yday;
    s_lastDateC = g_dateColor;
    s_lastHomeT = homeT10;
    s_lastHomeH = homeH;
  }

  if (s_dirtyData || s_lastIconSt != g_iconStyle || outChanged) {
    drawCurrentWeather(wx, extra);
    drawForecastStrip(wx);
    s_lastIconSt = g_iconStyle;
    s_lastHasOut = extra.hasOut;
    s_lastOutT   = outT10;
    s_dirtyData  = false;
  }

  tickAnimations(wx);
}
