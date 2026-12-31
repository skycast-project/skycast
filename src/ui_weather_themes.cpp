#include "ui_weather_themes.h"
#include "lgfx_crowpanel.h"
#include "settings.h"
#include "ui_clock.h"
#include "ui_fonts.h"
#include "smart_home.h"
#include "wsensors.h"
#include "extra_data.h"
#include "v4_data.h"
#include "audio_engine.h"
#include <WiFi.h>
#include <esp_heap_caps.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#define RGB16(r, g, b) ((uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3)))
static inline uint16_t rgb24(uint32_t c) {
  return RGB16((c >> 16) & 0xFF, (c >> 8) & 0xFF, c & 0xFF);
}

static const char* const WD_FULL[]   = {"Воскресенье", "Понедельник", "Вторник", "Среда",
                                        "Четверг", "Пятница", "Суббота"};
static const char* const WD_SHORT[]  = {"Вс", "Пн", "Вт", "Ср", "Чт", "Пт", "Сб"};
static const char* const MONTH_GEN[] = {"января", "февраля", "марта", "апреля", "мая", "июня",
                                        "июля", "августа", "сентября", "октября", "ноября", "декабря"};
static const char* const WIND_DIR[]  = {"С", "СВ", "В", "ЮВ", "Ю", "ЮЗ", "З", "СЗ"};

static LGFX_Sprite spr(&gfx);
static bool        sprReady = false;
static float       animT = 0.0f;
static bool        forceRedraw = true;
static uint32_t    lastRenderSig = 0;

static uint32_t fnvMix(uint32_t h, uint32_t v) {
  h ^= v;
  return h * 16777619UL;
}

static uint32_t calcThemeSig(const tm* t, const Weather& w, const WxThemeExtra& ex) {
  uint32_t h = 2166136261UL;
  h = fnvMix(h, g_weatherTheme);
  h = fnvMix(h, g_clockFont);
  h = fnvMix(h, g_clockColor);
  h = fnvMix(h, t ? (uint32_t)(t->tm_yday * 1440 + t->tm_hour * 60 + t->tm_min) : 0xFFFFFFFFUL);
  h = fnvMix(h, (uint32_t)w.updated);
  h = fnvMix(h, w.hasCur ? (uint32_t)lroundf(w.cur.temp * 10.0f) : 0x7FFF0000UL);
  h = fnvMix(h, ex.outTFromSensor ? (uint32_t)lroundf(ex.outT * 10.0f) : 0x7FFF0001UL);
  h = fnvMix(h, ex.outHFromSensor ? (uint32_t)lroundf(ex.outH) : 0x7FFF0002UL);
  h = fnvMix(h, ex.outPFromSensor ? (uint32_t)lroundf(ex.outPMmHg) : 0x7FFF0003UL);
  h = fnvMix(h, ex.homeHas ? (uint32_t)lroundf(ex.homeT * 10.0f) : 0x7FFF0004UL);
  h = fnvMix(h, (ex.homeHas && isfinite(ex.homeH)) ? (uint32_t)lroundf(ex.homeH) : 0x7FFF0005UL);
  h = fnvMix(h, (uint32_t)ex.footerErr);
  if (ex.footerNote) {
    for (const char* p = ex.footerNote; *p; p++) h = fnvMix(h, (uint8_t)*p);
  }
  if (g_weatherTheme == 4) {
    h = fnvMix(h, smartVersion());
    h = fnvMix(h, extraVersion());
  } else {
    char pin[96]; extraGetPinnedNote(pin, sizeof(pin));
    for (const char* p = pin; *p; p++) h = fnvMix(h, (uint8_t)*p);
  }
  h = fnvMix(h, v4Version());
  h = fnvMix(h, g_nightRedActive ? 1U : 0U);
  h = fnvMix(h, sfNavToastActive() ? 1U : 0U);
  return h;
}

// История давления для реального тренда за ~3 часа
struct PresPt { uint32_t ms; int mm; };
static PresPt   presHist[24];
static int      presCnt = 0;
static uint32_t lastPresRecMs = 0;
static int      seededDelta3h = 0;
static bool     hasSeededDelta = false;

void uiWxThemeSeedPressure(const float* newestFirst, int count) {
  if (!newestFirst || count < 4) return;
  int cur = (int)lroundf(newestFirst[0]);
  int ago3 = (int)lroundf(newestFirst[3]);
  if (cur >= 650 && cur <= 820 && ago3 >= 650 && ago3 <= 820) {
    seededDelta3h = cur - ago3;
    hasSeededDelta = true;
    forceRedraw = true;
  }
}

void uiWxThemePushPressure(int mmHg) {
  if (mmHg < 650 || mmHg > 820) return;
  uint32_t now = millis();
  if (presCnt > 0 && (uint32_t)(now - lastPresRecMs) < 600000UL) {
    presHist[presCnt - 1].mm = mmHg;
    return;
  }
  lastPresRecMs = now;
  if (presCnt < 24) {
    presHist[presCnt++] = {now, mmHg};
  } else {
    memmove(presHist, presHist + 1, sizeof(PresPt) * 23);
    presHist[23] = {now, mmHg};
  }
}

static int pressureDelta3h(int curMm) {
  if (presCnt >= 2) {
    uint32_t now = millis();
    if ((uint32_t)(now - presHist[0].ms) >= 30UL * 60000UL) {
      int ref = presHist[0].mm;
      for (int i = presCnt - 1; i >= 0; i--) {
        ref = presHist[i].mm;
        if ((uint32_t)(now - presHist[i].ms) >= 3UL * 3600000UL) break;
      }
      return curMm - ref;
    }
  }
  return hasSeededDelta ? seededDelta3h : 0;
}

// Частицы неба (в PSRAM — экономим 2 КБ внутренней DRAM)
struct SkyParticle { float x, y, r, sp, ph; };
static SkyParticle* g_pts   = nullptr;
static SkyParticle* g_stars = nullptr;
static bool         g_ptsInited = false;

static void initParticles() {
  if (g_ptsInited) return;
  if (!g_pts)   g_pts   = (SkyParticle*)heap_caps_malloc(sizeof(SkyParticle) * 54, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!g_stars) g_stars = (SkyParticle*)heap_caps_malloc(sizeof(SkyParticle) * 48, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!g_pts || !g_stars) return;
  g_ptsInited = true;
  uint32_t s = 0x2468ACE1UL;
  auto rnd = [&]() -> float {
    s = s * 1664525UL + 1013904223UL;
    return (float)(s >> 8) / 16777216.0f;
  };
  for (int i = 0; i < 54; i++) {
    g_pts[i] = { rnd() * 800.0f, rnd() * 480.0f, 1.0f + rnd() * 2.3f, 0.65f + rnd() * 1.65f, rnd() * 6.283f };
  }
  for (int i = 0; i < 48; i++) {
    g_stars[i] = { rnd() * 800.0f, rnd() * 260.0f, 1.0f + rnd() * 1.4f, 0.8f + rnd() * 1.2f, rnd() * 6.283f };
  }
}

enum SceneKind { SK_SUN, SK_NIGHT, SK_PART, SK_CLOUD, SK_RAIN, SK_STORM, SK_SNOW };

static SceneKind iconToScene(const char* code) {
  if (!code || !code[0]) return SK_CLOUD;
  bool night = (code[2] == 'n');
  if (strncmp(code, "01", 2) == 0) return night ? SK_NIGHT : SK_SUN;
  if (strncmp(code, "02", 2) == 0) return night ? SK_NIGHT : SK_PART;
  if (strncmp(code, "03", 2) == 0 || strncmp(code, "04", 2) == 0 || strncmp(code, "50", 2) == 0) return SK_CLOUD;
  if (strncmp(code, "09", 2) == 0 || strncmp(code, "10", 2) == 0) return SK_RAIN;
  if (strncmp(code, "11", 2) == 0) return SK_STORM;
  if (strncmp(code, "13", 2) == 0) return SK_SNOW;
  return SK_CLOUD;
}

static void skyColors(SceneKind sk, uint16_t& top, uint16_t& mid, uint16_t& bot, uint16_t& acc) {
  switch (sk) {
    case SK_SUN:
      top = RGB16(15, 76, 129);  mid = RGB16(29, 122, 196); bot = RGB16(59, 163, 224); acc = RGB16(253, 224, 71);  break;
    case SK_NIGHT:
      top = RGB16(5, 8, 20);     mid = RGB16(11, 20, 44);   bot = RGB16(16, 29, 59);   acc = RGB16(147, 197, 253); break;
    case SK_PART:
      top = RGB16(18, 60, 106);  mid = RGB16(36, 94, 148);  bot = RGB16(24, 52, 82);   acc = RGB16(252, 211, 77);  break;
    case SK_RAIN:
      top = RGB16(20, 32, 48);   mid = RGB16(31, 51, 74);   bot = RGB16(22, 37, 53);   acc = RGB16(56, 189, 248);  break;
    case SK_STORM:
      top = RGB16(13, 16, 33);   mid = RGB16(30, 27, 58);   bot = RGB16(22, 27, 46);   acc = RGB16(192, 132, 252); break;
    case SK_SNOW:
      top = RGB16(22, 38, 61);   mid = RGB16(36, 60, 92);   bot = RGB16(24, 36, 54);   acc = RGB16(125, 211, 252); break;
    default: // SK_CLOUD
      top = RGB16(24, 36, 54);   mid = RGB16(42, 58, 82);   bot = RGB16(24, 34, 48);   acc = RGB16(186, 230, 253); break;
  }
}

static void displayCityName(char* out, size_t n, bool upper = false) {
  const char* src = g_set.city[0] ? g_set.city : "Ярославль";
  if (strcmp(src, "Ярославле") == 0) strlcpy(out, "Ярославль", n);
  else                               strlcpy(out, src, n);

  if (!upper) return;
  for (size_t i = 0; out[i]; ) {
    uint8_t a = (uint8_t)out[i];
    if (a < 0x80) {
      if (a >= 'a' && a <= 'z') out[i] = (char)(a - 32);
      i++;
    } else if (a == 0xD0 && out[i + 1]) {
      uint8_t b = (uint8_t)out[i + 1];
      if (b >= 0xB0 && b <= 0xBF) out[i + 1] = (char)(b - 0x20);
      i += 2;
    } else if (a == 0xD1 && out[i + 1]) {
      uint8_t b = (uint8_t)out[i + 1];
      if (b >= 0x80 && b <= 0x8F) { out[i] = (char)0xD0; out[i + 1] = (char)(b + 0x20); }
      else if (b == 0x91)         { out[i] = (char)0xD0; out[i + 1] = (char)0x81; }
      i += 2;
    } else {
      i++;
    }
  }
}

static void capitalizeRu(char* s) {
  uint8_t a = (uint8_t)s[0], b = (uint8_t)s[1];
  if (a == 0xD0 && b >= 0xB0 && b <= 0xBF) s[1] = (char)(b - 0x20);
  else if (a == 0xD1 && b >= 0x80 && b <= 0x8F) { s[0] = (char)0xD0; s[1] = (char)(b + 0x20); }
}

