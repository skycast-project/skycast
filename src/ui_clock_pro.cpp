#include "ui_clock_pro.h"
#include "lgfx_crowpanel.h"
#include "ui.h"
#include "ui_anim.h"
#include "ui_clock.h"
#include "icons.h"
#include "moon.h"
#include "settings.h"
#include <esp_heap_caps.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

using lgfx::textdatum_t;

static const lgfx::IFont* const F_J16 = &lgfx::fonts::lgfxJapanGothic_16;
static const lgfx::IFont* const F_J20 = &lgfx::fonts::lgfxJapanGothic_20;
static const lgfx::IFont* const F_J24 = &lgfx::fonts::lgfxJapanGothic_24;
static const lgfx::IFont* const F_J32 = &lgfx::fonts::lgfxJapanGothic_32;
static const lgfx::IFont* const F_J40 = &lgfx::fonts::lgfxJapanGothic_40;

static const char* const WD_FULL[]   = {"воскресенье", "понедельник", "вторник", "среда",
                                        "четверг", "пятница", "суббота"};
static const char* const MONTH_GEN[] = {"января", "февраля", "марта", "апреля", "мая", "июня",
                                        "июля", "августа", "сентября", "октября", "ноября", "декабря"};
static const char* const WIND_DIR[]  = {"С", "СВ", "В", "ЮВ", "Ю", "ЮЗ", "З", "СЗ"};

// Кольцевой буфер истории давления
static constexpr int MAX_BARO_PTS = 24;
static int g_baroHist[MAX_BARO_PTS];
static int g_baroCount = 0;

// Кэш состояния для частичной перерисовки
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

static uint32_t s_lastAnimMs = 0;
static int      s_lastAnimFr = -1;

static uint16_t rgb16(uint32_t c) {
  return (uint16_t)((((c >> 16) & 0xF8) << 8) | (((c >> 8) & 0xFC) << 3) | ((c & 0xFF) >> 3));
}

