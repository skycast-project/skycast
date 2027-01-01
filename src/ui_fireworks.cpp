#include "ui_fireworks.h"
#include "ui_v3.h"
#include "ui_fonts.h"
#include "lgfx_crowpanel.h"
#include "settings.h"
#include "v4_data.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#define FW_RGB16(r, g, b) ((uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3)))

static inline uint16_t fwScaleCol(uint16_t c, uint8_t bri) {
  if (bri >= 250) return c;
  if (bri <= 4)   return 0x0000;
  uint32_t r = ((c >> 11) & 0x1F) * bri / 255;
  uint32_t g = ((c >> 5)  & 0x3F) * bri / 255;
  uint32_t b = (c & 0x1F)         * bri / 255;
  return (uint16_t)((r << 11) | (g << 5) | b);
}

static inline uint16_t fwLerpCol(uint16_t a, uint16_t b, uint8_t t) {
  uint32_t ar = (a >> 11) & 0x1F, ag = (a >> 5) & 0x3F, ab = a & 0x1F;
  uint32_t br = (b >> 11) & 0x1F, bg = (b >> 5) & 0x3F, bb = b & 0x1F;
  uint32_t r = ar + ((int32_t)(br - ar) * t) / 255;
  uint32_t g = ag + ((int32_t)(bg - ag) * t) / 255;
  uint32_t bl = ab + ((int32_t)(bb - ab) * t) / 255;
  return (uint16_t)((r << 11) | (g << 5) | bl);
}

struct FwBurst {
  float    cx;
  float    cy;
  float    launchX;
  float    maxR;
  float    rotOff;
  uint32_t startMs;
  uint16_t rocketMs;
  uint16_t burstMs;
  uint16_t colA;
  uint16_t colB;
  uint8_t  rays;
  uint8_t  style; // 0=хризантема, 1=двойное кольцо, 2=ива с искрами
};

static const int FW_BURSTS = 9;
static FwBurst   s_bursts[FW_BURSTS];
static bool      s_active     = false;
static uint32_t  s_openMs     = 0;
static uint32_t  s_durMs      = 45000UL;
static uint32_t  s_lastFrame  = 0;
static uint32_t  s_rng        = 0xC0FFEE42UL;
static char      s_caption[64] = "С Новым годом!";

static uint32_t fwRand() {
  s_rng = s_rng * 1664525UL + 1013904223UL;
  return s_rng;
}

static const uint16_t FW_PAL_A[7] = {
  FW_RGB16(255, 215, 70),   // Золото
  FW_RGB16(255, 72, 92),    // Рубин
  FW_RGB16(56, 212, 255),   // Бирюза
  FW_RGB16(74, 245, 148),   // Изумруд
  FW_RGB16(224, 96, 255),   // Пурпур
  FW_RGB16(255, 148, 36),   // Янтарь
  FW_RGB16(148, 216, 255)   // Серебристый лёд
};
static const uint16_t FW_PAL_B[7] = {
  FW_RGB16(255, 248, 200),
  FW_RGB16(255, 198, 72),
  FW_RGB16(224, 248, 255),
  FW_RGB16(255, 236, 120),
  FW_RGB16(96, 200, 255),
  FW_RGB16(255, 230, 140),
  FW_RGB16(255, 160, 220)
};

