#include "ui_boot.h"
#include "ui_fonts.h"
#include "config.h"
#include "lgfx_crowpanel.h"
#include <math.h>
#include <esp_heap_caps.h>

#define RGB16(r, g, b) ((uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3)))
#define F_D72 (&lgfx::fonts::DejaVu72)
#define F_D56 (&lgfx::fonts::DejaVu56)
#define F_D40 (&lgfx::fonts::DejaVu40)

using lgfx::textdatum_t;

static const int BAND_Y = 100, BAND_H = 280;          // полоса экрана, в которой идёт анимация
static const int GRAD_L_R = 90,  GRAD_L_G = 200, GRAD_L_B = 255;   // левый цвет градиента (голубой)
static const int GRAD_R_R = 250, GRAD_R_G = 205, GRAD_R_B = 90;    // правый цвет (янтарный)

struct Particle {
  float x, y, vx, vy;
  uint8_t r, g, b;
  uint16_t delay;      // кадров до начала разлёта (слева направо)
};

static float easeOutCubic(float t) { float u = 1.0f - t; return 1.0f - u * u * u; }

static void frameWait(uint32_t& next, uint32_t period) {
  uint32_t now = millis();
  if ((int32_t)(next - now) > 0) delay(next - now);
  next = millis() + period;
}

