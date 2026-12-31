#include "ui_clock.h"
#include "ui_fonts.h"
#include "ui_style.h"
#include "lgfx_crowpanel.h"
#include "settings.h"
#include "integrations.h"
#include "wsensors.h"
#include "clock_western.h"   // цифры стиля «Западный» (стиль 6)
#include "clock_marquee.h"   // глифы бегущей строки в том же стиле
#include "clock_flip.h"      // цифры-«перекидные карточки» (стиль 7)
#include <esp_heap_caps.h>
#include <math.h>

// ---------- цвета и шрифты ----------
#define RGB16(r, g, b) ((uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3)))
static const uint16_t C_BG      = 0x0000;
static const uint16_t C_TEXT    = RGB16(255, 255, 255);
static const uint16_t C_DIM     = RGB16(170, 180, 196);
static const uint16_t C_ACC     = RGB16(255, 196, 0);
static const uint16_t C_COLD    = RGB16(66, 196, 255);
static const uint16_t C_DIG     = RGB16(235, 245, 255);   // цифры часов
static const uint16_t C_DIG_OFF = RGB16(30, 38, 52);      // погашенные сегменты (еле видны)
static const uint16_t C_SEC     = RGB16(255, 196, 0);    // секунды
static const uint16_t C_SEC_OFF = RGB16(40, 36, 16);
static const uint16_t C_WEST_SHADOW = RGB16(54, 70, 96);    // тень объёмных цифр
static const uint16_t C_WEST_RIM    = RGB16(150, 168, 190); // светлая обводка вокруг тени

#define F_D72 (&lgfx::fonts::DejaVu72)

using lgfx::textdatum_t;

// ---------- геометрия ----------
static int HY = 80;                                                         // верх основных цифр (зависит от раскладки)
static const int HW = 125, HH = 250, HT = 26, HG = 18, HCW = 50;           // основные цифры
static const int HX = 24;
static int SY = 80;                                                         // верх секунд (зависит от раскладки)
static const int SW = 46, SH = 92, ST = 11;                                 // секунды
static const int SX0 = 664, SX1 = 720;
// Раскладка 1 ("Дата сверху"): дата по центру вверху, часы ниже, секунды по нижней линии часов, над ними день недели
static const int L1_HY = 104;
static const int L1_DATE_CY = 50;                                           // центр строки даты по вертикали
static const int L1_WD_GAP = 8;                                             // зазор между днём недели и секундами
static const int DATE_X = 640, DATE_Y = 190, DATE_W = 150, DATE_H = 170;    // блок дня недели и даты
static const int SCR_Y = 404, SCR_H = 68;                                   // бегущая строка
static const float SCROLL_PX_PER_MS = 0.14f;                                // 140 пикселей в секунду

static const char* WD_SHORT[] = {"ВС", "ПН", "ВТ", "СР", "ЧТ", "ПТ", "СБ"};
static const char* WD_ABBR[]  = {"Вс", "Пн", "Вт", "Ср", "Чт", "Пт", "Сб"};     // для раскладки 1
static const char* WD_FULL[]  = {"воскресенье", "понедельник", "вторник", "среда",
                                 "четверг", "пятница", "суббота"};
static const char* MONTH_GEN[] = {"января", "февраля", "марта", "апреля", "мая", "июня",
                                  "июля", "августа", "сентября", "октября", "ноября", "декабря"};
static const char* WIND_DIR[] = {"С", "СВ", "В", "ЮВ", "Ю", "ЮЗ", "З", "СЗ"};
// Полные названия направлений - для бегущей строки (порядок тот же: 0 = север)
static const char* WIND_FULL[] = {"северный", "северо-восточный", "восточный", "юго-восточный",
                                  "южный", "юго-западный", "западный", "северо-западный"};

// сегменты: бит 0 = a (верх), 1 = b (верхний правый), 2 = c (нижний правый),
// 3 = d (низ), 4 = e (нижний левый), 5 = f (верхний левый), 6 = g (середина)
static const uint8_t SEG_MASK[10] = {
  0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F
};

// ---------- состояние ----------
static int  shownDigit[6];     // 0..3 - ЧЧММ, 4..5 - секунды; -2 = ещё не рисовали
static int  shownColon = -1;
static int  shownDay = -1;
static uint8_t shownFont = 255;   // стиль цифр, которым нарисован экран
static uint8_t shownLayout = 255; // раскладка, по которой нарисован экран
static uint32_t shownColor = 0;   // цвет цифр, которым нарисован экран
static uint8_t shownTextFont = 255; // шрифт текста, которым нарисована дата
static int  colonX = 0;
static int  digX[4];

static lgfx::LGFX_Sprite scr(&gfx);
static bool scrReady = false;

static Weather wxCopy;
static bool    haveWx = false;

#define MAX_LINES 6
#define LINE_BUF_LEN 300
#define RX_LINE_BASE 100                 // lineId >= 100: строки приёма (0 MQTT, 1 Народмон, 2 датчики Wi-Fi), цвет и скорость - из integrations
static char (*lines)[LINE_BUF_LEN] = nullptr;
static void ensureLinesBuf() {
  if (!lines) {
    lines = (char (*)[LINE_BUF_LEN])heap_caps_calloc(MAX_LINES, LINE_BUF_LEN, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!lines) lines = (char (*)[LINE_BUF_LEN])calloc(MAX_LINES, LINE_BUF_LEN);
  }
}
static uint8_t  lineId[MAX_LINES];   // индекс строки в настройках g_set.line[] или RX_LINE_BASE + источник
static int      nLines = 0, curLine = 0;
static float    scrollOff = 800;
static uint32_t lastFrame = 0;

static uint16_t clkBg()     { return gfxTintCol(uiStyleBgBaseCol()); }
static uint16_t clkCardBg() { return gfxTintCol((g_uiTheme == 2) ? RGB16(11, 16, 27) : RGB16(14, 22, 38)); }
static uint16_t clkBrdCol() { return gfxTintCol((g_uiTheme == 2) ? RGB16(36, 48, 68) : RGB16(54, 78, 114)); }

static void drawClock01Backdrop() {
  const uint16_t bg  = clkBg();
  const uint16_t brd = clkBrdCol();
  gfx.fillScreen(bg);
  // Современная скруглённая рамка вокруг зоны больших часов (0..394)
  gfx.drawRoundRect(10, 6, 780, 390, 18, brd);
  gfx.drawFastHLine(28, 7, 744, gfxTintCol(RGB16(72, 116, 168)));
}

static uint16_t rgb16(uint32_t c) { return RGB16((c >> 16) & 0xFF, (c >> 8) & 0xFF, c & 0xFF); }

// Цвет цифр часов (настройка) и его затемнённый вариант для подписей
static uint16_t clockCol() { return (g_clockLayout < 2) ? gfxTintCol(rgb16(g_clockColor)) : rgb16(g_clockColor); }
static uint16_t dateCol()  { return (g_clockLayout < 2) ? gfxTintCol(rgb16(g_dateColor))  : rgb16(g_dateColor); }
static uint16_t wdCol()    { return (g_clockLayout < 2) ? gfxTintCol(rgb16(g_weekdayColor)) : rgb16(g_weekdayColor); }
static uint16_t monthCol() { return (g_clockLayout < 2) ? gfxTintCol(rgb16(g_monthColor)) : rgb16(g_monthColor); }
static uint16_t secCol()   { return (g_clockLayout < 2) ? gfxTintCol(rgb16(g_secColor))   : rgb16(g_secColor); }
static uint16_t clockColDim(int pct) {
  uint16_t c = clockCol();
  int r = ((c >> 11) & 0x1F) * pct / 100;
  int g = ((c >> 5) & 0x3F) * pct / 100;
  int b = (c & 0x1F) * pct / 100;
  return (uint16_t)((r << 11) | (g << 5) | b);
}
// скорость 1..10 -> пикселей в миллисекунду (40..310 пикс/с)
static float speedPxPerMs(int s) {
  if (s < 1) s = 1;
  if (s > 10) s = 10;
  return (40.0f + (s - 1) * 30.0f) / 1000.0f;
}

// ---------- стили цифр (выбор: g_clockFont) ----------
// 0 скруглённые сегменты, 1 шестигранные LED, 2 тонкие, 3 блоки, 4 точечная матрица 5x7

// один сегмент: горизонтальный, если w >= h
static void seg(int x, int y, int w, int h, uint16_t c) {
  const bool horiz = w >= h;
  switch (g_clockFont) {
    case 1: {   // шестигранник: прямоугольник и два треугольника по краям
      if (horiz) {
        int k = h / 2;
        gfx.fillRect(x + k, y, w - 2 * k, h, c);
        gfx.fillTriangle(x, y + k, x + k, y, x + k, y + h - 1, c);
        gfx.fillTriangle(x + w - 1, y + k, x + w - k - 1, y, x + w - k - 1, y + h - 1, c);
      } else {
        int k = w / 2;
        gfx.fillRect(x, y + k, w, h - 2 * k, c);
        gfx.fillTriangle(x + k, y, x, y + k, x + w - 1, y + k, c);
        gfx.fillTriangle(x + k, y + h - 1, x, y + h - k - 1, x + w - 1, y + h - k - 1, c);
      }
      break;
    }
    case 2: {   // тонкий: та же ось, толщина около 40%
      if (horiz) { int nh = h * 2 / 5 < 3 ? 3 : h * 2 / 5; y += (h - nh) / 2; h = nh; }
      else       { int nw = w * 2 / 5 < 3 ? 3 : w * 2 / 5; x += (w - nw) / 2; w = nw; }
      gfx.fillRoundRect(x, y, w, h, (w < h ? w : h) / 2, c);
      break;
    }
    case 3:     // блок: почти прямые углы
      gfx.fillRoundRect(x, y, w, h, 3, c);
      break;
    default: {  // 0: скруглённый (таблетка)
      int r = (w < h ? w : h) / 2;
      gfx.fillRoundRect(x, y, w, h, r, c);
    }
  }
}

// ---------- стиль 6: каллиграфические цифры и дата (clock_western.h) ----------
static uint16_t* westBuf = nullptr;   // общий буфер под глиф в PSRAM (до 125x250)

// Глиф хранится по 2 бита на точку: 0 - фон, 1 - фигура. fitW > 0 - сжать по ширине.
static void drawGlyph(const ClockGlyph& g, int x, int y, uint16_t col, int fitW = 0) {
  if (!westBuf) westBuf = (uint16_t*)heap_caps_malloc(125 * 250 * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!westBuf || !g.data || !g.w || !g.h) return;
  const int dw = (fitW > 0 && fitW < (int)g.w) ? fitW : (int)g.w;
  const int dh = (int)g.h * dw / (int)g.w;
  const uint8_t* src = g.data;
  int n = 0;
  for (int dy = 0; dy < dh; dy++) {
    const int sy = dy * g.h / dh;
    for (int dx = 0; dx < dw; dx++) {
      const int idx = sy * g.w + (dx * g.w / dw);
      const uint8_t v = (src[idx >> 2] >> ((idx & 3) * 2)) & 3;
      westBuf[n++] = (v == 1) ? col : clkBg();
    }
  }
  bool oldSwap = gfx.getSwapBytes();
  gfx.setSwapBytes(true);
  gfx.pushImage(x, y, dw, dh, westBuf);
  gfx.setSwapBytes(oldSwap);
}

static void drawWestDigit(int x, int y, int w, int h, int val, uint16_t face) {
  if (val < 0 || val > 9) { gfx.fillRect(x, y, w, h, clkBg()); return; }
  drawGlyph((w >= 100) ? CLOCK_TBIG[val] : CLOCK_TSMALL[val], x, y, face);
}

// Ширина строки из цифр таблицы tbl (с зазором gap между ними)
static int digitsWidth(const char* s, const ClockGlyph* tbl, int gap) {
  int w = 0;
  for (const char* p = s; *p; p++) w += tbl[*p - '0'].w + gap;
  return w > 0 ? w - gap : 0;
}
static void drawDigits(const char* s, const ClockGlyph* tbl, int x, int y, int gap, uint16_t col) {
  for (const char* p = s; *p; p++) {
    const ClockGlyph& g = tbl[*p - '0'];
    drawGlyph(g, x, y, col);
    x += g.w + gap;
  }
}