static void spawnBurst(int idx, uint32_t nowMs, uint32_t delayMs) {
  FwBurst& b = s_bursts[idx];
  // Разносим залпы по горизонтали, чтобы экран всегда был сбалансированно заполнен
  int zoneW = 680 / FW_BURSTS;
  int baseX = 65 + idx * zoneW + (int)(fwRand() % (uint32_t)max(24, zoneW - 10));
  b.cx       = (float)constrain(baseX, 74, 726);
  b.cy       = (float)(64 + (int)(fwRand() % 205)); // верхняя и средняя зона над надписью
  b.launchX  = b.cx + (float)((int)(fwRand() % 70) - 35);
  b.maxR     = (float)(64 + (int)(fwRand() % 54));
  b.rotOff   = (float)(fwRand() % 360) * 0.0174533f;
  b.rocketMs = (uint16_t)(380 + (fwRand() % 260));
  b.burstMs  = (uint16_t)(1250 + (fwRand() % 650));
  b.startMs  = nowMs + delayMs;
  uint8_t p  = (uint8_t)(fwRand() % 7);
  b.colA     = FW_PAL_A[p];
  b.colB     = FW_PAL_B[p];
  b.rays     = (uint8_t)(14 + (fwRand() % 11)); // 14..24 луча
  b.style    = (uint8_t)(fwRand() % 3);
}

static void drawSparkleStar(LGFX_Sprite& spr, int cx, int cy, int r, uint16_t col) {
  if (r <= 1) return;
  spr.drawFastHLine(cx - r, cy, r * 2 + 1, col);
  spr.drawFastVLine(cx, cy - r, r * 2 + 1, col);
  int d = r * 45 / 100;
  if (d >= 1) {
    spr.drawLine(cx - d, cy - d, cx + d, cy + d, fwScaleCol(col, 170));
    spr.drawLine(cx - d, cy + d, cx + d, cy - d, fwScaleCol(col, 170));
  }
  spr.fillCircle(cx, cy, max(1, r / 4), TFT_WHITE);
}

void uiFireworksOpen(uint32_t durMs, const char* customCaption) {
  if (!uiV3EnsureSprite()) return;
  s_active    = true;
  s_openMs    = millis();
  s_durMs     = (durMs < 5000UL) ? 45000UL : durMs;
  s_lastFrame = 0;
  s_rng      ^= (uint32_t)esp_random();

  if (customCaption && customCaption[0]) {
    strlcpy(s_caption, customCaption, sizeof(s_caption));
  } else {
    tm ti{};
    if (localTimeNow(&ti)) {
      String g = v4HolidayGreetingForDate(ti);
      if (g.length()) {
        strlcpy(s_caption, g.c_str(), sizeof(s_caption));
      } else {
        V4Flags fl; v4FlagsGet(fl);
        strlcpy(s_caption, fl.fwCaption[0] ? fl.fwCaption : "С Новым годом!", sizeof(s_caption));
      }
    } else {
      V4Flags fl; v4FlagsGet(fl);
      strlcpy(s_caption, fl.fwCaption[0] ? fl.fwCaption : "С Новым годом!", sizeof(s_caption));
    }
  }

  for (int i = 0; i < FW_BURSTS; i++) {
    spawnBurst(i, s_openMs, (uint32_t)i * 290UL);
  }
  v4Log("FW", "Запуск фейерверка: %s (%lu с)", s_caption, (unsigned long)(s_durMs / 1000UL));
}

void uiFireworksClose() {
  if (!s_active) return;
  s_active = false;
  uiV3CloseAll();
}

bool uiFireworksActive() {
  return s_active;
}