static void bootClassic(const char* title, const char* subtitle) {
  // самый крупный шрифт, в который влезает название
  const lgfx::IFont* fs[] = {F_D72, F_D56, F_D40};
  const lgfx::IFont* f = fs[2];
  for (int i = 0; i < 3; i++) {
    gfx.setFont(fs[i]);
    if (gfx.textWidth(title) <= 740) { f = fs[i]; break; }
  }
  gfx.setFont(f);
  const int tw = gfx.textWidth(title) + 8;
  const int th = gfx.fontHeight() + 4;

  // 1) маска текста (8 бит, белое на чёрном)
  lgfx::LGFX_Sprite mk(&gfx);
  mk.setPsram(true);
  mk.setColorDepth(8);
  if (!mk.createSprite(tw, th)) return;
  mk.fillSprite(0);
  mk.setFont(f);
  mk.setTextColor(0xFFFF, 0x0000);
  mk.setTextDatum(textdatum_t::top_left);
  mk.drawString(title, 4, 2);
  const uint8_t* mb = (const uint8_t*)mk.getBuffer();

  // 2) цветное название с горизонтальным градиентом (яркость - по покрытию маски)
  lgfx::LGFX_Sprite cs(&gfx);
  cs.setPsram(true);
  cs.setColorDepth(16);
  if (!cs.createSprite(tw, th)) return;
  cs.fillSprite(0);

  int cnt = 0;
  for (int y = 0; y < th; y++) {
    for (int x = 0; x < tw; x++) {
      uint8_t v = mb[y * tw + x];
      if (!v) continue;
      int cov = ((v >> 5) & 7) * 255 / 7;                       // 0..255
      float t = (float)x / (float)tw;
      int r = (int)((GRAD_L_R + (GRAD_R_R - GRAD_L_R) * t) * cov / 255);
      int g = (int)((GRAD_L_G + (GRAD_R_G - GRAD_L_G) * t) * cov / 255);
      int b = (int)((GRAD_L_B + (GRAD_R_B - GRAD_L_B) * t) * cov / 255);
      cs.drawPixel(x, y, RGB16(r, g, b));
      if (cov > 90 && ((x & 1) == 0) && ((y & 1) == 0)) cnt++;
    }
  }

  // 3) частицы для распада: каждая 2-я точка по обеим осям из ярких пикселей
  Particle* pt = (Particle*)heap_caps_malloc(sizeof(Particle) * (cnt > 0 ? cnt : 1), MALLOC_CAP_SPIRAM);
  int np = 0;
  const int tx = (800 - tw) / 2;
  const int ty = 70;
  if (pt) {
    for (int y = 0; y < th; y++) {
      for (int x = 0; x < tw; x++) {
        uint8_t v = mb[y * tw + x];
        if (!v) continue;
        int cov = ((v >> 5) & 7) * 255 / 7;
        if (cov <= 90 || (x & 1) || (y & 1) || np >= cnt) continue;
        float t = (float)x / (float)tw;
        Particle& p = pt[np++];
        p.x = tx + x;
        p.y = ty + y;
        p.r = (uint8_t)(GRAD_L_R + (GRAD_R_R - GRAD_L_R) * t);
        p.g = (uint8_t)(GRAD_L_G + (GRAD_R_G - GRAD_L_G) * t);
        p.b = (uint8_t)(GRAD_L_B + (GRAD_R_B - GRAD_L_B) * t);
        p.vx = (random(-30, 31) / 10.0f) + ((p.x - 400.0f) / 160.0f);
        p.vy = random(-45, 8) / 10.0f;
        p.delay = (uint16_t)(t * 22.0f + random(0, 6));
      }
    }
  }

  // полоса анимации
  lgfx::LGFX_Sprite band(&gfx);
  band.setPsram(true);
  band.setColorDepth(16);
  if (!band.createSprite(800, BAND_H)) { if (pt) heap_caps_free(pt); return; }
  band.fillSprite(0);
  gfx.fillRect(0, BAND_Y, 800, BAND_H, 0);

  const int subY = ty + th + 14;
  auto drawSubtitle = [&](float a) {
    if (!subtitle || a <= 0.02f) return;
    int r = (int)(160 * a), g = (int)(170 * a), b = (int)(185 * a);
    sfDraw(band, SF26, subtitle, 400, subY, RGB16(r, g, b), SF_TC);
  };

  // 4) выплывает снизу
  uint32_t next = millis();
  const uint32_t riseMs = 1100;
  uint32_t t0 = millis();
  for (;;) {
    uint32_t el = millis() - t0;
    float k = el >= riseMs ? 1.0f : easeOutCubic((float)el / riseMs);
    int y = (int)(BAND_H + (ty - BAND_H) * k);
    band.fillSprite(0);
    cs.pushSprite(&band, tx, y);
    band.pushSprite(0, BAND_Y);
    if (el >= riseMs) break;
    frameWait(next, 33);
  }

  // 5) подпись проявляется и пауза
  t0 = millis();
  for (;;) {
    uint32_t el = millis() - t0;
    float a = el >= 600 ? 1.0f : (float)el / 600.0f;
    band.fillSprite(0);
    cs.pushSprite(&band, tx, ty);
    drawSubtitle(a);
    band.pushSprite(0, BAND_Y);
    if (el >= 1300) break;
    frameWait(next, 33);
  }

  // 6) распад на пиксели
  const int FR = 52;
  for (int fr = 0; fr < FR; fr++) {
    band.fillSprite(0);
    drawSubtitle(1.0f - fr / 14.0f);
    for (int i = 0; i < np; i++) {
      Particle& p = pt[i];
      if (fr >= p.delay) {
        p.x += p.vx;
        p.y += p.vy;
        p.vy += 0.09f;
      }
      float life = 1.0f;
      if (fr >= p.delay) life = 1.0f - (float)(fr - p.delay) / (float)(FR - p.delay);
      if (life <= 0.02f) continue;
      int px = (int)p.x, py = (int)p.y - 0;
      if (px < 0 || px > 797 || py < 0 || py > BAND_H - 3) continue;
      band.fillRect(px, py, 2, 2, RGB16((int)(p.r * life), (int)(p.g * life), (int)(p.b * life)));
    }
    band.pushSprite(0, BAND_Y);
    frameWait(next, 33);
  }

  gfx.fillRect(0, BAND_Y, 800, BAND_H, 0);
  if (pt) heap_caps_free(pt);
}


// =====================================================================
// СЦЕНАРИЙ 2: название выплывает снизу, за ним по очереди три строки;
// потом строки осыпаются пикселями вниз (с последней), а название взрывается.
// =====================================================================
#ifndef SPLASH_LINE1
#define SPLASH_LINE1 "Метеостанция"
#endif
#ifndef SPLASH_LINE3
#define SPLASH_LINE3 "Часы"
#endif

struct Layer {
  lgfx::LGFX_Sprite* cs = nullptr;
  int w = 0, h = 0, x = 0, y = 0;     // x, y - конечное положение на экране
  Particle* pt = nullptr;
  int np = 0;
};

static void freeLayer(Layer& L) {
  if (L.cs) { L.cs->deleteSprite(); delete L.cs; L.cs = nullptr; }
  if (L.pt) { heap_caps_free(L.pt); L.pt = nullptr; }
  L.np = 0;
}