// Стиль 7: перекидная карточка - светлая плашка, тёмная цифра и перекладина
static void drawFlipDigit(int x, int y, int w, int h, int val) {
  const uint16_t bg = clkBg();
  if (val < 0 || val > 9) { gfx.fillRect(x, y, w, h, bg); return; }
  if (!westBuf) westBuf = (uint16_t*)heap_caps_malloc(125 * 250 * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!westBuf) return;
  const FlipGlyph& g = (w >= 100) ? FLIP_BIG[val] : FLIP_SMALL[val];
  const uint16_t card = gfxTintCol(RGB16(232, 236, 244)), ink = gfxTintCol(RGB16(18, 22, 32));
  const int n = g.w * g.h;
  for (int i = 0; i < n; i++) {
    const uint8_t v = (g.data[i >> 2] >> ((i & 3) * 2)) & 3;
    westBuf[i] = (v == 1) ? card : (v == 2) ? ink : bg;
  }
  bool oldSwap = gfx.getSwapBytes();
  gfx.setSwapBytes(true);
  gfx.pushImage(x, y, g.w, g.h, westBuf);
  gfx.setSwapBytes(oldSwap);
}

static void drawFlipDigitH(int x, int y, int targetH, int val) {
  const uint16_t bg = clkBg();
  if (val < 0 || val > 9) return;
  if (!westBuf) westBuf = (uint16_t*)heap_caps_malloc(125 * 250 * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!westBuf) return;
  const FlipGlyph& g = FLIP_SMALL[val];
  const int dh = targetH;
  const int dw = (int)g.w * dh / (int)g.h;
  if (dw <= 0 || dh <= 0 || dw * dh > 125 * 250) return;
  const uint16_t card = gfxTintCol(RGB16(232, 236, 244)), ink = gfxTintCol(RGB16(18, 22, 32));
  for (int dy = 0; dy < dh; dy++) {
    const int sy = dy * g.h / dh;
    for (int dx = 0; dx < dw; dx++) {
      const int idx = sy * g.w + (dx * g.w / dw);
      const uint8_t v = (g.data[idx >> 2] >> ((idx & 3) * 2)) & 3;
      westBuf[dy * dw + dx] = (v == 1) ? card : (v == 2) ? ink : bg;
    }
  }
  bool oldSwap = gfx.getSwapBytes();
  gfx.setSwapBytes(true);
  gfx.pushImage(x, y, dw, dh, westBuf);
  gfx.setSwapBytes(oldSwap);
}
// точечная матрица 5 столбцов x 7 строк
static const uint8_t DOT57[10][7] = {
  {0b01110, 0b10001, 0b10011, 0b10101, 0b11001, 0b10001, 0b01110},
  {0b00100, 0b01100, 0b00100, 0b00100, 0b00100, 0b00100, 0b01110},
  {0b01110, 0b10001, 0b00001, 0b00010, 0b00100, 0b01000, 0b11111},
  {0b11110, 0b00001, 0b00001, 0b01110, 0b00001, 0b00001, 0b11110},
  {0b00010, 0b00110, 0b01010, 0b10010, 0b11111, 0b00010, 0b00010},
  {0b11111, 0b10000, 0b11110, 0b00001, 0b00001, 0b10001, 0b01110},
  {0b00110, 0b01000, 0b10000, 0b11110, 0b10001, 0b10001, 0b01110},
  {0b11111, 0b00001, 0b00010, 0b00100, 0b01000, 0b01000, 0b01000},
  {0b01110, 0b10001, 0b10001, 0b01110, 0b10001, 0b10001, 0b01110},
  {0b01110, 0b10001, 0b10001, 0b01111, 0b00001, 0b00010, 0b01100},
};

static void drawDigitDots(int x, int y, int w, int h, int val, uint16_t on, uint16_t off) {
  const int cw = w / 5, ch = h / 7;
  const int r = ((cw < ch ? cw : ch) * 42) / 100;
  const int x0 = x + (w - 5 * cw) / 2;
  const bool ok = (val >= 0 && val <= 9);
  for (int row = 0; row < 7; row++) {
    for (int col = 0; col < 5; col++) {
      bool lit = ok && ((DOT57[val][row] >> (4 - col)) & 1);
      gfx.fillCircle(x0 + col * cw + cw / 2, y + row * ch + ch / 2, r, lit ? on : off);
    }
  }
}

// val < 0 - все сегменты погашены
static void drawDigit(int x, int y, int w, int h, int t, int val, uint16_t on, uint16_t off) {
  if (g_clockFont == 5) { drawWestDigit(x, y, w, h, val, on); return; }
  if (g_clockFont == 6) { drawFlipDigit(x, y, w, h, val); return; }
  if (g_clockFont == 4) { drawDigitDots(x, y, w, h, val, on, off); return; }
  uint8_t m = (val >= 0 && val <= 9) ? SEG_MASK[val] : 0;
  const int g = 3;                       // зазор между сегментами
  const int hl = w - t - 2 * g;          // длина горизонтального сегмента
  const int vl = h / 2 - t / 2 - 2 * g;  // длина вертикального сегмента
  const int hx = x + t / 2 + g;
  const int yMid = y + h / 2;

  seg(hx, y,               hl, t, (m & 0x01) ? on : off);       // a
  seg(hx, yMid - t / 2,    hl, t, (m & 0x40) ? on : off);       // g
  seg(hx, y + h - t,       hl, t, (m & 0x08) ? on : off);       // d
  seg(x + w - t, y + t / 2 + g, t, vl, (m & 0x02) ? on : off);  // b
  seg(x,         y + t / 2 + g, t, vl, (m & 0x20) ? on : off);  // f
  seg(x + w - t, yMid + g,      t, vl, (m & 0x04) ? on : off);  // c
  seg(x,         yMid + g,      t, vl, (m & 0x10) ? on : off);  // e
}

static void drawDigitIfChanged(int idx, int val) {
  if (shownDigit[idx] == val) return;
  shownDigit[idx] = val;
  if (idx < 4) drawDigit(digX[idx], HY, HW, HH, HT, val, clockCol(), C_DIG_OFF);
  else         drawDigit(idx == 4 ? SX0 : SX1, SY, SW, SH, ST, val, secCol(), C_SEC_OFF);
}

static void drawColon(bool on) {
  int c = on ? 1 : 0;
  if (shownColon == c) return;
  shownColon = c;
  uint16_t col = on ? clockCol() : C_DIG_OFF;
  const int cx = colonX + HCW / 2;
  const int ys[2] = {HY + HH / 3, HY + 2 * HH / 3};
  if (g_clockFont == 5) {                        // западный стиль: точки с тенью
    int d = HT + 4;
    for (int i = 0; i < 2; i++) {
      gfx.fillCircle(cx + 4, ys[i] + 5, d / 2, C_WEST_SHADOW);
      gfx.fillCircle(cx, ys[i], d / 2, col);
    }
    return;
  }
  for (int i = 0; i < 2; i++) {
    int d = HT;                                   // диаметр / сторона точки
    if (g_clockFont == 2) d = HT * 2 / 3;         // тонкий стиль - точки поменьше
    if (g_clockFont == 4) d = HT * 4 / 5;
    if (g_clockFont == 1 || g_clockFont == 3) gfx.fillRect(cx - d / 2, ys[i] - d / 2, d, d, col);
    else gfx.fillCircle(cx, ys[i], d / 2, col);
  }
}

// ---------- раскладка ----------
static void applyLayout() {
  if (g_clockLayout == 1) { HY = L1_HY; SY = HY + HH - SH; }   // секунды - по нижней линии часов
  else                    { HY = 80;    SY = 80; }
  shownLayout = g_clockLayout;
}


// ---- число дня в стиле выбранных часов (для обоих раскладок) ----
static int dayNumW(int day, int h) {
  char b[4];
  snprintf(b, sizeof(b), "%d", day);
  const int n = (int)strlen(b);
  if (g_clockFont == 5) {                        // стиль 6: глифы Gabriola
    const ClockGlyph* tbl = (h >= 60) ? CLOCK_DAYBIG : CLOCK_DAYDIG;
    return digitsWidth(b, tbl, 6);
  }
  if (g_clockFont == 6) {
    int dw = (h > 0 && h < (int)FLIP_SMALL[0].h) ? ((int)FLIP_SMALL[0].w * h / (int)FLIP_SMALL[0].h) : (int)FLIP_SMALL[0].w;
    return n * dw + (n - 1) * 4;
  }
  const int dw = h / 2;                          // сегментные стили 1-5
  return n * dw + (n - 1) * (h / 10);
}

static void drawDayNum(int x, int y, int h, int day, uint16_t col) {
  char b[4];
  snprintf(b, sizeof(b), "%d", day);
  if (g_clockFont == 5) {                        // стиль 6
    const ClockGlyph* tbl = (h >= 60) ? CLOCK_DAYBIG : CLOCK_DAYDIG;
    int xx = x;
    for (const char* p = b; *p; p++) {
      const ClockGlyph& g = tbl[*p - '0'];
      drawGlyph(g, xx, y, col);
      xx += g.w + 6;
    }
    return;
  }
  if (g_clockFont == 6) {                        // стиль 7: перекидные карточки
    int xx = x;
    bool scaled = (h > 0 && h < (int)FLIP_SMALL[0].h);
    int dw = scaled ? ((int)FLIP_SMALL[0].w * h / (int)FLIP_SMALL[0].h) : (int)FLIP_SMALL[0].w;
    for (const char* p = b; *p; p++) {
      if (scaled) drawFlipDigitH(xx, y, h, *p - '0');
      else        drawFlipDigit(xx, y, FLIP_SMALL[0].w, FLIP_SMALL[0].h, *p - '0');
      xx += dw + 4;
    }
    return;
  }
  const int dw = h / 2, gap = h / 10;            // сегменты и точки
  const int t = dw * 21 / 100 < 4 ? 4 : dw * 21 / 100;
  int xx = x;
  for (const char* p = b; *p; p++) { drawDigit(xx, y, dw, h, t, *p - '0', col, C_DIG_OFF); xx += dw + gap; }
}
static void drawMaskText(const char* s, int x, int y, int targetH, uint16_t col);
static int  maskTextW(const char* s, int targetH);

// раскладка 1: дата вверху ("18 октября") и день недели над секундами
static void drawDateTop(const tm& t) {
  const uint16_t bg = clkBg();
  gfx.fillRect(24, 12, 752, HY - 14, bg);
  const int nh = (g_clockFont == 6) ? 72 : 46;                // высота числа в стиле часов (вписывается внутри рамки y=17..89)
  const int cy = (g_clockFont == 6) ? 53 : L1_DATE_CY;
  const int ny = cy - nh / 2;
  char num[4];
  snprintf(num, sizeof(num), "%d", t.tm_mday);
  const int wnum = dayNumW(t.tm_mday, nh);
  const int mh = 46;
  int wmon;
  if (g_clockFont == 5) {
    wmon = CLOCK_MONTHS[t.tm_mon].w;
  } else if (g_textFont >= 1) {
    wmon = maskTextW(MONTH_GEN[t.tm_mon], mh);
  } else {
    wmon = sfTextWidth(SF34, MONTH_GEN[t.tm_mon]);
  }
  const int gap = 10;
  int x = 400 - (wnum + gap + wmon) / 2;

  if (g_clockFont == 5) {                       // стиль 6: глифы Gabriola
    drawDayNum(x, ny, nh, t.tm_mday, dateCol());
    drawGlyph(CLOCK_MONTHS[t.tm_mon], x + wnum + gap, ny, monthCol());
  } else {
    drawDayNum(x, ny, nh, t.tm_mday, dateCol());
    if (g_textFont >= 1) {
      drawMaskText(MONTH_GEN[t.tm_mon], x + wnum + gap, cy - mh / 2, mh, monthCol());
    } else {
      sfDrawOnBg(gfx, SF34, MONTH_GEN[t.tm_mon], x + wnum + gap, cy, monthCol(), bg, SF_ML);
    }
  }

  // день недели: блок над секундами, ширина и высота как у цифр секунд
  const int bx = SX0, bw = SX1 + SW - SX0, bh = SH;
  int by = SY - L1_WD_GAP - SH;
  gfx.fillRect(bx - 4, by, bw + 8, bh, bg);
  if (g_clockFont == 5) {
    const ClockGlyph& wd = CLOCK_WDAYS[t.tm_wday];
    drawGlyph(wd, bx + bw / 2 - wd.w / 2, by + (bh - wd.h) / 2, wdCol(), bw);
    return;
  }
  if (g_textFont >= 1) {
    const int th = 40;
    drawMaskText(WD_ABBR[t.tm_wday], bx + (bw - maskTextW(WD_ABBR[t.tm_wday], th)) / 2,
                 by + (bh - th) / 2, th, wdCol());
    return;
  }
  sfDrawFitOnBg(gfx, WD_ABBR[t.tm_wday], bx + bw / 2, by + bh / 2, bw, wdCol(), bg, SF_MC, SF34, SF26, SF20);
}