void uiFireworksTick() {
  if (!s_active) return;
  const uint32_t now = millis();
  if ((uint32_t)(now - s_openMs) >= s_durMs) {
    uiFireworksClose();
    return;
  }
  if (s_lastFrame != 0 && (uint32_t)(now - s_lastFrame) < 55UL) return;
  s_lastFrame = now;

  if (!uiV3EnsureSprite()) {
    s_active = false;
    return;
  }

  // Чистый чёрный фон без подложек
  g_v3Spr.fillScreen(TFT_BLACK);

  // Редкие деликатные мерцающие искорки по полю экрана
  static const int16_t kGlints[][2] = {
    {42, 48}, {136, 92}, {264, 38}, {410, 56}, {562, 42}, {692, 86}, {760, 50},
    {86, 250}, {718, 240}, {52, 396}, {748, 392}
  };
  for (size_t i = 0; i < sizeof(kGlints) / sizeof(kGlints[0]); i++) {
    float ph = sinf((float)now * 0.0045f + (float)i * 1.37f);
    if (ph > 0.35f) {
      uint8_t b = (uint8_t)((ph - 0.35f) / 0.65f * 200.0f);
      int r = (ph > 0.78f) ? 4 : 2;
      drawSparkleStar(g_v3Spr, kGlints[i][0], kGlints[i][1], r, fwScaleCol(FW_RGB16(255, 224, 130), b));
    }
  }

  // Отрисовка 7 салютных залпов
  for (int i = 0; i < FW_BURSTS; i++) {
    FwBurst& b = s_bursts[i];
    if ((int32_t)(now - b.startMs) < 0) continue;
    uint32_t el = now - b.startMs;

    if (el < b.rocketMs) {
      // Фаза взлёта ракеты с огненным хвостом
      float u = (float)el / (float)b.rocketMs;
      float ease = 1.0f - (1.0f - u) * (1.0f - u);
      float ry = 468.0f + (b.cy - 468.0f) * ease;
      float rx = b.launchX + (b.cx - b.launchX) * ease;
      for (int tr = 1; tr <= 7; tr++) {
        float ut = u - (float)tr * 0.032f;
        if (ut < 0.0f) break;
        float et = 1.0f - (1.0f - ut) * (1.0f - ut);
        int tx = (int)lroundf(b.launchX + (b.cx - b.launchX) * et);
        int ty = (int)lroundf(468.0f + (b.cy - 468.0f) * et);
        uint8_t alpha = (uint8_t)(210 - tr * 26);
        g_v3Spr.fillCircle(tx, ty, (tr <= 2) ? 2 : 1, fwScaleCol(b.colA, alpha));
      }
      g_v3Spr.fillCircle((int)lroundf(rx), (int)lroundf(ry), 3, TFT_WHITE);
      continue;
    }

    uint32_t bel = el - b.rocketMs;
    if (bel >= b.burstMs) {
      spawnBurst(i, now, 120UL + (fwRand() % 420UL));
      continue;
    }

    float t = (float)bel / (float)b.burstMs; // 0..1
    // Быстрое раскрытие, затем плавное замедление + гравитационный спад
    float expand = 1.0f - powf(1.0f - t, 2.4f);
    float grav   = t * t * (b.style == 2 ? 68.0f : 36.0f);
    float fade   = (t < 0.62f) ? 1.0f : (1.0f - (t - 0.62f) / 0.38f);
    if (fade < 0.0f) fade = 0.0f;
    uint8_t mainBri = (uint8_t)constrain((int)(fade * 255.0f), 0, 255);

    // Вспышка ядра в первые 20% времени раскрытия
    if (t < 0.24f) {
      float fl = 1.0f - (t / 0.24f);
      sfFillRadialGlow(g_v3Spr, (int)b.cx, (int)b.cy, (int)(b.maxR * 0.42f * (0.4f + t * 2.5f)),
                       b.colB, (uint8_t)(fl * 170.0f));
    }

    float curR = b.maxR * expand;
    float prevExpand = 1.0f - powf(1.0f - fmaxf(0.0f, t - 0.16f), 2.2f);
    float tailR = b.maxR * prevExpand;
    float tailGrav = fmaxf(0.0f, t - 0.16f);
    tailGrav = tailGrav * tailGrav * (b.style == 2 ? 68.0f : 36.0f);

    uint16_t headCol = fwScaleCol(fwLerpCol(b.colB, b.colA, (uint8_t)(t * 190.0f)), mainBri);
    uint16_t tailCol = fwScaleCol(b.colA, (uint8_t)(mainBri * 72 / 100));

    const float stepA = 6.2831853f / (float)b.rays;
    for (int r = 0; r < b.rays; r++) {
      float ang = b.rotOff + (float)r * stepA;
      float ca = cosf(ang), sa = sinf(ang);
      float k = (r & 1) ? 1.0f : 0.88f;
      int hx = (int)lroundf(b.cx + ca * curR * k);
      int hy = (int)lroundf(b.cy + sa * curR * k + grav);
      int tx = (int)lroundf(b.cx + ca * tailR * k);
      int ty = (int)lroundf(b.cy + sa * tailR * k + tailGrav);

      if (hx >= 2 && hx < 798 && hy >= 2 && hy < 478) {
        g_v3Spr.drawLine(tx, ty, hx, hy, tailCol);
        g_v3Spr.drawLine(tx + 1, ty, hx + 1, hy, tailCol);
        bool twinkle = (t < 0.58f) || (((now / 65UL + (uint32_t)r * 3UL + (uint32_t)i) & 3U) != 0);
        if (twinkle) {
          int dotR = (t < 0.48f) ? 3 : 2;
          g_v3Spr.fillCircle(hx, hy, dotR, headCol);
          if (t < 0.40f) g_v3Spr.fillCircle(hx, hy, 1, fwScaleCol(TFT_WHITE, mainBri));
        }
      }

      if (b.style == 1 && (r & 1) == 0) {
        int ix = (int)lroundf(b.cx + cosf(ang + stepA * 0.5f) * curR * 0.56f);
        int iy = (int)lroundf(b.cy + sinf(ang + stepA * 0.5f) * curR * 0.56f + grav * 0.7f);
        if (ix >= 2 && ix < 798 && iy >= 2 && iy < 478) {
          g_v3Spr.fillCircle(ix, iy, 2, fwScaleCol(b.colB, mainBri));
        }
      }
    }
  }

  // Тонкие часы в правом верхнем углу (не отвлекают от салюта)
  tm ti{};
  if (localTimeNow(&ti)) {
    char tb[12];
    snprintf(tb, sizeof(tb), "%02d:%02d", ti.tm_hour, ti.tm_min);
    sfDraw(g_v3Spr, SF20, tb, 778, 16, FW_RGB16(186, 206, 232), SF_TR);
  }

  // Нижняя праздничная надпись прямо на чистом чёрном фоне (SF34 поддерживает полную кириллицу!)
  // 1) «С праздником!» — ледяной голубой с мягким свечением и мерцающими звёздочками по бокам
  const int yLine1 = 336;
  const char* line1 = "С праздником!";
  int w1 = sfTextWidth(SF34, line1);
  sfDraw(g_v3Spr, SF34, line1, 400 + 2, yLine1 + 2, FW_RGB16(16, 62, 102), SF_TC);
  sfDraw(g_v3Spr, SF34, line1, 400, yLine1, FW_RGB16(125, 228, 255), SF_TC);

  int starR = 8 + (int)lroundf(sinf((float)now * 0.007f) * 3.0f);
  drawSparkleStar(g_v3Spr, 400 - w1 / 2 - 26, yLine1 + 19, starR, FW_RGB16(255, 215, 70));
  drawSparkleStar(g_v3Spr, 400 + w1 / 2 + 26, yLine1 + 19, starR, FW_RGB16(255, 215, 70));

  // 2) Основное поздравление («С Новым годом!» / праздник / ДР / своя надпись) — тёплое переливающееся золото
  float shim = 0.5f + 0.5f * sinf((float)now * 0.0045f);
  uint16_t goldCol = fwLerpCol(FW_RGB16(255, 192, 36), FW_RGB16(255, 244, 168), (uint8_t)(shim * 255.0f));
  sfDrawFit(g_v3Spr, s_caption, 400, 394, 740, goldCol, SF_TC, SF34, SF26, SF20);

  sfDraw(g_v3Spr, SF12, "Коснитесь экрана, чтобы закрыть", 400, 452, FW_RGB16(110, 128, 152), SF_TC);

  // Показываем салют в полных цветах даже в ночные часы (не накладываем красный фильтр)
  bool savedRed = g_nightRedActive;
  g_nightRedActive = false;
  gfxPushSpriteDiff(g_v3Spr);
  g_nightRedActive = savedRed;
}