// Рисует надпись в цветной спрайт (градиент слева направо) и готовит частицы (блоки 2x2).
static bool makeLayer(Layer& L, const char* text, const lgfx::IFont* f, int y,
                      int r0, int g0, int b0, int r1, int g1, int b1) {
  gfx.setFont(f);
  const int w = gfx.textWidth(text) + 8;
  const int h = gfx.fontHeight() + 4;

  lgfx::LGFX_Sprite mk(&gfx);
  mk.setPsram(true);
  mk.setColorDepth(8);
  if (!mk.createSprite(w, h)) return false;
  mk.fillSprite(0);
  mk.setFont(f);
  mk.setTextColor(0xFFFF, 0x0000);
  mk.setTextDatum(textdatum_t::top_left);
  mk.drawString(text, 4, 2);
  const uint8_t* mb = (const uint8_t*)mk.getBuffer();

  L.cs = new lgfx::LGFX_Sprite(&gfx);
  L.cs->setPsram(true);
  L.cs->setColorDepth(16);
  if (!L.cs->createSprite(w, h)) { freeLayer(L); return false; }
  L.cs->fillSprite(0);
  L.w = w; L.h = h; L.y = y; L.x = (800 - w) / 2;

  int cnt = 0;
  for (int yy = 0; yy < h; yy++) {
    for (int xx = 0; xx < w; xx++) {
      uint8_t v = mb[yy * w + xx];
      if (!v) continue;
      int cov = ((v >> 5) & 7) * 255 / 7;
      float t = (float)xx / (float)w;
      int r = (int)((r0 + (r1 - r0) * t) * cov / 255);
      int g = (int)((g0 + (g1 - g0) * t) * cov / 255);
      int b = (int)((b0 + (b1 - b0) * t) * cov / 255);
      L.cs->drawPixel(xx, yy, RGB16(r, g, b));
      if (cov > 60 && !(xx & 1) && !(yy & 1)) cnt++;
    }
  }
  L.pt = (Particle*)heap_caps_malloc(sizeof(Particle) * (cnt > 0 ? cnt : 1), MALLOC_CAP_SPIRAM);
  if (!L.pt) { freeLayer(L); return false; }
  for (int yy = 0; yy < h; yy += 2) {
    for (int xx = 0; xx < w; xx += 2) {
      uint8_t v = mb[yy * w + xx];
      if (!v) continue;
      int cov = ((v >> 5) & 7) * 255 / 7;
      if (cov <= 60 || L.np >= cnt) continue;
      float t = (float)xx / (float)w;
      Particle& p = L.pt[L.np++];
      p.x = L.x + xx;
      p.y = y + yy;
      p.vx = p.vy = 0;
      p.r = (uint8_t)((r0 + (r1 - r0) * t) * cov / 255);
      p.g = (uint8_t)((g0 + (g1 - g0) * t) * cov / 255);
      p.b = (uint8_t)((b0 + (b1 - b0) * t) * cov / 255);
      p.delay = 0;
    }
  }
  return true;
}

// Рисует надпись сглаженным Segoe UI в цветной спрайт (градиент) и готовит частицы
static bool makeLayerSf(Layer& L, const char* text, SfFontId fid, int y,
                        int r0, int g0, int b0, int r1, int g1, int b1) {
  const int w = sfTextWidth(fid, text) + 12;
  const int h = sfLineHeight(fid) + 16;

  lgfx::LGFX_Sprite mk(&gfx);
  mk.setPsram(true);
  mk.setColorDepth(16);
  if (!mk.createSprite(w, h)) return false;
  mk.fillSprite(0);
  sfDraw(mk, fid, text, 6, 4, TFT_WHITE, SF_TL);

  L.cs = new lgfx::LGFX_Sprite(&gfx);
  L.cs->setPsram(true);
  L.cs->setColorDepth(16);
  if (!L.cs->createSprite(w, h)) { freeLayer(L); return false; }
  L.cs->fillSprite(0);
  L.w = w; L.h = h; L.y = y; L.x = (800 - w) / 2;

  const uint16_t* mb = (const uint16_t*)mk.getBuffer();
  const bool sw = (mk.getColorDepth() == lgfx::color_depth_t::rgb565_2Byte);
  auto covAt = [&](int xx, int yy) -> int {
    uint16_t raw = mb[yy * w + xx];
    if (sw) raw = (uint16_t)((raw >> 8) | (raw << 8));
    return ((raw >> 5) & 0x3F) * 255 / 63;
  };

  int cnt = 0;
  for (int yy = 0; yy < h; yy++) {
    for (int xx = 0; xx < w; xx++) {
      int cov = covAt(xx, yy);
      if (!cov) continue;
      float t = (float)xx / (float)w;
      int r = (int)((r0 + (r1 - r0) * t) * cov / 255);
      int g = (int)((g0 + (g1 - g0) * t) * cov / 255);
      int b = (int)((b0 + (b1 - b0) * t) * cov / 255);
      L.cs->drawPixel(xx, yy, RGB16(r, g, b));
      if (cov > 60 && !(xx & 1) && !(yy & 1)) cnt++;
    }
  }
  L.pt = (Particle*)heap_caps_malloc(sizeof(Particle) * (cnt > 0 ? cnt : 1), MALLOC_CAP_SPIRAM);
  if (!L.pt) { freeLayer(L); return false; }
  for (int yy = 0; yy < h; yy += 2) {
    for (int xx = 0; xx < w; xx += 2) {
      int cov = covAt(xx, yy);
      if (cov <= 60 || L.np >= cnt) continue;
      float t = (float)xx / (float)w;
      Particle& p = L.pt[L.np++];
      p.x = L.x + xx;
      p.y = y + yy;
      p.vx = p.vy = 0;
      p.r = (uint8_t)((r0 + (r1 - r0) * t) * cov / 255);
      p.g = (uint8_t)((g0 + (g1 - g0) * t) * cov / 255);
      p.b = (uint8_t)((b0 + (b1 - b0) * t) * cov / 255);
      p.delay = 0;
    }
  }
  return true;
}