// ---------- Атмосферные частицы и свечение неба (как в HTML5 Canvas превью) ----------
static void drawSkyParticles(SceneKind sk, int clipW, int clipH) {
  if (!g_pts || !g_stars) return;
  spr.setClipRect(0, 0, clipW, clipH);

  if (sk == SK_NIGHT) {
    for (int i = 0; i < 48; i++) {
      if (g_stars[i].x > clipW) continue;
      float tw = 0.35f + 0.65f * fabsf(sinf(animT * 1.4f + g_stars[i].ph));
      uint8_t a = (uint8_t)(tw * 230.0f);
      sfFillAlphaCircle(spr, (int)g_stars[i].x, (int)g_stars[i].y, (int)lroundf(g_stars[i].r),
                        RGB16(224, 242, 254), a);
    }
  } else if (sk == SK_SUN) {
    sfFillRadialGlow(spr, clipW * 16 / 100, 86, 168, RGB16(254, 240, 138), 112);
  } else {
    uint16_t clCol = (sk == SK_STORM) ? RGB16(15, 23, 42) : RGB16(226, 232, 240);
    uint8_t  clAlp = (sk == SK_STORM) ? 90 : 24;
    for (int i = 0; i < 5; i++) {
      int cw = 140 + (i % 3) * 45;
      float sp = 0.14f + (i % 3) * 0.08f;
      int cx = (int)fmodf(i * 190.0f + animT * 18.0f * sp, (float)(clipW + 240)) - 120;
      int cy = 34 + (i % 3) * 44;
      sfFillAlphaEllipse(spr, cx, cy, cw * 55 / 100, 22, clCol, clAlp);
      sfFillAlphaEllipse(spr, cx - cw * 24 / 100, cy + 8, cw * 32 / 100, 16, clCol, clAlp);
      sfFillAlphaEllipse(spr, cx + cw * 24 / 100, cy + 8, cw * 32 / 100, 16, clCol, clAlp);
    }
  }

  if (sk == SK_SNOW) {
    for (int i = 0; i < 54; i++) {
      int px = ((int)(g_pts[i].x + sinf(animT * 1.3f + g_pts[i].ph) * 24.0f) % clipW + clipW) % clipW;
      int py = (int)fmodf(g_pts[i].y + animT * 26.0f * g_pts[i].sp, (float)clipH);
      uint8_t a = (uint8_t)constrain((int)((0.28f + g_pts[i].r * 0.20f) * 255.0f), 70, 220);
      sfFillAlphaCircle(spr, px, py, (int)lroundf(g_pts[i].r), RGB16(224, 242, 254), a);
    }
  } else if (sk == SK_RAIN || sk == SK_STORM) {
    uint16_t rc = (sk == SK_STORM) ? RGB16(165, 180, 252) : RGB16(125, 211, 252);
    for (int i = 0; i < 54; i++) {
      int px = ((int)(g_pts[i].x - animT * 48.0f * g_pts[i].sp) % clipW + clipW) % clipW;
      int py = (int)fmodf(g_pts[i].y + animT * 185.0f * g_pts[i].sp, (float)clipH);
      spr.drawLine(px, py, px - 4, py + 14, rc);
    }
    if (sk == SK_STORM) {
      float cycle = fmodf(animT, 4.6f);
      if (cycle > 4.42f && cycle < 4.55f) {
        sfFillGlassRoundRect(spr, 0, 0, clipW, clipH, 0, RGB16(224, 231, 255), 55, 0, 0);
      }
    }
  }
  spr.clearClipRect();
}

// ---------- Богатые многослойные погодные иконки (без чёрных квадратов) ----------
static void drawCloudShape(int cx, int cy, int r, uint16_t colBot, uint16_t colTop) {
  // Тень снизу + светлый верх
  spr.fillCircle(cx - r * 72 / 100, cy + r * 14 / 100, r * 66 / 100, colBot);
  spr.fillCircle(cx + r * 74 / 100, cy + r * 16 / 100, r * 58 / 100, colBot);
  spr.fillRoundRect(cx - r * 95 / 100, cy + r * 8 / 100, r * 190 / 100, r * 68 / 100, r / 3, colBot);
  // Объёмная светлая шапка облака
  spr.fillCircle(cx, cy - r * 28 / 100, r * 84 / 100, colTop);
  spr.fillCircle(cx - r * 66 / 100, cy + r * 4 / 100, r * 58 / 100, colTop);
  spr.fillCircle(cx + r * 66 / 100, cy + r * 6 / 100, r * 50 / 100, colTop);
  spr.fillRoundRect(cx - r * 88 / 100, cy - r * 2 / 100, r * 176 / 100, r * 56 / 100, r / 3, colTop);
}

static void drawVecIcon(const char* code, int cx, int cy, int size) {
  SceneKind sk = iconToScene(code);
  int r = size * 31 / 100;
  if (r < 6) r = 6;

  if (sk == SK_SUN) {
    int pulse = (size >= 50) ? (int)lroundf(sinf(animT * 1.4f) * 3.0f) : 0;
    sfFillRadialGlow(spr, cx, cy, size * 48 / 100 + pulse, RGB16(251, 191, 36), 140);
    spr.fillCircle(cx, cy, r * 78 / 100, RGB16(253, 224, 71));
    spr.fillCircle(cx - r / 5, cy - r / 5, r * 42 / 100, RGB16(254, 240, 138));
    uint16_t cRay = RGB16(253, 224, 71);
    for (int i = 0; i < 8; i++) {
      float a = i * 0.785398f + animT * 0.55f;
      int x1 = cx + (int)lroundf(cosf(a) * (r * 0.96f));
      int y1 = cy + (int)lroundf(sinf(a) * (r * 0.96f));
      int x2 = cx + (int)lroundf(cosf(a) * (r * 1.32f));
      int y2 = cy + (int)lroundf(sinf(a) * (r * 1.32f));
      spr.drawLine(x1, y1, x2, y2, cRay);
      if (size >= 50) {
        spr.drawLine(x1 + 1, y1, x2 + 1, y2, cRay);
        spr.drawLine(x1, y1 + 1, x2, y2 + 1, cRay);
      }
    }
  } else if (sk == SK_NIGHT) {
    sfFillRadialGlow(spr, cx, cy, size * 44 / 100, RGB16(147, 197, 253), 75);
    spr.fillArc(cx, cy, r * 92 / 100, r * 46 / 100, 118, 355, RGB16(191, 219, 254));
    int s1 = (sinf(animT * 2.2f) > 0.0f) ? (size >= 60 ? 3 : 2) : (size >= 60 ? 2 : 1);
    int s2 = (cosf(animT * 1.8f) > 0.0f) ? (size >= 60 ? 3 : 2) : 1;
    spr.fillCircle(cx + r * 85 / 100, cy - r * 72 / 100, s1, RGB16(254, 240, 138));
    spr.fillCircle(cx - r * 92 / 100, cy - r * 58 / 100, s2, RGB16(254, 240, 138));
  } else if (sk == SK_PART) {
    int dx = (int)lroundf(sinf(animT * 1.4f) * (size >= 55 ? 4.0f : 2.0f));
    sfFillRadialGlow(spr, cx - r * 48 / 100, cy - r * 44 / 100, r, RGB16(251, 191, 36), 115);
    spr.fillCircle(cx - r * 48 / 100, cy - r * 44 / 100, r * 68 / 100, RGB16(251, 191, 36));
    drawCloudShape(cx + r / 6 + dx, cy + r / 5, r, RGB16(196, 212, 232), RGB16(248, 250, 252));
  } else if (sk == SK_CLOUD) {
    float amp = (size >= 55) ? 5.0f : ((size >= 34) ? 3.0f : 2.0f);
    int dx1 = (int)lroundf(sinf(animT * 1.4f) * amp);
    int dx2 = -(int)lroundf(sinf(animT * 1.4f) * amp * 0.85f);
    int dy2 = (int)lroundf(cosf(animT * 1.9f) * (size >= 55 ? 2.0f : 1.0f));
    drawCloudShape(cx - r * 28 / 100 + dx1, cy - r * 24 / 100, r * 78 / 100, RGB16(100, 116, 139), RGB16(148, 163, 184));
    drawCloudShape(cx + r * 18 / 100 + dx2, cy + r * 16 / 100 + dy2, r, RGB16(148, 163, 184), RGB16(226, 232, 240));
  } else if (sk == SK_RAIN) {
    int dxC = (int)lroundf(sinf(animT * 1.4f) * (size >= 55 ? 2.5f : 1.0f));
    drawCloudShape(cx + dxC, cy - r * 22 / 100, r, RGB16(100, 116, 139), RGB16(203, 213, 225));
    uint16_t cDrop = RGB16(56, 189, 248);
    int off = ((int)(animT * 16.0f)) % 12;
    for (int i = -1; i <= 1; i++) {
      int dx = cx + i * (r * 62 / 100);
      int dy = cy + r * 52 / 100 + ((off + (i + 1) * 4) % 12);
      spr.drawLine(dx, dy, dx - 3, dy + r * 48 / 100, cDrop);
      spr.drawLine(dx + 1, dy, dx - 2, dy + r * 48 / 100, cDrop);
    }
  } else if (sk == SK_STORM) {
    int dxC = (int)lroundf(sinf(animT * 1.6f) * (size >= 55 ? 3.0f : 1.5f));
    drawCloudShape(cx + dxC, cy - r * 28 / 100, r, RGB16(71, 85, 105), RGB16(148, 163, 184));
    bool flash = fmodf(animT, 3.0f) > 2.65f;
    uint16_t cBolt = flash ? TFT_WHITE : RGB16(250, 204, 21);
    spr.fillTriangle(cx + r / 6, cy + r / 5, cx - r * 46 / 100, cy + r, cx + 1, cy + r, cBolt);
    spr.fillTriangle(cx + 1, cy + r - 2, cx - r * 30 / 100, cy + r * 155 / 100, cx + r * 52 / 100, cy + r - 2, cBolt);
  } else { // SK_SNOW
    int dxC = (int)lroundf(sinf(animT * 1.2f) * (size >= 55 ? 2.5f : 1.0f));
    drawCloudShape(cx + dxC, cy - r * 22 / 100, r, RGB16(148, 163, 184), RGB16(226, 232, 240));
    uint16_t cSn = RGB16(224, 242, 254);
    int off = ((int)(animT * 10.0f)) % 14;
    for (int i = -1; i <= 1; i++) {
      int dx = cx + i * (r * 66 / 100) + (int)lroundf(sinf(animT * 2.4f + i * 1.7f) * (size >= 55 ? 3.5f : 2.0f));
      int dy = cy + r * 56 / 100 + ((off + (i + 1) * 5) % 14);
      spr.fillCircle(dx, dy, size >= 60 ? 3 : 2, cSn);
    }
  }
}

