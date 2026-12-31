#include "ui.h"
#include "ui_fonts.h"
#include "config.h"
#include "settings.h"
#include "icons.h"
#include "logo_skycast.h"
#include "wsensors.h"
#include "ui_anim.h"
#include "ui_clock.h"
#include "moon.h"
#include <time.h>
#include "lgfx_crowpanel.h"
#include <esp_heap_caps.h>
#include <math.h>
#include <string.h>

// ---------- цвета (фон чёрный - как у иконок) ----------
#define RGB16(r, g, b) ((uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3)))
static const uint16_t C_BG    = 0x0000;
static const uint16_t C_TEXT  = RGB16(255, 255, 255);
static const uint16_t C_DIM   = RGB16(170, 180, 196);
static const uint16_t C_LINE  = RGB16(58, 70, 88);
static const uint16_t C_ACC   = RGB16(255, 196, 0);   // тёплый акцент
static const uint16_t C_COLD  = RGB16(66, 196, 255);
static const uint16_t C_ERR   = RGB16(255, 72, 72);
static const uint16_t C_MQTT  = RGB16(255, 40, 30);    // красная точка "температура принята по MQTT"

// ---------- шрифты ----------
#define F_D24 (&lgfx::fonts::DejaVu24)
#define F_D40 (&lgfx::fonts::DejaVu40)
#define F_D56 (&lgfx::fonts::DejaVu56)
#define F_D72 (&lgfx::fonts::DejaVu72)

using lgfx::textdatum_t;

// ---------- геометрия ----------
static const int CLK_X = 604, CLK_Y = 6, CLK_W = 196, CLK_H = 76;
static const int Y_DIV1 = 86;
static const int Y_DIV2 = 248;
static const int Y_FOOT = 452;
static void drawFootIp();
static void drawHumPresRows();

static lgfx::LGFX_Sprite clk(&gfx);
static int lastSec = -1;
static int lastDay = -1;

static const char* WD_FULL[] = {"Воскресенье", "Понедельник", "Вторник", "Среда",
                                "Четверг", "Пятница", "Суббота"};
static const char* WD_SHORT[] = {"Вс", "Пн", "Вт", "Ср", "Чт", "Пт", "Сб"};
static const char* MONTH_GEN[] = {"января", "февраля", "марта", "апреля", "мая", "июня",
                                  "июля", "августа", "сентября", "октября", "ноября", "декабря"};
static const char* WIND_DIR[] = {"С", "СВ", "В", "ЮВ", "Ю", "ЮЗ", "З", "СЗ"};

// ---------- вспомогательное ----------

static void text(const char* s, int x, int y, const lgfx::IFont* f, uint16_t col, textdatum_t datum) {
  gfx.setFont(f);
  gfx.setTextColor(col, C_BG);
  gfx.setTextDatum(datum);
  gfx.drawString(s, x, y);
}

// Первая русская буква - заглавная (UTF-8)
static void capitalizeRu(char* s) {
  uint8_t a = (uint8_t)s[0], b = (uint8_t)s[1];
  if (a == 0xD0 && b >= 0xB0 && b <= 0xBF) s[1] = (char)(b - 0x20);          // а..п
  else if (a == 0xD1 && b >= 0x80 && b <= 0x8F) { s[0] = (char)0xD0; s[1] = (char)(b + 0x20); }  // р..я
}

static int roundTemp(float t) {
  int v = (int)lroundf(t);
  return v;                     // -0 в int не бывает
}

// Рисует "число°" (знак градуса - кольцо). Возвращает ширину. dry=true - только измерить.
// dec=true - с десятыми ("21.4"), иначе целое ("21"; так рисуется прогноз).
static int drawTemp(int x, int y, float t, const lgfx::IFont* f, uint16_t col, int ringR,
                    const char* unit, bool dry, bool dec = false) {
  char buf[16];
  if (dec) {
    if (fabsf(t) < 0.05f) t = 0;                  // иначе получится "-0.0"
    snprintf(buf, sizeof(buf), "%.1f", t);
  } else {
    snprintf(buf, sizeof(buf), "%d", roundTemp(t));
  }
  gfx.setFont(f);
  int w = gfx.textWidth(buf);
  int ringW = ringR * 2 + 4;
  int uw = 0;
  if (unit) uw = gfx.textWidth(unit) + 2;
  int total = w + ringW + uw;
  if (dry) return total;

  gfx.setTextColor(col, C_BG);
  gfx.setTextDatum(textdatum_t::top_left);
  gfx.drawString(buf, x, y);
  int rx = x + w + ringR + 2;
  int ry = y + ringR + 2 + gfx.fontHeight() / 12;
  gfx.fillCircle(rx, ry, ringR, col);
  gfx.fillCircle(rx, ry, ringR - (ringR > 6 ? 3 : 2), C_BG);
  if (unit) gfx.drawString(unit, x + w + ringW, y);
  return total;
}

static void drawTempCenter(int cx, int y, float t, const lgfx::IFont* f, uint16_t col, int ringR) {
  int w = drawTemp(0, y, t, f, col, ringR, nullptr, true);
  drawTemp(cx - w / 2, y, t, f, col, ringR, nullptr, false);
}

// ---------- Полная заливка и раскраска погодных иконок ----------
// Яркость исходного пикселя RGB565 (0..255)
static inline int rawLum(uint16_t raw) {
  if (!raw) return 0;
  int r5 = (raw >> 11) & 0x1F;
  int g6 = (raw >> 5)  & 0x3F;
  int b5 =  raw        & 0x1F;
  int lum = (r5 * 8 * 77 + g6 * 4 * 150 + b5 * 8 * 29) >> 8;
  return lum > 255 ? 255 : lum;
}

// Буферы для заливки и цветного рендера (в PSRAM)
static uint8_t*  extMask   = nullptr;   // 1 = внешний фон, 0 = фигура или её внутренняя область
static uint16_t* bfsQueue  = nullptr;   // очередь обхода в ширину (до 110*64 = 7040)
static uint8_t*  rgba1x    = nullptr;   // 110 * 64 * 3 (R, G, B) для 1x и билинейного сглаживания 2x
static uint16_t* icon1xBuf = nullptr;
static uint16_t* bigBuf    = nullptr;