static void bootSequence(const char* title) {
  const char* lines[2] = {SPLASH_LINE1, SPLASH_LINE3};

  const lgfx::IFont* fs[] = {F_D72, F_D56, F_D40};
  const lgfx::IFont* tf = fs[2];
  for (int i = 0; i < 3; i++) {
    gfx.setFont(fs[i]);
    if (gfx.textWidth(title) <= 740) { tf = fs[i]; break; }
  }
  gfx.setFont(tf);
  const int th = gfx.fontHeight() + 4;
  const int lh = sfLineHeight(SF34) + 12;
  const int pitch = lh + 10;
  int total = th + 18 + 2 * pitch - 10;
  int y0 = (480 - total) / 2;
  if (y0 < 8) y0 = 8;

  Layer L[3];
  bool ok = makeLayer(L[0], title, tf, y0, 90, 200, 255, 250, 205, 90);
  static const int C[3][6] = {{110, 190, 240, 150, 215, 255},
                              {120, 220, 150, 190, 245, 170},
                              {250, 205, 90, 255, 160, 110}};
  for (int i = 0; i < 2 && ok; i++)
    ok = makeLayerSf(L[i + 1], lines[i], SF34, y0 + th + 18 + i * pitch, C[i][0], C[i][1], C[i][2], C[i][3], C[i][4], C[i][5]);

  lgfx::LGFX_Sprite band(&gfx);
  band.setPsram(true);
  band.setColorDepth(16);
  if (ok) ok = band.createSprite(800, 480);
  if (!ok) { for (int i = 0; i < 3; i++) freeLayer(L[i]); return; }

  // начальные скорости: строки (1..3) осыпаются вниз, название (0) взрывается
  const float cx = L[0].x + L[0].w / 2.0f, cy = L[0].y + L[0].h / 2.0f;
  for (int i = 0; i < 3; i++) {
    for (int k = 0; k < L[i].np; k++) {
      Particle& p = L[i].pt[k];
      if (i == 0) {
        float a = random(0, 6283) / 1000.0f;
        float sp = random(30, 150) / 10.0f;
        p.vx = cosf(a) * sp + (p.x - cx) / 90.0f;
        p.vy = sinf(a) * sp + (p.y - cy) / 90.0f;
        p.delay = (uint16_t)random(0, 5);
      } else {
        p.vx = random(-8, 9) / 10.0f;
        p.vy = random(0, 16) / 10.0f;
        float t = (p.x - L[i].x) / (float)L[i].w;
        p.delay = (uint16_t)(t * 10.0f + random(0, 8));
      }
    }
  }

  gfx.fillScreen(0);
  uint32_t next = millis();

  // 1) выплывание: название, затем Метеостанция, Часы
  const uint32_t startMs[3] = {0, 1000, 1500};
  const uint32_t durMs[3]   = {1050, 650, 650};
  const uint32_t riseTotal = 2000 + 650;
  uint32_t t0 = millis();
  for (;;) {
    uint32_t el = millis() - t0;
    band.fillSprite(0);
    for (int i = 0; i < 3; i++) {
      if (el < startMs[i]) continue;
      float pr = el >= startMs[i] + durMs[i] ? 1.0f : (float)(el - startMs[i]) / durMs[i];
      int y = (int)(480 + (L[i].y - 480) * easeOutCubic(pr));
      L[i].cs->pushSprite(&band, L[i].x, y);
    }
    band.pushSprite(0, 0);
    if (el >= riseTotal) break;
    frameWait(next, 33);
  }
  delay(800);
  next = millis();

  // 2) осыпание строк (с последней) и взрыв названия
  const int startFr[3] = {40, 24, 12};
  const int EXP_FR = 46;
  const int totalFr = 92;
  for (int fr = 0; fr < totalFr; fr++) {
    band.fillSprite(0);
    for (int i = 0; i < 3; i++) {
      if (fr < startFr[i]) { L[i].cs->pushSprite(&band, L[i].x, L[i].y); continue; }
      const int f = fr - startFr[i];
      for (int k = 0; k < L[i].np; k++) {
        Particle& p = L[i].pt[k];
        float life = 1.0f;
        if (f >= p.delay) {
          if (i == 0) {
            p.x += p.vx; p.y += p.vy;
            p.vx *= 0.985f; p.vy *= 0.985f;
            life = 1.0f - (float)(f - p.delay) / (float)EXP_FR;
            if (life <= 0.03f) continue;
          } else {
            p.vy += 0.55f;
            p.x += p.vx; p.y += p.vy;
          }
        }
        int px = (int)p.x, py = (int)p.y;
        if (px < 0 || px > 797 || py < 0 || py > 477) continue;
        band.fillRect(px, py, 2, 2, RGB16((int)(p.r * life), (int)(p.g * life), (int)(p.b * life)));
      }
    }
    band.pushSprite(0, 0);
    frameWait(next, 33);
  }

  gfx.fillScreen(0);
  for (int i = 0; i < 3; i++) freeLayer(L[i]);
}