// ---------- Индикатор источника улицы: «● ДАТЧИК Wi-Fi/MQTT» vs «☁ ИНТЕРНЕТ» ----------
static int drawSourceBadge(int x, int y, bool fromSensor, const char* label) {
  char txt[36];
  if (fromSensor) {
    snprintf(txt, sizeof(txt), "%s", (label && label[0]) ? label : "ДАТЧИК УЛИЦЫ");
  } else {
    snprintf(txt, sizeof(txt), "%s", (label && label[0]) ? label : "ИНТЕРНЕТ");
  }

  int tw = sfTextWidth(SF12, txt);
  int iconPad = fromSensor ? 22 : 24;
  int w = tw + iconPad + 12;
  int h = 26;

  if (fromSensor) {
    sfFillGlassRoundRect(spr, x, y, w, h, 13, RGB16(16, 185, 129), 64, RGB16(52, 211, 153), 235);
    sfFillAlphaCircle(spr, x + 12, y + h / 2, 6, RGB16(52, 211, 153), 85);
    spr.fillCircle(x + 12, y + h / 2, 3, RGB16(110, 231, 183));
    sfDraw(spr, SF12, txt, x + 22, y + h / 2, RGB16(110, 231, 183), SF_ML);
  } else {
    sfFillGlassRoundRect(spr, x, y, w, h, 13, RGB16(148, 163, 184), 48, RGB16(148, 163, 184), 125);
    sfIconCloud(spr, x + 13, y + h / 2 + 1, 5, RGB16(203, 213, 225));
    sfDraw(spr, SF12, txt, x + 24, y + h / 2, RGB16(203, 213, 225), SF_ML);
  }
  return w;
}

static void drawSensorDot(int cx, int cy) {
  sfFillAlphaCircle(spr, cx, cy, 7, RGB16(52, 211, 153), 90);
  spr.fillCircle(cx, cy, 4, RGB16(52, 211, 153));
}

// ---------- Компас ветра (с С / Ю / В / З и аккуратной орбитальной стрелкой) ----------
static void drawCompass(int cx, int cy, int r, int deg, float speed) {
  const uint16_t cRing  = RGB16(92, 112, 138);
  const uint16_t cTickM = RGB16(195, 210, 228);
  const uint16_t cDim   = RGB16(148, 163, 184);

  spr.drawCircle(cx, cy, r, cRing);
  for (int i = 0; i < 12; i++) {
    float a = i * 0.523599f;
    int r0 = (i % 3 == 0) ? (r - 6) : (r - 3);
    spr.drawLine(cx + (int)lroundf(cosf(a) * r0), cy + (int)lroundf(sinf(a) * r0),
                 cx + (int)lroundf(cosf(a) * r),  cy + (int)lroundf(sinf(a) * r),
                 (i % 3 == 0) ? cTickM : cRing);
  }

  // Стороны света С / Ю / В / З (точно как в превью)
  sfDraw(spr, SF12, "С", cx, cy - r + 13, cDim, SF_MC);
  sfDraw(spr, SF12, "Ю", cx, cy + r - 12, cDim, SF_MC);
  sfDraw(spr, SF12, "В", cx + r - 12, cy, cDim, SF_MC);
  sfDraw(spr, SF12, "З", cx - r + 12, cy, cDim, SF_MC);

  // Стрелка направления ветра на внешней орбите (не пересекает цифры в центре!)
  float rad = ((float)deg - 90.0f) * 0.0174533f + sinf(animT * 1.5f) * 0.04f;
  float cA = cosf(rad), sA = sinf(rad);
  float px = -sA, py = cA;
  int tipX = cx + (int)lroundf(cA * (float)(r + 2));
  int tipY = cy + (int)lroundf(sA * (float)(r + 2));
  int baseR = r - 9;
  int bx = cx + (int)lroundf(cA * (float)baseR);
  int by = cy + (int)lroundf(sA * (float)baseR);
  int lx = bx + (int)lroundf(px * 5.0f), ly = by + (int)lroundf(py * 5.0f);
  int rx = bx - (int)lroundf(px * 5.0f), ry = by - (int)lroundf(py * 5.0f);
  spr.fillTriangle(tipX, tipY, lx, ly, rx, ry, RGB16(56, 189, 248));

  // Цифры скорости и румб в центре (читаются издалека)
  char sb[20];
  snprintf(sb, sizeof(sb), "%.1f", (double)speed);
  sfDraw(spr, SF20, sb, cx, cy - 8, TFT_WHITE, SF_MC);
  snprintf(sb, sizeof(sb), "м/с %s", WIND_DIR[((deg + 22) / 45) % 8]);
  sfDraw(spr, SF12, sb, cx, cy + 12, cDim, SF_MC);
}