// Выбирает базовый цвет (tr, tg, tb) для точки (x, y) в зависимости от кода погоды и того,
// является ли точка контуром (isStroke) или внутренней заливкой (!isStroke)
static void pickIconColor(int x, int y, const char* code, bool isStroke, int& tr, int& tg, int& tb) {
  // По умолчанию - объёмное бело-голубое облако
  tr = 230; tg = 240; tb = 255;

  if (!code || code[0] == 0) {
    // Заставка (weather.h): солнце слева-сверху + облако + капли/снежинка снизу
    if (y >= 45) {
      tr = 60; tg = 185; tb = 255;
    } else if ((y < 23 && x < 60) || (x < 40 && y < 37) || (x < 46 && y < 29)) {
      tr = 255; tg = isStroke ? 205 : 185; tb = 35;
    } else {
      int shade = (y - 16) * 2;
      if (shade < 0) shade = 0;
      tr = 240 - shade; tg = 246 - shade * 2 / 3; tb = 255;
    }
  } else if (strncmp(code, "01d", 3) == 0) {
    // Ясное солнце: яркий золотисто-жёлтый диск внутри, тёплый оранжево-золотой контур и лучи
    float dx = x - 55.0f, dy = y - 32.0f;
    float dist = sqrtf(dx * dx + dy * dy);
    if (!isStroke) {
      int k = (int)(dist * 3.0f);
      if (k > 45) k = 45;
      tr = 255; tg = 235 - k; tb = 80 - k;
    } else {
      tr = 255; tg = dist < 18.0f ? 200 : 175; tb = 30;
    }
  } else if (strncmp(code, "01n", 3) == 0) {
    // Ясная ночь: полностью залитый неоново-голубой полумесяц
    int shade = (y - 8) * 3 / 4;
    if (shade < 0) shade = 0;
    if (!isStroke) {
      tr = 135 - shade / 2; tg = 205 - shade / 3; tb = 255;
    } else {
      tr = 175; tg = 225; tb = 255;
    }
  } else if (strncmp(code, "02d", 3) == 0) {
    // Переменная облачность (день): залитое солнце слева-сверху + залитое белое облако
    bool inSun = (y < 21 && x < 62) || (x < 39 && y < 39) || (x < 45 && y < 30) || (x < 51 && y < 24);
    if (inSun) {
      tr = 255; tg = isStroke ? 200 : 215; tb = isStroke ? 30 : 55;
    } else {
      int shade = (y - 16) * 2;
      if (shade < 0) shade = 0;
      if (shade > 55) shade = 55;
      tr = (isStroke ? 245 : 235) - shade;
      tg = (isStroke ? 250 : 242) - shade * 2 / 3;
      tb = 255;
    }
  } else if (strncmp(code, "02n", 3) == 0) {
    // Переменная облачность (ночь): залитая голубая луна + залитое светлое облако
    bool inMoon = (y < 21 && x < 62) || (x < 39 && y < 39) || (x < 45 && y < 30) || (x < 51 && y < 24);
    if (inMoon) {
      tr = isStroke ? 160 : 120; tg = isStroke ? 215 : 190; tb = 255;
    } else {
      int shade = (y - 16) * 2;
      if (shade < 0) shade = 0;
      if (shade > 60) shade = 60;
      tr = 225 - shade; tg = 235 - shade * 2 / 3; tb = 250;
    }
  } else if (strncmp(code, "03", 2) == 0) {
    // Облачно: полностью залитое бело-голубое облако с объёмом книзу
    int shade = (y - 12) * 3 / 2;
    if (shade < 0) shade = 0;
    if (shade > 55) shade = 55;
    tr = (isStroke ? 245 : 235) - shade;
    tg = (isStroke ? 250 : 243) - shade * 2 / 3;
    tb = 255;
  } else if (strncmp(code, "04", 2) == 0) {
    // Пасмурно: задняя туча темнее (сине-стальная), переднее облако светлое
    bool backCloud = (y < 22) || (x > 60 && y < 36) || (x > 52 && y < 27);
    if (backCloud) {
      tr = isStroke ? 165 : 135; tg = isStroke ? 190 : 160; tb = isStroke ? 225 : 200;
    } else {
      int shade = (y - 20) * 3 / 2;
      if (shade < 0) shade = 0;
      if (shade > 50) shade = 50;
      tr = 235 - shade; tg = 243 - shade * 2 / 3; tb = 255;
    }
  } else if (strncmp(code, "09", 2) == 0) {
    // Ливень: плотная сине-серая дождевая туча + ярко-голубые капли снизу
    if (y >= 42) {
      tr = 50; tg = 180; tb = 255;
    } else {
      int shade = (y - 10) * 3 / 2;
      if (shade < 0) shade = 0;
      if (shade > 50) shade = 50;
      tr = 195 - shade; tg = 215 - shade * 2 / 3; tb = 240 - shade / 3;
    }
  } else if (strncmp(code, "10d", 3) == 0) {
    // Дождь с солнцем: залитое солнце + залитое облако + голубые капли
    if (y >= 43) {
      tr = 50; tg = 180; tb = 255;
    } else if ((y < 20 && x < 60) || (x < 39 && y < 35) || (x < 45 && y < 28) || (x < 50 && y < 23)) {
      tr = 255; tg = isStroke ? 195 : 215; tb = isStroke ? 30 : 55;
    } else {
      int shade = (y - 16) * 3 / 2;
      if (shade < 0) shade = 0;
      if (shade > 50) shade = 50;
      tr = 225 - shade; tg = 235 - shade * 2 / 3; tb = 250;
    }
  } else if (strncmp(code, "10n", 3) == 0) {
    // Ночной дождь: залитая луна + залитое облако + голубые капли
    if (y >= 43) {
      tr = 50; tg = 180; tb = 255;
    } else if ((y < 20 && x < 60) || (x < 39 && y < 35) || (x < 45 && y < 28) || (x < 50 && y < 23)) {
      tr = isStroke ? 160 : 120; tg = isStroke ? 215 : 190; tb = 255;
    } else {
      int shade = (y - 16) * 3 / 2;
      if (shade < 0) shade = 0;
      if (shade > 50) shade = 50;
      tr = 210 - shade; tg = 225 - shade * 2 / 3; tb = 245;
    }
  } else if (strncmp(code, "11", 2) == 0) {
    // Гроза: залитая грозовая туча сверху + залитая ярко-жёлтая молния снизу
    if (y >= 41 || (y >= 36 && x >= 46 && x <= 64)) {
      tr = 255; tg = isStroke ? 210 : 230; tb = isStroke ? 25 : 65;
    } else {
      int shade = (y - 10) * 3 / 2;
      if (shade < 0) shade = 0;
      if (shade > 55) shade = 55;
      tr = 185 - shade; tg = 205 - shade * 2 / 3; tb = 235 - shade / 3;
    }
  } else if (strncmp(code, "13", 2) == 0) {
    // Снег: залитое светлое облако + голубые снежинки
    if (y >= 42) {
      tr = 130; tg = 220; tb = 255;
    } else {
      int shade = (y - 10) * 3 / 2;
      if (shade < 0) shade = 0;
      if (shade > 45) shade = 45;
      tr = 235 - shade; tg = 243 - shade * 2 / 3; tb = 255;
    }
  } else if (strncmp(code, "50", 2) == 0) {
    // Туман: плотные бирюзово-серебристые полосы
    tr = 165; tg = 215; tb = 235;
  }
}