// ---------- день недели / число / месяц (раскладка 0) ----------
static void drawDateBlock(const tm& t) {
  if (g_clockLayout == 1) { drawDateTop(t); return; }
  const uint16_t bg = clkBg();
  gfx.fillRect(DATE_X, DATE_Y - 8, DATE_W, DATE_H + 8, bg);
  const int cx = DATE_X + DATE_W / 2;
  const int wdY = DATE_Y - ((g_clockFont == 6) ? 5 : 0);   // стиль 7: день недели на 5 px выше

  // день недели
  if (g_clockFont == 5) {
    const ClockGlyph& wd = CLOCK_WDAYS[t.tm_wday];
    drawGlyph(wd, cx - wd.w / 2, wdY, wdCol(), DATE_W - 8);
  } else if (g_textFont >= 1) {
    drawMaskText(WD_SHORT[t.tm_wday], cx - maskTextW(WD_SHORT[t.tm_wday], 40) / 2, wdY, 40, wdCol());
  } else {
    sfDrawOnBg(gfx, SF26, WD_SHORT[t.tm_wday], cx, wdY, wdCol(), bg, SF_TC);
  }

  // число - стилем выбранных часов
  {
    const int h = (g_clockFont == 6) ? FLIP_SMALL[0].h : 76;
    const int y = (g_clockFont == 6) ? DATE_Y + 30 : DATE_Y + 40;
    drawDayNum(cx - dayNumW(t.tm_mday, h) / 2, y, h, t.tm_mday, dateCol());
  }

  // месяц
  if (g_clockFont == 5) {
    const ClockGlyph& mon = CLOCK_MONTHS[t.tm_mon];
    drawGlyph(mon, cx - mon.w / 2, DATE_Y + 128, monthCol(), DATE_W - 4);
  } else if (g_textFont >= 1) {
    drawMaskText(MONTH_GEN[t.tm_mon], cx - maskTextW(MONTH_GEN[t.tm_mon], 46) / 2, DATE_Y + 128, 46, monthCol());
  } else {
    sfDrawFitOnBg(gfx, MONTH_GEN[t.tm_mon], cx, DATE_Y + 128, DATE_W - 4, monthCol(), bg, SF_TC, SF20, SF15, SF12);
  }
}
// ---------- бегущая строка ----------
static int rt(float v) { return (int)lroundf(v); }

// ---------- бегущая строка в стиле 6: свой шрифт из clock_marquee.h ----------
// Коды в MG_CODES отсортированы - ищем двоичным поиском
static int mgFind(uint16_t code) {
  int lo = 0, hi = MG_COUNT - 1;
  while (lo <= hi) {
    int mid = (lo + hi) >> 1;
    if (MG_CODES[mid] == code) return mid;
    if (MG_CODES[mid] < code) lo = mid + 1; else hi = mid - 1;
  }
  return -1;
}

static uint16_t mgUtf8(const char*& p) {
  const uint8_t* s = (const uint8_t*)p;
  uint16_t c = *s++;
  if (c < 0x80) { p = (const char*)s; return c; }
  if ((c & 0xE0) == 0xC0) {
    if (*s) c = (uint16_t)(((c & 0x1F) << 6) | (*s++ & 0x3F));
  } else if ((c & 0xF0) == 0xE0) {
    c = (uint16_t)((c & 0x0F) << 12);
    if (*s) c |= (uint16_t)((*s++ & 0x3F) << 6);
    if (*s) c |= (uint16_t)(*s++ & 0x3F);
  }
  p = (const char*)s;
  return c;
}

// Текущий набор глифов бегущей строки (0 - встроенный шрифт, рисуем им)
static const MgGlyph* mgSet() {
  const int i = (g_textFont >= 1 && g_textFont <= 2) ? g_textFont - 1 : 0;
  return MG_SETS[i];
}

static int marqueeWidth(const char* s) {
  int w = 0;
  const char* p = s;
  while (*p) {
    const uint16_t c = mgUtf8(p);
    const int i = mgFind(c);
    w += (i >= 0) ? mgSet()[i].adv : 12;
  }
  return w;
}

// Рисуем глиф прямо в буфер спрайта бегущей строки (он 16-битный, RGB565)
static void blitGlyph(uint16_t* buf, int stride, const MgGlyph& g, int x, int y, uint16_t col) {
  for (int dy = 0; dy < g.h; dy++) {
    const int py = y + dy;
    if (py < 0 || py >= SCR_H) continue;
    uint16_t* row = buf + py * stride;
    for (int dx = 0; dx < g.w; dx++) {
      const int px = x + dx;
      if (px < 0 || px >= 800) continue;
      const int idx = dy * g.w + dx;
      const uint8_t v = (g.data[idx >> 2] >> ((idx & 3) * 2)) & 3;
      if (v) row[px] = col;
    }
  }
}

static void marqueeDraw(const char* s, int x, int y, uint16_t col) {
  uint16_t* buf = (uint16_t*)scr.getBuffer();
  if (!buf) return;
  const int stride = scr.width();
  const uint16_t colRaw = (scr.getColorDepth() == lgfx::color_depth_t::rgb565_2Byte)
                            ? (uint16_t)((col >> 8) | (col << 8)) : col;
  int pen = x;
  const char* p = s;
  while (*p) {
    const uint16_t c = mgUtf8(p);
    const int i = mgFind(c);
    if (i < 0) { pen += 12; continue; }
    const MgGlyph& g = mgSet()[i];
    if (g.data && g.w && g.h && pen + g.xo < 800 && pen + g.xo + (int)g.w > 0) {
      blitGlyph(buf, stride, g, pen + g.xo, y + g.yo, colRaw);
    }
    pen += g.adv;
  }
}


// Текст выбранным декоративным шрифтом (набор из clock_marquee.h) с масштабом по высоте
static int maskTextW(const char* s, int targetH) {
  const MgGlyph* set = mgSet();
  int w = 0;
  const char* p = s;
  while (*p) {
    const uint16_t c = mgUtf8(p);
    const int i = mgFind(c);
    w += (i >= 0) ? (int)set[i].adv * targetH / MG_LINE_H : 10 * targetH / MG_LINE_H;
  }
  return w;
}

static void drawMaskText(const char* s, int x, int y, int targetH, uint16_t col) {
  if (g_textFont < 1 || g_textFont > 2) return;
  static uint16_t* buf = nullptr;
  if (!buf) buf = (uint16_t*)heap_caps_malloc(80 * 80 * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!buf) return;
  const MgGlyph* set = mgSet();
  bool oldSwap = gfx.getSwapBytes();
  gfx.setSwapBytes(true);
  int pen = x;
  const char* p = s;
  while (*p) {
    const uint16_t c = mgUtf8(p);
    const int i = mgFind(c);
    if (i < 0) { pen += 10 * targetH / MG_LINE_H; continue; }
    const MgGlyph& g = set[i];
    const int dw = (int)g.w * targetH / MG_LINE_H;
    const int dh = (int)g.h * targetH / MG_LINE_H;
    if (g.data && dw > 0 && dh > 0 && dw <= 80 && dh <= 80) {
      for (int dy = 0; dy < dh; dy++) {
        const int sy = dy * g.h / dh;
        for (int dx = 0; dx < dw; dx++) {
          const int idx = sy * g.w + (dx * g.w / dw);
          const uint8_t v = (g.data[idx >> 2] >> ((idx & 3) * 2)) & 3;
          buf[dy * dw + dx] = v ? col : clkBg();
        }
      }
      gfx.pushImage(pen + (int)g.xo * targetH / MG_LINE_H, y + (int)g.yo * targetH / MG_LINE_H, dw, dh, buf);
    }
    pen += (int)g.adv * targetH / MG_LINE_H;
  }
  gfx.setSwapBytes(oldSwap);
}
static void buildLines() {
  ensureLinesBuf();
  if (!lines) return;
  nLines = 0;
  time_t now = time(nullptr);
  tm t;
  localtime_r(&now, &t);

  // 0) дата
  if (g_set.line[0].en) {
    snprintf(lines[nLines], sizeof(lines[0]), "Сегодня %s, %d %s %d года.",
             WD_FULL[t.tm_wday], t.tm_mday, MONTH_GEN[t.tm_mon], t.tm_year + 1900);
    lineId[nLines++] = 0;
  }

  // 1) погода сейчас - полное описание: температура, состояние, «ощущается», ветер,
  // влажность, давление, облачность, сегодняшние минимум/максимум, восход и закат
  if (g_set.line[1].en && haveWx && wxCopy.hasCur) {
    const CurrentWx& c = wxCopy.cur;
    int n = snprintf(lines[nLines], sizeof(lines[0]),
                     "Сейчас %+.1f°C, %s. Ощущается как %+.1f°C. Ветер %.1f м/с %s, влажность %d%%, давление %d мм рт.ст., облачность %d%%.",
                     c.temp, c.desc, c.feels, c.wind, WIND_FULL[((c.windDeg + 22) / 45) % 8],
                     c.humidity, c.pressureMmHg, c.clouds);
    if (n > 0 && n < (int)sizeof(lines[0]) && wxCopy.dayCount > 0) {
      const DayWx& d0 = wxCopy.days[0];
      n += snprintf(lines[nLines] + n, sizeof(lines[0]) - n, " Сегодня от %+.1f°C до %+.1f°C.",
                    d0.tmin, d0.tmax);
    }
    if (n > 0 && n < (int)sizeof(lines[0]) && c.sunrise) {
      tm a, b;
      localtime_r(&c.sunrise, &a);
      localtime_r(&c.sunset, &b);
      snprintf(lines[nLines] + n, sizeof(lines[0]) - n, " Восход %02d:%02d, закат %02d:%02d.",
               a.tm_hour, a.tm_min, b.tm_hour, b.tm_min);
    }
    lineId[nLines++] = 1;
  }

  // 2) завтра
  if (g_set.line[2].en && haveWx && wxCopy.dayCount >= 2) {
    const DayWx& d = wxCopy.days[1];
    snprintf(lines[nLines], sizeof(lines[0]), "Завтра от %+d°C до %+d°C.", rt(d.tmin), rt(d.tmax));
    lineId[nLines++] = 2;
  }

  // 3, 4) принятые данные: MQTT и Народмон (пусто, если выключено или нет свежих значений)
  for (int w = 0; w < 3; w++) {
    String txt = (w == 2) ? wsensorsLineText() : integrationsRxLineText(w);
    if (txt.length() && nLines < MAX_LINES) {
      strlcpy(lines[nLines], txt.c_str(), sizeof(lines[0]));
      lineId[nLines++] = RX_LINE_BASE + w;
    }
  }
}

static bool s_marqueeEmptyCleared = false;
static bool s_marqueeArmedVsync   = true;