void uiBootAnim(const char* title, const char* subtitle) {
#if SPLASH_STYLE == 1
  (void)subtitle;
  bootSequence(title);
#else
  bootClassic(title, subtitle);
#endif
}

// ============================================================================
//  ЭКРАНЫ WI-FI И NTP В СТИЛЕ PIXELHUB75E (800×480 HD, PSRAM СПРАЙТ)
// ============================================================================
static lgfx::LGFX_Sprite s_bootSpr(&gfx);
static bool              s_bootReady = false;

static bool ensureBootSpr() {
  if (!s_bootReady) {
    s_bootSpr.setPsram(true);
    s_bootSpr.setColorDepth(16);
    s_bootReady = s_bootSpr.createSprite(800, 480) != nullptr;
  }
  return s_bootReady;
}

void uiBootRelease() {
  if (s_bootReady) {
    s_bootSpr.deleteSprite();
    s_bootReady = false;
  }
}

static uint16_t hsv565(float hDeg, float s, float v) {
  float h = fmodf(hDeg, 360.0f);
  if (h < 0) h += 360.0f;
  float c = v * s;
  float x = c * (1.0f - fabsf(fmodf(h / 60.0f, 2.0f) - 1.0f));
  float m = v - c;
  float r = 0, g = 0, b = 0;
  if (h < 60)       { r = c; g = x; }
  else if (h < 120) { r = x; g = c; }
  else if (h < 180) { g = c; b = x; }
  else if (h < 240) { g = x; b = c; }
  else if (h < 300) { r = x; b = c; }
  else              { r = c; b = x; }
  return RGB16((int)((r + m) * 255.0f), (int)((g + m) * 255.0f), (int)((b + m) * 255.0f));
}

static void drawBootDivider(LGFX_Sprite& s, int y, uint16_t midCol) {
  int mr = ((midCol >> 11) & 31) * 8;
  int mg = ((midCol >> 5) & 63) * 4;
  int mb = (midCol & 31) * 8;
  for (int x = 60; x < 740; x++) {
    float k = 1.0f - fabsf((float)(x - 400)) / 340.0f;
    k = 0.15f + 0.85f * k * k;
    uint16_t c = RGB16((int)(mr * k), (int)(mg * k), (int)(mb * k));
    s.drawPixel(x, y, c);
    s.drawPixel(x, y + 1, c);
  }
}

