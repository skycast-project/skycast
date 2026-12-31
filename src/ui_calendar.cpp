#include "ui_calendar.h"
#include "ui_fonts.h"
#include "ui_style.h"
#include "lgfx_crowpanel.h"
#include "settings.h"
#include <stdio.h>
#include <string.h>
#include <time.h>

#define CAL_RGB16(r, g, b) ((uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3)))

static const uint16_t C_BG   = CAL_RGB16(6, 9, 16);
static const uint16_t C_CARD = CAL_RGB16(15, 22, 36);
static const uint16_t C_LINE = CAL_RGB16(36, 48, 68);
static const uint16_t C_TEXT = CAL_RGB16(248, 250, 252);
static const uint16_t C_DIM  = CAL_RGB16(148, 163, 184);
static const uint16_t C_MUTE = CAL_RGB16(96, 112, 136);
static const uint16_t C_CYAN = CAL_RGB16(56, 189, 248);
static const uint16_t C_GOLD = CAL_RGB16(251, 191, 36);
static const uint16_t C_RED  = CAL_RGB16(248, 113, 113);
static const uint16_t C_OK   = CAL_RGB16(52, 211, 153);

static const char* const MONTH_NOM[] = {
  "Январь", "Февраль", "Март", "Апрель", "Май", "Июнь",
  "Июль", "Август", "Сентябрь", "Октябрь", "Ноябрь", "Декабрь"
};
static const char* const MONTH_GEN[] = {
  "января", "февраля", "марта", "апреля", "мая", "июня",
  "июля", "августа", "сентября", "октября", "ноября", "декабря"
};
static const char* const WD_FULL[] = {
  "Воскресенье", "Понедельник", "Вторник", "Среда", "Четверг", "Пятница", "Суббота"
};
static const char* const WD_HDR[] = {"Пн", "Вт", "Ср", "Чт", "Пт", "Сб", "Вс"};

struct Holiday { uint8_t d, m; const char* name; };
static const Holiday kHolidays[] = {
  {1,  1, "Новый год"},
  {7,  1, "Рождество"},
  {23, 2, "День защитника От."},
  {8,  3, "8 Марта"},
  {1,  5, "Праздник Весны и Труда"},
  {9,  5, "День Победы"},
  {12, 6, "День России"},
  {4, 11, "День народного единства"},
  {31,12, "Канун Нового года"}
};
static const int kHolidayN = (int)(sizeof(kHolidays) / sizeof(kHolidays[0]));

static LGFX_Sprite spr(&gfx);
static bool        sprReady = false;
static int         viewYear  = 2026;
static int         viewMonth = 0;   // 0..11
static int         lastMin   = -1;
static bool        lastToast = false;

static int daysInMonth(int y, int m0) {
  static const int dm[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  if (m0 == 1 && ((y % 4 == 0 && y % 100 != 0) || (y % 400 == 0))) return 29;
  return dm[m0];
}

// День недели (0=Пн .. 6=Вс) для 1-го числа месяца (формула Сакамото)
static int firstWeekdayMon0(int y, int m0) {
  static const int t[] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4};
  int m = m0 + 1;
  if (m < 3) y -= 1;
  int sun0 = (y + y / 4 - y / 100 + y / 400 + t[m - 1] + 1) % 7;
  return (sun0 + 6) % 7;
}

static bool hasMarker(int d, int m1, bool& isUser) {
  isUser = false;
  for (int i = 0; i < CAL_EVENT_MAX; i++) {
    if (g_calEvents[i].day == d && g_calEvents[i].month == m1 && g_calEvents[i].title[0]) {
      isUser = true;
      return true;
    }
  }
  for (int i = 0; i < kHolidayN; i++) {
    if (kHolidays[i].d == d && kHolidays[i].m == m1) return true;
  }
  return false;
}

static int dayOfYearSimple(int y, int m1, int d) {
  int s = 0;
  for (int i = 0; i < m1 - 1; i++) s += daysInMonth(y, i);
  return s + d;
}