// Буфер в PSRAM под масштабирование луны (180x180)
static uint16_t* getMoonScaleBuf() {
  static uint16_t* buf = nullptr;
  if (!buf) {
    buf = (uint16_t*)heap_caps_malloc(180 * 180 * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  }
  return buf;
}

static void blitMoonScaled(const uint16_t* src, int srcW, int srcH,
                           int dstX, int dstY, int dstW, int dstH) {
  if (!src || srcW <= 0 || srcH <= 0) return;
  bool oldSwap = gfx.getSwapBytes();
  gfx.setSwapBytes(true);

  if (srcW == dstW && srcH == dstH) {
    gfx.pushImage(dstX, dstY, dstW, dstH, src);
    gfx.setSwapBytes(oldSwap);
    return;
  }

  uint16_t* buf = getMoonScaleBuf();
  if (!buf || dstW > 180 || dstH > 180) {
    gfx.setSwapBytes(oldSwap);
    return;
  }

  for (int y = 0; y < dstH; ++y) {
    const uint16_t* row = src + (y * srcH / dstH) * srcW;
    for (int x = 0; x < dstW; ++x) {
      buf[y * dstW + x] = row[x * srcW / dstW];
    }
  }
  gfx.pushImage(dstX, dstY, dstW, dstH, buf);
  gfx.setSwapBytes(oldSwap);
}

// Расчёт ширины ЧЧ:ММ для точного центрирования uiClockDrawTime (все 7 стилей имеют пропорцию 1:2)
static int calcClockWidth(int h) {
  const int dw  = h / 2;
  const int gap = h / 12;
  const int cw  = h / 8;
  return 4 * dw + 3 * gap + cw;
}

// 1. Статическая сетка
static void drawClockProFrame() {
  using namespace ClockProLayout;
  gfx.fillScreen(COL_BG);

  gfx.drawFastVLine(X_SPLIT, 10, H - 20, COL_LINE);
  gfx.drawFastHLine(12, Y_SPLIT, X_SPLIT - 24, COL_LINE);
  gfx.drawFastVLine(X_BARO, Y_SPLIT + 12, H - Y_SPLIT - 24, COL_LINE);
  gfx.drawFastHLine(X_SPLIT + 12, 254, W - X_SPLIT - 24, COL_LINE);
  gfx.drawFastHLine(X_SPLIT + 12, 374, W - X_SPLIT - 24, COL_LINE);
}

// 2. Зона часов, даты и статуса
static void drawClockProTime(int hh, int mm, const char* dateStr,
                             const char* updStr, const char* ipStr) {
  using namespace ClockProLayout;

  gfx.fillRect(CLOCK_X, CLOCK_Y, CLOCK_W, CLOCK_H, COL_BG);
  int cw = calcClockWidth(CLOCK_H);
  int cx = CLOCK_X + (CLOCK_W - cw) / 2;
  if (cx < CLOCK_X) cx = CLOCK_X;
  uiClockDrawTime(cx, CLOCK_Y, CLOCK_H, hh, mm, rgb16(g_clockColor), -1);

  gfx.fillRect(12, DATE_Y, X_SPLIT - 24, 72, COL_BG);
  gfx.setFont(F_J24);
  gfx.setTextDatum(textdatum_t::top_center);
  gfx.setTextColor(rgb16(g_dateColor), COL_BG);
  gfx.drawString(dateStr, X_SPLIT / 2, DATE_Y);

  gfx.setFont(F_J16);
  gfx.setTextColor(COL_MUTED, COL_BG);
  gfx.setTextDatum(textdatum_t::top_left);
  gfx.drawString(updStr, 20, STATUS_Y);
  gfx.setTextDatum(textdatum_t::top_right);
  gfx.drawString(ipStr, X_SPLIT - 20, STATUS_Y);
}

// 3. Текущая погода + датчик ДОМ
static void drawClockProWeather(const Weather& wx, const ClockProExtra& extra) {
  using namespace ClockProLayout;
  gfx.fillRect(0, Y_SPLIT + 1, X_BARO - 1, H - Y_SPLIT - 1, COL_BG);

  const char* icCode = wx.hasCur ? wx.cur.icon : "01d";
  const char* animNm = uiAnimNameFor(icCode);
  if (g_iconStyle == 0 && uiAnimFrames(animNm) > 0) {
    uiAnimDraw(animNm, CUR_ICON_X, CUR_ICON_Y - 6, 128, 92);
    s_lastAnimFr = -1;
  } else {
    uiDrawWeatherIconScaled(icCode, CUR_ICON_X, CUR_ICON_Y + 6, CUR_ICON_W, CUR_ICON_H);
  }

  char buf[40];
  gfx.setTextDatum(textdatum_t::top_left);

  if (extra.hasOut || wx.hasCur) {
    float tVal = extra.hasOut ? extra.outTemp : wx.cur.temp;
    if (fabsf(tVal) < 0.05f) tVal = 0.0f;
    uint16_t tCol = (tVal < 0.0f) ? COL_COLD : COL_TEXT;
    gfx.setFont(F_J40);
    gfx.setTextSize(1.4f);
    gfx.setTextColor(tCol, COL_BG);
    snprintf(buf, sizeof(buf), tVal > 0.05f ? "+%.1f°" : "%.1f°", tVal);
    gfx.drawString(buf, CUR_TEMP_X, CUR_TEMP_Y);
    gfx.setTextSize(1.0f);

    if (wx.hasCur) {
      gfx.setFont(F_J20);
      gfx.setTextColor(COL_MUTED, COL_BG);
      snprintf(buf, sizeof(buf), "Ощущ. %+.0f°  %d%%", wx.cur.feels, wx.cur.humidity);
      gfx.drawString(buf, CUR_TEMP_X, CUR_TEMP_Y + 64);
    }
  } else {
    gfx.setFont(F_J32);
    gfx.setTextColor(COL_MUTED, COL_BG);
    gfx.drawString("--.-°C", CUR_TEMP_X, CUR_TEMP_Y + 14);
  }

  gfx.setFont(F_J24);
  gfx.setTextDatum(textdatum_t::top_center);
  if (extra.hasHome) {
    float ht = (fabsf(extra.homeTemp) < 0.05f) ? 0.0f : extra.homeTemp;
    gfx.setTextColor(COL_CYAN, COL_BG);
    if (extra.homeHum > 0) snprintf(buf, sizeof(buf), "ДОМ %+.1f°  %d%%", ht, extra.homeHum);
    else                   snprintf(buf, sizeof(buf), "ДОМ %+.1f°", ht);
  } else {
    gfx.setTextColor(COL_MUTED, COL_BG);
    strlcpy(buf, "ДОМ --.-°  --%", sizeof(buf));
  }
  gfx.drawString(buf, X_BARO / 2, HOME_Y);
}

// 4. Давление и столбиковый барограф
static void drawClockProPressure(int pressureMm, const int* history, int count) {
  using namespace ClockProLayout;
  gfx.fillRect(X_BARO + 2, Y_SPLIT + 2, X_SPLIT - X_BARO - 4, H - Y_SPLIT - 4, COL_BG);

  char buf[24];
  gfx.setTextDatum(textdatum_t::top_left);
  gfx.setFont(F_J16);
  gfx.setTextColor(COL_MUTED, COL_BG);
  gfx.drawString("ДАВЛЕНИЕ", BARO_X, Y_SPLIT + 14);

  gfx.setFont(F_J32);
  gfx.setTextColor(COL_TEXT, COL_BG);
  if (pressureMm > 0) snprintf(buf, sizeof(buf), "%d мм", pressureMm);
  else                strlcpy(buf, "--- мм", sizeof(buf));
  gfx.drawString(buf, BARO_X, Y_SPLIT + 42);

  gfx.setFont(F_J16);
  gfx.setTextColor(COL_MUTED, COL_BG);
  gfx.drawString("ИСТОРИЯ", BARO_X, Y_SPLIT + 90);

  if (!history || count <= 0) return;

  int minP = history[0], maxP = history[0];
  for (int i = 1; i < count; ++i) {
    if (history[i] < minP) minP = history[i];
    if (history[i] > maxP) maxP = history[i];
  }
  int range = (maxP - minP < 4) ? 4 : (maxP - minP);

  int gap = 3;
  int barW = (BARO_W - gap * (count - 1)) / count;
  if (barW > 16) barW = 16;
  if (barW < 2)  barW = 2;

  for (int i = 0; i < count; ++i) {
    int h = 8 + ((history[i] - minP) * (CHART_H - 8)) / range;
    int x = BARO_X + i * (barW + gap);
    int y = CHART_Y + CHART_H - h;
    uint16_t col = (i == count - 1) ? COL_CYAN : COL_BAR;
    gfx.fillRect(x, y, barW, h, col);
  }
}

// 5. Правая колонка: Луна + Восход/Закат + Ветер
static void drawClockProAstroWind(const Weather& wx, const ClockProExtra& extra) {
  using namespace ClockProLayout;
  gfx.fillRect(X_SPLIT + 2, 0, W - X_SPLIT - 2, 252, COL_BG);
  gfx.fillRect(X_SPLIT + 2, 256, W - X_SPLIT - 2, 116, COL_BG);
  gfx.fillRect(X_SPLIT + 2, 376, W - X_SPLIT - 2, H - 376, COL_BG);

  // Луна из moon.bin
  const uint16_t* mFrame = moonFrame(extra.moonPhaseIdx);
  if (mFrame) {
    blitMoonScaled(mFrame, moonW(), moonH(), MOON_X, MOON_Y, MOON_S, MOON_S);
  } else {
    gfx.drawCircle(RIGHT_CX, MOON_Y + MOON_S / 2, MOON_S / 2 - 4, COL_MUTED);
  }

  char buf[32];
  gfx.setFont(F_J20);
  gfx.setTextDatum(textdatum_t::top_center);
  gfx.setTextColor(COL_MUTED, COL_BG);
  snprintf(buf, sizeof(buf), "Луна %d%%", extra.moonPct);
  gfx.drawString(buf, RIGHT_CX, MOON_PCT_Y);

  // Восход и закат
  char srStr[8] = "--:--", ssStr[8] = "--:--";
  if (wx.hasCur && wx.cur.sunrise > 0) {
    tm sr, ss;
    localtime_r(&wx.cur.sunrise, &sr);
    localtime_r(&wx.cur.sunset, &ss);
    snprintf(srStr, sizeof(srStr), "%02d:%02d", sr.tm_hour, sr.tm_min);
    snprintf(ssStr, sizeof(ssStr), "%02d:%02d", ss.tm_hour, ss.tm_min);
  }

  gfx.setFont(F_J16);
  gfx.setTextColor(COL_MUTED, COL_BG);
  gfx.drawString("Восход", X_SPLIT + 66, SUN_Y + 6);
  gfx.drawString("Закат",  X_SPLIT + 184, SUN_Y + 6);

  gfx.setFont(F_J24);
  gfx.setTextColor(COL_TEXT, COL_BG);
  gfx.drawString(srStr, X_SPLIT + 66, SUN_Y + 38);
  gfx.drawString(ssStr, X_SPLIT + 184, SUN_Y + 38);

  // Ветер
  gfx.setFont(F_J20);
  gfx.setTextColor(COL_MUTED, COL_BG);
  gfx.drawString("Ветер", RIGHT_CX, WIND_Y);

  gfx.setFont(F_J24);
  gfx.setTextColor(COL_TEXT, COL_BG);
  if (wx.hasCur) {
    const char* dir = WIND_DIR[((wx.cur.windDeg + 22) / 45) % 8];
    snprintf(buf, sizeof(buf), "%.1f м/с %s", wx.cur.wind, dir);
  } else {
    strlcpy(buf, "-- м/с", sizeof(buf));
  }
  gfx.drawString(buf, RIGHT_CX, WIND_Y + 32);
}

static void tickProIconAnim(const Weather& wx) {
  using namespace ClockProLayout;
  if (g_iconStyle != 0 || !wx.hasCur) return;
  const uint32_t now = millis();
  if (now - s_lastAnimMs < 160) return;
  s_lastAnimMs = now;
  const char* nm = uiAnimNameFor(wx.cur.icon);
  const int frames = uiAnimFrames(nm);
  if (frames <= 0) return;
  const int f = (int)((now / 160) % (uint32_t)frames);
  if (f == s_lastAnimFr) return;
  s_lastAnimFr = f;
  uiAnimDraw(nm, CUR_ICON_X, CUR_ICON_Y - 6, 128, 92);
}

// ---------- публичный API ----------
void uiClockProPushPressure(int pressureMmHg) {
  if (pressureMmHg <= 0) return;
  if (g_baroCount > 0 && g_baroHist[g_baroCount - 1] == pressureMmHg) return;
  if (g_baroCount < MAX_BARO_PTS) {
    g_baroHist[g_baroCount++] = pressureMmHg;
  } else {
    memmove(g_baroHist, g_baroHist + 1, (MAX_BARO_PTS - 1) * sizeof(int));
    g_baroHist[MAX_BARO_PTS - 1] = pressureMmHg;
  }
  s_dirtyData = true;
}

void uiClockProInvalidate() {
  s_dirtyData = true;
}

void uiClockProOpen() {
  drawClockProFrame();
  s_lastMin    = -1;
  s_lastYday   = -1;
  s_lastFont   = 255;
  s_lastColor  = 0;
  s_lastDateC  = 0;
  s_lastIconSt = 255;
  s_lastHomeT  = -9999;
  s_lastHomeH  = -1;
  s_lastOutT   = -9999;
  s_lastHasOut = false;
  s_lastAnimFr = -1;
  s_dirtyData  = true;
}

void uiClockProTick(const tm* t, const Weather& wx, const ClockProExtra& extra) {
  int hh   = t ? t->tm_hour : 0;
  int mm   = t ? t->tm_min  : 0;
  int yday = t ? t->tm_yday : -1;

  bool styleChanged = (s_lastFont != g_clockFont ||
                       s_lastColor != g_clockColor ||
                       s_lastDateC != g_dateColor ||
                       s_lastIconSt != g_iconStyle);

  int homeT10 = extra.hasHome ? (int)lroundf(extra.homeTemp * 10.0f) : -9999;
  int homeH   = extra.hasHome ? extra.homeHum : -1;
  bool homeChanged = (homeT10 != s_lastHomeT || homeH != s_lastHomeH);

  int outT10 = extra.hasOut ? (int)lroundf(extra.outTemp * 10.0f) : -9999;
  bool outChanged = (extra.hasOut != s_lastHasOut || outT10 != s_lastOutT);

  if (styleChanged || mm != s_lastMin || yday != s_lastYday || s_dirtyData) {
    char dateBuf[64] = "Ожидание NTP...";
    if (t) {
      snprintf(dateBuf, sizeof(dateBuf), "%d %s, %s",
               t->tm_mday, MONTH_GEN[t->tm_mon], WD_FULL[t->tm_wday]);
    }

    char updBuf[48] = "Погода: нет данных";
    if (wx.updated > 0) {
      tm ut;
      localtime_r(&wx.updated, &ut);
      snprintf(updBuf, sizeof(updBuf), "Обн. %02d:%02d", ut.tm_hour, ut.tm_min);
    }

    drawClockProTime(hh, mm, dateBuf, updBuf, extra.ipStr);
    s_lastMin   = mm;
    s_lastYday  = yday;
    s_lastFont  = g_clockFont;
    s_lastColor = g_clockColor;
    s_lastDateC = g_dateColor;
  }

  if (s_dirtyData || styleChanged || homeChanged || outChanged) {
    drawClockProWeather(wx, extra);
    s_lastHomeT  = homeT10;
    s_lastHomeH  = homeH;
    s_lastHasOut = extra.hasOut;
    s_lastOutT   = outT10;
  }

  if (s_dirtyData || styleChanged) {
    drawClockProPressure(wx.hasCur ? wx.cur.pressureMmHg : 0, g_baroHist, g_baroCount);
    drawClockProAstroWind(wx, extra);
    s_lastIconSt = g_iconStyle;
    s_dirtyData  = false;
  }

  tickProIconAnim(wx);
}