static void drawWifiArcsHD(LGFX_Sprite& s, int cx, int dotY, float scale, uint16_t cArc, uint16_t cDot,
                           int activeMask, bool crossed) {
  const int radii[3] = {(int)(36 * scale), (int)(66 * scale), (int)(96 * scale)};
  const int thick = max(4, (int)(10 * scale));
  for (int i = 0; i < 3; i++) {
    bool lit = (activeMask & (1 << i)) != 0;
    uint16_t col = lit ? cArc : RGB16(24, 38, 56);
    s.fillArc(cx, dotY, radii[i], radii[i] - thick, 224, 316, col);
    // Скруглённые концы дуг
    for (int side = 0; side < 2; side++) {
      float a = (side == 0 ? 224.0f : 316.0f) * 0.0174533f;
      int rm = radii[i] - thick / 2;
      s.fillCircle(cx + (int)lroundf(cosf(a) * rm), dotY + (int)lroundf(sinf(a) * rm), thick / 2, col);
    }
  }
  s.fillCircle(cx, dotY, max(5, (int)(11 * scale)), cDot);
  if (crossed) {
    int r = (int)(86 * scale);
    for (int t = -6; t <= 6; t++) {
      s.drawLine(cx - r + t, dotY - r - 12, cx + r + t, dotY + 14, 0x0000);
    }
    for (int t = -3; t <= 3; t++) {
      s.drawLine(cx - r + t, dotY - r - 12, cx + r + t, dotY + 14, RGB16(255, 66, 62));
    }
  }
}

// Рисует текст сглаженным шрифтом ui_fonts с бегущей радугой по каждому пикселю (как на PixelHub75E!)
static void drawRainbowTextHD(LGFX_Sprite& dst, SfFontId fid, const char* text, int cx, int cy, float phaseDeg) {
  int tw = sfTextWidth(fid, text) + 16;
  int th = sfLineHeight(fid) + 16;
  if (tw > 780) tw = 780;
  lgfx::LGFX_Sprite mk(&gfx);
  mk.setPsram(true);
  mk.setColorDepth(16);
  if (!mk.createSprite(tw, th)) {
    sfDraw(dst, fid, text, cx, cy, hsv565(phaseDeg, 0.85f, 1.0f), SF_MC);
    return;
  }
  mk.fillSprite(0);
  sfDraw(mk, fid, text, tw / 2, th / 2, TFT_WHITE, SF_MC);
  const uint16_t* mb = (const uint16_t*)mk.getBuffer();
  const int ox = cx - tw / 2;
  const int oy = cy - th / 2;
  for (int y = 0; y < th; y++) {
    int dy = oy + y;
    if (dy < 0 || dy >= 480) continue;
    for (int x = 0; x < tw; x++) {
      uint16_t raw = mb[y * tw + x];
      if (!raw) continue;
      uint16_t sw = (uint16_t)((raw >> 8) | (raw << 8));
      uint8_t cov = (uint8_t)(((sw >> 5) & 0x3F) * 255 / 63);
      if (cov < 20) continue;
      int dx = ox + x;
      if (dx < 0 || dx >= 800) continue;
      float hue = fmodf(phaseDeg + (float)dx * 0.48f + (float)dy * 0.22f, 360.0f);
      uint16_t rc = hsv565(hue, 0.82f, (float)cov / 255.0f);
      dst.drawPixel(dx, dy, rc);
    }
  }
  mk.deleteSprite();
}