static void scrollFrame(uint32_t now) {
  if (!scrReady) return;
  if (nLines == 0 || !lines) {
    // Все бегущие строки выключены — очищаем полосу ОДИН раз, не гоняем 108 КБ по PSRAM 30 раз/с!
    if (!s_marqueeEmptyCleared) {
      s_marqueeEmptyCleared = true;
      gfx.fillRect(0, SCR_Y, 800, SCR_H, clkBg());
    }
    return;
  }
  s_marqueeEmptyCleared = false;

  // Аппаратная VSYNC-синхронизация бегущей строки по регистру GDMA:
  // обновляем полосу y=404..472 СТРОГО ОДИН РАЗ за кадр LCD, пока луч находится вверху экрана (y < 260) —
  // за 15–25 мс ДО того, как луч дойдёт до бегущей строки! Это полностью убирает разрывы и строб-мерцание.
  const int scanY = gfxCurrentScanline();
  if (scanY >= 0) {
    if (scanY >= 260) {
      s_marqueeArmedVsync = true;
      return;
    }
    if (!s_marqueeArmedVsync && (uint32_t)(now - lastFrame) < 65UL) return;
    s_marqueeArmedVsync = false;
  } else {
    if ((uint32_t)(now - lastFrame) < 38UL) return;
  }

  uint32_t dt = now - lastFrame;
  if (dt < 20UL) return;             // защита от двойного срабатывания на одном VSYNC
  if (dt > 120UL) dt = 120UL;
  lastFrame = now;

  const uint16_t mBg  = (g_uiTheme == 2) ? RGB16(11, 16, 27) : RGB16(14, 22, 38);
  const uint16_t mBrd = (g_uiTheme == 2) ? RGB16(36, 48, 68) : RGB16(54, 78, 114);
  scr.fillSprite(uiStyleBgBaseCol());
  scr.fillRoundRect(10, 2, 780, SCR_H - 4, 14, mBg);
  scr.drawRoundRect(10, 2, 780, SCR_H - 4, 14, mBrd);
  scr.setClipRect(16, 4, 768, SCR_H - 8);
  if (curLine >= nLines) curLine = 0;

  uint32_t lineRgb;
  int lineSpeed;
  if (lineId[curLine] >= RX_LINE_BASE) {                    // строки приёма
    int w = lineId[curLine] - RX_LINE_BASE;
    lineRgb = (w == 2) ? wsensorsLineColor() : integrationsRxLineColor(w);
    lineSpeed = (w == 2) ? wsensorsLineSpeed() : integrationsRxLineSpeed(w);
  } else {                                                  // цвет и скорость - живые настройки строки
    lineRgb = g_set.line[lineId[curLine]].rgb;
    lineSpeed = g_set.line[lineId[curLine]].speed;
  }
  const bool styled = (g_textFont >= 1 && g_textFont <= 2);   // выбран декоративный шрифт
  const uint16_t col = rgb16(lineRgb);
  int w = styled ? marqueeWidth(lines[curLine]) : sfTextWidth(SF34, lines[curLine]);
  scrollOff -= dt * speedPxPerMs(lineSpeed);
  if (scrollOff < -w) {
    curLine = (curLine + 1) % nLines;
    scrollOff = 800;
    if (curLine == 0) buildLines();  // новый круг - свежие тексты и погода
  }
  if (styled) marqueeDraw(lines[curLine], (int)lroundf(scrollOff), (SCR_H - MG_LINE_H) / 2, col);
  else        sfDraw(scr, SF34, lines[curLine], (int)lroundf(scrollOff), SCR_H / 2, col, SF_ML);
  scr.clearClipRect();
  gfxPushBandFast(scr, SCR_Y);
}

// ---------- Новые раскладки 2 (Аналоговые стрелочные) и 3 (Отрывной календарь 800×480) ----------
static lgfx::LGFX_Sprite clkSpr(&gfx);
static bool clkSprReady = false;
static int  altLastSec  = -1;
static int  altLastMin  = -1;
static bool altLastToast = false;
static bool altForce    = true;

static const char* const MONTH_UPPER[] = {
  "ЯНВАРЬ", "ФЕВРАЛЬ", "МАРТ", "АПРЕЛЬ", "МАЙ", "ИЮНЬ",
  "ИЮЛЬ", "АВГУСТ", "СЕНТЯБРЬ", "ОКТЯБРЬ", "НОЯБРЬ", "ДЕКАБРЬ"
};
static const char* const WD_UPPER[] = {
  "ВОСКРЕСЕНЬЕ", "ПОНЕДЕЛЬНИК", "ВТОРНИК", "СРЕДА", "ЧЕТВЕРГ", "ПЯТНИЦА", "СУББОТА"
};

static void drawHandThick(lgfx::LGFX_Sprite& s, int cx, int cy, float ang, int len, int tail, int halfW, uint16_t col) {
  float ca = cosf(ang), sa = sinf(ang);
  float px = -sa, py = ca;
  int tx = cx + (int)lroundf(ca * len),   ty = cy + (int)lroundf(sa * len);
  int bx = cx - (int)lroundf(ca * tail),  by = cy - (int)lroundf(sa * tail);
  int lx = bx + (int)lroundf(px * halfW), ly = by + (int)lroundf(py * halfW);
  int rx = bx - (int)lroundf(px * halfW), ry = by - (int)lroundf(py * halfW);
  s.fillTriangle(tx, ty, lx, ly, rx, ry, col);
}

static void renderAnalogLayout(const tm* t) {
  if (!clkSprReady) return;
  const uint16_t cBg   = RGB16(6, 9, 16);
  const uint16_t cCard = RGB16(15, 22, 36);
  const uint16_t cLine = RGB16(36, 48, 68);
  const uint16_t cGold = RGB16(251, 191, 36);
  const uint16_t cCyan = RGB16(56, 189, 248);
  const uint16_t cDim  = RGB16(148, 163, 184);

  uiStyleBg(clkSpr, cCyan);
  // Левая часть: роскошный аналоговый циферблат (cx=232, cy=240, r=196)
  const int cx = 232, cy = 240, r = 196;
  sfFillRadialGlow(clkSpr, cx, cy, r + 18, cCyan, 38);
  clkSpr.fillCircle(cx, cy, r, RGB16(12, 18, 30));
  clkSpr.drawCircle(cx, cy, r, RGB16(82, 102, 134));
  clkSpr.drawCircle(cx, cy, r - 1, RGB16(52, 68, 94));
  clkSpr.drawCircle(cx, cy, r - 8, RGB16(24, 34, 52));

  // Деления 60 минут и 12 часов
  for (int i = 0; i < 60; i++) {
    float a = (float)i * 0.10471975f - 1.5707963f;
    float ca = cosf(a), sa = sinf(a);
    bool major = (i % 5) == 0;
    int r0 = major ? (r - 24) : (r - 15);
    int r1 = r - 9;
    int x0 = cx + (int)lroundf(ca * r0), y0 = cy + (int)lroundf(sa * r0);
    int x1 = cx + (int)lroundf(ca * r1), y1 = cy + (int)lroundf(sa * r1);
    uint16_t col = (i % 15 == 0) ? cGold : (major ? RGB16(226, 232, 240) : RGB16(56, 72, 96));
    clkSpr.drawLine(x0, y0, x1, y1, col);
    if (major) {
      clkSpr.drawLine(x0 + 1, y0, x1 + 1, y1, col);
      clkSpr.drawLine(x0, y0 + 1, x1, y1 + 1, col);
    }
  }
  sfDraw(clkSpr, SF26, "12", cx, cy - r + 42, TFT_WHITE, SF_MC);
  sfDraw(clkSpr, SF26, "3",  cx + r - 38, cy, TFT_WHITE, SF_MC);
  sfDraw(clkSpr, SF26, "6",  cx, cy + r - 40, TFT_WHITE, SF_MC);
  sfDraw(clkSpr, SF26, "9",  cx - r + 38, cy, TFT_WHITE, SF_MC);
  sfDraw(clkSpr, SF12, "SKYCAST", cx, cy - 66, RGB16(82, 102, 134), SF_MC);

  if (t) {
    float secA  = (float)t->tm_sec * 0.10471975f - 1.5707963f;
    float minA  = ((float)t->tm_min + (float)t->tm_sec / 60.0f) * 0.10471975f - 1.5707963f;
    float hourA = ((float)(t->tm_hour % 12) + (float)t->tm_min / 60.0f) * 0.5235987f - 1.5707963f;

    drawHandThick(clkSpr, cx, cy, hourA, r * 54 / 100, 22, 7, clockCol());
    drawHandThick(clkSpr, cx, cy, minA,  r * 78 / 100, 28, 5, TFT_WHITE);
    // Тонкая секундная стрелка
    int sx0 = cx - (int)lroundf(cosf(secA) * 32), sy0 = cy - (int)lroundf(sinf(secA) * 32);
    int sx1 = cx + (int)lroundf(cosf(secA) * (r - 22)), sy1 = cy + (int)lroundf(sinf(secA) * (r - 22));
    clkSpr.drawLine(sx0, sy0, sx1, sy1, secCol());
    clkSpr.drawLine(sx0 + 1, sy0, sx1 + 1, sy1, secCol());
  }
  clkSpr.fillCircle(cx, cy, 10, cGold);
  clkSpr.fillCircle(cx, cy, 4, cBg);

  // Правая панель: цифровое время + дата + погода + дом
  const int rx = 468, rw = 308;
  uiStyleCard(clkSpr, rx, 36, rw, 152, 18);
  if (t) {
    char tb[16]; snprintf(tb, sizeof(tb), "%02d:%02d", t->tm_hour, t->tm_min);
    sfDraw(clkSpr, SF68, tb, rx + rw / 2, 54, clockCol(), SF_TC);
    char db[48]; snprintf(db, sizeof(db), "%d %s", t->tm_mday, MONTH_GEN[t->tm_mon]);
    sfDraw(clkSpr, SF20, db, rx + rw / 2, 130, dateCol(), SF_TC);
    sfDraw(clkSpr, SF15, WD_UPPER[t->tm_wday], rx + rw / 2, 158, wdCol(), SF_TC);
  }

  uiStyleCard(clkSpr, rx, 202, rw, 126, 18);
  sfDraw(clkSpr, SF12, "УЛИЦА", rx + 16, 214, cDim, SF_TL);
  float wt = NAN, wh = NAN, wp = NAN;
  bool hasOutSens = wsensorsMain(wt, wh, wp) && isfinite(wt);
  if (hasOutSens || (haveWx && wxCopy.hasCur)) {
    float tv = hasOutSens ? wt : wxCopy.cur.temp;
    char tb[16]; snprintf(tb, sizeof(tb), tv > 0.05f ? "+%.1f°" : "%.1f°", (double)(fabsf(tv) < 0.05f ? 0.0f : tv));
    sfDraw(clkSpr, SF68, tb, rx + 16, 236, tv < 0.0f ? cCyan : TFT_WHITE, SF_TL);
    if (haveWx && wxCopy.hasCur && wxCopy.cur.desc[0]) {
      sfDrawFit(clkSpr, wxCopy.cur.desc, rx + 16, 300, rw - 32, cGold, SF_TL, SF15, SF12, SF12);
    }
  } else {
    sfDraw(clkSpr, SF34, "--.-°", rx + 16, 246, cDim, SF_TL);
  }

  uiStyleCard(clkSpr, rx, 342, rw, 102, 18);
  sfDraw(clkSpr, SF12, "ДОМА (ДАТЧИК)", rx + 16, 354, cGold, SF_TL);
  float ht = NAN, hh = NAN, hp = NAN;
  if (wsensorsHome(ht, hh, hp) && isfinite(ht)) {
    char hb[24]; snprintf(hb, sizeof(hb), "%+.1f°C", (double)ht);
    sfDraw(clkSpr, SF34, hb, rx + 16, 382, TFT_WHITE, SF_TL);
    if (isfinite(hh) && hh > 0) {
      snprintf(hb, sizeof(hb), "%d%%", (int)lroundf(hh));
      sfDraw(clkSpr, SF26, hb, rx + rw - 16, 388, cCyan, SF_TR);
    }
  } else {
    sfDraw(clkSpr, SF20, "нет датчика", rx + 16, 390, cDim, SF_TL);
  }

  sfNavToastDrawSprite(clkSpr);
  gfxPushSpriteDiff(clkSpr);
}