// Строит RGB-карту иконки (W x H) в буфере rgba1x.
// raw = true  - иконка уже нарисована в цвете, берём её пиксели как есть (мультяшный, цветной, яркий наборы);
// raw = false - контурная иконка: пустые области внутри фигуры заливаются по коду погоды (как раньше).
static bool buildFilledIcon(const tImage* im, const char* code, bool raw) {
  const int W = im->width, H = im->height, N = W * H;
  if (!extMask)  extMask  = (uint8_t*)heap_caps_malloc(N, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!bfsQueue) bfsQueue = (uint16_t*)heap_caps_malloc(N * sizeof(uint16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!rgba1x)   rgba1x   = (uint8_t*)heap_caps_malloc(N * 3, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!extMask || !bfsQueue || !rgba1x) return false;

  if (raw) {
    for (int i = 0; i < N; i++) {
      uint16_t v = im->data[i];
      rgba1x[i * 3]     = (uint8_t)(((v >> 11) & 0x1F) * 255 / 31);
      rgba1x[i * 3 + 1] = (uint8_t)(((v >> 5) & 0x3F) * 255 / 63);
      rgba1x[i * 3 + 2] = (uint8_t)((v & 0x1F) * 255 / 31);
    }
    return true;
  }

  memset(extMask, 0, N);
  int head = 0, tail = 0;

  // Порог яркости контура, который не пропускает заливку снаружи внутрь фигуры
  const int WALL_LUM = 28;

  auto tryPush = [&](int x, int y) {
    int idx = y * W + x;
    if (extMask[idx]) return;
    if (rawLum(im->data[idx]) >= WALL_LUM) return;
    extMask[idx] = 1;
    bfsQueue[tail++] = (uint16_t)idx;
  };

  // Запускаем волну с краёв иконки
  for (int x = 0; x < W; x++) { tryPush(x, 0); tryPush(x, H - 1); }
  for (int y = 0; y < H; y++) { tryPush(0, y); tryPush(W - 1, y); }

  while (head < tail) {
    int idx = bfsQueue[head++];
    int x = idx % W, y = idx / W;
    if (x > 0)     tryPush(x - 1, y);
    if (x + 1 < W) tryPush(x + 1, y);
    if (y > 0)     tryPush(x, y - 1);
    if (y + 1 < H) tryPush(x, y + 1);
  }

  // Заполняем итоговые R, G, B для каждого пикселя
  for (int y = 0; y < H; y++) {
    for (int x = 0; x < W; x++) {
      int idx = y * W + x;
      int lum = rawLum(im->data[idx]);
      uint8_t r = 0, g = 0, b = 0;

      if (!extMask[idx]) {
        // Внутренняя область фигуры или сам контур: закрашиваем полностью!
        bool isStroke = (lum >= 140);
        int tr, tg, tb;
        pickIconColor(x, y, code, isStroke, tr, tg, tb);
        // Для плавного перехода от заливки к яркому контуру слегка учитываем яркость контура
        int boost = (lum > 150) ? (lum - 150) / 5 : 0;
        int rr = tr + boost, gg = tg + boost, bb = tb + boost;
        r = (uint8_t)(rr > 255 ? 255 : (rr < 0 ? 0 : rr));
        g = (uint8_t)(gg > 255 ? 255 : (gg < 0 ? 0 : gg));
        b = (uint8_t)(bb > 255 ? 255 : (bb < 0 ? 0 : bb));
      } else if (lum > 0) {
        // Внешние сглаженные края (антиалиасинг контура, лучи, капли, снежинки)
        int tr, tg, tb;
        pickIconColor(x, y, code, true, tr, tg, tb);
        // Усиливаем плотность мелких деталей (лучей, капель, снежинок)
        int effLum = lum + (lum >> 1);
        if (effLum > 255) effLum = 255;
        r = (uint8_t)((tr * effLum) / 255);
        g = (uint8_t)((tg * effLum) / 255);
        b = (uint8_t)((tb * effLum) / 255);
      }

      int p3 = idx * 3;
      rgba1x[p3]     = r;
      rgba1x[p3 + 1] = g;
      rgba1x[p3 + 2] = b;
    }
  }
  return true;
}

// Иконка 1:1 (полностью закрашенная). style >= 0 - нарисовать иконку этого набора (предпросмотр).
static void drawIcon2x(const tImage* im, int x, int y, const char* code);

static char g_animCode[4] = "01d";

// имя иконки в наборе icons.bin по коду OpenWeather

static char g_fc0[4] = "";      // иконка первого дня прогноза
static char g_fc[5][4];          // коды иконок всех дней полосы
static int  g_fcN = 0;
static int  s_iconLastFrame = -1;
static char s_iconLastCode[4] = "";
static int  s_fcLastFrame[5] = {-1, -1, -1, -1, -1};
static char s_fcLastCode[5][4] = {};
static int  s_fcStepIdx = 0;

// Поочерёдная анимация иконок полосы прогноза (по 1 иконке за шаг, diff-вывод без мерцания)
void uiTickForecastAnim() {
  if (g_iconStyle != 0 || g_fcN <= 0) return;   // анимация только для пастельного стиля
  static uint32_t lastMs = 0;
  const uint32_t now = millis();
  if (now - lastMs < 120UL) return;
  lastMs = now;
  const int nDays = (g_fcN < 5) ? g_fcN : 5;
  if (s_fcStepIdx >= nDays) s_fcStepIdx = 0;
  const int i = s_fcStepIdx;
  s_fcStepIdx = (s_fcStepIdx + 1) % nDays;
  if (!g_fc[i][0]) return;
  const char* nm = uiAnimNameFor(g_fc[i]);
  const int nf = uiAnimFrames(nm);
  if (nf <= 0) return;
  const bool codeChanged = (strcmp(s_fcLastCode[i], g_fc[i]) != 0);
  const int f = (int)((now / 600UL) % (uint32_t)nf);
  if (!codeChanged && f == s_fcLastFrame[i]) return;
  if (codeChanged) {
    strlcpy(s_fcLastCode[i], g_fc[i], sizeof(s_fcLastCode[i]));
    gfx.fillRect(24 + i * 150, 288, 150, 68, C_BG);
  }
  s_fcLastFrame[i] = f;
  uiAnimDrawFrame(nm, f, 24 + i * 150 + 20, 290, 110, 64);
}

const char* uiAnimNameFor(const char* code) {
  if (!code) return "day";
  if (!strcmp(code, "01d")) return "day";
  if (!strcmp(code, "01n")) return "night";
  if (!strcmp(code, "02d")) return "cloudy-day-1";
  if (!strcmp(code, "02n")) return "cloudy-night-1";
  if (!strcmp(code, "03d")) return "cloudy-day-2";
  if (!strcmp(code, "03n")) return "cloudy-night-2";
  if (!strcmp(code, "04d") || !strcmp(code, "04n")) return "cloudy";
  if (!strcmp(code, "09d")) return "rainy-1";
  if (!strcmp(code, "09n")) return "rainy-2";
  if (!strcmp(code, "10d")) return "rainy-3";
  if (!strcmp(code, "10n")) return "rainy-4";
  if (!strcmp(code, "11d") || !strcmp(code, "11n")) return "thunder";
  if (!strcmp(code, "13d")) return "snowy-1";
  if (!strcmp(code, "13n")) return "snowy-2";
  if (!strcmp(code, "50d") || !strcmp(code, "50n")) return "weather";
  return "day";
}

// Анимация иконки погоды на главном экране (вызывать из loop)
void uiTickIconAnim() {
  if (g_iconStyle != 0) return;   // анимация только для пастельного стиля
  static uint32_t lastMs = 0;
  const uint32_t now = millis();
  if (now - lastMs < 200UL) return;
  lastMs = now;
  const char* nm = uiAnimNameFor(g_animCode);
  const int n = uiAnimFrames(nm);
  if (n <= 0) return;                       // набора нет - остаётся встроенная иконка
  const bool codeChanged = (strcmp(s_iconLastCode, g_animCode) != 0);
  const int f = (int)((now / 200UL) % (uint32_t)n);
  if (!codeChanged && f == s_iconLastFrame) return;
  if (codeChanged) {                        // сменился тип погоды - чистим один раз
    strlcpy(s_iconLastCode, g_animCode, sizeof(s_iconLastCode));
    gfx.fillRect(24, 100, 240, 144, C_BG);
  }
  s_iconLastFrame = f;
  uiAnimDrawFrame(nm, f, 80, 126, 128, 92); // diff-вывод без нагрузки на PSRAM
}

bool uiDrawPhaseIcon(const char* code, int x, int y) {
  if (!code || moonCount() <= 0) return false;
  const bool clear  = (strcmp(code, "01n") == 0);   // ясно, ночь
  const bool partly = (strcmp(code, "02n") == 0);   // облачно с прояснениями, ночь
  if (!clear && !partly) return false;

  static uint16_t* buf = nullptr;
  const int SZ = clear ? 128 : 96;                  // 64x64 удваиваем (плотное облако - меньше)
  if (!buf) buf = (uint16_t*)heap_caps_malloc(128 * 128 * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!buf) return false;

  time_t ts = time(nullptr);
  const double syn = 29.530588853;
  double ph = fmod(((double)ts - 947182440.0) / 86400.0 / syn, 1.0);
  if (ph < 0) ph += 1.0;
  int idx = (int)lroundf((ph + 0.5f) * (float)moonCount()) % moonCount();   // набор начинается с полной луны
  if (idx < 0) idx += moonCount();
  const uint16_t* src = moonFrame(idx);
  if (!src) return false;
  for (int dy = 0; dy < SZ; dy++) {
    const int sy = dy * moonH() / SZ;
    for (int dx = 0; dx < SZ; dx++) buf[dy * SZ + dx] = src[sy * moonW() + dx * moonW() / SZ];
  }

  // место под иконку: 2x-область 220x128; для «с прояснениями» луна выше и левее
  const int bx = x + 110 - SZ / 2 - (partly ? 26 : 0);
  const int by = y + 64 - SZ / 2 - (partly ? 20 : 0);
  bool oldSwap = gfx.getSwapBytes();
  gfx.setSwapBytes(true);
  gfx.pushImage(bx, by, SZ, SZ, buf);
  gfx.setSwapBytes(oldSwap);

  if (partly) {
    // облако поверх нижней правой части луны
    const int cx = x + 128, cy = y + 84;
    const uint16_t cl = RGB16(226, 236, 248), out = RGB16(120, 138, 160);
    gfx.fillCircle(cx - 26, cy + 6, 15, cl);
    gfx.fillCircle(cx - 2, cy - 6, 21, cl);
    gfx.fillCircle(cx + 22, cy + 7, 14, cl);
    gfx.fillRect(cx - 26, cy + 6, 48, 16, cl);
    gfx.drawCircle(cx - 26, cy + 6, 15, out);
    gfx.drawCircle(cx - 2, cy - 6, 21, out);
    gfx.drawCircle(cx + 22, cy + 7, 14, out);
    gfx.drawFastHLine(cx - 26, cy + 22, 49, out);
  }
  return true;
}

// Иконка погоды вдвое крупнее - для второго экрана (как на главном)
void uiDrawWeatherIcon2x(const char* code, int x, int y) {
  const tImage* im = iconByCode(code);
  if (!im) return;
  drawIcon2x(im, x, y, code);
}

static void drawIcon1x(const tImage* im, int x, int y, const char* code = nullptr, int style = -1) {
  const int W = im->width, H = im->height;
  const uint8_t st = (style >= 0) ? (uint8_t)style : g_iconStyle;
  if (!icon1xBuf) icon1xBuf = (uint16_t*)heap_caps_malloc(W * H * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!icon1xBuf || !buildFilledIcon(im, code, !iconsStylePainted(st))) {
    bool oldSwap = gfx.getSwapBytes();
    gfx.setSwapBytes(true);
    gfx.pushImage(x, y, W, H, im->data);
    gfx.setSwapBytes(oldSwap);
    return;
  }
  for (int i = 0; i < W * H; i++) {
    icon1xBuf[i] = RGB16(rgba1x[i * 3], rgba1x[i * 3 + 1], rgba1x[i * 3 + 2]);
  }
  bool oldSwap = gfx.getSwapBytes();
  gfx.setSwapBytes(true);
  gfx.pushImage(x, y, W, H, icon1xBuf);
  gfx.setSwapBytes(oldSwap);
}

// Иконка x2 с полной заливкой и билинейным сглаживанием (буфер в PSRAM)
static void drawIcon2x(const tImage* im, int x, int y, const char* code = nullptr) {
  const int W = im->width, H = im->height, DW = W * 2, DH = H * 2;
  if (!bigBuf) bigBuf = (uint16_t*)heap_caps_malloc(DW * DH * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!bigBuf || !buildFilledIcon(im, code, !iconsStylePainted(g_iconStyle))) { drawIcon1x(im, x, y, code); return; }

  for (int dy = 0; dy < DH; dy++) {
    float sy = (dy + 0.5f) * 0.5f - 0.5f;
    int y0 = (int)floorf(sy);
    float fy = sy - y0;
    int ya = y0 < 0 ? 0 : y0;
    int yb = y0 + 1 > H - 1 ? H - 1 : y0 + 1;
    for (int dx = 0; dx < DW; dx++) {
      float sx = (dx + 0.5f) * 0.5f - 0.5f;
      int x0 = (int)floorf(sx);
      float fx = sx - x0;
      int xa = x0 < 0 ? 0 : x0;
      int xb = x0 + 1 > W - 1 ? W - 1 : x0 + 1;

      const uint8_t* p00 = &rgba1x[(ya * W + xa) * 3];
      const uint8_t* p10 = &rgba1x[(ya * W + xb) * 3];
      const uint8_t* p01 = &rgba1x[(yb * W + xa) * 3];
      const uint8_t* p11 = &rgba1x[(yb * W + xb) * 3];

      float w00 = (1 - fx) * (1 - fy), w10 = fx * (1 - fy), w01 = (1 - fx) * fy, w11 = fx * fy;

      int r = (int)(p00[0] * w00 + p10[0] * w10 + p01[0] * w01 + p11[0] * w11 + 0.5f);
      int g = (int)(p00[1] * w00 + p10[1] * w10 + p01[1] * w01 + p11[1] * w11 + 0.5f);
      int b = (int)(p00[2] * w00 + p10[2] * w10 + p01[2] * w01 + p11[2] * w11 + 0.5f);
      bigBuf[dy * DW + dx] = RGB16(r, g, b);
    }
  }
  bool oldSwap = gfx.getSwapBytes();
  gfx.setSwapBytes(true);
  gfx.pushImage(x, y, DW, DH, bigBuf);
  gfx.setSwapBytes(oldSwap);
}

// Предпросмотр иконки набора на экране настроек: тот же путь вывода, что и на главном экране
void uiPreviewIcon(const tImage* im, int x, int y, const char* code, uint8_t style) {
  drawIcon1x(im, x, y, code, (int)style);
}

// Иконка погоды 1:1 (110x64) тем же конвейером заливки/цветов, что на главном экране
void uiDrawWeatherIcon1x(const char* code, int x, int y) {
  const tImage* im = iconByCode(code);
  if (!im) return;
  drawIcon1x(im, x, y, code);
}

// Иконка погоды с масштабированием (до 2x) и билинейным сглаживанием тем же конвейером, что drawIcon2x
void uiDrawWeatherIconScaled(const char* code, int x, int y, int dstW, int dstH) {
  const tImage* im = iconByCode(code);
  if (!im || !im->data || dstW <= 0 || dstH <= 0) return;
  const int W = im->width, H = im->height;
  if (dstW == W && dstH == H) { drawIcon1x(im, x, y, code); return; }
  if (dstW > W * 2 || dstH > H * 2) { drawIcon1x(im, x, y, code); return; }
  if (!bigBuf) bigBuf = (uint16_t*)heap_caps_malloc(W * 2 * H * 2 * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!bigBuf || !buildFilledIcon(im, code, !iconsStylePainted(g_iconStyle))) { drawIcon1x(im, x, y, code); return; }

  const float sxStep = (float)W / (float)dstW;
  const float syStep = (float)H / (float)dstH;
  for (int dy = 0; dy < dstH; dy++) {
    float sy = (dy + 0.5f) * syStep - 0.5f;
    int y0 = (int)floorf(sy);
    float fy = sy - y0;
    int ya = y0 < 0 ? 0 : (y0 > H - 1 ? H - 1 : y0);
    int yb = y0 + 1 < 0 ? 0 : (y0 + 1 > H - 1 ? H - 1 : y0 + 1);
    for (int dx = 0; dx < dstW; dx++) {
      float sx = (dx + 0.5f) * sxStep - 0.5f;
      int x0 = (int)floorf(sx);
      float fx = sx - x0;
      int xa = x0 < 0 ? 0 : (x0 > W - 1 ? W - 1 : x0);
      int xb = x0 + 1 < 0 ? 0 : (x0 + 1 > W - 1 ? W - 1 : x0 + 1);

      const uint8_t* p00 = &rgba1x[(ya * W + xa) * 3];
      const uint8_t* p10 = &rgba1x[(ya * W + xb) * 3];
      const uint8_t* p01 = &rgba1x[(yb * W + xa) * 3];
      const uint8_t* p11 = &rgba1x[(yb * W + xb) * 3];

      float w00 = (1 - fx) * (1 - fy), w10 = fx * (1 - fy), w01 = (1 - fx) * fy, w11 = fx * fy;
      int r = (int)(p00[0] * w00 + p10[0] * w10 + p01[0] * w01 + p11[0] * w11 + 0.5f);
      int g = (int)(p00[1] * w00 + p10[1] * w10 + p01[1] * w01 + p11[1] * w11 + 0.5f);
      int b = (int)(p00[2] * w00 + p10[2] * w10 + p01[2] * w01 + p11[2] * w11 + 0.5f);
      bigBuf[dy * dstW + dx] = RGB16(r, g, b);
    }
  }
  bool oldSwap = gfx.getSwapBytes();
  gfx.setSwapBytes(true);
  gfx.pushImage(x, y, dstW, dstH, bigBuf);
  gfx.setSwapBytes(oldSwap);
}

// ---------- шапка: город и дата ----------
// Значок шестерёнки: нажатие в шапке слева открывает настройки
static void drawHomeBlock();

static void drawGear(int cx, int cy, uint16_t col) {
  for (int i = 0; i < 8; i++) {
    float a = i * 0.785398f;
    gfx.fillCircle(cx + (int)lroundf(cosf(a) * 14), cy + (int)lroundf(sinf(a) * 14), 3, col);
  }
  gfx.fillCircle(cx, cy, 11, col);
  gfx.fillCircle(cx, cy, 5, C_BG);
}

static void drawHeaderLeft(const tm& t) {
  gfx.fillRect(0, 0, CLK_X - 4, Y_DIV1 - 2, C_BG);
  sfDrawFitOnBg(gfx, g_set.city, 24, 12, 340, C_TEXT, C_BG, SF_TL, SF26, SF20, SF15);
  char buf[64];
  snprintf(buf, sizeof(buf), "%s, %d %s", WD_FULL[t.tm_wday], t.tm_mday, MONTH_GEN[t.tm_mon]);
  sfDrawFitOnBg(gfx, buf, 24, 52, 335, C_DIM, C_BG, SF_TL, SF15, SF12, SF12);
  drawHomeBlock();
  drawGear(CLK_X - 24, 43, C_DIM);
}

// Значок дома + показания «Дома» (слева от шестерёнки)
static void drawHomeBlock() {
  float t = NAN, h = NAN, pv = NAN;
  if (!wsensorsPick(wsensorsSrc(0), t, h, pv)) return;
  const int x = CLK_X - 190, y = 16;
  const uint16_t c = C_DIM;
  gfx.drawLine(x, y + 16, x + 14, y + 4, c);
  gfx.drawLine(x + 14, y + 4, x + 28, y + 16, c);
  gfx.drawRect(x + 5, y + 16, 18, 16, c);
  gfx.fillRect(x + 12, y + 22, 5, 10, c);

  char b[32];
  if (!isnan(t)) {
    snprintf(b, sizeof(b), "%+.1f°", (double)t);
    sfDrawOnBg(gfx, SF20, b, x + 36, y + 2, C_TEXT, C_BG, SF_TL);
  }
  if (!isnan(h)) {
    snprintf(b, sizeof(b), "%d%%", (int)lroundf(h));
    sfDrawOnBg(gfx, SF15, b, x + 36, y + 30, C_DIM, C_BG, SF_TL);
  }
}

// Часы в шапке - тем же стилем, что и на экране часов (uiClockDrawTime рисует прямо на экран).
// Спрайт больше не используем: стили 1-7 рисуют векторно/глифами, в спрайт их так просто не положить.
static void drawClock(const tm* t, bool colonOn) {
  (void)colonOn;
  gfx.fillRect(CLK_X, CLK_Y, CLK_W, CLK_H, C_BG);
  if (!t) return;
  int h = 66;
  int w = uiClockMeasureTime(h, t->tm_hour, t->tm_min);
  if (w > CLK_W - 6) {
    h = h * (CLK_W - 6) / w;
    w = uiClockMeasureTime(h, t->tm_hour, t->tm_min);
  }
  uiClockDrawTimeTo(gfx, CLK_X + CLK_W - 4 - w, CLK_Y + (CLK_H - h) / 2, h,
                    t->tm_hour, t->tm_min, C_TEXT, (g_clockFont <= 4), RGB16(26, 32, 44));
}

// ---------- большая температура: из погоды или с внешнего датчика (MQTT) ----------
static bool  haveWx = false;    // текущая погода получена
static float wxTemp = 0;        // температура из погоды
static bool  extHas = false;    // есть температура с внешнего датчика
static float extTemp = 0;
static const int BT_X = 268, BT_Y = 96, BT_W = 240, BT_H = 86;   // ниже, с y = 182, идёт описание погоды

// Красная точка "температура приходит по MQTT" (диаметр 10)
static const int MQTT_DOT = 10;
static void drawMqttDot(int x, int y, uint16_t col) {
  gfx.fillCircle(x + MQTT_DOT / 2, y + MQTT_DOT / 2, MQTT_DOT / 2, col);
}

static void drawBigTemp() {
  float t = extHas ? extTemp : wxTemp;
  if (fabsf(t) < 0.05f) t = 0.0f;
  char tb[20];
  snprintf(tb, sizeof(tb), (t > 0.05f) ? "+%.1f°" : "%.1f°", (double)t);
  uint16_t col = t < 0.0f ? C_COLD : C_TEXT;
  SfFontId fid = (sfTextWidth(SF68, tb) <= BT_W - 36) ? SF68 : SF34;
  int w = sfDrawOnBg(gfx, fid, tb, BT_X, fid == SF68 ? (BT_Y + 8) : (BT_Y + 20), col, C_BG, SF_TL);
  int cw = sfDrawOnBg(gfx, SF26, "C", BT_X + w + 2, BT_Y + 18, C_DIM, C_BG, SF_TL);
  if (extHas) {   // число с датчика - справа от температуры красная/изумрудная точка
    int ix = BT_X + w + cw + 10;
    if (ix > BT_X + BT_W - MQTT_DOT) ix = BT_X + BT_W - MQTT_DOT;
    drawMqttDot(ix, BT_Y + 10, C_MQTT);
  }
}

// Перерисовка одного числа: сначала стираем область, а рисуем строго внутри неё (описание не заденем)
static void redrawBigTemp() {
  gfx.setClipRect(BT_X, BT_Y, BT_W, BT_H);
  gfx.fillRect(BT_X, BT_Y, BT_W, BT_H, C_BG);
  if (extHas || haveWx) drawBigTemp();
  gfx.clearClipRect();
}

// Десятые доли - для сравнения "изменилось ли число на экране"
static int temp10(float t) { return (int)lroundf(t * 10.0f); }

void uiSetMainTemp(bool has, float t, bool redraw) {
  // на экране десятые: перерисовываем, только если изменилось число (0.1 градуса) или источник
  bool same = (has == extHas) && (!has || temp10(t) == temp10(extTemp));
  extHas = has;
  extTemp = has ? t : 0;
  if (!same && redraw) redrawBigTemp();
}

// ---------- влажность и давление: две верхние строки правой колонки ----------
static int  wxHum = 0, wxPres = 0;                 // из погоды (давление в мм рт. ст.)
static bool  extHumHas = false, extPresHas = false; // есть значение с внешнего датчика
static float extHum = 0, extPres = 0;               // с датчика; на экране - целые (45 %, 745 мм)
static const int HP_X = 516, HP_Y0 = 98, HP_ROW = 36, HP_W = 268;

static void redrawHumPresRows() {
  gfx.setClipRect(HP_X, HP_Y0 - 2, HP_W, HP_ROW * 2);
  gfx.fillRect(HP_X, HP_Y0 - 2, HP_W, HP_ROW * 2, C_BG);
  drawHumPresRows();
  gfx.clearClipRect();
}

void uiSetMainHumPres(bool humHas, float hum, bool presHas, float presMmHg, bool redraw) {
  bool same = (humHas == extHumHas) && (presHas == extPresHas) &&
              (!humHas || (int)lroundf(hum) == (int)lroundf(extHum)) &&
              (!presHas || (int)lroundf(presMmHg) == (int)lroundf(extPres));
  extHumHas = humHas;   extHum = humHas ? hum : 0;
  extPresHas = presHas; extPres = presHas ? presMmHg : 0;
  if (!same && redraw) redrawHumPresRows();
}

// ---------- публичное ----------
void uiBegin() {
  clk.setColorDepth(16);
  clk.createSprite(CLK_W, CLK_H);
}

void uiSplash(const char* line1, const char* line2) {
  gfx.fillScreen(C_BG);
  {   // вместо значков погоды - логотип SKYCAST
    bool oldSwap = gfx.getSwapBytes();
    gfx.setSwapBytes(true);
    gfx.pushImage(400 - LOGO_SKYCAST_W / 2, 70, LOGO_SKYCAST_W, LOGO_SKYCAST_H, LOGO_SKYCAST);
    gfx.setSwapBytes(oldSwap);
  }
  sfDrawFitOnBg(gfx, line1, 400, 272, 760, C_TEXT, C_BG, SF_TC, SF26, SF20, SF15);
  if (line2) sfDrawFitOnBg(gfx, line2, 400, 318, 760, C_DIM, C_BG, SF_TC, SF20, SF15, SF12);
}

void uiShowMain() {
  gfx.fillScreen(C_BG);
  gfx.drawFastHLine(24, Y_DIV1, 752, C_LINE);
  gfx.drawFastHLine(24, Y_DIV2, 752, C_LINE);
  drawFootIp();
  { tm t; if (localTimeNow(&t)) { drawHeaderLeft(t); drawClock(&t, true); } }  // шапка и часы сразу
  if (extHas) drawBigTemp();   // значения с датчиков показываем и без погоды
  if (extHumHas || extPresHas) drawHumPresRows();
  lastSec = -1;
  lastDay = -1;
  s_iconLastFrame = -1;
  s_iconLastCode[0] = 0;
  for (int i = 0; i < 5; i++) { s_fcLastFrame[i] = -1; s_fcLastCode[i][0] = 0; }
  s_fcStepIdx = 0;
}

void uiTickClock(const tm* t) {
  if (!t) {
    if (lastSec != -2) { lastSec = -2; drawClock(nullptr, true); }
    return;
  }
  if (t->tm_sec == lastSec) return;
  lastSec = t->tm_sec;
  if (t->tm_yday != lastDay) { lastDay = t->tm_yday; drawHeaderLeft(*t); }
  static int lastMin = -1;
  if (t->tm_min != lastMin) { lastMin = t->tm_min; drawClock(t, true); }
}

static void drawRow(int y, const char* label, const char* value) {
  sfDrawOnBg(gfx, SF15, label, 520, y + 4, C_DIM, C_BG, SF_TL);
  sfDrawOnBg(gfx, SF20, value, 776, y + 2, C_TEXT, C_BG, SF_TR);
}

static void drawHumPresRows() {
  char v[40];
  for (int k = 0; k < 2; k++) {
    bool ext = (k == 0) ? extHumHas : extPresHas;
    if (!ext && !haveWx) continue;
    int y = HP_Y0 + k * HP_ROW;
    if (k == 0) {
      snprintf(v, sizeof(v), "%d%%", ext ? (int)lroundf(extHum) : wxHum);
    } else {
      snprintf(v, sizeof(v), "%d мм", ext ? (int)lroundf(extPres) : wxPres);
    }
    drawRow(y, k == 0 ? "Влажность" : "Давление", v);
    if (ext) {
      gfx.fillCircle(776 - sfTextWidth(SF20, v) - 12, y + 12, 4, C_MQTT);
    }
  }
}

static int drawDesc(const char* d, int x, int y0, int maxW, uint16_t col, int* descH) {
  static const SfFontId one[] = {SF26, SF20};
  for (SfFontId f : one) {
    if (sfTextWidth(f, d) <= maxW) {
      *descH = sfLineHeight(f);
      sfDrawOnBg(gfx, f, d, x, y0, col, C_BG, SF_TL);
      return 218;
    }
  }
  static const SfFontId two[] = {SF20, SF15, SF12};
  const int n = (int)strlen(d);
  for (SfFontId f : two) {
    char a[64], b[64];
    int best = -1, bestW = 1 << 30;
    for (int i = 1; i < n - 1 && n < (int)sizeof(a); i++) {
      if (d[i] != ' ') continue;
      memcpy(a, d, i); a[i] = 0;
      strlcpy(b, d + i + 1, sizeof(b));
      int wa = sfTextWidth(f, a), wb = sfTextWidth(f, b);
      int w = wa > wb ? wa : wb;
      if (w < bestW) { bestW = w; best = i; }
    }
    if (best > 0 && bestW <= maxW) {
      memcpy(a, d, best); a[best] = 0;
      strlcpy(b, d + best + 1, sizeof(b));
      int h = sfLineHeight(f) + 3;
      *descH = h;
      sfDrawOnBg(gfx, f, a, x, y0, col, C_BG, SF_TL);
      sfDrawOnBg(gfx, f, b, x, y0 + h, col, C_BG, SF_TL);
      int fy = y0 + 2 * h + 2;
      return fy < 218 ? 218 : fy;
    }
  }
  sfDrawFitOnBg(gfx, d, x, y0, maxW, col, C_BG, SF_TL, SF20, SF15, SF12);
  *descH = sfLineHeight(SF15);
  return 218;
}

static void drawCurrent(const CurrentWx& c) {
  // иконка x2 (с заливкой по коду погоды) и большая температура
  strlcpy(g_animCode, c.icon, sizeof(g_animCode));
  gfx.fillRect(24, 100, 240, 144, C_BG);          // область иконки - под анимацию
  const char* nm = uiAnimNameFor(c.icon);
  const int nf = uiAnimFrames(nm);
  if (g_iconStyle == 0 && nf > 0) {
    const int f = (int)((millis() / 200UL) % (uint32_t)nf);
    uiAnimDrawFrame(nm, f, 80, 126, 128, 92);
    s_iconLastFrame = f;
    strlcpy(s_iconLastCode, c.icon, sizeof(s_iconLastCode));
  } else {   // нет кадров/другой стиль - статичная
    if (!uiDrawPhaseIcon(c.icon, 34, 108)) drawIcon2x(iconByCode(c.icon), 34, 108, c.icon);
  }
  drawBigTemp();   // из погоды (wxTemp) или с датчика MQTT, если он включён

  // описание и "ощущается"
  char d[64];
  strlcpy(d, c.desc, sizeof(d));
  capitalizeRu(d);
  int descH = 28;
  int feelsY = drawDesc(d, 268, 182, 236, C_ACC, &descH);   // одна строка или две; возвращает, где начинается "Ощущается"

  char fl[48];
  snprintf(fl, sizeof(fl), "Ощущается %.1f°", (double)c.feels);
  sfDrawFitOnBg(gfx, fl, 268, feelsY, 236, C_DIM, C_BG, SF_TL, SF20, SF15, SF12);

  // правая колонка: подробности
  drawHumPresRows();   // влажность и давление: из погоды (wxHum, wxPres) или с датчика
  char v[40];
  int y = HP_Y0 + HP_ROW * 2;
  snprintf(v, sizeof(v), "%.1f м/с %s", c.wind, WIND_DIR[((c.windDeg + 22) / 45) % 8]);
  drawRow(y, "Ветер", v);                  y += 36;
  snprintf(v, sizeof(v), "%d %%", c.clouds);
  drawRow(y, "Облачность", v);
}

static void dayLabel(time_t ts, char* out, size_t n) {
  time_t now = time(nullptr);
  int k = dayKey(ts);
  if (k == dayKey(now)) { strlcpy(out, "Сегодня", n); return; }
  if (k == dayKey(now + 86400)) { strlcpy(out, "Завтра", n); return; }
  tm lt;
  localtime_r(&ts, &lt);
  snprintf(out, n, "%s, %d", WD_SHORT[lt.tm_wday], lt.tm_mday);
}

static void drawForecast(const Weather& w) {
  const int colW = 752 / 5;                       // 150
  for (int i = 0; i < w.dayCount && i < 5; i++) {
    const DayWx& d = w.days[i];
    int x0 = 24 + i * colW;
    int cx = x0 + colW / 2;

    char lb[24];
    dayLabel(d.ts, lb, sizeof(lb));
    sfDrawFitOnBg(gfx, lb, cx, 258, colW - 8, i == 0 ? C_ACC : C_DIM, C_BG, SF_TC, SF20, SF15, SF12);

    const tImage* ic = iconByCode(d.icon);
    if (i < 5) { strlcpy(g_fc[i], d.icon, sizeof(g_fc[i])); g_fcN = i + 1; }
    const char* fnm = uiAnimNameFor(d.icon);
    const int fnf = uiAnimFrames(fnm);
    if (g_iconStyle == 0 && fnf > 0) {
      const int f = (int)((millis() / 600UL) % (uint32_t)fnf);
      uiAnimDrawFrame(fnm, f, 24 + i * 150 + 20, 290, 110, 64);
      s_fcLastFrame[i] = f;
      strlcpy(s_fcLastCode[i], d.icon, sizeof(s_fcLastCode[i]));
    } else {
      drawIcon1x(ic, cx - ic->width / 2, 290, d.icon);
      s_fcLastFrame[i] = -1;
    }

    // Дневная температура — крупно гладким SF34
    char tMaxB[12], tMinB[12];
    int imax = (int)lroundf(d.tmax);
    int imin = (int)lroundf(d.tmin);
    snprintf(tMaxB, sizeof(tMaxB), imax > 0 ? "+%d°" : "%d°", imax);
    snprintf(tMinB, sizeof(tMinB), imin > 0 ? "+%d°" : "%d°", imin);
    sfDrawOnBg(gfx, SF34, tMaxB, cx, 362, imax < 0 ? C_COLD : C_TEXT, C_BG, SF_TC);

    // Ночная температура (крупный SF26) + вероятность осадков (SF15)
    if (d.pop > 0) {
      char popB[10];
      snprintf(popB, sizeof(popB), "%d%%", d.pop);
      SfFontId fMin = SF26;
      int mw = sfTextWidth(fMin, tMinB);
      int pw = sfTextWidth(SF15, popB);
      int gap = 8, dropW = 12;
      if (mw + gap + dropW + pw > colW - 8) {
        fMin = SF20;
        mw = sfTextWidth(fMin, tMinB);
        gap = 6;
      }
      int sx = cx - (mw + gap + dropW + pw) / 2;
      const uint16_t cPop = RGB16(56, 189, 248);
      sfDrawOnBg(gfx, fMin, tMinB, sx, 421, C_DIM, C_BG, SF_ML);
      int dx = sx + mw + gap + 4;
      gfx.fillTriangle(dx, 414, dx - 4, 422, dx + 4, 422, cPop);
      gfx.fillCircle(dx, 423, 4, cPop);
      sfDrawOnBg(gfx, SF15, popB, sx + mw + gap + dropW, 421, cPop, C_BG, SF_ML);
    } else {
      sfDrawOnBg(gfx, SF26, tMinB, cx, 421, C_DIM, C_BG, SF_MC);
    }

    if (i > 0) gfx.drawFastVLine(x0 - 1, 260, 182, C_LINE);
  }
}

void uiDrawWeather(const Weather& w) {
  // область между шапкой и подвалом
  gfx.fillRect(0, Y_DIV1 + 1, 800, Y_DIV2 - Y_DIV1 - 1, C_BG);
  gfx.fillRect(0, Y_DIV2 + 1, 800, Y_FOOT - Y_DIV2 - 1, C_BG);

  haveWx = w.hasCur;
  if (w.hasCur) { wxTemp = w.cur.temp; wxHum = w.cur.humidity; wxPres = w.cur.pressureMmHg; }
  if (w.hasCur) drawCurrent(w.cur);
  else {   // погоды нет, но значения с датчиков показываем
    if (extHas) drawBigTemp();
    drawHumPresRows();
  }
  if (w.dayCount) drawForecast(w);

  // восход / закат - справа в подвале
  gfx.fillRect(470, Y_FOOT, 330, 480 - Y_FOOT, C_BG);
  if (w.hasCur && w.cur.sunrise) {
    tm a, b;
    localtime_r(&w.cur.sunrise, &a);
    localtime_r(&w.cur.sunset, &b);
    char s[64];
    snprintf(s, sizeof(s), "Восход %02d:%02d   Закат %02d:%02d", a.tm_hour, a.tm_min, b.tm_hour, b.tm_min);
    sfDrawOnBg(gfx, SF15, s, 776, Y_FOOT + 4, C_DIM, C_BG, SF_TR);
  }
}


static char footIp[24] = "";
static char timerBadge[28] = "";

static void drawFootIp() {
  gfx.fillRect(300, Y_FOOT, 170, 480 - Y_FOOT, C_BG);
  if (timerBadge[0]) sfDrawOnBg(gfx, SF15, timerBadge, 310, Y_FOOT + 4, C_ACC, C_BG, SF_TL);
  else if (footIp[0]) sfDrawOnBg(gfx, SF15, footIp, 310, Y_FOOT + 4, C_DIM, C_BG, SF_TL);
}

void uiSetIp(const char* ip) {
  strlcpy(footIp, ip ? ip : "", sizeof(footIp));
  drawFootIp();
}

void uiSetTimerBadge(const char* badge) {
  const char* nb = badge ? badge : "";
  if (strcmp(timerBadge, nb) == 0) return;
  strlcpy(timerBadge, nb, sizeof(timerBadge));
  drawFootIp();
}

void uiFooter(const char* left, bool error) {
  gfx.fillRect(0, Y_FOOT, 300, 480 - Y_FOOT, C_BG);
  sfDrawOnBg(gfx, SF15, left, 24, Y_FOOT + 4, error ? C_ERR : C_DIM, C_BG, SF_TL);
}

// Экран сработавшего будильника: время крупно + кнопки «Отложить 5 мин», «Отложить 10 мин», «Выключить»
void uiAlarmShow(int hour, int minute) {
  gfx.fillScreen(C_BG);
  sfDrawOnBg(gfx, SF34, "БУДИЛЬНИК", 400, 46, C_ACC, C_BG, SF_TC);
  char tb[8];
  snprintf(tb, sizeof(tb), "%02d:%02d", hour, minute);
  text(tb, 400, 128, F_D72, C_TEXT, textdatum_t::top_center);

  // Три крупные сенсорные кнопки внизу (y = 290..396)
  const uint16_t cSnooze = RGB16(30, 52, 82);
  const uint16_t cStop   = RGB16(180, 44, 44);

  gfx.fillRoundRect(40, 290, 224, 106, 16, cSnooze);
  gfx.drawRoundRect(40, 290, 224, 106, 16, C_COLD);
  sfDrawOnBg(gfx, SF20, "Отложить", 152, 326, C_TEXT, cSnooze, SF_MC);
  sfDrawOnBg(gfx, SF26, "5 мин", 152, 362, C_TEXT, cSnooze, SF_MC);

  gfx.fillRoundRect(288, 290, 224, 106, 16, cSnooze);
  gfx.drawRoundRect(288, 290, 224, 106, 16, C_COLD);
  sfDrawOnBg(gfx, SF20, "Отложить", 400, 326, C_TEXT, cSnooze, SF_MC);
  sfDrawOnBg(gfx, SF26, "10 мин", 400, 362, C_TEXT, cSnooze, SF_MC);

  gfx.fillRoundRect(536, 290, 224, 106, 16, cStop);
  gfx.drawRoundRect(536, 290, 224, 106, 16, C_ACC);
  sfDrawOnBg(gfx, SF26, "ВЫКЛ", 648, 343, C_TEXT, cStop, SF_MC);
}

int uiAlarmTouch(int x, int y) {
  if (y >= 270 && y <= 430) {
    if (x >= 20 && x < 276)  return 5;
    if (x >= 276 && x < 524) return 10;
    if (x >= 524 && x <= 780) return 0;
  }
  return 0;
}

// Полноэкранное уведомление / тревога (HA alert, таймер, Telegram /say)
void uiAlertOverlay(const char* title, const char* body, bool urgent) {
  const uint16_t bg     = urgent ? RGB16(58, 12, 16) : RGB16(14, 24, 42);
  const uint16_t border = urgent ? C_ERR : C_ACC;
  const uint16_t btnCol = urgent ? RGB16(190, 46, 46) : RGB16(36, 98, 168);

  gfx.fillScreen(C_BG);
  gfx.fillRoundRect(36, 36, 728, 408, 20, bg);
  gfx.drawRoundRect(36, 36, 728, 408, 20, border);
  gfx.drawRoundRect(37, 37, 726, 406, 19, border);

  const char* ttl = (title && title[0]) ? title : (urgent ? "ТРЕВОГА" : "СООБЩЕНИЕ");
  sfDrawFitOnBg(gfx, ttl, 400, 62, 680, border, bg, SF_TC, SF34, SF26, SF20);
  gfx.drawFastHLine(72, 112, 656, border);

  String msg = body ? String(body) : String("");
  msg.trim();
  int y = 148;
  int lines = 0;
  while (msg.length() > 0 && lines < 3) {
    if (sfTextWidth(SF26, msg.c_str()) <= 660) {
      sfDrawOnBg(gfx, SF26, msg.c_str(), 400, y, C_TEXT, bg, SF_TC);
      break;
    }
    int cut = -1;
    for (int i = (int)msg.length() - 1; i > 0; i--) {
      if (msg[i] == ' ') {
        if (sfTextWidth(SF26, msg.substring(0, i).c_str()) <= 660) { cut = i; break; }
      }
    }
    if (cut < 0) {
      int i = (int)msg.length() - 1;
      while (i > 1) {
        while (i > 1 && (((uint8_t)msg[i]) & 0xC0) == 0x80) i--;
        if (sfTextWidth(SF26, msg.substring(0, i).c_str()) <= 660) { cut = i; break; }
        i--;
      }
      if (cut < 1) cut = 1;
    }
    sfDrawOnBg(gfx, SF26, msg.substring(0, cut).c_str(), 400, y, C_TEXT, bg, SF_TC);
    msg = msg.substring(cut);
    msg.trim();
    y += 42;
    lines++;
  }

  gfx.fillRoundRect(240, 336, 320, 76, 16, btnCol);
  gfx.drawRoundRect(240, 336, 320, 76, 16, C_TEXT);
  sfDrawOnBg(gfx, SF26, "OK — Закрыть", 400, 374, C_TEXT, btnCol, SF_MC);
}

bool uiAlertTouch(int x, int y) {
  (void)x; (void)y;
  return true;
}

void uiBanner(const char* text) {
  if (!text || !text[0]) return;
  const int w = 440, h = 54, x = (800 - w) / 2, y = 352;
  gfx.fillRoundRect(x, y, w, h, 12, RGB16(18, 24, 34));
  gfx.drawRoundRect(x, y, w, h, 12, C_ACC);
  sfDrawFitOnBg(gfx, text, x + w / 2, y + h / 2, w - 28, C_TEXT, RGB16(18, 24, 34), SF_MC, SF20, SF15, SF12);
}