static void drawAll() {
  if (!sprReady) return;
  uiStyleHeader(spr, "Календарь", "< назад", ST_CYAN);

  tm nowT{};
  bool haveT = localTimeNow(&nowT);
  int curY = haveT ? (nowT.tm_year + 1900) : 2026;
  int curM = haveT ? nowT.tm_mon : 0;
  int curD = haveT ? nowT.tm_mday : 1;

  // Левая карточка: сетка месяца (x=24..496, y=72..446)
  const int lx = 24, ly = 72, lw = 472, lh = 374;
  uiStyleCard(spr, lx, ly, lw, lh, 16);

  // Навигация < Месяц Год >
  spr.fillRoundRect(lx + 14, ly + 12, 46, 36, 10, CAL_RGB16(24, 36, 56));
  spr.drawRoundRect(lx + 14, ly + 12, 46, 36, 10, C_LINE);
  sfDraw(spr, SF20, "<", lx + 37, ly + 30, C_TEXT, SF_MC);

  spr.fillRoundRect(lx + lw - 60, ly + 12, 46, 36, 10, CAL_RGB16(24, 36, 56));
  spr.drawRoundRect(lx + lw - 60, ly + 12, 46, 36, 10, C_LINE);
  sfDraw(spr, SF20, ">", lx + lw - 37, ly + 30, C_TEXT, SF_MC);

  char hdr[32];
  snprintf(hdr, sizeof(hdr), "%s %d", MONTH_NOM[viewMonth], viewYear);
  sfDraw(spr, SF26, hdr, lx + lw / 2, ly + 30, C_TEXT, SF_MC);

  // Заголовки дней недели
  const int cellW = (lw - 28) / 7;   // 63
  const int gx0 = lx + 14;
  for (int i = 0; i < 7; i++) {
    sfDraw(spr, SF15, WD_HDR[i], gx0 + i * cellW + cellW / 2, ly + 68, i >= 5 ? C_RED : C_DIM, SF_MC);
  }
  spr.drawFastHLine(lx + 14, ly + 86, lw - 28, CAL_RGB16(26, 38, 56));

  // Числа месяца
  int startCol = firstWeekdayMon0(viewYear, viewMonth);
  int totalDays = daysInMonth(viewYear, viewMonth);
  const int rowH = 46;
  for (int d = 1; d <= totalDays; d++) {
    int idx = startCol + (d - 1);
    int col = idx % 7;
    int row = idx / 7;
    if (row >= 6) break;
    int cx = gx0 + col * cellW + cellW / 2;
    int cy = ly + 114 + row * rowH;

    bool isToday = (viewYear == curY && viewMonth == curM && d == curD);
    bool isUser = false;
    bool marked = hasMarker(d, viewMonth + 1, isUser);

    if (isToday) {
      spr.fillRoundRect(cx - 24, cy - 20, 48, 38, 12, C_CYAN);
    } else if (marked) {
      sfFillGlassRoundRect(spr, cx - 24, cy - 20, 48, 38, 12, isUser ? C_GOLD : C_RED, 34, isUser ? C_GOLD : C_RED, 140);
    }

    char db[4]; snprintf(db, sizeof(db), "%d", d);
    uint16_t colTxt = isToday ? CAL_RGB16(6, 10, 18) : (col >= 5 ? C_RED : C_TEXT);
    sfDraw(spr, SF20, db, cx, cy - 2, colTxt, SF_MC);

    if (marked) {
      spr.fillCircle(cx, cy + 13, 3, isToday ? CAL_RGB16(6, 10, 18) : (isUser ? C_GOLD : C_RED));
    }
  }

  // Правая колонка (x=508..776): «Сегодня» + «Ближайшие события»
  const int rx = 508, rw = 268;
  uiStyleCard(spr, rx, ly, rw, 142, 16, C_CYAN, CAL_RGB16(18, 28, 46));
  sfDraw(spr, SF12, "СЕГОДНЯ", rx + 14, ly + 10, C_CYAN, SF_TL);

  char bigD[8]; snprintf(bigD, sizeof(bigD), "%d", curD);
  sfDraw(spr, SF68, bigD, rx + 16, ly + 32, C_TEXT, SF_TL);
  sfDrawFit(spr, MONTH_GEN[curM], rx + 114, ly + 42, rw - 126, C_GOLD, SF_TL, SF20, SF15, SF12);
  if (haveT) {
    sfDrawFit(spr, WD_FULL[nowT.tm_wday], rx + 114, ly + 72, rw - 126, C_DIM, SF_TL, SF15, SF12, SF12);
  }
  char yb[16]; snprintf(yb, sizeof(yb), "%d год", curY);
  sfDraw(spr, SF12, yb, rx + 114, ly + 102, C_MUTE, SF_TL);

  // Список ближайших событий и праздников (до 5 штук)
  const int ey = ly + 154, eh = lh - 154;
  uiStyleCard(spr, rx, ey, rw, eh, 16);
  sfDraw(spr, SF12, "БЛИЖАЙШИЕ ДАТЫ", rx + 14, ey + 10, C_GOLD, SF_TL);

  struct UpItem { int daysAway; uint8_t d, m; const char* title; bool user; };
  UpItem items[20];
  int in = 0;
  int todayDoy = dayOfYearSimple(curY, curM + 1, curD);
  int yearLen = ((curY % 4 == 0 && curY % 100 != 0) || curY % 400 == 0) ? 366 : 365;

  auto addItem = [&](uint8_t d, uint8_t m, const char* nm, bool user) {
    if (d < 1 || d > 31 || m < 1 || m > 12 || !nm || !nm[0] || in >= 20) return;
    int doy = dayOfYearSimple(curY, m, d);
    int diff = doy - todayDoy;
    if (diff < 0) diff += yearLen;
    items[in++] = {diff, d, m, nm, user};
  };

  for (int i = 0; i < CAL_EVENT_MAX; i++) addItem(g_calEvents[i].day, g_calEvents[i].month, g_calEvents[i].title, true);
  for (int i = 0; i < kHolidayN; i++)     addItem(kHolidays[i].d, kHolidays[i].m, kHolidays[i].name, false);

  // Простая сортировка по daysAway
  for (int i = 0; i < in - 1; i++) {
    for (int j = i + 1; j < in; j++) {
      if (items[j].daysAway < items[i].daysAway) { UpItem tmp = items[i]; items[i] = items[j]; items[j] = tmp; }
    }
  }

  for (int i = 0; i < in && i < 5; i++) {
    int y = ey + 34 + i * 36;
    if (i > 0) spr.drawFastHLine(rx + 12, y - 4, rw - 24, CAL_RGB16(24, 34, 52));
    spr.fillCircle(rx + 18, y + 12, 4, items[i].user ? C_GOLD : C_RED);

    char when[20];
    if (items[i].daysAway == 0)      strlcpy(when, "СЕГОДНЯ", sizeof(when));
    else if (items[i].daysAway == 1) strlcpy(when, "завтра", sizeof(when));
    else                             snprintf(when, sizeof(when), "%02d.%02d", items[i].d, items[i].m);
    int ww = sfTextWidth(SF12, when);
    int maxTitleW = rw - 52 - ww;
    if (maxTitleW < 60) maxTitleW = 60;

    spr.setClipRect(rx + 26, y - 2, maxTitleW + 2, 30);
    sfDrawFit(spr, items[i].title, rx + 28, y + 3, maxTitleW, C_TEXT, SF_TL, SF15, SF12, SF12);
    spr.clearClipRect();

    sfDraw(spr, SF12, when, rx + rw - 12, y + 6,
           items[i].daysAway == 0 ? C_OK : (items[i].daysAway <= 3 ? C_GOLD : C_DIM), SF_TR);
  }

  sfDraw(spr, SF12, "Стрелки < > — смена месяца  •  Ваши даты задаются в /settings", 400, 456, C_MUTE, SF_TC);
  sfNavToastDrawSprite(spr);
  gfxPushSpriteDiff(spr);
}