static void renderTearoffLayout(const tm* t) {
  if (!clkSprReady) return;
  const uint16_t cBg    = RGB16(8, 12, 22);
  const uint16_t cCard  = RGB16(15, 22, 36);
  const uint16_t cLine  = RGB16(36, 48, 68);
  const uint16_t cPaper = RGB16(246, 242, 234);
  const uint16_t cRed   = RGB16(204, 38, 48);
  const uint16_t cInk   = RGB16(20, 26, 38);
  const uint16_t cGold  = RGB16(251, 191, 36);
  const uint16_t cCyan  = RGB16(56, 189, 248);
  const uint16_t cDim   = RGB16(148, 163, 184);

  uiStyleBg(clkSpr, cCyan);

  // Левая карточка: Отрывной календарь (x=34..374, y=34..446)
  const int px = 34, py = 34, pw = 340, ph = 412;
  // Стопка страниц с тенью снизу
  clkSpr.fillRoundRect(px + 8, py + 12, pw, ph, 20, RGB16(4, 7, 14));
  clkSpr.fillRoundRect(px + 4, py + 6,  pw, ph, 20, RGB16(196, 192, 184));
  // Основной лист бумаги
  clkSpr.fillRoundRect(px, py, pw, ph, 20, cPaper);
  // Красная шапка переплёта
  clkSpr.fillRoundRect(px, py, pw, 92, 20, cRed);
  clkSpr.fillRect(px, py + 70, pw, 22, cRed);
  // Металлические люверсы
  for (int k = 0; k < 2; k++) {
    int ex = px + (k == 0 ? 74 : pw - 74);
    clkSpr.fillCircle(ex, py + 20, 11, RGB16(140, 22, 30));
    clkSpr.fillCircle(ex, py + 20, 8,  RGB16(220, 226, 236));
    clkSpr.fillCircle(ex, py + 20, 4,  RGB16(40, 48, 62));
  }
  // Перфорация линии отрыва
  for (int dx = 14; dx < pw - 14; dx += 14) {
    clkSpr.fillCircle(px + dx, py + 92, 2, RGB16(160, 152, 140));
  }

  if (t) {
    bool weekend = (t->tm_wday == 0 || t->tm_wday == 6);
    sfDraw(clkSpr, SF26, MONTH_UPPER[t->tm_mon], px + pw / 2, py + 56, TFT_WHITE, SF_MC);
    char db[8]; snprintf(db, sizeof(db), "%d", t->tm_mday);
    sfDraw(clkSpr, SF96, db, px + pw / 2, py + 216, weekend ? cRed : cInk, SF_MC);
    clkSpr.drawFastHLine(px + 34, py + 314, pw - 68, RGB16(210, 204, 194));
    sfDraw(clkSpr, SF26, WD_UPPER[t->tm_wday], px + pw / 2, py + 348, weekend ? cRed : RGB16(64, 74, 92), SF_MC);
    char yb[16]; snprintf(yb, sizeof(yb), "%d год", t->tm_year + 1900);
    sfDraw(clkSpr, SF15, yb, px + pw / 2, py + 394, RGB16(116, 124, 138), SF_MC);
  }

  // Правая половина: Крупные стилизованные часы + Погода + Дом (x=402..772)
  const int rx = 402, rw = 370;
  uiStyleCard(clkSpr, rx, 34, rw, 170, 20);
  if (t) {
    int h = 112;
    int cw = uiClockMeasureTime(h, t->tm_hour, t->tm_min);
    if (cw > rw - 28) { h = h * (rw - 28) / cw; cw = uiClockMeasureTime(h, t->tm_hour, t->tm_min); }
    uiClockDrawTimeTo(clkSpr, rx + (rw - cw) / 2, 34 + (170 - h) / 2, h, t->tm_hour, t->tm_min,
                      clockCol(), (g_clockFont <= 4), RGB16(24, 34, 52));
  }

  // Погода на улице
  uiStyleCard(clkSpr, rx, 218, rw, 122, 20);
  sfDraw(clkSpr, SF12, "ПОГОДА НА УЛИЦЕ", rx + 18, 230, cDim, SF_TL);
  float wt = NAN, wh = NAN, wp = NAN;
  bool hasOutSens = wsensorsMain(wt, wh, wp) && isfinite(wt);
  if (hasOutSens || (haveWx && wxCopy.hasCur)) {
    float tv = hasOutSens ? wt : wxCopy.cur.temp;
    char tb[16]; snprintf(tb, sizeof(tb), tv > 0.05f ? "+%.1f°" : "%.1f°", (double)(fabsf(tv) < 0.05f ? 0.0f : tv));
    sfDraw(clkSpr, SF68, tb, rx + 18, 254, tv < 0.0f ? cCyan : TFT_WHITE, SF_TL);
    if (haveWx && wxCopy.hasCur) {
      char ib[32];
      snprintf(ib, sizeof(ib), "%d мм · %.0f м/с", wxCopy.cur.pressureMmHg, (double)wxCopy.cur.wind);
      sfDraw(clkSpr, SF15, ib, rx + rw - 16, 266, cDim, SF_TR);
      sfDrawFit(clkSpr, wxCopy.cur.desc, rx + rw - 16, 298, 170, cGold, SF_TR, SF15, SF12, SF12);
    }
  } else {
    sfDraw(clkSpr, SF34, "--.-°", rx + 18, 264, cDim, SF_TL);
  }

  // Дом + восход/закат
  uiStyleCard(clkSpr, rx, 354, rw, 92, 20);
  sfDraw(clkSpr, SF12, "ДОМА", rx + 18, 366, cGold, SF_TL);
  float ht = NAN, hh = NAN, hp = NAN;
  if (wsensorsHome(ht, hh, hp) && isfinite(ht)) {
    char hb[32];
    if (isfinite(hh) && hh > 0) snprintf(hb, sizeof(hb), "%+.1f° · %d%%", (double)ht, (int)lroundf(hh));
    else                        snprintf(hb, sizeof(hb), "%+.1f°C", (double)ht);
    sfDrawFit(clkSpr, hb, rx + 18, 396, 178, TFT_WHITE, SF_TL, SF20, SF15, SF12);
  } else {
    sfDraw(clkSpr, SF20, "нет датчика", rx + 18, 396, cDim, SF_TL);
  }
  if (haveWx && wxCopy.hasCur && wxCopy.cur.sunrise > 0) {
    tm sr, ss; localtime_r(&wxCopy.cur.sunrise, &sr); localtime_r(&wxCopy.cur.sunset, &ss);
    char sb[24]; snprintf(sb, sizeof(sb), "%02d:%02d — %02d:%02d", sr.tm_hour, sr.tm_min, ss.tm_hour, ss.tm_min);
    sfDraw(clkSpr, SF12, "СВЕТОДЕНЬ", rx + rw - 16, 366, cDim, SF_TR);
    sfDraw(clkSpr, SF15, sb, rx + rw - 16, 400, cCyan, SF_TR);
  }

  sfNavToastDrawSprite(clkSpr);
  gfxPushSpriteDiff(clkSpr);
}

// ============================================================================
// РАСКЛАДКА 4: ЛАМПОВЫЕ ЧАСЫ «НИКСИ» (ИН-14)
// ============================================================================
static void nixieSeg(LGFX_Sprite& s, int x0, int y0, int x1, int y1, int rad, uint16_t col) {
  int dx = x1 - x0, dy = y1 - y0;
  int steps = max(abs(dx), abs(dy)) / max(1, rad);
  if (steps < 1) steps = 1;
  for (int i = 0; i <= steps; i++) {
    int x = x0 + dx * i / steps;
    int y = y0 + dy * i / steps;
    s.fillCircle(x, y, rad, col);
  }
}

static void nixiePoly(LGFX_Sprite& s, int bx, int by, int bw, int bh,
                      const int8_t (*pts)[2], int n, int rad, uint16_t col) {
  for (int i = 0; i < n - 1; i++) {
    int x0 = bx + bw * pts[i][0]     / 100;
    int y0 = by + bh * pts[i][1]     / 100;
    int x1 = bx + bw * pts[i + 1][0] / 100;
    int y1 = by + bh * pts[i + 1][1] / 100;
    nixieSeg(s, x0, y0, x1, y1, rad, col);
  }
}

static void nixieDrawDigitPath(LGFX_Sprite& s, int bx, int by, int bw, int bh, int d, int rad, uint16_t col) {
  static const int8_t P0[][2] = {{50,6},{76,14},{86,38},{86,62},{76,86},{50,94},{24,86},{14,62},{14,38},{24,14},{50,6}};
  static const int8_t P1A[][2]= {{30,24},{54,6},{54,94}};
  static const int8_t P1B[][2]= {{32,94},{76,94}};
  static const int8_t P2[][2] = {{16,28},{28,10},{52,6},{76,14},{84,30},{76,48},{16,94},{86,94}};
  static const int8_t P3[][2] = {{18,12},{80,12},{46,44},{68,48},{84,64},{80,84},{56,94},{28,90},{16,78}};
  static const int8_t P4A[][2]= {{66,6},{14,64},{88,64}};
  static const int8_t P4B[][2]= {{66,6},{66,94}};
  static const int8_t P5[][2] = {{82,10},{24,10},{18,46},{46,40},{74,48},{84,66},{76,86},{50,94},{24,88},{16,76}};
  static const int8_t P6[][2] = {{72,10},{42,12},{20,34},{14,66},{26,88},{52,94},{78,86},{86,66},{74,48},{48,44},{20,56}};
  static const int8_t P7[][2] = {{16,10},{86,10},{58,48},{36,94}};
  static const int8_t P8A[][2]= {{50,48},{24,40},{18,24},{30,10},{50,6},{70,10},{82,24},{76,40},{50,48}};
  static const int8_t P8B[][2]= {{50,48},{78,56},{86,74},{74,90},{50,94},{26,90},{14,74},{22,56},{50,48}};
  static const int8_t P9[][2] = {{80,44},{52,54},{24,46},{14,30},{24,12},{50,6},{76,14},{86,36},{78,70},{56,90},{28,94}};
  switch (d) {
    case 0: nixiePoly(s, bx, by, bw, bh, P0, 11, rad, col); break;
    case 1: nixiePoly(s, bx, by, bw, bh, P1A, 3, rad, col); nixiePoly(s, bx, by, bw, bh, P1B, 2, rad, col); break;
    case 2: nixiePoly(s, bx, by, bw, bh, P2, 8, rad, col); break;
    case 3: nixiePoly(s, bx, by, bw, bh, P3, 9, rad, col); break;
    case 4: nixiePoly(s, bx, by, bw, bh, P4A, 3, rad, col); nixiePoly(s, bx, by, bw, bh, P4B, 2, rad, col); break;
    case 5: nixiePoly(s, bx, by, bw, bh, P5, 10, rad, col); break;
    case 6: nixiePoly(s, bx, by, bw, bh, P6, 11, rad, col); break;
    case 7: nixiePoly(s, bx, by, bw, bh, P7, 4, rad, col); break;
    case 8: nixiePoly(s, bx, by, bw, bh, P8A, 9, rad, col); nixiePoly(s, bx, by, bw, bh, P8B, 9, rad, col); break;
    case 9: nixiePoly(s, bx, by, bw, bh, P9, 11, rad, col); break;
    default: break;
  }
}

static void drawNixieTube(LGFX_Sprite& s, int x, int y, int w, int h, int digit, bool big) {
  const int r = w / 2;
  const int cx = x + r;
  // Стеклянный колпак (тёмное дымчатое стекло)
  s.fillRoundRect(x, y, w, h, r / 2, RGB16(18, 13, 11));
  s.drawRoundRect(x, y, w, h, r / 2, RGB16(82, 68, 56));
  s.drawRoundRect(x + 1, y + 1, w - 2, h - 2, r / 2, RGB16(46, 36, 28));
  // Стеклянный «носик» откачки сверху колбы
  s.fillRoundRect(cx - 7, y - 8, 14, 10, 4, RGB16(54, 46, 40));
  s.drawFastHLine(cx - 5, y - 7, 10, RGB16(110, 96, 84));

  // Катодная сетка внутри лампы
  for (int gy = y + 22; gy < y + h - 18; gy += 12) {
    s.drawFastHLine(x + 10, gy, w - 20, RGB16(28, 20, 16));
  }
  for (int gx = x + 16; gx < x + w - 12; gx += 14) {
    s.drawFastVLine(gx, y + 18, h - 36, RGB16(25, 18, 14));
  }

  // Тёплое оранжевое свечение газа внутри колбы
  if (digit >= 0 && digit <= 9) {
    sfFillRadialGlow(s, cx, y + h / 2, w * 56 / 100, RGB16(255, 82, 8), 115);
    sfFillRadialGlow(s, cx, y + h / 2, w * 32 / 100, RGB16(255, 148, 30), 85);
  }

  // Призрачные неактивные катоды (8 на фоне)
  int padX = w * 18 / 100;
  int padY = h * 15 / 100;
  int dw = w - padX * 2;
  int dh = h - padY * 2;
  nixieDrawDigitPath(s, x + padX, y + padY, dw, dh, 8, 1, RGB16(38, 24, 16));

  // Активная светящаяся цифра (3 слоя: ореол -> неон -> раскалённая нить)
  if (digit >= 0 && digit <= 9) {
    nixieDrawDigitPath(s, x + padX, y + padY, dw, dh, digit, big ? 7 : 5, RGB16(150, 38, 4));
    nixieDrawDigitPath(s, x + padX, y + padY, dw, dh, digit, big ? 4 : 3, RGB16(255, 126, 20));
    nixieDrawDigitPath(s, x + padX, y + padY, dw, dh, digit, big ? 2 : 1, RGB16(255, 238, 188));
  }

  // Блик на стекле слева
  s.drawFastVLine(x + 8, y + 26, h - 52, RGB16(96, 86, 78));
  s.drawFastVLine(x + 9, y + 32, h - 68, RGB16(64, 56, 50));

  // Латунный цоколь лампы
  int by = y + h - 4;
  s.fillRoundRect(x + 4, by, w - 8, 26, 5, RGB16(72, 50, 24));
  s.drawRoundRect(x + 4, by, w - 8, 26, 5, RGB16(156, 114, 56));
  s.drawFastHLine(x + 8, by + 5, w - 16, RGB16(204, 158, 86));
  s.fillRect(x + 12, by + 18, w - 24, 5, RGB16(42, 28, 14));
}