// ---------- Живая дуга Солнца (Восход -> Закат с векторными ☀ и ☾) ----------
static void drawSunArc(int x, int y, int w, int h, time_t sr, time_t ss) {
  int cx = x + w / 2;
  int base = y + h - 18;
  int rx = w * 42 / 100;
  int ry = h - 30;
  if (ry < 14) ry = 14;

  spr.drawFastHLine(x + 8, base, w - 16, RGB16(82, 102, 128));

  time_t nowT = time(nullptr);
  float prog = -1.0f;
  bool isDay = false;
  if (sr > 0 && ss > sr) {
    if (nowT >= sr && nowT <= ss) {
      prog = (float)(nowT - sr) / (float)(ss - sr);
      isDay = true;
    } else if (nowT > ss) {
      prog = 1.0f;
    } else {
      prog = 0.0f;
    }
  }

  // Гладкая сплошная линия траектории Солнца (без точек!) + золотая пройденная часть
  const int STEPS = 72;
  int prevX = 0, prevY = 0;
  for (int i = 0; i <= STEPS; i++) {
    float f = (float)i / (float)STEPS;
    float a = 3.1415926f + f * 3.1415926f;
    int px = cx + (int)lroundf(cosf(a) * (float)rx);
    int py = base + (int)lroundf(sinf(a) * (float)ry);
    if (i > 0) {
      bool passed = (isDay && f <= prog);
      uint16_t col = passed ? RGB16(251, 191, 36) : RGB16(136, 118, 72);
      spr.drawLine(prevX, prevY, px, py, col);
      spr.drawLine(prevX, prevY - 1, px, py - 1, col);
      if (passed) {
        spr.drawLine(prevX, prevY + 1, px, py + 1, RGB16(253, 224, 71));
      }
    }
    prevX = px;
    prevY = py;
  }

  // Сияющее солнце на дуге днём или мягкая точка восхода/заката
  if (isDay && prog > 0.01f && prog < 0.99f) {
    float a = 3.1415926f + prog * 3.1415926f;
    int sx = cx + (int)lroundf(cosf(a) * (float)rx);
    int sy = base + (int)lroundf(sinf(a) * (float)ry);
    sfFillRadialGlow(spr, sx, sy, 14, RGB16(253, 224, 71), 180);
    spr.fillCircle(sx, sy, 5, RGB16(254, 240, 138));
    spr.fillCircle(sx, sy, 2, TFT_WHITE);
  }

  char b1[12] = "--:--", b2[12] = "--:--";
  if (sr > 0) { tm lt; localtime_r(&sr, &lt); snprintf(b1, sizeof(b1), "%02d:%02d", lt.tm_hour, lt.tm_min); }
  if (ss > 0) { tm lt; localtime_r(&ss, &lt); snprintf(b2, sizeof(b2), "%02d:%02d", lt.tm_hour, lt.tm_min); }

  const int ty = y + h - 8;
  sfIconSun(spr, x + 15, ty, 5, RGB16(251, 191, 36));
  sfDraw(spr, SF12, b1, x + 25, ty, RGB16(203, 213, 225), SF_ML);

  sfIconMoon(spr, x + w - 14, ty, 5, RGB16(147, 197, 253));
  sfDraw(spr, SF12, b2, x + w - 24, ty, RGB16(203, 213, 225), SF_MR);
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

static float calcDewPoint(float t, float rh) {
  if (rh < 1.0f) rh = 1.0f;
  float a = 17.27f, b = 237.7f;
  float alpha = ((a * t) / (b + t)) + logf(rh / 100.0f);
  return (b * alpha) / (a - alpha);
}

static void fmtTemp1(float v, char* out, size_t n, bool withDeg = true) {
  if (fabsf(v) < 0.05f) v = 0.0f;
  snprintf(out, n, (v > 0.05f) ? (withDeg ? "+%.1f°" : "+%.1f")
                               : (withDeg ? "%.1f°"  : "%.1f"), (double)v);
}

static void fmtTemp0(float v, char* out, size_t n, bool withDeg = true) {
  int iv = (int)lroundf(v);
  snprintf(out, n, (iv > 0) ? (withDeg ? "+%d°" : "+%d")
                            : (withDeg ? "%d°"  : "%d"), iv);
}

static int drawStyledClockRight(int rightX, int y, int h, const tm* t, uint16_t offCol, int maxW = 280) {
  if (!t) return 0;
  uint16_t col = rgb24(g_clockColor);
  int w = uiClockMeasureTime(h, t->tm_hour, t->tm_min);
  int hUse = h;
  if (maxW > 0 && w > maxW) {
    hUse = h * maxW / w;
    if (hUse < 28) hUse = 28;
    w = uiClockMeasureTime(hUse, t->tm_hour, t->tm_min);
  }
  int dy = (h - hUse) / 2;
  uiClockDrawTimeTo(spr, rightX - w, y + dy, hUse, t->tm_hour, t->tm_min, col, (g_clockFont <= 4), offCol);
  return w;
}

// ============================================================================
// ТЕМА 1: «Живое Небо» (Atmospheric Glass — крупный шрифт и часы 72px)
// ============================================================================
static void renderTheme1(const tm* t, const Weather& w, const WxThemeExtra& ex) {
  SceneKind sk = w.hasCur ? iconToScene(w.cur.icon) : SK_CLOUD;
  uint16_t cTop, cMid, cBot, cAcc;
  skyColors(sk, cTop, cMid, cBot, cAcc);

  // 1) Диагональный плавный dither-градиент неба + частицы
  sfFillGradient(spr, 0, 0, 800, 480, cTop, cMid, cBot, true);
  drawSkyParticles(sk, 800, 480);

  const uint16_t cGlass  = RGB16(8, 14, 26);
  const uint16_t cBrdW   = TFT_WHITE;
  const uint16_t cBrdOk  = RGB16(52, 211, 153);
  const uint16_t cDim    = RGB16(148, 163, 184);
  const uint16_t cSub    = RGB16(218, 228, 240);

  // 2) Шапка: Город + Дата | Дома (стекло) | Крупные часы 72px (все 7 шрифтов)
  int clkW = drawStyledClockRight(778, 8, 72, t, RGB16(30, 44, 68), 232);
  int homeRight = 778 - clkW - 14;
  if (homeRight > 560) homeRight = 560;
  int homeW = 196;
  int homeX = homeRight - homeW;
  if (homeX < 326) { homeX = 326; homeW = homeRight - homeX; }

  char cityBuf[48];
  displayCityName(cityBuf, sizeof(cityBuf), false);
  sfDrawFit(spr, cityBuf, 24, 12, homeX - 34, TFT_WHITE, SF_TL, SF26, SF20, SF15);

  if (t) {
    char db[64];
    snprintf(db, sizeof(db), "%s, %d %s", WD_FULL[t->tm_wday], t->tm_mday, MONTH_GEN[t->tm_mon]);
    sfDrawFit(spr, db, 24, 48, homeX - 32, cSub, SF_TL, SF15, SF12, SF12);
  }

  if (ex.homeHas && homeW >= 150) {
    sfFillGlassRoundRect(spr, homeX, 10, homeW, 64, 14, RGB16(9, 15, 28), 138, cBrdW, 42);
    sfDraw(spr, SF12, "ДОМА (ДАТЧИК)", homeX + 12, 16, cDim, SF_TL);
    char hb[24];
    fmtTemp1(ex.homeT, hb, sizeof(hb), true);
    sfDrawFit(spr, hb, homeX + 12, 37, homeW - 70, TFT_WHITE, SF_TL, SF26, SF20, SF15);
    if (isfinite(ex.homeH) && ex.homeH > 0) {
      snprintf(hb, sizeof(hb), "%d%%", (int)lroundf(ex.homeH));
      sfDraw(spr, SF20, hb, homeX + homeW - 10, 41, RGB16(125, 211, 252), SF_TR);
    }
  }

  // Эффективные показания улицы (уличный датчик имеет приоритет!)
  const bool  haveOutT = ex.outTFromSensor || w.hasCur;
  const float outT     = ex.outTFromSensor ? ex.outT : w.cur.temp;
  const bool  haveOutH = ex.outHFromSensor || w.hasCur;
  const int   outH     = ex.outHFromSensor ? (int)lroundf(ex.outH) : w.cur.humidity;
  const bool  haveOutP = ex.outPFromSensor || w.hasCur;
  const int   outP     = ex.outPFromSensor ? (int)lroundf(ex.outPMmHg) : w.cur.pressureMmHg;
  const int   pDelta   = haveOutP ? pressureDelta3h(outP) : 0;

  // 3) Левая Hero-карточка («матовое стекло»)
  sfFillGlassRoundRect(spr, 24, 86, 412, 206, 20, cGlass, 122,
                       ex.outTFromSensor ? cBrdOk : cBrdW,
                       ex.outTFromSensor ? 140 : 44);

  drawSourceBadge(172, 94, ex.outTFromSensor, ex.outSourceLabel);
  drawVecIcon(w.hasCur ? w.cur.icon : "03d", 98, 168, 86);

  if (haveOutT) {
    char tb[20];
    fmtTemp1(outT, tb, sizeof(tb), true);
    uint16_t tCol = (outT < 0.0f) ? RGB16(158, 224, 255) : TFT_WHITE;
    sfDrawFit(spr, tb, 172, 126, 254, tCol, SF_TL, SF68, SF34, SF26);
  } else {
    sfDraw(spr, SF68, "--°", 172, 126, cDim, SF_TL);
  }

  char desc[64] = "Нет данных о погоде";
  if (w.hasCur && w.cur.desc[0]) { strlcpy(desc, w.cur.desc, sizeof(desc)); capitalizeRu(desc); }
  sfDrawFit(spr, desc, 174, 198, 252, cAcc, SF_TL, SF20, SF15, SF12);

  // 3 стеклянные капсулы внизу Hero-карточки
  char p1[32] = "", p2[24] = "", p3[24] = "";
  if (w.hasCur) {
    char fs[12]; fmtTemp1(w.cur.feels, fs, sizeof(fs), true);
    snprintf(p1, sizeof(p1), "Ощущ. %s", fs);
    snprintf(p2, sizeof(p2), "Осадки %d%%", w.popNow);
  }
  if (haveOutT && haveOutH) {
    char ds[12]; fmtTemp1(calcDewPoint(outT, (float)outH), ds, sizeof(ds), true);
    snprintf(p3, sizeof(p3), "Роса %s", ds);
  }
  const char* pills[3] = {p1, p2, p3};
  int px = 34;
  for (int i = 0; i < 3; i++) {
    if (!pills[i][0]) continue;
    int pw = sfTextWidth(SF12, pills[i]) + 18;
    if (px + pw > 428) break;
    sfFillGlassRoundRect(spr, px, 246, pw, 34, 17, TFT_WHITE, 28, TFT_WHITE, 26);
    sfDraw(spr, SF12, pills[i], px + 9, 263, RGB16(236, 242, 248), SF_ML);
    px += pw + 7;
  }

  // 4) Правая панель: Ветер | Давление+Влажность | Дуга Солнца
  sfFillGlassRoundRect(spr, 450, 86, 156, 126, 18, cGlass, 124, cBrdW, 40);
  sfDraw(spr, SF12, "ВЕТЕР", 462, 92, cDim, SF_TL);
  drawCompass(528, 159, 44, w.hasCur ? w.cur.windDeg : 0, w.hasCur ? w.cur.wind : 0.0f);

  bool sensPH = ex.outPFromSensor || ex.outHFromSensor;
  sfFillGlassRoundRect(spr, 618, 86, 158, 126, 18, cGlass, 124,
                       sensPH ? cBrdOk : cBrdW, sensPH ? 120 : 40);
  sfDraw(spr, SF12, "ДАВЛЕНИЕ", 630, 92, cDim, SF_TL);
  if (ex.outPFromSensor) drawSensorDot(762, 98);

  char pb[32];
  if (haveOutP) {
    snprintf(pb, sizeof(pb), "%d", outP);
    int nw = sfDraw(spr, SF26, pb, 630, 112, TFT_WHITE, SF_TL);
    sfDraw(spr, SF12, "мм рт.ст.", 630 + nw + 5, 122, cDim, SF_TL);
    if (pDelta > 0)      snprintf(pb, sizeof(pb), "↗ +%d мм/3ч", pDelta);
    else if (pDelta < 0) snprintf(pb, sizeof(pb), "↘ %d мм/3ч", pDelta);
    else                 strlcpy(pb, "• стабильно", sizeof(pb));
    uint16_t dc = (pDelta > 0) ? RGB16(52, 211, 153) : (pDelta < 0 ? RGB16(248, 113, 113) : cDim);
    sfDraw(spr, SF12, pb, 630, 144, dc, SF_TL);
  } else {
    sfDraw(spr, SF26, "-- мм", 630, 114, cDim, SF_TL);
  }
  snprintf(pb, sizeof(pb), "Влажн. %d%%", haveOutH ? outH : 0);
  sfDraw(spr, SF12, pb, 630, 168, cDim, SF_TL);
  if (ex.outHFromSensor) drawSensorDot(762, 174);
  sfFillGlassRoundRect(spr, 630, 192, 132, 8, 4, TFT_WHITE, 32, 0, 0);
  if (haveOutH) {
    int fw = constrain(outH, 0, 100) * 132 / 100;
    if (fw > 4) spr.fillRoundRect(630, 192, fw, 8, 4, RGB16(56, 189, 248));
  }

  sfFillGlassRoundRect(spr, 450, 222, 326, 70, 18, cGlass, 124, cBrdW, 40);
  drawSunArc(458, 224, 310, 66, w.hasCur ? w.cur.sunrise : 0, w.hasCur ? w.cur.sunset : 0);

  // 5) Нижняя стеклянная лента прогноза на 5 дней (крупные SF26/SF20/SF15!)
  sfFillGlassRoundRect(spr, 24, 300, 752, 160, 20, cGlass, 128, cBrdW, 42);

  if (w.dayCount > 0) {
    float allLo = 999.0f, allHi = -999.0f;
    for (int i = 0; i < w.dayCount && i < 5; i++) {
      if (w.days[i].tmin < allLo) allLo = w.days[i].tmin;
      if (w.days[i].tmax > allHi) allHi = w.days[i].tmax;
    }
    float span = (allHi - allLo) < 1.0f ? 1.0f : (allHi - allLo);
    const int colW = 736 / 5;

    for (int i = 0; i < w.dayCount && i < 5; i++) {
      const DayWx& d = w.days[i];
      int x0 = 32 + i * colW;
      int cx = x0 + colW / 2;
      if (i > 0) spr.drawFastVLine(x0, 312, 136, RGB16(46, 62, 86));

      char dl[20]; dayLabel(d.ts, dl, sizeof(dl));
      sfDrawFit(spr, dl, cx, 307, colW - 8, i == 0 ? TFT_WHITE : RGB16(215, 225, 236),
                SF_TC, SF20, SF15, SF12);

      drawVecIcon(d.icon, cx, 352, 38);

      // Крупная пара температур: ДЕНЬ (SF26) + НОЧЬ (SF20) по центру колонки
      char hiB[12], loB[12];
      fmtTemp0(d.tmax, hiB, sizeof(hiB), true);
      fmtTemp0(d.tmin, loB, sizeof(loB), true);
      SfFontId fHi = SF26, fLo = SF20;
      int gap = 8;
      int wHi = sfTextWidth(fHi, hiB);
      int wLo = sfTextWidth(fLo, loB);
      if (wHi + gap + wLo > colW - 10) {
        fHi = SF20; fLo = SF15; gap = 6;
        wHi = sfTextWidth(fHi, hiB);
        wLo = sfTextWidth(fLo, loB);
      }
      int sxT = cx - (wHi + gap + wLo) / 2;
      uint16_t hiCol = ((int)lroundf(d.tmax) < 0) ? RGB16(158, 224, 255) : TFT_WHITE;
      sfDraw(spr, fHi, hiB, sxT, 378, hiCol, SF_TL);
      sfDraw(spr, fLo, loB, sxT + wHi + gap, (fHi == SF26) ? 383 : 381, RGB16(186, 202, 222), SF_TL);

      // Градиентная полоса диапазона температур
      int bx = x0 + 12, bw = colW - 24;
      sfFillGlassRoundRect(spr, bx, 414, bw, 7, 3, TFT_WHITE, 32, 0, 0);
      int sx0 = (int)((d.tmin - allLo) / span * (float)bw);
      int sx1 = (int)((d.tmax - allLo) / span * (float)bw);
      if (sx1 - sx0 < 12) {
        sx1 = sx0 + 12;
        if (sx1 > bw) { sx1 = bw; sx0 = max(0, bw - 12); }
      }
      sfFillGradHBar(spr, bx + sx0, 414, sx1 - sx0, 7, 3, RGB16(56, 189, 248), RGB16(251, 191, 36));

      // Крупные осадки внизу колонки (SF15)
      if (d.pop > 0) {
        char popB[12];
        snprintf(popB, sizeof(popB), "%d%%", d.pop);
        int pw = sfTextWidth(SF15, popB);
        int sx = cx - (14 + pw) / 2;
        uint16_t pc = (d.pop >= 40) ? RGB16(125, 211, 252) : RGB16(168, 184, 204);
        sfIconDrop(spr, sx + 5, 439, 13, pc);
        sfDraw(spr, SF15, popB, sx + 14, 439, pc, SF_ML);
      } else {
        sfDraw(spr, SF15, "—", cx, 439, RGB16(100, 116, 139), SF_MC);
      }
    }
  }

  if (ex.footerNote && ex.footerNote[0]) {
    uint16_t fc = ex.footerErr ? RGB16(248, 113, 113)
                               : ((strstr(ex.footerNote, "T ") || strstr(ex.footerNote, "Snooze"))
                                   ? RGB16(251, 191, 36) : RGB16(148, 163, 184));
    sfDraw(spr, SF12, ex.footerNote, 26, 463, fc, SF_TL);
  }
  if (WiFi.status() == WL_CONNECTED) {
    char ipb[32]; snprintf(ipb, sizeof(ipb), "IP %s", WiFi.localIP().toString().c_str());
    sfDraw(spr, SF12, ipb, 774, 463, RGB16(134, 174, 214), SF_TR);
  }
}

// ============================================================================
// ТЕМА 2: «Метео-кабина PRO» (Dark OLED Cockpit — крупные часы 66px и 5 дней)
// ============================================================================
static void renderTheme2(const tm* t, const Weather& w, const WxThemeExtra& ex) {
  const uint16_t cBg    = RGB16(5, 7, 12);
  const uint16_t cCard  = RGB16(11, 16, 27);
  const uint16_t cBrd   = RGB16(30, 41, 59);
  const uint16_t cBrdOk = RGB16(52, 211, 153);
  const uint16_t cDim   = RGB16(148, 163, 184);
  const uint16_t cMute  = RGB16(100, 116, 139);

  spr.fillScreen(cBg);
  for (int x = 40; x < 800; x += 40) spr.drawFastVLine(x, 0, 480, RGB16(10, 17, 26));
  for (int y = 40; y < 480; y += 40) spr.drawFastHLine(0, y, 800, RGB16(10, 17, 26));

  // Шапка: ГОРОД + Дата | ● ДОМА | ● СВЕТОДЕНЬ | Крупные часы 66px
  int clkW = drawStyledClockRight(782, 6, 66, t, RGB16(20, 28, 44), 214);
  int rightLim = 782 - clkW - 10;
  if (rightLim > 588) rightLim = 588;

  int sunW = 166, sunX = rightLim - sunW;
  int homeW = 160, homeX = sunX - 8 - homeW;
  if (homeX < 218) {
    homeX = 218;
    int avail = rightLim - homeX - 8;
    homeW = avail * 48 / 100;
    sunX = homeX + homeW + 8;
    sunW = rightLim - sunX;
  }

  char cityBuf[48];
  displayCityName(cityBuf, sizeof(cityBuf), true);
  sfDrawFit(spr, cityBuf, 18, 10, homeX - 26, TFT_WHITE, SF_TL, SF26, SF20, SF15);

  if (t) {
    char db[64];
    snprintf(db, sizeof(db), "%s, %d %s", WD_FULL[t->tm_wday], t->tm_mday, MONTH_GEN[t->tm_mon]);
    sfDrawFit(spr, db, 18, 44, homeX - 24, cDim, SF_TL, SF15, SF12, SF12);
  }

  // Плитка «● ДОМА»
  spr.fillRoundRect(homeX, 8, homeW, 60, 12, RGB16(13, 19, 32));
  spr.drawRoundRect(homeX, 8, homeW, 60, 12, cBrd);
  spr.fillCircle(homeX + 12, 20, 3, RGB16(245, 158, 11));
  sfDraw(spr, SF12, "ДОМА", homeX + 20, 13, RGB16(245, 158, 11), SF_TL);
  if (ex.homeHas) {
    char b[24]; fmtTemp1(ex.homeT, b, sizeof(b), true);
    sfDrawFit(spr, b, homeX + 10, 35, homeW - 56, RGB16(248, 250, 252), SF_TL, SF26, SF20, SF15);
    if (isfinite(ex.homeH) && ex.homeH > 0) {
      snprintf(b, sizeof(b), "%d%%", (int)lroundf(ex.homeH));
      sfDraw(spr, SF15, b, homeX + homeW - 8, 41, cDim, SF_TR);
    }
  } else {
    sfDraw(spr, SF12, "нет датчика", homeX + 10, 40, cMute, SF_TL);
  }

  // Плитка «● СВЕТОДЕНЬ»
  spr.fillRoundRect(sunX, 8, sunW, 60, 12, RGB16(13, 19, 32));
  spr.drawRoundRect(sunX, 8, sunW, 60, 12, cBrd);
  spr.fillCircle(sunX + 12, 20, 3, RGB16(56, 189, 248));
  sfDraw(spr, SF12, "СВЕТОДЕНЬ", sunX + 20, 13, RGB16(56, 189, 248), SF_TL);
  if (w.hasCur && w.cur.sunrise) {
    tm a, b; localtime_r(&w.cur.sunrise, &a); localtime_r(&w.cur.sunset, &b);
    char s1[10], s2[10];
    snprintf(s1, sizeof(s1), "%02d:%02d", a.tm_hour, a.tm_min);
    snprintf(s2, sizeof(s2), "%02d:%02d", b.tm_hour, b.tm_min);
    sfIconSun(spr, sunX + 14, 48, 5, RGB16(251, 191, 36));
    sfDraw(spr, SF12, s1, sunX + 23, 48, RGB16(226, 232, 240), SF_ML);
    int midS = sunX + sunW / 2 + 4;
    sfIconMoon(spr, midS + 5, 48, 5, RGB16(147, 197, 253));
    sfDraw(spr, SF12, s2, midS + 14, 48, RGB16(226, 232, 240), SF_ML);
  } else {
    sfDraw(spr, SF12, "--:--", sunX + 12, 42, cMute, SF_TL);
  }

  spr.drawFastHLine(20, 76, 760, cBrd);

  // Эффективные показания улицы
  const bool  haveOutT = ex.outTFromSensor || w.hasCur;
  const float outT     = ex.outTFromSensor ? ex.outT : w.cur.temp;
  const bool  haveOutH = ex.outHFromSensor || w.hasCur;
  const int   outH     = ex.outHFromSensor ? (int)lroundf(ex.outH) : w.cur.humidity;
  const bool  haveOutP = ex.outPFromSensor || w.hasCur;
  const int   outP     = ex.outPFromSensor ? (int)lroundf(ex.outPMmHg) : w.cur.pressureMmHg;
  const int   pDelta   = haveOutP ? pressureDelta3h(outP) : 0;

  // Левая карточка: текущая улица + бейдж источника
  spr.fillRoundRect(20, 84, 232, 228, 16, cCard);
  spr.drawRoundRect(20, 84, 232, 228, 16, ex.outTFromSensor ? cBrdOk : cBrd);
  drawSourceBadge(32, 92, ex.outTFromSensor, ex.outSourceLabel);
  drawVecIcon(w.hasCur ? w.cur.icon : "03d", 136, 150, 60);

  if (haveOutT) {
    char tb[20]; fmtTemp1(outT, tb, sizeof(tb), true);
    sfDrawFit(spr, tb, 136, 186, 214, outT < 0.0f ? RGB16(125, 211, 252) : TFT_WHITE,
              SF_TC, SF68, SF34, SF26);
  } else {
    sfDraw(spr, SF68, "--°", 136, 186, cDim, SF_TC);
  }

  char desc[64] = "Нет данных";
  if (w.hasCur && w.cur.desc[0]) { strlcpy(desc, w.cur.desc, sizeof(desc)); capitalizeRu(desc); }
  sfDrawFit(spr, desc, 136, 250, 212, RGB16(251, 191, 36), SF_TC, SF15, SF12, SF12);

  char fl[48];
  char fs[12]; fmtTemp1(w.hasCur ? w.cur.feels : 0.0f, fs, sizeof(fs), true);
  snprintf(fl, sizeof(fl), "Ощущ. %s · Вл. %d%%", fs, haveOutH ? outH : 0);
  sfDraw(spr, SF12, fl, 136, 280, cDim, SF_TC);
  if (ex.outHFromSensor) drawSensorDot(238, 286);

  // Центр: 24-часовой МЕТЕОГРАФ (температура + заливка + столбики осадков с %)
  spr.fillRoundRect(264, 84, 336, 228, 16, cCard);
  spr.drawRoundRect(264, 84, 336, 228, 16, cBrd);
  sfDrawFit(spr, "МЕТЕОГРАФ 24 Ч (T° И ОСАДКИ %)", 278, 92, 312, RGB16(56, 189, 248), SF_TL, SF12, SF12, SF12);

  const int gx = 282, gy = 122, gw = 300, gh = 144;
  for (int i = 0; i <= 3; i++) spr.drawFastHLine(gx, gy + i * gh / 3, gw, RGB16(22, 32, 48));

  if (w.hourCount >= 2) {
    float lo = 999.0f, hi = -999.0f;
    for (int i = 0; i < w.hourCount; i++) {
      if (w.hours[i].temp < lo) lo = w.hours[i].temp;
      if (w.hours[i].temp > hi) hi = w.hours[i].temp;
    }
    lo -= 1.0f; hi += 1.0f;
    float span = (hi - lo) < 2.0f ? 2.0f : (hi - lo);
    const int n = w.hourCount > 8 ? 8 : w.hourCount;

    for (int i = 0; i < n; i++) {
      int x = gx + i * gw / (n - 1);
      int p = constrain(w.hours[i].pop, 0, 100);
      int bh = p * 54 / 100;
      if (bh > 2) {
        sfFillGlassRoundRect(spr, x - 10, gy + gh - bh, 20, bh, 4, RGB16(56, 189, 248), 64, 0, 0);
        if (p >= 20) {
          char pb[8]; snprintf(pb, sizeof(pb), "%d%%", p);
          sfDraw(spr, SF12, pb, x, gy + gh - bh - 13, RGB16(125, 211, 252), SF_TC);
        }
      }
    }

    int xs[8], ys[8];
    for (int i = 0; i < n; i++) {
      xs[i] = gx + i * gw / (n - 1);
      ys[i] = gy + gh - 22 - (int)((w.hours[i].temp - lo) / span * (float)(gh - 42));
    }
    sfFillAreaUnderCurve(spr, xs, ys, n, gy + gh, RGB16(251, 191, 36), 80);

    const uint16_t cLine = RGB16(251, 191, 36);
    for (int i = 1; i < n; i++) {
      spr.drawLine(xs[i - 1], ys[i - 1] - 1, xs[i], ys[i] - 1, cLine);
      spr.drawLine(xs[i - 1], ys[i - 1],     xs[i], ys[i],     cLine);
      spr.drawLine(xs[i - 1], ys[i - 1] + 1, xs[i], ys[i] + 1, cLine);
    }

    for (int i = 0; i < n; i++) {
      spr.fillCircle(xs[i], ys[i], 3, TFT_WHITE);
      char tb[10]; fmtTemp0(w.hours[i].temp, tb, sizeof(tb), true);
      sfDraw(spr, SF12, tb, xs[i], ys[i] - 16, RGB16(254, 240, 138), SF_TC);

      tm lt; localtime_r(&w.hours[i].ts, &lt);
      char hb[8]; snprintf(hb, sizeof(hb), "%02dч", lt.tm_hour);
      sfDraw(spr, SF12, hb, xs[i], gy + gh + 8, cMute, SF_TC);
    }
  } else {
    sfDraw(spr, SF15, "Ожидание прогноза...", gx + gw / 2, gy + gh / 2, cDim, SF_MC);
  }

  // Правая колонка: Компас + Барометр
  spr.fillRoundRect(612, 84, 168, 122, 16, cCard);
  spr.drawRoundRect(612, 84, 168, 122, 16, cBrd);
  drawCompass(696, 146, 46, w.hasCur ? w.cur.windDeg : 0, w.hasCur ? w.cur.wind : 0.0f);

  spr.fillRoundRect(612, 214, 168, 98, 16, cCard);
  spr.drawRoundRect(612, 214, 168, 98, 16, ex.outPFromSensor ? cBrdOk : cBrd);
  sfDraw(spr, SF12, "БАРОМЕТР", 626, 222, cMute, SF_TL);
  if (ex.outPFromSensor) drawSensorDot(764, 228);
  if (haveOutP) {
    char pb[32]; snprintf(pb, sizeof(pb), "%d", outP);
    int nw = sfDraw(spr, SF26, pb, 624, 242, TFT_WHITE, SF_TL);
    sfDraw(spr, SF12, "мм рт.ст.", 624 + nw + 5, 252, cDim, SF_TL);
    if (pDelta > 0)      snprintf(pb, sizeof(pb), "▲ растёт +%d мм", pDelta);
    else if (pDelta < 0) snprintf(pb, sizeof(pb), "▼ падает %d мм", pDelta);
    else                 strlcpy(pb, "• стабильно", sizeof(pb));
    uint16_t dc = (pDelta > 0) ? RGB16(52, 211, 153) : (pDelta < 0 ? RGB16(248, 113, 113) : cDim);
    sfDraw(spr, SF12, pb, 624, 282, dc, SF_TL);
  }

  // Низ: 5 карточек прогноза (крупные SF26/SF20/SF15!)
  const int cw = (760 - 4 * 10) / 5;
  for (int i = 0; i < w.dayCount && i < 5; i++) {
    const DayWx& d = w.days[i];
    int x = 20 + i * (cw + 10);
    int cx = x + cw / 2;
    spr.fillRoundRect(x, 320, cw, 138, 14, i == 0 ? RGB16(17, 26, 46) : cCard);
    spr.drawRoundRect(x, 320, cw, 138, 14, i == 0 ? RGB16(56, 189, 248) : cBrd);

    char dl[20]; dayLabel(d.ts, dl, sizeof(dl));
    sfDrawFit(spr, dl, cx, 326, cw - 8, i == 0 ? TFT_WHITE : RGB16(210, 220, 232),
              SF_TC, SF20, SF15, SF12);
    drawVecIcon(d.icon, cx, 368, 36);

    char hiB[12], loB[12];
    fmtTemp0(d.tmax, hiB, sizeof(hiB), true);
    fmtTemp0(d.tmin, loB, sizeof(loB), true);
    SfFontId fHi = SF26, fLo = SF20;
    int gap = 7;
    int wHi = sfTextWidth(fHi, hiB);
    int wLo = sfTextWidth(fLo, loB);
    if (wHi + gap + wLo > cw - 10) {
      fHi = SF20; fLo = SF15; gap = 5;
      wHi = sfTextWidth(fHi, hiB);
      wLo = sfTextWidth(fLo, loB);
    }
    int sxT = cx - (wHi + gap + wLo) / 2;
    uint16_t hiCol = ((int)lroundf(d.tmax) < 0) ? RGB16(125, 211, 252) : TFT_WHITE;
    sfDraw(spr, fHi, hiB, sxT, 392, hiCol, SF_TL);
    sfDraw(spr, fLo, loB, sxT + wHi + gap, (fHi == SF26) ? 397 : 395, RGB16(176, 192, 212), SF_TL);

    if (d.pop > 0) {
      char popB[12]; snprintf(popB, sizeof(popB), "%d%%", d.pop);
      int pw = sfTextWidth(SF15, popB);
      int sx = cx - (14 + pw) / 2;
      uint16_t pc = (d.pop >= 40) ? RGB16(56, 189, 248) : cDim;
      sfIconDrop(spr, sx + 5, 439, 13, pc);
      sfDraw(spr, SF15, popB, sx + 14, 439, pc, SF_ML);
    } else {
      sfDraw(spr, SF15, "—", cx, 439, RGB16(71, 85, 105), SF_MC);
    }
  }

  if (ex.footerNote && ex.footerNote[0]) {
    uint16_t fc = ex.footerErr ? RGB16(248, 113, 113) : cMute;
    sfDraw(spr, SF12, ex.footerNote, 24, 463, fc, SF_TL);
  }
  if (WiFi.status() == WL_CONNECTED) {
    char ipb[32]; snprintf(ipb, sizeof(ipb), "IP %s", WiFi.localIP().toString().c_str());
    sfDraw(spr, SF12, ipb, 776, 463, RGB16(134, 174, 214), SF_TR);
  }
}

// ============================================================================
// ТЕМА 3: «Скандинавская открытка» (крупные часы 70px и крупный прогноз 5 дней)
// ============================================================================
static void renderTheme3(const tm* t, const Weather& w, const WxThemeExtra& ex) {
  const int split = 452;
  SceneKind sk = w.hasCur ? iconToScene(w.cur.icon) : SK_CLOUD;
  uint16_t cTop, cMid, cBot, cAcc;
  skyColors(sk, cTop, cMid, cBot, cAcc);

  // Левая живая сцена: плавный вертикальный dither-градиент + частицы
  sfFillGradient(spr, 0, 0, split, 480, cTop, cMid, cBot, false);
  drawSkyParticles(sk, split, 480);

  // Двухслойный полупрозрачный силуэт холмов внизу сцены
  spr.setClipRect(0, 0, split, 480);
  sfFillAlphaEllipse(spr, 112, 456, 225, 92, RGB16(7, 12, 24), 118);
  sfFillAlphaEllipse(spr, 360, 462, 215, 96, RGB16(7, 12, 24), 118);
  sfFillAlphaEllipse(spr, 175, 482, 285, 76, RGB16(5, 9, 18), 192);
  sfFillAlphaEllipse(spr, 396, 484, 210, 74, RGB16(5, 9, 18), 192);
  sfFillGlassRoundRect(spr, 0, 434, split, 46, 0, RGB16(5, 9, 18), 185, 0, 0);
  spr.clearClipRect();

  // Крупные часы 70px (все 7 шрифтов) справа в шапке сцены + город и дата слева без наезда
  int clkW = drawStyledClockRight(split - 16, 14, 70, t, RGB16(28, 42, 64), 210);
  int cityMaxW = (split - 16 - clkW) - 34;
  if (cityMaxW < 150) cityMaxW = 150;

  char cityBuf[48];
  displayCityName(cityBuf, sizeof(cityBuf), false);
  sfDrawFit(spr, cityBuf, 22, 16, cityMaxW, TFT_WHITE, SF_TL, SF26, SF20, SF15);
  if (t) {
    char db[64];
    snprintf(db, sizeof(db), "%s, %d %s", WD_FULL[t->tm_wday], t->tm_mday, MONTH_GEN[t->tm_mon]);
    sfDrawFit(spr, db, 22, 52, cityMaxW + 8, RGB16(226, 232, 240), SF_TL, SF15, SF12, SF12);
  }

  // Эффективные показания улицы
  const bool  haveOutT = ex.outTFromSensor || w.hasCur;
  const float outT     = ex.outTFromSensor ? ex.outT : w.cur.temp;
  const bool  haveOutH = ex.outHFromSensor || w.hasCur;
  const int   outH     = ex.outHFromSensor ? (int)lroundf(ex.outH) : w.cur.humidity;
  const bool  haveOutP = ex.outPFromSensor || w.hasCur;
  const int   outP     = ex.outPFromSensor ? (int)lroundf(ex.outPMmHg) : w.cur.pressureMmHg;
  const int   pDelta   = haveOutP ? pressureDelta3h(outP) : 0;

  // Иконка + бейдж «● ДАТЧИК» / «☁ ИНТЕРНЕТ» + ГИГАНТСКАЯ ТЕМПЕРАТУРА (110px)
  drawVecIcon(w.hasCur ? w.cur.icon : "03d", 78, 158, 72);
  drawSourceBadge(138, 146, ex.outTFromSensor, ex.outSourceLabel);

  if (haveOutT) {
    char tb[20]; fmtTemp1(outT, tb, sizeof(tb), true);
    sfDrawFit(spr, tb, 24, 212, split - 38, outT < 0.0f ? RGB16(186, 230, 253) : TFT_WHITE,
              SF_TL, SF96, SF68, SF34);
  } else {
    sfDraw(spr, SF96, "--°", 24, 212, RGB16(148, 163, 184), SF_TL);
  }

  char desc[64] = "Нет данных";
  if (w.hasCur && w.cur.desc[0]) { strlcpy(desc, w.cur.desc, sizeof(desc)); capitalizeRu(desc); }
  sfDrawFit(spr, desc, 26, 322, split - 44, cAcc, SF_TL, SF26, SF20, SF15);

  // Нижняя строка открытки: Ощущается · ☀ Восход · ☾ Закат (или активный таймер/ошибка)
  const int fy = 450;
  if (ex.footerNote && ex.footerNote[0] && (ex.footerErr || strstr(ex.footerNote, "T ") || strstr(ex.footerNote, "Snooze"))) {
    sfDraw(spr, SF15, ex.footerNote, 22, fy, ex.footerErr ? RGB16(248, 113, 113) : RGB16(251, 191, 36), SF_ML);
  } else if (w.hasCur) {
    char fs[12], f1[40];
    fmtTemp1(w.cur.feels, fs, sizeof(fs), true);
    snprintf(f1, sizeof(f1), "Ощущ. %s", fs);
    int curX = 22;
    curX += sfDraw(spr, SF15, f1, curX, fy, RGB16(226, 232, 240), SF_ML);
    if (w.cur.sunrise && w.cur.sunset) {
      tm a, b; localtime_r(&w.cur.sunrise, &a); localtime_r(&w.cur.sunset, &b);
      char s1[10], s2[10];
      snprintf(s1, sizeof(s1), "%02d:%02d", a.tm_hour, a.tm_min);
      snprintf(s2, sizeof(s2), "%02d:%02d", b.tm_hour, b.tm_min);
      curX += sfDraw(spr, SF15, " · ", curX, fy, RGB16(148, 163, 184), SF_ML);
      sfIconSun(spr, curX + 5, fy, 5, RGB16(251, 191, 36));
      curX += 15;
      curX += sfDraw(spr, SF15, s1, curX, fy, RGB16(226, 232, 240), SF_ML);
      curX += sfDraw(spr, SF15, " · ", curX, fy, RGB16(148, 163, 184), SF_ML);
      sfIconMoon(spr, curX + 5, fy, 5, RGB16(147, 197, 253));
      curX += 15;
      sfDraw(spr, SF15, s2, curX, fy, RGB16(226, 232, 240), SF_ML);
    }
  }

  // Правая тёмная колонка (#090E1A)
  const uint16_t cPanel = RGB16(9, 14, 26);
  const uint16_t cCard  = RGB16(17, 24, 39);
  const uint16_t cBrd   = RGB16(36, 48, 68);
  const uint16_t cDim   = RGB16(148, 163, 184);
  const uint16_t cMute  = RGB16(100, 116, 139);

  spr.fillRect(split, 0, 800 - split, 480, cPanel);
  spr.drawFastVLine(split, 0, 480, RGB16(36, 50, 72));

  const int rx = split + 14, rw = 800 - split - 28;  // rx=466, rw=320

  // 1) Микроклимат дома
  spr.fillRoundRect(rx, 12, rw, 68, 16, RGB16(17, 26, 45));
  spr.drawRoundRect(rx, 12, rw, 68, 16, RGB16(110, 88, 32));
  sfDraw(spr, SF12, "МИКРОКЛИМАТ ДОМА", rx + 12, 18, RGB16(251, 191, 36), SF_TL);
  if (ex.homeHas) {
    char b[24];
    fmtTemp1(ex.homeT, b, sizeof(b), false);
    strlcat(b, "°C", sizeof(b));
    sfDraw(spr, SF26, b, rx + 12, 42, TFT_WHITE, SF_TL);
    if (isfinite(ex.homeH) && ex.homeH > 0) {
      snprintf(b, sizeof(b), "%d%%", (int)lroundf(ex.homeH));
      sfDraw(spr, SF20, b, rx + rw - 12, 46, RGB16(125, 211, 252), SF_TR);
    }
  } else {
    sfDraw(spr, SF20, "нет датчика", rx + 12, 44, cMute, SF_TL);
  }

  // 2) Сетка 2×2 метрик
  const int mw = (rw - 10) / 2, mh = 62;
  struct MCell { const char* k; char v[20]; char sub[28]; uint16_t subCol; bool sens; };
  MCell mc[4];
  mc[0] = {"ВЕТЕР", "", "", RGB16(56, 189, 248), false};
  snprintf(mc[0].v, sizeof(mc[0].v), "%.1f м/с", w.hasCur ? (double)w.cur.wind : 0.0);
  snprintf(mc[0].sub, sizeof(mc[0].sub), "%s", w.hasCur ? WIND_DIR[((w.cur.windDeg + 22) / 45) % 8] : "—");

  mc[1] = {"ДАВЛЕНИЕ", "", "", pDelta >= 0 ? RGB16(52, 211, 153) : RGB16(248, 113, 113), ex.outPFromSensor};
  if (haveOutP) snprintf(mc[1].v, sizeof(mc[1].v), "%d мм", outP); else strlcpy(mc[1].v, "--", sizeof(mc[1].v));
  if (pDelta > 0)      snprintf(mc[1].sub, sizeof(mc[1].sub), "↗ +%d мм", pDelta);
  else if (pDelta < 0) snprintf(mc[1].sub, sizeof(mc[1].sub), "↘ %d мм", pDelta);
  else                 { strlcpy(mc[1].sub, "стабильно", sizeof(mc[1].sub)); mc[1].subCol = cDim; }

  mc[2] = {"ВЛАЖНОСТЬ", "", "", RGB16(96, 165, 250), ex.outHFromSensor};
  if (haveOutH) snprintf(mc[2].v, sizeof(mc[2].v), "%d%%", outH); else strlcpy(mc[2].v, "--", sizeof(mc[2].v));
  if (haveOutT && haveOutH) {
    char ds[12]; fmtTemp1(calcDewPoint(outT, (float)outH), ds, sizeof(ds), true);
    snprintf(mc[2].sub, sizeof(mc[2].sub), "роса %s", ds);
  } else strlcpy(mc[2].sub, "—", sizeof(mc[2].sub));

  mc[3] = {"ОСАДКИ", "", "", RGB16(192, 132, 252), false};
  snprintf(mc[3].v, sizeof(mc[3].v), "%d%%", w.popNow);
  strlcpy(mc[3].sub, w.popNow >= 60 ? "возьмите зонт" : (w.popNow >= 30 ? "возможны" : "сухо"), sizeof(mc[3].sub));

  for (int i = 0; i < 4; i++) {
    int col = i % 2, row = i / 2;
    int cx = rx + col * (mw + 10), cy = 88 + row * (mh + 8);
    spr.fillRoundRect(cx, cy, mw, mh, 12, cCard);
    spr.drawRoundRect(cx, cy, mw, mh, 12, mc[i].sens ? RGB16(52, 211, 153) : cBrd);
    sfDraw(spr, SF12, mc[i].k, cx + 10, cy + 5, cMute, SF_TL);
    if (mc[i].sens) drawSensorDot(cx + mw - 12, cy + 12);
    sfDrawFit(spr, mc[i].v, cx + 10, cy + 22, mw - 16, TFT_WHITE, SF_TL, SF20, SF15, SF12);
    sfDrawFit(spr, mc[i].sub, cx + 10, cy + 44, mw - 16, mc[i].subCol, SF_TL, SF12, SF12, SF12);
  }

  // 3) Крупный вертикальный список прогноза на 5 дней (MIN=SF20, MAX=SF26!)
  spr.fillRoundRect(rx, 228, rw, 242, 16, cCard);
  spr.drawRoundRect(rx, 228, rw, 242, 16, cBrd);
  sfDraw(spr, SF12, "ПРОГНОЗ НА 5 ДНЕЙ", rx + 12, 236, cMute, SF_TL);

  if (w.dayCount > 0) {
    float allLo = 999.0f, allHi = -999.0f;
    for (int i = 0; i < w.dayCount && i < 5; i++) {
      if (w.days[i].tmin < allLo) allLo = w.days[i].tmin;
      if (w.days[i].tmax > allHi) allHi = w.days[i].tmax;
    }
    float span = (allHi - allLo) < 1.0f ? 1.0f : (allHi - allLo);

    for (int i = 0; i < w.dayCount && i < 5; i++) {
      const DayWx& d = w.days[i];
      int ry = 258 + i * 41;
      if (i > 0) spr.drawFastHLine(rx + 10, ry - 2, rw - 20, RGB16(28, 40, 58));

      char dl[20]; dayLabel(d.ts, dl, sizeof(dl));
      sfDrawFit(spr, dl, rx + 10, ry + 19, 88, i == 0 ? TFT_WHITE : RGB16(215, 225, 236), SF_ML, SF15, SF12, SF12);

      drawVecIcon(d.icon, rx + 112, ry + 19, 26);

      char loB[10], hiB[10];
      fmtTemp0(d.tmin, loB, sizeof(loB), true);
      fmtTemp0(d.tmax, hiB, sizeof(hiB), true);
      sfDrawFit(spr, loB, rx + 186, ry + 19, 54, RGB16(182, 198, 218), SF_MR, SF20, SF15, SF12);

      int bx = rx + 194, bw = 48;
      sfFillGlassRoundRect(spr, bx, ry + 16, bw, 7, 3, TFT_WHITE, 32, 0, 0);
      int sx0 = (int)((d.tmin - allLo) / span * (float)bw);
      int sx1 = (int)((d.tmax - allLo) / span * (float)bw);
      if (sx1 - sx0 < 10) {
        sx1 = sx0 + 10;
        if (sx1 > bw) { sx1 = bw; sx0 = max(0, bw - 10); }
      }
      sfFillGradHBar(spr, bx + sx0, ry + 16, sx1 - sx0, 7, 3, RGB16(56, 189, 248), RGB16(251, 191, 36));

      uint16_t hiCol = ((int)lroundf(d.tmax) < 0) ? RGB16(158, 224, 255) : TFT_WHITE;
      sfDrawFit(spr, hiB, rx + rw - 8, ry + 19, 66, hiCol, SF_MR, SF26, SF20, SF15);
    }
  }
  if (WiFi.status() == WL_CONNECTED) {
    char ipb[32]; snprintf(ipb, sizeof(ipb), "IP %s", WiFi.localIP().toString().c_str());
    sfDraw(spr, SF12, ipb, 780, 460, RGB16(134, 174, 214), SF_TR);
  }
}

// ============================================================================
// ТЕМА 4: «Умный дашборд» — Часы + Погода + Дом/Улица + 2 кнопки HA + Дела/Дата
// ============================================================================
static void renderTheme4(const tm* t, const Weather& w, const WxThemeExtra& ex) {
  const uint16_t cBg   = RGB16(6, 9, 16);
  const uint16_t cCard = RGB16(15, 22, 36);
  const uint16_t cBrd  = RGB16(36, 48, 68);
  const uint16_t cDim  = RGB16(148, 163, 184);
  const uint16_t cMute = RGB16(100, 116, 139);
  const uint16_t cCyan = RGB16(56, 189, 248);
  const uint16_t cGold = RGB16(251, 191, 36);
  const uint16_t cOk   = RGB16(52, 211, 153);

  spr.fillScreen(cBg);

  // Шапка (совместима со штатными тач-зонами: город, шестерёнка, часы)
  char cityBuf[48];
  displayCityName(cityBuf, sizeof(cityBuf), false);
  sfDrawFit(spr, cityBuf, 20, 14, 240, TFT_WHITE, SF_TL, SF26, SF20, SF15);
  if (t) {
    char db[56];
    snprintf(db, sizeof(db), "%s, %d %s", WD_FULL[t->tm_wday], t->tm_mday, MONTH_GEN[t->tm_mon]);
    sfDrawFit(spr, db, 20, 48, 300, cDim, SF_TL, SF15, SF12, SF12);
  }
  // Бейдж воздуха AQI в центре шапки
  AirData air; extraGetAir(air);
  if (air.hasOut) {
    uint16_t ac = air.aqi <= 40 ? cOk : (air.aqi <= 60 ? cGold : RGB16(248, 113, 113));
    char ab[24]; snprintf(ab, sizeof(ab), "AQI %d", air.aqi);
    sfFillGlassRoundRect(spr, 336, 20, 84, 30, 15, ac, 42, ac, 160);
    sfDraw(spr, SF12, ab, 378, 35, TFT_WHITE, SF_MC);
  }
  // Кнопка настроек (x=556..604, y<96)
  spr.fillRoundRect(560, 18, 38, 36, 10, cCard);
  spr.drawRoundRect(560, 18, 38, 36, 10, cBrd);
  spr.drawCircle(579, 36, 8, cDim);
  spr.fillCircle(579, 36, 3, cBg);
  // Часы справа (66px — для перекидных цифр SF68!)
  drawStyledClockRight(782, 8, 66, t, RGB16(24, 34, 52), 205);
  spr.drawFastHLine(20, 80, 760, cBrd);

  // Карточка 1 (верх-лево): Погода + Дом + Совет (x=20..404, y=90..268)
  const bool  haveOutT = ex.outTFromSensor || w.hasCur;
  const float outT     = ex.outTFromSensor ? ex.outT : w.cur.temp;
  const int   outP     = ex.outPFromSensor ? (int)lroundf(ex.outPMmHg) : w.cur.pressureMmHg;
  spr.fillRoundRect(20, 90, 384, 178, 16, cCard);
  spr.drawRoundRect(20, 90, 384, 178, 16, ex.outTFromSensor ? cOk : cBrd);
  sfDraw(spr, SF12, ex.outTFromSensor ? "УЛИЦА · ДАТЧИК" : "УЛИЦА · ПОГОДА", 34, 100, cCyan, SF_TL);
  if (ex.homeHas) {
    char hb[32];
    if (isfinite(ex.homeH) && ex.homeH > 0) snprintf(hb, sizeof(hb), "Дом %+.1f° · %d%%", (double)ex.homeT, (int)lroundf(ex.homeH));
    else snprintf(hb, sizeof(hb), "Дом %+.1f°", (double)ex.homeT);
    sfDraw(spr, SF12, hb, 390, 100, cGold, SF_TR);
  }
  if (w.hasCur) drawVecIcon(w.cur.icon, 76, 162, 62);
  if (haveOutT) {
    char tb[16]; fmtTemp1(outT, tb, sizeof(tb), true);
    sfDraw(spr, SF68, tb, 134, 124, outT < 0.0f ? RGB16(125, 211, 252) : TFT_WHITE, SF_TL);
  } else {
    sfDraw(spr, SF34, "--.-°", 134, 138, cMute, SF_TL);
  }
  if (w.hasCur) {
    char sb[64];
    snprintf(sb, sizeof(sb), "%s · %d мм · %.0f м/с", w.cur.desc, outP, (double)w.cur.wind);
    sfDrawFit(spr, sb, 34, 208, 356, cDim, SF_TL, SF15, SF12, SF12);
    char adv[128]; weatherAdviceRu(w, outT, w.cur.humidity, adv, sizeof(adv));
    spr.setClipRect(30, 234, 364, 28);
    sfDrawFit(spr, adv, 34, 238, 356, cGold, SF_TL, SF12, SF12, SF12);
    spr.clearClipRect();
  }

  // Карточка 2 (верх-право): 2 интерактивные кнопки Умного дома + 2 комнаты (x=416..780, y=90..268)
  spr.fillRoundRect(416, 90, 364, 178, 16, cCard);
  spr.drawRoundRect(416, 90, 364, 178, 16, cBrd);
  sfDraw(spr, SF12, "УМНЫЙ ДОМ (ТАП) И КОМНАТЫ", 430, 100, cGold, SF_TL);

  for (int i = 0; i < 2; i++) {
    SmartBtn b;
    smartGetBtn(i, b);
    int bx = 428 + i * 174;
    uint16_t acc = rgb24(b.color);
    spr.fillRoundRect(bx, 122, 164, 62, 12, b.stateOn ? RGB16(20, 40, 62) : RGB16(22, 32, 50));
    spr.drawRoundRect(bx, 122, 164, 62, 12, b.stateOn ? acc : cBrd);
    spr.fillRoundRect(bx + 12, 128, 38, 4, 2, acc);
    spr.fillCircle(bx + 148, 134, 4, b.stateOn ? cOk : cMute);
    sfDrawFit(spr, b.label[0] ? b.label : "Кнопка", bx + 82, 155, 146, TFT_WHITE, SF_MC, SF20, SF15, SF12);
  }
  // 2 мини-карточки комнатных датчиков Wi-Fi
  int wCnt = wsensorsCount(), shown = 0;
  for (int i = 0; i < wCnt && shown < 2; i++) {
    String k, lbl;
    if (!wsensorsInfo(i, k, lbl)) continue;
    float rt = NAN, rh = NAN, rp = NAN; uint32_t age = 0;
    if (!wsensorsValues(i, rt, rh, rp, age) || !isfinite(rt)) continue;
    int rx = 428 + shown * 174;
    spr.fillRoundRect(rx, 194, 164, 62, 12, RGB16(10, 16, 28));
    spr.drawRoundRect(rx, 194, 164, 62, 12, cBrd);
    sfDrawFit(spr, lbl.length() ? lbl.c_str() : k.c_str(), rx + 10, 200, 144, cDim, SF_TL, SF12, SF12, SF12);
    char rb[28];
    if (isfinite(rh) && rh > 0) snprintf(rb, sizeof(rb), "%+.1f°  %d%%", (double)rt, (int)lroundf(rh));
    else                        snprintf(rb, sizeof(rb), "%+.1f°C", (double)rt);
    sfDrawFit(spr, rb, rx + 10, 224, 144, TFT_WHITE, SF_TL, SF20, SF15, SF12);
    shown++;
  }
  if (shown == 0) {
    sfDraw(spr, SF12, "Настройте Wi-Fi датчики в /settings/sensors", 598, 224, cMute, SF_MC);
  }

  // Карточка 3 (низ-лево): Прогноз на 3 дня (x=20..404, y=280..448)
  spr.fillRoundRect(20, 280, 384, 168, 16, cCard);
  spr.drawRoundRect(20, 280, 384, 168, 16, cBrd);
  sfDraw(spr, SF12, "ПРОГНОЗ НА 3 ДНЯ", 34, 290, cCyan, SF_TL);
  for (int i = 0; i < w.dayCount && i < 3; i++) {
    int dx = 32 + i * 122;
    int cx = dx + 56;
    spr.fillRoundRect(dx, 312, 114, 124, 12, RGB16(10, 16, 28));
    char dl[20]; dayLabel(w.days[i].ts, dl, sizeof(dl));
    sfDrawFit(spr, dl, cx, 318, 104, i == 0 ? TFT_WHITE : cDim, SF_TC, SF15, SF12, SF12);
    drawVecIcon(w.days[i].icon, cx, 356, 32);
    char hi[10], lo[10]; fmtTemp0(w.days[i].tmax, hi, sizeof(hi)); fmtTemp0(w.days[i].tmin, lo, sizeof(lo));
    char rng[24]; snprintf(rng, sizeof(rng), "%s / %s", hi, lo);
    sfDrawFit(spr, rng, cx, 388, 106, TFT_WHITE, SF_TC, SF20, SF15, SF12);
    if (w.days[i].pop > 0) {
      char pb[12]; snprintf(pb, sizeof(pb), "%d%%", w.days[i].pop);
      sfDraw(spr, SF12, pb, cx, 416, w.days[i].pop >= 40 ? cCyan : cMute, SF_TC);
    }
  }

  // Карточка 4 (низ-право): Дела / Закреплённая заметка / События (x=416..780, y=280..448)
  spr.fillRoundRect(416, 280, 364, 168, 16, cCard);
  spr.drawRoundRect(416, 280, 364, 168, 16, cBrd);
  sfDraw(spr, SF12, "ДЕЛА И ЗАМЕТКИ", 430, 290, cOk, SF_TL);
  char pin[96]; extraGetPinnedNote(pin, sizeof(pin));
  int ly = 314;
  if (pin[0]) {
    spr.fillRoundRect(428, ly, 340, 28, 8, RGB16(38, 30, 12));
    spr.drawRoundRect(428, ly, 340, 28, 8, cGold);
    sfDrawFit(spr, pin, 438, ly + 14, 320, cGold, SF_ML, SF15, SF12, SF12);
    ly += 34;
  }
  int shownT = 0;
  for (int i = 0; i < V3_TODO_MAX && ly < 428; i++) {
    TodoItem it;
    if (!extraTodoGet(i, it) || it.done) continue;
    spr.drawRoundRect(430, ly + 2, 16, 16, 4, cCyan);
    sfDrawFit(spr, it.text, 454, ly + 10, 314, TFT_WHITE, SF_ML, SF15, SF12, SF12);
    ly += 28;
    shownT++;
  }
  if (shownT == 0 && !pin[0]) {
    sfDraw(spr, SF15, "Все дела выполнены!", 598, 366, cOk, SF_MC);
    sfDraw(spr, SF12, "Добавьте через /todo или дашборд", 598, 396, cMute, SF_MC);
  }

  // Подвал + IP-адрес справа
  const char* foot = (ex.footerNote && ex.footerNote[0]) ? ex.footerNote : "Свайп влево/вправо — экраны  •  вверх/вниз — темы";
  sfDraw(spr, SF12, foot, 24, 458, ex.footerErr ? RGB16(248, 113, 113) : cMute, SF_TL);
  if (WiFi.status() == WL_CONNECTED) {
    char ipb[32]; snprintf(ipb, sizeof(ipb), "IP %s", WiFi.localIP().toString().c_str());
    sfDraw(spr, SF12, ipb, 776, 458, RGB16(134, 174, 214), SF_TR);
  }
}

bool uiWxThemeTouch(int x, int y) {
  // Кнопка «Прочитано» на активном семейном стикере из Telegram (на любой теме 1..4)
  V4Sticker stk; v4StickerGet(stk);
  if (stk.active && stk.text[0] && y >= 426 && y <= 478 && x >= 610 && x <= 786) {
    v4StickerAck();
    forceRedraw = true;
    return true;
  }
  if (g_weatherTheme != 4) return false;
  // 2 кнопки Умного дома на Теме 4: y=122..184, x=428..592 и 602..766
  if (y >= 118 && y <= 188) {
    if (x >= 424 && x <= 596) { smartPressBtn(0); forceRedraw = true; return true; }
    if (x >= 598 && x <= 770) { smartPressBtn(1); forceRedraw = true; return true; }
  }
  return false;
}

void uiWxThemeOpen() {
  initParticles();
  if (!sprReady) {
    spr.setPsram(true);
    spr.setColorDepth(16);
    sprReady = spr.createSprite(800, 480) != nullptr;
  }
  forceRedraw = true;
  lastRenderSig = 0;
}

void uiWxThemeClose() {
  if (sprReady) {
    spr.deleteSprite();
    sprReady = false;
  }
}

void uiWxThemeInvalidate() {
  forceRedraw = true;
}

void uiWxThemeTick(const tm* t, const Weather& w, const WxThemeExtra& ex) {
  if (!sprReady) uiWxThemeOpen();
  if (!sprReady) return;

  // Живая плавная анимация неба, иконок и компаса (~4 FPS) через diff-вывод gfxPushSpriteDiff:
  // неизменившиеся часы и статичные карточки вообще не переписываются — никакого мерцания!
  static uint32_t lastAnimMs = 0;
  const uint32_t nowMs = millis();
  const uint32_t sig = calcThemeSig(t, w, ex);
  const bool dataChanged = forceRedraw || (sig != lastRenderSig);
  const bool animDue = !dataChanged && !isAudioPlaying() && ((uint32_t)(nowMs - lastAnimMs) >= 260UL);
  if (!dataChanged && !animDue) return;

  lastAnimMs = nowMs;
  animT += 0.28f;
  if (animT > 10000.0f) animT -= 10000.0f;
  lastRenderSig = sig;
  forceRedraw = false;

  if (g_weatherTheme == 1)      renderTheme1(t, w, ex);
  else if (g_weatherTheme == 2) renderTheme2(t, w, ex);
  else if (g_weatherTheme == 3) renderTheme3(t, w, ex);
  else                          renderTheme4(t, w, ex);

  // Семейный стикер из Telegram (приоритетнее обычной заметки, с кнопкой «Прочитано»)
  V4Sticker stk; v4StickerGet(stk);
  if (stk.active && stk.text[0]) {
    spr.fillRoundRect(20, 430, 760, 42, 12, RGB16(54, 40, 10));
    spr.drawRoundRect(20, 430, 760, 42, 12, RGB16(251, 191, 36));
    char sb[180];
    if (stk.timeStr[0]) snprintf(sb, sizeof(sb), "%s (%s): %s", stk.sender[0] ? stk.sender : "Стикер", stk.timeStr, stk.text);
    else                snprintf(sb, sizeof(sb), "%s: %s", stk.sender[0] ? stk.sender : "Стикер", stk.text);
    sfDrawFit(spr, sb, 34, 451, 580, RGB16(254, 243, 199), SF_ML, SF15, SF15, SF12);
    spr.fillRoundRect(622, 436, 148, 30, 10, RGB16(52, 211, 153));
    sfIconCheck(spr, 634, 445, 12, RGB16(6, 9, 16));
    sfDraw(spr, SF12, "Прочитано", 704, 451, RGB16(6, 9, 16), SF_MC);
  } else if (g_weatherTheme >= 1 && g_weatherTheme <= 3 && (!ex.footerNote || !ex.footerNote[0])) {
    char pin[96]; extraGetPinnedNote(pin, sizeof(pin));
    if (pin[0]) {
      int pw = sfTextWidth(SF12, pin) + 28;
      if (pw > 560) pw = 560;
      sfFillGlassRoundRect(spr, 400 - pw / 2, 452, pw, 24, 12, RGB16(251, 191, 36), 44, RGB16(251, 191, 36), 160);
      sfDrawFit(spr, pin, 400, 464, pw - 16, RGB16(254, 243, 199), SF_MC, SF12, SF12, SF12);
    }
  }

  sfNavToastDrawSprite(spr);
  gfxPushSpriteDiff(spr);
}