void uiBootWifiConnecting(uint32_t elapsedMs, const char* ssid) {
  if (!ensureBootSpr()) return;
  s_bootSpr.fillScreen(0x0000);

  // Анимированные дуги поиска (волна 0 -> 1 -> 2 -> 3 -> улыбка свечения)
  int step = (int)((elapsedMs / 220UL) % 5UL);
  int mask = (step == 0) ? 0 : (step == 1 ? 1 : (step == 2 ? 3 : 7));
  float glow = 0.55f + 0.45f * sinf((float)elapsedMs / 320.0f);
  uint16_t arcCol = (step == 4) ? RGB16(68, 255, 200) : RGB16(42, 212, 255);
  sfFillRadialGlow(s_bootSpr, 400, 198, 125, arcCol, (uint8_t)(40 + glow * 55));
  drawWifiArcsHD(s_bootSpr, 400, 244, 1.35f, arcCol, RGB16(140, 245, 255), mask, false);

  sfDraw(s_bootSpr, SF26, "Подключение к Wi-Fi", 400, 302, RGB16(160, 212, 248), SF_MC);
  if (ssid && ssid[0]) {
    sfDrawFit(s_bootSpr, ssid, 400, 352, 700, TFT_WHITE, SF_MC, SF34, SF26, SF20);
  }

  // Бегущая световая полоска сканирования внизу (как в PixelHub75E)
  const int bx = 140, by = 414, bw = 520, bh = 10;
  s_bootSpr.fillRoundRect(bx, by, bw, bh, 5, RGB16(15, 34, 54));
  float pos = sinf((float)elapsedMs / 460.0f) * 0.5f + 0.5f;
  const int cw = 150;
  int cx = bx + (int)lroundf(pos * (bw - cw));
  sfFillGradHBar(s_bootSpr, cx, by, cw, bh, 5, RGB16(36, 185, 255), RGB16(96, 245, 220));

  gfxPushSpriteDiff(s_bootSpr);
}

void uiBootWifiConnected(const char* ip, const char* ssid, int rssi, uint32_t holdMs) {
  if (!ensureBootSpr()) return;
  uint32_t t0 = millis();
  int bars = rssi > -58 ? 4 : rssi > -68 ? 3 : rssi > -78 ? 2 : rssi > -88 ? 1 : 0;

  while (true) {
    uint32_t el = (uint32_t)(millis() - t0);
    s_bootSpr.fillScreen(0x0000);

    // Шапка: Wi-Fi бейдж + «Wi-Fi ОК» + 4 столбика RSSI (точно как в PixelHub75E)
    drawWifiArcsHD(s_bootSpr, 96, 98, 0.58f, RGB16(42, 232, 142), RGB16(125, 255, 192), 7, false);
    sfDraw(s_bootSpr, SF34, "Wi-Fi ОК", 400, 74, RGB16(61, 242, 156), SF_MC);

    for (int i = 0; i < 4; i++) {
      int bh = 16 + i * 13;
      uint16_t col = (i < bars) ? (i >= 2 ? RGB16(52, 240, 154) : RGB16(34, 199, 122))
                                : RGB16(26, 40, 52);
      s_bootSpr.fillRoundRect(654 + i * 24, 102 - bh, 16, bh, 4, col);
    }

    drawBootDivider(s_bootSpr, 126, RGB16(36, 216, 138));

    // Крупный радужный переливающийся IP-адрес по центру!
    float phase = fmodf((float)el * 0.14f, 360.0f);
    drawRainbowTextHD(s_bootSpr, SF68, (ip && ip[0]) ? ip : "0.0.0.0", 400, 246, phase);

    // Имя сети и реальный уровень сигнала
    char sub[80];
    if (ssid && ssid[0]) snprintf(sub, sizeof(sub), "%s   •   %d дБм", ssid, rssi);
    else                 snprintf(sub, sizeof(sub), "Сигнал Wi-Fi: %d дБм", rssi);
    sfDrawFit(s_bootSpr, sub, 400, 356, 720, RGB16(140, 179, 208), SF_MC, SF26, SF20, SF15);

    // Полоса обратного отсчёта 5 секунд
    float rem = holdMs ? constrain(1.0f - (float)el / (float)holdMs, 0.0f, 1.0f) : 1.0f;
    s_bootSpr.fillRoundRect(110, 422, 580, 10, 5, RGB16(17, 37, 32));
    int fw = max(8, (int)lroundf(580.0f * rem));
    s_bootSpr.fillRoundRect(110, 422, fw, 10, 5, RGB16(42, 232, 142));

    gfxPushSpriteDiff(s_bootSpr);

    // Возможность пропустить 5-секундную паузу касанием
    int32_t tx = 0, ty = 0;
    if (el >= holdMs || (el > 600UL && gfx.getTouch(&tx, &ty))) break;
    delay(45);
  }
}