static void renderNixieLayout(const tm* t) {
  if (!clkSprReady) return;
  sfFillGradient(clkSpr, 0, 0, 800, 480, RGB16(10, 7, 5), RGB16(20, 14, 10), RGB16(12, 8, 6), false);

  // Деревянно-металлическая подставка шасси
  clkSpr.fillRoundRect(16, 328, 768, 36, 10, RGB16(44, 28, 16));
  clkSpr.drawRoundRect(16, 328, 768, 36, 10, RGB16(112, 76, 38));
  clkSpr.drawFastHLine(24, 332, 752, RGB16(142, 98, 52));
  // Декоративные винты на шасси
  clkSpr.fillCircle(34, 346, 5, RGB16(168, 128, 68));
  clkSpr.fillCircle(766, 346, 5, RGB16(168, 128, 68));

  // Заголовок сверху
  sfDraw(clkSpr, SF12, "SKYCAST  •  IN-14 NIXIE", 400, 24, RGB16(168, 124, 72), SF_MC);

  int d[6] = {-1, -1, -1, -1, -1, -1};
  bool colonOn = true;
  if (t) {
    d[0] = t->tm_hour / 10; d[1] = t->tm_hour % 10;
    d[2] = t->tm_min  / 10; d[3] = t->tm_min  % 10;
    d[4] = t->tm_sec  / 10; d[5] = t->tm_sec  % 10;
    colonOn = (t->tm_sec & 1) == 0;
  }

  // 4 большие лампы HH : MM + 2 средние SS
  drawNixieTube(clkSpr, 24,  74, 112, 236, d[0], true);
  drawNixieTube(clkSpr, 144, 74, 112, 236, d[1], true);
  drawNixieTube(clkSpr, 298, 74, 112, 236, d[2], true);
  drawNixieTube(clkSpr, 418, 74, 112, 236, d[3], true);
  drawNixieTube(clkSpr, 572, 114, 96, 196, d[4], false);
  drawNixieTube(clkSpr, 678, 114, 96, 196, d[5], false);

  // Неоновые разделители (ИНС-1)
  auto drawColonBulb = [&](int cx, int cy, bool lit) {
    clkSpr.fillCircle(cx, cy, 10, RGB16(24, 16, 12));
    clkSpr.drawCircle(cx, cy, 10, RGB16(72, 56, 44));
    if (lit) {
      sfFillRadialGlow(clkSpr, cx, cy, 18, RGB16(255, 92, 12), 130);
      clkSpr.fillCircle(cx, cy, 5, RGB16(255, 138, 24));
      clkSpr.fillCircle(cx, cy, 2, RGB16(255, 236, 188));
    } else {
      clkSpr.fillCircle(cx, cy, 4, RGB16(58, 26, 12));
    }
  };
  drawColonBulb(277, 162, colonOn);
  drawColonBulb(277, 226, colonOn);
  drawColonBulb(551, 186, colonOn);
  drawColonBulb(551, 240, colonOn);

  // Нижняя информационная табличка: Дата + Улица + Дом
  clkSpr.fillRoundRect(20, 380, 760, 80, 16, RGB16(20, 14, 11));
  clkSpr.drawRoundRect(20, 380, 760, 80, 16, RGB16(82, 56, 32));
  if (t) {
    char db[48];
    snprintf(db, sizeof(db), "%d %s", t->tm_mday, MONTH_GEN[t->tm_mon]);
    sfDraw(clkSpr, SF26, db, 42, 404, RGB16(255, 214, 140), SF_ML);
    sfDraw(clkSpr, SF15, WD_UPPER[t->tm_wday], 42, 438, RGB16(180, 132, 82), SF_ML);
  }

  // Улица (центр)
  float wt = NAN, wh = NAN, wp = NAN;
  bool hasOut = wsensorsMain(wt, wh, wp) && isfinite(wt);
  sfDraw(clkSpr, SF12, "УЛИЦА", 410, 396, RGB16(160, 116, 72), SF_MC);
  if (hasOut || (haveWx && wxCopy.hasCur)) {
    float tv = hasOut ? wt : wxCopy.cur.temp;
    char tb[20]; snprintf(tb, sizeof(tb), "%+.1f°C", (double)tv);
    sfDraw(clkSpr, SF26, tb, 410, 428, RGB16(255, 194, 96), SF_MC);
  } else {
    sfDraw(clkSpr, SF26, "--.-°", 410, 428, RGB16(110, 82, 56), SF_MC);
  }

  // Дом (справа)
  float ht = NAN, hh = NAN, hp = NAN;
  sfDraw(clkSpr, SF12, "ДОМА", 756, 396, RGB16(160, 116, 72), SF_MR);
  if (wsensorsHome(ht, hh, hp) && isfinite(ht)) {
    char hb[32];
    if (isfinite(hh) && hh > 0) snprintf(hb, sizeof(hb), "%+.1f° · %d%%", (double)ht, (int)lroundf(hh));
    else                        snprintf(hb, sizeof(hb), "%+.1f°C", (double)ht);
    sfDraw(clkSpr, SF26, hb, 756, 428, RGB16(255, 224, 168), SF_MR);
  } else {
    sfDraw(clkSpr, SF20, "нет датчика", 756, 428, RGB16(110, 82, 56), SF_MR);
  }

  sfNavToastDrawSprite(clkSpr);
  gfxPushSpriteDiff(clkSpr);
}

// ============================================================================
// РАСКЛАДКА 5: ЧАСЫ СЛОВАМИ (РУССКАЯ МАТРИЦА QLOCKTWO-СТИЛЯ)
// ============================================================================
enum WcWordId : uint8_t {
  WC_NONE = 0, WC_NOW,
  WC_H0, WC_H1, WC_H2, WC_H3, WC_H4, WC_H5, WC_H6, WC_H7, WC_H8, WC_H9, WC_H10,
  WC_H11, WC_H12, WC_H13, WC_H14, WC_H15, WC_H16, WC_H17, WC_H18, WC_H19, WC_H20,
  WC_HOUR1, WC_HOUR2, WC_HOUR5,
  WC_EXACT,
  WC_M20, WC_M30, WC_M40, WC_M50,
  WC_M1, WC_M2, WC_M3, WC_M4, WC_M5, WC_M6, WC_M7, WC_M8, WC_M9, WC_M10,
  WC_M11, WC_M12, WC_M13, WC_M14, WC_M15, WC_M16, WC_M17, WC_M18, WC_M19,
  WC_MIN1, WC_MIN2, WC_MIN5
};

static void renderWordClockLayout(const tm* t) {
  if (!clkSprReady) return;
  const uint16_t cBg   = RGB16(7, 10, 16);
  const uint16_t cFrm  = RGB16(13, 19, 32);
  const uint16_t cBrd  = RGB16(36, 48, 68);
  const uint16_t cOff  = RGB16(36, 45, 62);
  const uint16_t cCyan = RGB16(56, 189, 248);
  const uint16_t cGold = RGB16(251, 191, 36);
  const uint16_t cDim  = RGB16(148, 163, 184);

  uiStyleBg(clkSpr, cCyan);
  uiStyleCard(clkSpr, 16, 12, 768, 404, 18);

  // Вычисляем маску активных слов (64 бита)
  uint64_t lit = (1ULL << WC_NOW);
  if (t) {
    int h = t->tm_hour;
    int m = t->tm_min;
    if (h == 0) {
      lit |= (1ULL << WC_H0) | (1ULL << WC_HOUR5);
    } else if (h <= 20) {
      lit |= (1ULL << (WC_H0 + h));
      if (h == 1) lit |= (1ULL << WC_HOUR1);
      else if (h >= 2 && h <= 4) lit |= (1ULL << WC_HOUR2);
      else lit |= (1ULL << WC_HOUR5);
    } else {
      lit |= (1ULL << WC_H20);
      int u = h - 20;
      lit |= (1ULL << (WC_H0 + u));
      if (u == 1) lit |= (1ULL << WC_HOUR1);
      else        lit |= (1ULL << WC_HOUR2);
    }
    if (m == 0) {
      lit |= (1ULL << WC_EXACT);
    } else if (m < 20) {
      lit |= (1ULL << (WC_M1 + (m - 1)));
      if (m == 1) lit |= (1ULL << WC_MIN1);
      else if (m >= 2 && m <= 4) lit |= (1ULL << WC_MIN2);
      else lit |= (1ULL << WC_MIN5);
    } else {
      int tens = m / 10;
      int u = m % 10;
      if (tens == 2) lit |= (1ULL << WC_M20);
      else if (tens == 3) lit |= (1ULL << WC_M30);
      else if (tens == 4) lit |= (1ULL << WC_M40);
      else if (tens == 5) lit |= (1ULL << WC_M50);
      if (u == 0) {
        lit |= (1ULL << WC_MIN5);
      } else {
        lit |= (1ULL << (WC_M1 + (u - 1)));
        if (u == 1) lit |= (1ULL << WC_MIN1);
        else if (u >= 2 && u <= 4) lit |= (1ULL << WC_MIN2);
        else lit |= (1ULL << WC_MIN5);
      }
    }
  }

  struct WItem { const char* w; uint8_t id; };
  struct WRow  { const WItem* items; uint8_t n; };
  static const WItem R0[]  = {{"СЕЙЧАС",WC_NOW},{"НОЛЬ",WC_H0},{"ДВАДЦАТЬ",WC_H20},{"ОДИН",WC_H1},{"ДВА",WC_H2},{"ТРИ",WC_H3},{"ЧЕТЫРЕ",WC_H4}};
  static const WItem R1[]  = {{"ПЯТЬ",WC_H5},{"ШЕСТЬ",WC_H6},{"СЕМЬ",WC_H7},{"ВОСЕМЬ",WC_H8},{"ДЕВЯТЬ",WC_H9},{"ДЕСЯТЬ",WC_H10}};
  static const WItem R2[]  = {{"ОДИННАДЦАТЬ",WC_H11},{"ДВЕНАДЦАТЬ",WC_H12},{"ТРИНАДЦАТЬ",WC_H13}};
  static const WItem R3[]  = {{"ЧЕТЫРНАДЦАТЬ",WC_H14},{"ПЯТНАДЦАТЬ",WC_H15},{"ШЕСТНАДЦАТЬ",WC_H16}};
  static const WItem R4[]  = {{"СЕМНАДЦАТЬ",WC_H17},{"ВОСЕМНАДЦАТЬ",WC_H18},{"ДЕВЯТНАДЦАТЬ",WC_H19}};
  static const WItem R5[]  = {{"ЧАС",WC_HOUR1},{"ЧАСА",WC_HOUR2},{"ЧАСОВ",WC_HOUR5},{"РОВНО",WC_EXACT},{"ДВАДЦАТЬ",WC_M20},{"ТРИДЦАТЬ",WC_M30}};
  static const WItem R6[]  = {{"СОРОК",WC_M40},{"ПЯТЬДЕСЯТ",WC_M50},{"ОДНА",WC_M1},{"ДВЕ",WC_M2},{"ТРИ",WC_M3},{"ЧЕТЫРЕ",WC_M4}};
  static const WItem R7[]  = {{"ПЯТЬ",WC_M5},{"ШЕСТЬ",WC_M6},{"СЕМЬ",WC_M7},{"ВОСЕМЬ",WC_M8},{"ДЕВЯТЬ",WC_M9},{"ДЕСЯТЬ",WC_M10}};
  static const WItem R8[]  = {{"ОДИННАДЦАТЬ",WC_M11},{"ДВЕНАДЦАТЬ",WC_M12},{"ТРИНАДЦАТЬ",WC_M13},{"ЧЕТЫРНАДЦАТЬ",WC_M14}};
  static const WItem R9[]  = {{"ПЯТНАДЦАТЬ",WC_M15},{"ШЕСТНАДЦАТЬ",WC_M16},{"СЕМНАДЦАТЬ",WC_M17},{"ВОСЕМНАДЦАТЬ",WC_M18}};
  static const WItem R10[] = {{"ДЕВЯТНАДЦАТЬ",WC_M19},{"МИНУТА",WC_MIN1},{"МИНУТЫ",WC_MIN2},{"МИНУТ",WC_MIN5}};
  static const WRow ROWS[11] = {
    {R0,7},{R1,6},{R2,3},{R3,3},{R4,3},{R5,6},{R6,6},{R7,6},{R8,4},{R9,4},{R10,4}
  };

  const int leftX = 38, spanW = 724;
  for (int r = 0; r < 11; r++) {
    const WRow& row = ROWS[r];
    int y = 32 + r * 35;
    SfFontId fid = SF20;
    int sumW = 0;
    for (int i = 0; i < row.n; i++) sumW += sfTextWidth(fid, row.items[i].w);
    if (sumW + (row.n - 1) * 14 > spanW) {
      fid = SF15;
      sumW = 0;
      for (int i = 0; i < row.n; i++) sumW += sfTextWidth(fid, row.items[i].w);
    }
    int gap = (row.n > 1) ? (spanW - sumW) / (row.n - 1) : 0;
    if (gap < 8) gap = 8;
    int cx = leftX;
    for (int i = 0; i < row.n; i++) {
      uint8_t id = row.items[i].id;
      int w = sfTextWidth(fid, row.items[i].w);
      bool on = (lit & (1ULL << id)) != 0;
      uint16_t col = cOff;
      if (on) {
        if (id == WC_NOW) col = cCyan;
        else if (id >= WC_EXACT) col = cGold;
        else col = clockCol();
        sfFillRadialGlow(clkSpr, cx + w / 2, y, max(24, w / 2 + 8), col, 36);
      }
      sfDraw(clkSpr, fid, row.items[i].w, cx, y, col, SF_ML);
      cx += w + gap;
    }
  }

  // Нижняя строка: точное время, дата, улица, дом
  uiStyleCard(clkSpr, 16, 424, 768, 44, 12);
  if (t) {
    char tb[16]; snprintf(tb, sizeof(tb), "%02d:%02d", t->tm_hour, t->tm_min);
    sfDraw(clkSpr, SF20, tb, 36, 446, clockCol(), SF_ML);
    char db[48]; snprintf(db, sizeof(db), "%d %s · %s", t->tm_mday, MONTH_GEN[t->tm_mon], WD_ABBR[t->tm_wday]);
    sfDraw(clkSpr, SF15, db, 120, 446, cDim, SF_ML);
  }
  float wt = NAN, wh = NAN, wp = NAN, ht = NAN, hh = NAN, hp = NAN;
  bool hasOut = wsensorsMain(wt, wh, wp) && isfinite(wt);
  if (hasOut || (haveWx && wxCopy.hasCur)) {
    char ob[32]; snprintf(ob, sizeof(ob), "Улица: %+.1f°", (double)(hasOut ? wt : wxCopy.cur.temp));
    sfDraw(clkSpr, SF15, ob, 540, 446, cCyan, SF_MR);
  }
  if (wsensorsHome(ht, hh, hp) && isfinite(ht)) {
    char hb[32]; snprintf(hb, sizeof(hb), "Дома: %+.1f°", (double)ht);
    sfDraw(clkSpr, SF15, hb, 764, 446, cGold, SF_MR);
  }

  sfNavToastDrawSprite(clkSpr);
  gfxPushSpriteDiff(clkSpr);
}