void uiCalendarOpen() {
  if (!sprReady) {
    spr.setPsram(true);
    spr.setColorDepth(16);
    sprReady = spr.createSprite(800, 480) != nullptr;
    if (!sprReady) return;
  }
  tm t;
  if (localTimeNow(&t)) {
    viewYear = t.tm_year + 1900;
    viewMonth = t.tm_mon;
    lastMin = t.tm_min;
  }
  lastToast = sfNavToastActive();
  drawAll();
}

void uiCalendarClose() {
  if (sprReady) {
    spr.deleteSprite();
    sprReady = false;
  }
}

void uiCalendarTick() {
  if (!sprReady) return;
  static uint32_t lastStSig = 0xFFFFFFFFUL;
  tm t;
  int m = localTimeNow(&t) ? t.tm_min : -2;
  bool ta = sfNavToastActive();
  uint32_t stSig = uiStyleSig();
  if (m != lastMin || ta != lastToast || stSig != lastStSig) {
    lastMin = m;
    lastToast = ta;
    lastStSig = stSig;
    drawAll();
  }
}

bool uiCalendarTouch(int x, int y) {
  if (y < 64) return true;
  // Кнопки < и > смены месяца
  if (y >= 78 && y <= 130) {
    if (x >= 28 && x <= 96) {
      viewMonth--;
      if (viewMonth < 0) { viewMonth = 11; viewYear--; }
      drawAll();
      return false;
    }
    if (x >= 426 && x <= 496) {
      viewMonth++;
      if (viewMonth > 11) { viewMonth = 0; viewYear++; }
      drawAll();
      return false;
    }
    if (x >= 100 && x <= 420) {
      tm t;
      if (localTimeNow(&t)) { viewYear = t.tm_year + 1900; viewMonth = t.tm_mon; }
      drawAll();
      return false;
    }
  }
  return false;
}