void uiBootWifiPortal(const char* apSsid, const char* apIp, uint32_t elapsedMs) {
  if (!ensureBootSpr()) return;
  s_bootSpr.fillScreen(0x0000);

  float pulse = 0.65f + 0.35f * sinf((float)elapsedMs / 320.0f);
  uint16_t redCol = RGB16(255, (int)(58 + pulse * 30.0f), (int)(54 + pulse * 24.0f));

  drawWifiArcsHD(s_bootSpr, 96, 102, 0.58f, RGB16(135, 42, 42), RGB16(204, 58, 58), 7, true);
  sfDraw(s_bootSpr, SF34, "Нет Wi-Fi", 400, 74, redCol, SF_MC);
  s_bootSpr.drawRoundRect(666, 48, 86, 48, 12, RGB16(255, 180, 59));
  sfDraw(s_bootSpr, SF26, "AP", 709, 72, RGB16(255, 204, 102), SF_MC);

  drawBootDivider(s_bootSpr, 126, RGB16(255, 94, 74));

  float phase = fmodf((float)elapsedMs * 0.12f, 360.0f);
  drawRainbowTextHD(s_bootSpr, SF34, (apSsid && apSsid[0]) ? apSsid : "CrowPanel-Weather", 400, 212, phase);

  char url[64]; snprintf(url, sizeof(url), "http://%s", (apIp && apIp[0]) ? apIp : "192.168.4.1");
  sfDraw(s_bootSpr, SF34, url, 400, 304, RGB16(88, 228, 255), SF_MC);
  sfDraw(s_bootSpr, SF20, "Подключитесь к этой сети Wi-Fi для настройки станции", 400, 386, RGB16(170, 184, 204), SF_MC);

  gfxPushSpriteDiff(s_bootSpr);
}

void uiBootNtpSync(const char* ip, const char* statusText, uint32_t elapsedMs) {
  if (!ensureBootSpr()) return;
  s_bootSpr.fillScreen(0x0000);

  // Анимированный оранжевый циферблат слева (как в PixelHub75E drawNoTime)
  const int cx = 190, cy = 200, r = 82;
  sfFillRadialGlow(s_bootSpr, cx, cy, r + 24, RGB16(255, 156, 59), 48);
  s_bootSpr.fillCircle(cx, cy, r, RGB16(14, 18, 28));
  s_bootSpr.drawCircle(cx, cy, r, RGB16(255, 156, 59));
  s_bootSpr.drawCircle(cx, cy, r - 1, RGB16(255, 156, 59));
  s_bootSpr.drawCircle(cx, cy, r - 2, RGB16(180, 108, 42));
  for (int i = 0; i < 12; i++) {
    float a = i * 0.523599f;
    s_bootSpr.drawLine(cx + (int)(cosf(a) * (r - 14)), cy + (int)(sinf(a) * (r - 14)),
                       cx + (int)(cosf(a) * (r - 5)),  cy + (int)(sinf(a) * (r - 5)), RGB16(180, 120, 56));
  }
  float a1 = fmodf((float)elapsedMs / 350.0f, 6.283185f) - 1.570796f;
  float a2 = fmodf((float)elapsedMs / 1900.0f, 6.283185f) - 1.570796f;
  for (int t = -2; t <= 2; t++) {
    s_bootSpr.drawLine(cx, cy + t, cx + (int)(cosf(a1) * 56), cy + (int)(sinf(a1) * 56) + t, RGB16(255, 224, 176));
    s_bootSpr.drawLine(cx + t, cy, cx + (int)(cosf(a2) * 38) + t, cy + (int)(sinf(a2) * 38), RGB16(255, 122, 56));
  }
  s_bootSpr.fillCircle(cx, cy, 7, TFT_WHITE);

  // Справа текст синхронизации
  sfDraw(s_bootSpr, SF34, "Синхронизация", 316, 154, RGB16(255, 146, 72), SF_ML);
  static const char* const DOTS[3] = {"Жду NTP / HTTP.", "Жду NTP / HTTP..", "Жду NTP / HTTP..."};
  sfDraw(s_bootSpr, SF26, DOTS[(elapsedMs / 400UL) % 3], 316, 212, RGB16(210, 226, 244), SF_ML);
  if (statusText && statusText[0]) {
    sfDrawFit(s_bootSpr, statusText, 316, 260, 440, RGB16(148, 163, 184), SF_ML, SF20, SF15, SF12);
  }

  drawBootDivider(s_bootSpr, 344, RGB16(60, 123, 166));
  s_bootSpr.fillCircle(284, 404, 8, RGB16(52, 240, 154));
  sfDraw(s_bootSpr, SF26, (ip && ip[0]) ? ip : "—", 310, 404, RGB16(90, 216, 255), SF_ML);

  gfxPushSpriteDiff(s_bootSpr);
}