// ---------- публичное ----------
void uiClockSetWeather(const Weather& w) {
  wxCopy = w;
  haveWx = true;
  altForce = true;
  buildLines();
  if (curLine >= nLines) curLine = 0;
}

void uiClockClose() {
  if (clkSprReady) {
    clkSpr.deleteSprite();
    clkSprReady = false;
  }
}

void uiClockOpen() {
  if (g_clockLayout >= 2) {
    if (!clkSprReady) {
      clkSpr.setPsram(true);
      clkSpr.setColorDepth(16);
      clkSprReady = clkSpr.createSprite(800, 480) != nullptr;
    }
    shownLayout = g_clockLayout;
    shownFont   = g_clockFont;
    shownColor  = g_clockColor;
    altLastSec  = -1;
    altLastMin  = -1;
    altForce    = true;
    tm tNow;
    if (clkSprReady && localTimeNow(&tNow)) {
      altForce = false;
      altLastSec = tNow.tm_sec;
      altLastMin = tNow.tm_min;
      altLastToast = sfNavToastActive();
      if (g_clockLayout == 2)      renderAnalogLayout(&tNow);
      else if (g_clockLayout == 3) renderTearoffLayout(&tNow);
      else if (g_clockLayout == 4) renderNixieLayout(&tNow);
      else                         renderWordClockLayout(&tNow);
    }
    return;
  }
  uiClockClose();
  drawClock01Backdrop();

  // позиции цифр ЧЧ:ММ
  digX[0] = HX;
  digX[1] = digX[0] + HW + HG;
  colonX  = digX[1] + HW + HG;
  digX[2] = colonX + HCW + HG;
  digX[3] = digX[2] + HW + HG;

  for (int i = 0; i < 6; i++) shownDigit[i] = -2;
  shownColon = -1;
  shownDay = -1;
  shownFont = g_clockFont;
  shownColor = g_clockColor;
  shownTextFont = g_textFont;
  applyLayout();

  if (!scrReady) {
    scr.setPsram(true);        // спрайт 800x68x16 бит = 106 КБ: во внутренней памяти его не выделить, строка тогда не рисуется
    scr.setColorDepth(16);
    scrReady = scr.createSprite(800, SCR_H) != nullptr;
    Serial.printf("Бегущая строка: спрайт %s\n", scrReady ? "создан" : "НЕ СОЗДАН (не хватило памяти)");
  }
  curLine = 0;
  scrollOff = 800;
  lastFrame = millis();
  s_marqueeEmptyCleared = false;
  buildLines();
}

void uiClockTick(const tm* t) {
  if (g_clockLayout >= 2) {
    if (!clkSprReady || shownLayout != g_clockLayout) { uiClockOpen(); }
    bool ta = sfNavToastActive();
    static uint32_t altLastStyleSig = 0xFFFFFFFFUL;
    uint32_t stSig = uiStyleSig();
    bool styleChg = (shownFont != g_clockFont || shownColor != g_clockColor || altLastStyleSig != stSig);
    if (g_clockLayout == 2 || g_clockLayout == 4) {
      int sec = t ? t->tm_sec : -2;
      if (altForce || styleChg || sec != altLastSec || ta != altLastToast) {
        altForce = false; altLastSec = sec; altLastToast = ta; altLastStyleSig = stSig;
        shownFont = g_clockFont; shownColor = g_clockColor;
        if (g_clockLayout == 2) renderAnalogLayout(t);
        else                    renderNixieLayout(t);
      }
    } else {
      int mn = t ? t->tm_min : -2;
      if (altForce || styleChg || mn != altLastMin || ta != altLastToast) {
        altForce = false; altLastMin = mn; altLastToast = ta; altLastStyleSig = stSig;
        shownFont = g_clockFont; shownColor = g_clockColor;
        if (g_clockLayout == 3) renderTearoffLayout(t);
        else                    renderWordClockLayout(t);
      }
    }
    return;
  }
  if (clkSprReady) { uiClockOpen(); }
  static uint32_t shownStyle01 = 0xFFFFFFFFUL;
  uint32_t st01 = uiStyleSig();
  if (shownFont != g_clockFont || shownLayout != g_clockLayout || shownColor != g_clockColor
      || shownTextFont != g_textFont || shownStyle01 != st01) {
    shownStyle01 = st01;
    applyLayout();
    drawClock01Backdrop();
    for (int i = 0; i < 6; i++) shownDigit[i] = -2;
    shownColon = -1;
    shownDay = -1;
    shownFont = g_clockFont;
    shownColor = g_clockColor;
    shownTextFont = g_textFont;
  }
  if (t) {
    drawDigitIfChanged(0, t->tm_hour / 10);
    drawDigitIfChanged(1, t->tm_hour % 10);
    drawDigitIfChanged(2, t->tm_min / 10);
    drawDigitIfChanged(3, t->tm_min % 10);
    drawDigitIfChanged(4, t->tm_sec / 10);
    drawDigitIfChanged(5, t->tm_sec % 10);
    drawColon((t->tm_sec & 1) == 0);
    if (t->tm_yday != shownDay) {
      shownDay = t->tm_yday;
      drawDateBlock(*t);
      buildLines();                       // сменилась дата - обновить первую строку
      if (curLine >= nLines) curLine = 0;
    }
  } else {
    for (int i = 0; i < 6; i++) drawDigitIfChanged(i, -1);
    drawColon(true);
  }
  scrollFrame(millis());
}

// ---------- отрисовка времени для второго экрана: тем же стилем, но меньшего размера ----------
// Глиф стиля 6/7 с масштабом по высоте (для остальных стилей работает drawDigit)
static void drawGlyphH(const ClockGlyph& g, int x, int y, int targetH, uint16_t col) {
  if (!g.data || !g.w || !g.h) return;
  if (!westBuf) westBuf = (uint16_t*)heap_caps_malloc(125 * 250 * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!westBuf) return;
  const int dh = targetH;
  const int dw = (int)g.w * dh / (int)g.h;
  if (dw <= 0 || dh <= 0 || dw > 250 || dh > 250) return;
  for (int dy = 0; dy < dh; dy++) {
    const int sy = dy * g.h / dh;
    for (int dx = 0; dx < dw; dx++) {
      const int idx = sy * g.w + (dx * g.w / dw);
      const uint8_t v = (g.data[idx >> 2] >> ((idx & 3) * 2)) & 3;
      westBuf[dy * dw + dx] = (v == 1) ? col : C_BG;
    }
  }
  bool oldSwap = gfx.getSwapBytes();
  gfx.setSwapBytes(true);
  gfx.pushImage(x, y, dw, dh, westBuf);
  gfx.setSwapBytes(oldSwap);
}

static void drawFlipH(const FlipGlyph& g, int x, int y, int targetH) {
  if (!g.data || !g.w || !g.h) return;
  if (!westBuf) westBuf = (uint16_t*)heap_caps_malloc(125 * 250 * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!westBuf) return;
  const int dh = targetH;
  const int dw = (int)g.w * dh / (int)g.h;
  if (dw <= 0 || dh <= 0 || dw > 250 || dh > 250) return;
  for (int dy = 0; dy < dh; dy++) {
    const int sy = dy * g.h / dh;
    for (int dx = 0; dx < dw; dx++) {
      const int idx = sy * g.w + (dx * g.w / dw);
      const uint8_t v = (g.data[idx >> 2] >> ((idx & 3) * 2)) & 3;
      westBuf[dy * dw + dx] = (v == 1) ? RGB16(232, 232, 232) : (v == 2) ? RGB16(20, 20, 24) : C_BG;
    }
  }
  bool oldSwap = gfx.getSwapBytes();
  gfx.setSwapBytes(true);
  gfx.pushImage(x, y, dw, dh, westBuf);
  gfx.setSwapBytes(oldSwap);
}

int uiClockDrawTime(int x, int y, int h, int hour, int minute, uint16_t col, int second) {
  const int d[4] = { hour / 10, hour % 10, minute / 10, minute % 10 };
  const int gap = h / 12;
  const int dw = h / 2;
  const int t = dw * 21 / 100 < 5 ? 5 : dw * 21 / 100;
  const int sh = h * 42 / 100;
  const int sdw = sh / 2;
  const int st2 = sdw * 21 / 100 < 3 ? 3 : sdw * 21 / 100;
  int xx = x;

  auto glyphW = [&](const ClockGlyph& g) { return (int)g.w * h / (int)g.h; };
  auto flipW  = [&](const FlipGlyph& g)  { return (int)g.w * h / (int)g.h; };

  for (int i = 0; i < 4; i++) {
    if (i == 2) {                                   // двоеточие между часами и минутами
      const int cw = h / 8;
      const int r = (g_clockFont == 6) ? h / 18 : (g_clockFont == 5 ? h / 16 : t / 2 + 1);
      const int cxx = (g_clockFont == 6) ? xx + h / 24 : xx + cw / 2 - 2;
      gfx.fillCircle(cxx, y + h / 3, r, col);
      gfx.fillCircle(cxx, y + 2 * h / 3, r, col);
      xx += cw;
    }
    if (g_clockFont == 5) {                         // стиль 6: глифы Gabriola
      drawGlyphH(CLOCK_TBIG[d[i]], xx, y, h, col);
      xx += glyphW(CLOCK_TBIG[d[i]]) + gap;
    } else if (g_clockFont == 6) {                  // стиль 7: перекидные карточки
      const FlipGlyph& fg = (h > 110) ? FLIP_BIG[d[i]] : FLIP_SMALL[d[i]];
      drawFlipH(fg, xx, y, h);
      xx += flipW(fg) + gap;
    } else {                                        // стили 0-4: сегменты и точки
      drawDigit(xx, y, dw, h, t, d[i], col, C_DIG_OFF);
      xx += dw + gap;
    }
  }

  if (second >= 0 && second <= 59) {                // секунды мельче, справа от минут
    xx += h / 14;
    const int sy = y + h - sh;
    if (g_clockFont == 5) {
      drawGlyphH(CLOCK_TBIG[second / 10], xx, sy, sh, col);
      xx += (int)CLOCK_TBIG[second / 10].w * sh / (int)CLOCK_TBIG[second / 10].h + gap / 2;
      drawGlyphH(CLOCK_TBIG[second % 10], xx, sy, sh, col);
      xx += (int)CLOCK_TBIG[second % 10].w * sh / (int)CLOCK_TBIG[second % 10].h;
    } else if (g_clockFont == 6) {
      drawFlipH(FLIP_SMALL[second / 10], xx, sy, sh);
      xx += (int)FLIP_SMALL[second / 10].w * sh / (int)FLIP_SMALL[second / 10].h + gap / 2;
      drawFlipH(FLIP_SMALL[second % 10], xx, sy, sh);
      xx += (int)FLIP_SMALL[second % 10].w * sh / (int)FLIP_SMALL[second % 10].h;
    } else {
      drawDigit(xx, sy, sdw, sh, st2, second / 10, col, C_DIG_OFF);
      xx += sdw + sh / 12;
      drawDigit(xx, sy, sdw, sh, st2, second % 10, col, C_DIG_OFF);
      xx += sdw;
    }
  }
  return xx - x;
}

// ---------- отрисовка ЧЧ:ММ выбранным стилем (0..6) прямо в LGFX_Sprite с прозрачным фоном ----------
static void segTo(lgfx::LovyanGFX& dst, int x, int y, int w, int h, uint16_t c) {
  const bool horiz = w >= h;
  switch (g_clockFont) {
    case 1: {
      if (horiz) {
        int k = h / 2;
        dst.fillRect(x + k, y, w - 2 * k, h, c);
        dst.fillTriangle(x, y + k, x + k, y, x + k, y + h - 1, c);
        dst.fillTriangle(x + w - 1, y + k, x + w - k - 1, y, x + w - k - 1, y + h - 1, c);
      } else {
        int k = w / 2;
        dst.fillRect(x, y + k, w, h - 2 * k, c);
        dst.fillTriangle(x + k, y, x, y + k, x + w - 1, y + k, c);
        dst.fillTriangle(x + k, y + h - 1, x, y + h - k - 1, x + w - 1, y + h - k - 1, c);
      }
      break;
    }
    case 2: {
      if (horiz) { int nh = h * 2 / 5 < 2 ? 2 : h * 2 / 5; y += (h - nh) / 2; h = nh; }
      else       { int nw = w * 2 / 5 < 2 ? 2 : w * 2 / 5; x += (w - nw) / 2; w = nw; }
      dst.fillRoundRect(x, y, w, h, (w < h ? w : h) / 2, c);
      break;
    }
    case 3:
      dst.fillRoundRect(x, y, w, h, 2, c);
      break;
    default: {
      int r = (w < h ? w : h) / 2;
      dst.fillRoundRect(x, y, w, h, r, c);
    }
  }
}

static void drawGlyphTransparentTo(lgfx::LovyanGFX& dst, const ClockGlyph& g, int x, int y, int targetH, uint16_t col, bool shadow = false) {
  if (!g.data || !g.w || !g.h) return;
  const int dh = targetH;
  const int dw = (int)g.w * dh / (int)g.h;
  if (dw <= 0 || dh <= 0 || dw > 250 || dh > 250) return;
  const uint16_t shCol = RGB16(10, 16, 28);
  for (int dy = 0; dy < dh; dy++) {
    const int sy = dy * g.h / dh;
    for (int dx = 0; dx < dw; dx++) {
      const int idx = sy * g.w + (dx * g.w / dw);
      const uint8_t v = (g.data[idx >> 2] >> ((idx & 3) * 2)) & 3;
      if (v == 1) {
        if (shadow) dst.drawPixel(x + dx + 2, y + dy + 2, shCol);
        dst.drawPixel(x + dx, y + dy, col);
      }
    }
  }
}

static void drawFlipVectorCardTo(lgfx::LovyanGFX& dst, int x, int y, int w, int h, int val) {
  const uint16_t cTop   = RGB16(236, 240, 246);
  const uint16_t cBot   = RGB16(214, 220, 232);
  const uint16_t cInk   = RGB16(15, 22, 36);
  const uint16_t cSplit = RGB16(66, 76, 94);
  const uint16_t cEdge  = RGB16(150, 160, 176);
  const int r = h >= 80 ? 8 : (h >= 44 ? 6 : 4);
  dst.fillRoundRect(x, y, w, h, r, cBot);
  dst.fillRoundRect(x, y, w, h / 2 + 1, r, cTop);
  dst.drawRoundRect(x, y, w, h, r, cEdge);
  if (val >= 0 && val <= 9) {
    char db[2] = { (char)('0' + val), 0 };
    static const SfFontId CAND[5] = {SF96, SF68, SF34, SF26, SF20};
    SfFontId fid = SF15;
    for (int i = 0; i < 5; i++) {
      int lh = sfLineHeight(CAND[i]);
      int tw = sfTextWidth(CAND[i], db);
      // Видимая ширина глифа ~86% от advance (боковые поля 2-3 px с каждой стороны)
      int inkW = (tw * 86 + 50) / 100;
      if (lh <= h - 2 && inkW <= w - 1) { fid = CAND[i]; break; }
    }
    sfDrawOnBg(dst, fid, db, x + w / 2, y + h / 2 + (fid == SF96 ? 1 : 0), cInk, cTop, SF_MC);
  }
  dst.fillRect(x + 1, y + h / 2 - 1, w - 2, h >= 80 ? 3 : 2, cSplit);
  dst.fillRect(x, y + h / 2 - 3, h >= 80 ? 3 : 2, h >= 80 ? 6 : 4, cInk);
  dst.fillRect(x + w - (h >= 80 ? 3 : 2), y + h / 2 - 3, h >= 80 ? 3 : 2, h >= 80 ? 6 : 4, cInk);
}

static void drawFlipTransparentTo(lgfx::LovyanGFX& dst, const FlipGlyph& g, int x, int y, int targetH, int val) {
  if (targetH <= 130) {
    int dw = (targetH * 68) / 100;
    if (dw < 16) dw = 16;
    drawFlipVectorCardTo(dst, x, y, dw, targetH, val);
    return;
  }
  if (!g.data || !g.w || !g.h) return;
  const int dh = targetH;
  const int dw = (int)g.w * dh / (int)g.h;
  if (dw <= 0 || dh <= 0 || dw > 250 || dh > 250) return;
  const uint16_t card = RGB16(232, 232, 232), ink = RGB16(20, 20, 24);
  for (int dy = 0; dy < dh; dy++) {
    const int sy = dy * g.h / dh;
    for (int dx = 0; dx < dw; dx++) {
      const int idx = sy * g.w + (dx * g.w / dw);
      const uint8_t v = (g.data[idx >> 2] >> ((idx & 3) * 2)) & 3;
      if (v == 1)      dst.drawPixel(x + dx, y + dy, card);
      else if (v == 2) dst.drawPixel(x + dx, y + dy, ink);
    }
  }
}

static void drawDigitTo(lgfx::LovyanGFX& dst, int x, int y, int w, int h, int t, int val,
                        uint16_t on, bool drawOff, uint16_t off) {
  if (g_clockFont == 4) {
    const int cw = w / 5, ch = h / 7;
    const int r = ((cw < ch ? cw : ch) * 42) / 100;
    const int x0 = x + (w - 5 * cw) / 2;
    const bool ok = (val >= 0 && val <= 9);
    for (int row = 0; row < 7; row++) {
      for (int col = 0; col < 5; col++) {
        bool lit = ok && ((DOT57[val][row] >> (4 - col)) & 1);
        if (lit) dst.fillCircle(x0 + col * cw + cw / 2, y + row * ch + ch / 2, r, on);
        else if (drawOff) dst.fillCircle(x0 + col * cw + cw / 2, y + row * ch + ch / 2, r, off);
      }
    }
    return;
  }
  uint8_t m = (val >= 0 && val <= 9) ? SEG_MASK[val] : 0;
  const int g = 2;
  const int hl = w - t - 2 * g;
  const int vl = h / 2 - t / 2 - 2 * g;
  const int hx = x + t / 2 + g;
  const int yMid = y + h / 2;
  auto put = [&](int sx, int sy, int sw, int sh, bool lit) {
    if (lit) segTo(dst, sx, sy, sw, sh, on);
    else if (drawOff) segTo(dst, sx, sy, sw, sh, off);
  };
  put(hx, y,               hl, t, (m & 0x01) != 0);
  put(hx, yMid - t / 2,    hl, t, (m & 0x40) != 0);
  put(hx, y + h - t,       hl, t, (m & 0x08) != 0);
  put(x + w - t, y + t / 2 + g, t, vl, (m & 0x02) != 0);
  put(x,         y + t / 2 + g, t, vl, (m & 0x20) != 0);
  put(x + w - t, yMid + g,      t, vl, (m & 0x04) != 0);
  put(x,         yMid + g,      t, vl, (m & 0x10) != 0);
}

int uiClockMeasureTime(int h, int hour, int minute) {
  const int d[4] = { hour / 10, hour % 10, minute / 10, minute % 10 };
  const int gap = (h / 12 < 3) ? 3 : (h / 12);
  const int dw = h / 2;
  const int cw = (h * 18) / 100 < 8 ? 8 : (h * 18) / 100;
  int w = cw;
  for (int i = 0; i < 4; i++) {
    if (g_clockFont == 5) {
      w += (int)CLOCK_TBIG[d[i]].w * h / (int)CLOCK_TBIG[d[i]].h;
    } else if (g_clockFont == 6) {
      if (h <= 130) {
        int fw = (h * 68) / 100;
        w += (fw < 16 ? 16 : fw);
      } else {
        const FlipGlyph& fg = (h > 110) ? FLIP_BIG[d[i]] : FLIP_SMALL[d[i]];
        w += (int)fg.w * h / (int)fg.h;
      }
    } else {
      w += dw;
    }
    if (i == 0 || i == 2) w += gap;
  }
  return w;
}

int uiClockDrawTimeTo(lgfx::LovyanGFX& dst, int x, int y, int h, int hour, int minute,
                      uint16_t col, bool drawOffSegs, uint16_t offCol) {
  const int d[4] = { hour / 10, hour % 10, minute / 10, minute % 10 };
  const int gap = (h / 12 < 3) ? 3 : (h / 12);
  const int dw = h / 2;
  const int cw = (h * 18) / 100 < 8 ? 8 : (h * 18) / 100;
  const int t = dw * 21 / 100 < 4 ? 4 : dw * 21 / 100;
  int xx = x;

  dst.startWrite();
  for (int i = 0; i < 4; i++) {
    if (i == 2) {
      const int r = (g_clockFont == 2) ? (t / 3 < 2 ? 2 : t / 3)
                  : (g_clockFont == 6) ? (h / 18 < 2 ? 2 : h / 18)
                  : (g_clockFont == 5) ? (h / 16 < 2 ? 2 : h / 16)
                  : (t / 2 < 2 ? 2 : t / 2);
      const int cxx = xx + cw / 2;
      if (g_clockFont == 1 || g_clockFont == 3) {
        dst.fillRect(cxx - r, y + h / 3 - r, r * 2, r * 2, col);
        dst.fillRect(cxx - r, y + 2 * h / 3 - r, r * 2, r * 2, col);
      } else {
        dst.fillCircle(cxx, y + h / 3, r, col);
        dst.fillCircle(cxx, y + 2 * h / 3, r, col);
      }
      xx += cw;
    }
    if (g_clockFont == 5) {
      drawGlyphTransparentTo(dst, CLOCK_TBIG[d[i]], xx, y, h, col, h <= 68);
      xx += (int)CLOCK_TBIG[d[i]].w * h / (int)CLOCK_TBIG[d[i]].h;
    } else if (g_clockFont == 6) {
      const FlipGlyph& fg = (h > 110) ? FLIP_BIG[d[i]] : FLIP_SMALL[d[i]];
      drawFlipTransparentTo(dst, fg, xx, y, h, d[i]);
      if (h <= 130) {
        int fw = (h * 68) / 100;
        xx += (fw < 16 ? 16 : fw);
      } else {
        xx += (int)fg.w * h / (int)fg.h;
      }
    } else {
      drawDigitTo(dst, xx, y, dw, h, t, d[i], col, drawOffSegs, offCol);
      xx += dw;
    }
    if (i == 0 || i == 2) xx += gap;
  }
  dst.endWrite();
  return xx - x;
}
