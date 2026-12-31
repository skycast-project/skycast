#include "ui_fonts.h"
#include "ui_fonts_data.h"
#include <math.h>
#include <string.h>

static const SfFont* getFontPtr(SfFontId fid) {
  switch (fid) {
    case SF12: return &SF_12B;
    case SF15: return &SF_15M;
    case SF20: return &SF_20B;
    case SF26: return &SF_26B;
    case SF34: return &SF_34B;
    case SF68: return &SF_68B;
    case SF96: return &SF_96L;
    default:   return &SF_15M;
  }
}

static uint16_t nextUtf8(const char*& p) {
  const uint8_t* s = (const uint8_t*)p;
  uint16_t c = *s++;
  if (c < 0x80) { p = (const char*)s; return c; }
  if ((c & 0xE0) == 0xC0) {
    if (*s) c = (uint16_t)(((c & 0x1F) << 6) | (*s++ & 0x3F));
  } else if ((c & 0xF0) == 0xE0) {
    c = (uint16_t)((c & 0x0F) << 12);
    if (*s) c |= (uint16_t)((*s++ & 0x3F) << 6);
    if (*s) c |= (uint16_t)(*s++ & 0x3F);
  } else if ((c & 0xF8) == 0xF0) {
    // 4-byte emoji: пропускаем 3 байта
    for (int i = 0; i < 3 && *s; i++) s++;
    c = ' ';
  }
  p = (const char*)s;
  return c;
}

static const SfGlyph* findGlyph(const SfFont* f, uint16_t code) {
  int lo = 0, hi = (int)f->count - 1;
  while (lo <= hi) {
    int mid = (lo + hi) >> 1;
    uint16_t mc = f->glyphs[mid].code;
    if (mc == code) return &f->glyphs[mid];
    if (mc < code) lo = mid + 1;
    else           hi = mid - 1;
  }
  return nullptr;
}

// Безопасная проверка формата 16-битного буфера спрайта (rgb565_2Byte = swapped)
static inline bool isSwapped16(const LGFX_Sprite& spr) {
  return spr.getColorDepth() == lgfx::color_depth_t::rgb565_2Byte;
}

static inline uint16_t rawToNative(uint16_t v, bool sw) {
  return sw ? (uint16_t)((v >> 8) | (v << 8)) : v;
}

static inline uint16_t nativeToRaw(uint16_t v, bool sw) {
  return sw ? (uint16_t)((v >> 8) | (v << 8)) : v;
}

// Быстрое смешивание RGB565 по 4-битной альфе (0..15) без деления
static inline uint16_t blend565_15(uint16_t bg, uint16_t fg, uint8_t a) {
  if (a == 0) return bg;
  if (a >= 15) return fg;
  const uint32_t inv = 15u - a;
  uint32_t r = (((bg >> 11) * inv + (fg >> 11) * a) * 17u + 128u) >> 8;
  uint32_t g = ((((bg >> 5) & 0x3Fu) * inv + ((fg >> 5) & 0x3Fu) * a) * 17u + 128u) >> 8;
  uint32_t b = (((bg & 0x1Fu) * inv + (fg & 0x1Fu) * a) * 17u + 128u) >> 8;
  return (uint16_t)((r << 11) | (g << 5) | b);
}

// Быстрое смешивание RGB565 по 8-битной альфе (0..255)
static inline uint16_t blend565_255(uint16_t bg, uint16_t fg, uint8_t a) {
  if (a == 0) return bg;
  if (a == 255) return fg;
  const uint32_t inv = 255u - a;
  uint32_t r = (((bg >> 11) * inv + (fg >> 11) * a) + 128u) >> 8;
  uint32_t g = ((((bg >> 5) & 0x3Fu) * inv + ((fg >> 5) & 0x3Fu) * a) + 128u) >> 8;
  uint32_t b = (((bg & 0x1Fu) * inv + (fg & 0x1Fu) * a) + 128u) >> 8;
  return (uint16_t)((r << 11) | (g << 5) | b);
}

static inline void blendRawPixel(uint16_t* dst, uint16_t fgNative, uint8_t a255, bool sw) {
  if (a255 == 0) return;
  if (a255 == 255) { *dst = nativeToRaw(fgNative, sw); return; }
  uint16_t bg = rawToNative(*dst, sw);
  *dst = nativeToRaw(blend565_255(bg, fgNative, a255), sw);
}

int sfTextWidth(SfFontId fid, const char* s) {
  if (!s || !*s) return 0;
  const SfFont* f = getFontPtr(fid);
  int w = 0;
  const char* p = s;
  while (*p) {
    uint16_t cp = nextUtf8(p);
    const SfGlyph* g = findGlyph(f, cp);
    w += g ? (int)g->adv : (int)f->spaceAdv;
  }
  return w;
}

static int visualTopOff(SfFontId fid) {
  switch (fid) {
    case SF12: return 4;
    case SF15: return 6;
    case SF20: return 8;
    case SF26: return 10;
    case SF34: return 13;
    case SF68: return 29;
    case SF96: return 39;
    default:   return 6;
  }
}

int sfLineHeight(SfFontId fid) {
  const SfFont* f = getFontPtr(fid);
  int vh = (int)f->baseline - visualTopOff(fid);
  return vh > 4 ? vh : (int)f->lineH;
}

static void applyAlign(int& x, int& y, int w, SfFontId fid, SfAlign align) {
  const int topOff = visualTopOff(fid);
  const int visH   = sfLineHeight(fid);
  switch (align) {
    case SF_TC: case SF_MC: case SF_BC: x -= w / 2; break;
    case SF_TR: case SF_MR: case SF_BR: x -= w;     break;
    default: break;
  }
  switch (align) {
    case SF_ML: case SF_MC: case SF_MR: y -= topOff + visH / 2; break;
    case SF_BL: case SF_BC: case SF_BR: y -= topOff + visH;     break;
    default:                            y -= topOff;            break;
  }
}

int sfDraw(LGFX_Sprite& spr, SfFontId fid, const char* s, int x, int y, uint16_t fg, SfAlign align) {
  if (!s || !*s) return 0;
  uint16_t* buf = (uint16_t*)spr.getBuffer();
  if (!buf) return 0;

  const SfFont* f = getFontPtr(fid);
  const int tw = sfTextWidth(fid, s);
  applyAlign(x, y, tw, fid, align);

  int32_t cx0, cy0, cw, ch;
  spr.getClipRect(&cx0, &cy0, &cw, &ch);
  const int cx1 = cx0 + cw;
  const int cy1 = cy0 + ch;
  const int swW = spr.width();
  const int swH = spr.height();
  const bool sw = isSwapped16(spr);
  const uint16_t fgRaw = nativeToRaw(fg, sw);

  int penX = x;
  const char* p = s;
  while (*p) {
    uint16_t cp = nextUtf8(p);
    const SfGlyph* g = findGlyph(f, cp);
    if (!g) { penX += f->spaceAdv; continue; }
    if (g->w > 0 && g->h > 0) {
      const int gx0 = penX + (int)g->xo;
      const int gy0 = y + (int)g->yo;
      const uint8_t* bmp = f->bitmap + g->offset;
      const int gw = g->w;
      const int gh = g->h;
      if (gx0 + gw > cx0 && gx0 < cx1 && gy0 + gh > cy0 && gy0 < cy1) {
        for (int dy = 0; dy < gh; dy++) {
          const int py = gy0 + dy;
          if (py < cy0 || py >= cy1 || py < 0 || py >= swH) continue;
          uint16_t* row = buf + py * swW;
          const int pixRow = dy * gw;
          for (int dx = 0; dx < gw; dx++) {
            const int px = gx0 + dx;
            if (px < cx0 || px >= cx1 || px < 0 || px >= swW) continue;
            const int idx = pixRow + dx;
            const uint8_t b = bmp[idx >> 1];
            const uint8_t a = (idx & 1) ? (b & 0x0F) : (b >> 4);
            if (a == 0) continue;
            if (a == 15) {
              row[px] = fgRaw;
            } else {
              uint16_t bg = rawToNative(row[px], sw);
              row[px] = nativeToRaw(blend565_15(bg, fg, a), sw);
            }
          }
        }
      }
    }
    penX += g->adv;
  }
  return tw;
}

int sfDrawFit(LGFX_Sprite& spr, const char* s, int x, int y, int maxW,
              uint16_t fg, SfAlign align, SfFontId f1, SfFontId f2, SfFontId f3) {
  SfFontId use = f3;
  if (sfTextWidth(f1, s) <= maxW) use = f1;
  else if (sfTextWidth(f2, s) <= maxW) use = f2;
  return sfDraw(spr, use, s, x, y, fg, align);
}

int sfDrawOnBg(lgfx::LovyanGFX& dst, SfFontId fid, const char* s, int x, int y,
               uint16_t fg, uint16_t bg, SfAlign align) {
  if (!s || !*s) return 0;
  const SfFont* f = getFontPtr(fid);
  const int tw = sfTextWidth(fid, s);
  applyAlign(x, y, tw, fid, align);

  // Предосчитываем 16-цветную палитру смешивания fg -> bg
  uint16_t pal[16];
  for (int i = 0; i < 16; i++) pal[i] = blend565_15(bg, fg, (uint8_t)i);

  int32_t cx0, cy0, cw, ch;
  dst.getClipRect(&cx0, &cy0, &cw, &ch);
  const int cx1 = cx0 + cw;
  const int cy1 = cy0 + ch;

  dst.startWrite();
  int penX = x;
  const char* p = s;
  while (*p) {
    uint16_t cp = nextUtf8(p);
    const SfGlyph* g = findGlyph(f, cp);
    if (!g) { penX += f->spaceAdv; continue; }
    if (g->w > 0 && g->h > 0) {
      const int gx0 = penX + (int)g->xo;
      const int gy0 = y + (int)g->yo;
      const uint8_t* bmp = f->bitmap + g->offset;
      const int gw = g->w;
      const int gh = g->h;
      if (gx0 + gw > cx0 && gx0 < cx1 && gy0 + gh > cy0 && gy0 < cy1) {
        for (int dy = 0; dy < gh; dy++) {
          const int py = gy0 + dy;
          if (py < cy0 || py >= cy1) continue;
          const int pixRow = dy * gw;
          for (int dx = 0; dx < gw; dx++) {
            const int px = gx0 + dx;
            if (px < cx0 || px >= cx1) continue;
            const int idx = pixRow + dx;
            const uint8_t b = bmp[idx >> 1];
            const uint8_t a = (idx & 1) ? (b & 0x0F) : (b >> 4);
            if (a == 0) continue;
            dst.writePixel(px, py, pal[a]);
          }
        }
      }
    }
    penX += g->adv;
  }
  dst.endWrite();
  return tw;
}

int sfDrawFitOnBg(lgfx::LovyanGFX& dst, const char* s, int x, int y, int maxW,
                  uint16_t fg, uint16_t bg, SfAlign align, SfFontId f1, SfFontId f2, SfFontId f3) {
  SfFontId use = f3;
  if (sfTextWidth(f1, s) <= maxW) use = f1;
  else if (sfTextWidth(f2, s) <= maxW) use = f2;
  return sfDrawOnBg(dst, use, s, x, y, fg, bg, align);
}

// ============================================================================
// GPU-grade графические примитивы для LGFX_Sprite
// ============================================================================

void sfFillGradient(LGFX_Sprite& spr, int x, int y, int w, int h,
                    uint16_t cTop, uint16_t cMid, uint16_t cBot, bool diagonal) {
  uint16_t* buf = (uint16_t*)spr.getBuffer();
  if (!buf || w <= 0 || h <= 0) return;
  const int swW = spr.width();
  const int swH = spr.height();
  const bool sw = isSwapped16(spr);

  const int r0 = ((cTop >> 11) & 0x1F) * 255 / 31;
  const int g0 = ((cTop >> 5)  & 0x3F) * 255 / 63;
  const int b0 = (cTop & 0x1F) * 255 / 31;
  const int r1 = ((cMid >> 11) & 0x1F) * 255 / 31;
  const int g1 = ((cMid >> 5)  & 0x3F) * 255 / 63;
  const int b1 = (cMid & 0x1F) * 255 / 31;
  const int r2 = ((cBot >> 11) & 0x1F) * 255 / 31;
  const int g2 = ((cBot >> 5)  & 0x3F) * 255 / 63;
  const int b2 = (cBot & 0x1F) * 255 / 31;

  // 2x2 Bayer матрица дизеринга (убирает ступеньки RGB565 полностью!)
  static const int8_t bayer[2][2] = { { -3, 1 }, { 3, -1 } };

  // Предвычисляем 512-шаговую таблицу RGB888 для сверхбыстрой заливки
  uint8_t lutR[513], lutG[513], lutB[513];
  for (int i = 0; i <= 512; i++) {
    if (i <= 282) { // 0..0.55
      int t = (i * 256) / 282;
      lutR[i] = (uint8_t)(r0 + (((r1 - r0) * t) >> 8));
      lutG[i] = (uint8_t)(g0 + (((g1 - g0) * t) >> 8));
      lutB[i] = (uint8_t)(b0 + (((b1 - b0) * t) >> 8));
    } else {
      int t = ((i - 282) * 256) / 230;
      lutR[i] = (uint8_t)(r1 + (((r2 - r1) * t) >> 8));
      lutG[i] = (uint8_t)(g1 + (((g2 - g1) * t) >> 8));
      lutB[i] = (uint8_t)(b1 + (((b2 - b1) * t) >> 8));
    }
  }

  const int x0 = x < 0 ? 0 : x;
  const int y0 = y < 0 ? 0 : y;
  const int x1 = (x + w > swW) ? swW : (x + w);
  const int y1 = (y + h > swH) ? swH : (y + h);

  if (!diagonal) {
    for (int py = y0; py < y1; py++) {
      int idx = ((py - y) * 512) / (h > 1 ? h - 1 : 1);
      int rr = lutR[idx], gg = lutG[idx], bb = lutB[idx];
      uint16_t* row = buf + py * swW;
      const int8_t* brow = bayer[py & 1];
      uint16_t p0, p1;
      {
        int d = brow[0];
        int cr = constrain(rr + d, 0, 255), cg = constrain(gg + (d >> 1), 0, 255), cb = constrain(bb + d, 0, 255);
        p0 = nativeToRaw((uint16_t)(((cr & 0xF8) << 8) | ((cg & 0xFC) << 3) | (cb >> 3)), sw);
      }
      {
        int d = brow[1];
        int cr = constrain(rr + d, 0, 255), cg = constrain(gg + (d >> 1), 0, 255), cb = constrain(bb + d, 0, 255);
        p1 = nativeToRaw((uint16_t)(((cr & 0xF8) << 8) | ((cg & 0xFC) << 3) | (cb >> 3)), sw);
      }
      int px = x0;
      if (px & 1) { row[px++] = p1; }
      for (; px + 1 < x1; px += 2) { row[px] = p0; row[px + 1] = p1; }
      if (px < x1) { row[px] = p0; }
    }
  } else {
    const int denom = (w + h) > 2 ? (w + h - 2) : 1;
    for (int py = y0; py < y1; py++) {
      uint16_t* row = buf + py * swW;
      const int8_t* brow = bayer[py & 1];
      const int dy = py - y;
      for (int px = x0; px < x1; px++) {
        int idx = ((px - x + dy) * 512) / denom;
        int d = brow[px & 1];
        int cr = lutR[idx] + d;       if (cr < 0) cr = 0; else if (cr > 255) cr = 255;
        int cg = lutG[idx] + (d >> 1); if (cg < 0) cg = 0; else if (cg > 255) cg = 255;
        int cb = lutB[idx] + d;       if (cb < 0) cb = 0; else if (cb > 255) cb = 255;
        uint16_t c = (uint16_t)(((cr & 0xF8) << 8) | ((cg & 0xFC) << 3) | (cb >> 3));
        row[px] = nativeToRaw(c, sw);
      }
    }
  }
}

void sfFillGlassRoundRect(LGFX_Sprite& spr, int x, int y, int w, int h, int r,
                          uint16_t fillCol, uint8_t fillAlpha,
                          uint16_t brdCol, uint8_t brdAlpha) {
  uint16_t* buf = (uint16_t*)spr.getBuffer();
  if (!buf || w <= 0 || h <= 0) return;
  const int swW = spr.width();
  const int swH = spr.height();
  const bool sw = isSwapped16(spr);

  if (r < 0) r = 0;
  if (r > w / 2) r = w / 2;
  if (r > h / 2) r = h / 2;

  // Вычисляем горизонтальный отступ скругления для каждой строки угла
  int inset[48];
  const int rr = r < 47 ? r : 47;
  const float rf = (float)rr;
  for (int i = 0; i < rr; i++) {
    float dy = rf - (float)i - 0.5f;
    float dx = sqrtf(rf * rf - dy * dy);
    int ins = (int)floorf(rf - dx + 0.5f);
    if (ins < 0) ins = 0;
    inset[i] = ins;
  }

  for (int dy = 0; dy < h; dy++) {
    const int py = y + dy;
    if (py < 0 || py >= swH) continue;
    int ins = 0;
    bool topOrBotEdge = (dy == 0 || dy == h - 1);
    if (dy < rr) ins = inset[dy];
    else if (dy >= h - rr) ins = inset[h - 1 - dy];

    int lx = x + ins;
    int rx = x + w - 1 - ins;
    if (lx > rx) continue;

    // Предыдущая/следующая строка угла — чтобы обводка в углах была непрерывной
    int brdW = 1;
    if (!topOrBotEdge && (dy < rr || dy >= h - rr)) {
      int nextIns = (dy < rr) ? (dy > 0 ? inset[dy - 1] : rr) : (dy + 1 < h ? inset[h - 2 - dy] : rr);
      brdW = nextIns - ins;
      if (brdW < 1) brdW = 1;
    }

    uint16_t* row = buf + py * swW;
    int clL = lx < 0 ? 0 : lx;
    int clR = rx >= swW ? (swW - 1) : rx;

    if (topOrBotEdge) {
      for (int px = clL; px <= clR; px++) {
        if (fillAlpha > 0) blendRawPixel(&row[px], fillCol, fillAlpha, sw);
        if (brdAlpha > 0)  blendRawPixel(&row[px], brdCol, brdAlpha, sw);
      }
    } else {
      for (int px = clL; px <= clR; px++) {
        bool isBrd = (px < lx + brdW) || (px > rx - brdW);
        if (fillAlpha > 0) blendRawPixel(&row[px], fillCol, fillAlpha, sw);
        if (isBrd && brdAlpha > 0) blendRawPixel(&row[px], brdCol, brdAlpha, sw);
      }
    }
  }
}

void sfFillAlphaCircle(LGFX_Sprite& spr, int cx, int cy, int r, uint16_t col, uint8_t alpha) {
  uint16_t* buf = (uint16_t*)spr.getBuffer();
  if (!buf || r <= 0 || alpha == 0) return;
  const int swW = spr.width(), swH = spr.height();
  const bool sw = isSwapped16(spr);
  int32_t clX, clY, clW, clH;
  spr.getClipRect(&clX, &clY, &clW, &clH);
  const int clX1 = clX + clW, clY1 = clY + clH;

  const int r2 = r * r;
  for (int dy = -r; dy <= r; dy++) {
    int py = cy + dy;
    if (py < clY || py >= clY1 || py < 0 || py >= swH) continue;
    int dxMax = (int)sqrtf((float)(r2 - dy * dy));
    int x0 = cx - dxMax, x1 = cx + dxMax;
    if (x0 < clX) x0 = clX; if (x0 < 0) x0 = 0;
    if (x1 >= clX1) x1 = clX1 - 1; if (x1 >= swW) x1 = swW - 1;
    uint16_t* row = buf + py * swW;
    for (int px = x0; px <= x1; px++) {
      blendRawPixel(&row[px], col, alpha, sw);
    }
  }
}

void sfFillRadialGlow(LGFX_Sprite& spr, int cx, int cy, int r, uint16_t col, uint8_t centerAlpha) {
  uint16_t* buf = (uint16_t*)spr.getBuffer();
  if (!buf || r <= 0 || centerAlpha == 0) return;
  const int swW = spr.width(), swH = spr.height();
  const bool sw = isSwapped16(spr);
  int32_t clX, clY, clW, clH;
  spr.getClipRect(&clX, &clY, &clW, &clH);
  const int clX1 = clX + clW, clY1 = clY + clH;

  const float invR2 = 1.0f / (float)(r * r);
  const int r2 = r * r;
  for (int dy = -r; dy <= r; dy++) {
    int py = cy + dy;
    if (py < clY || py >= clY1 || py < 0 || py >= swH) continue;
    int dy2 = dy * dy;
    int dxMax = (int)sqrtf((float)(r2 - dy2));
    int x0 = cx - dxMax, x1 = cx + dxMax;
    if (x0 < clX) x0 = clX; if (x0 < 0) x0 = 0;
    if (x1 >= clX1) x1 = clX1 - 1; if (x1 >= swW) x1 = swW - 1;
    uint16_t* row = buf + py * swW;
    for (int px = x0; px <= x1; px++) {
      int dx = px - cx;
      float d2 = (float)(dx * dx + dy2) * invR2;
      float falloff = 1.0f - d2;
      if (falloff <= 0.0f) continue;
      uint8_t a = (uint8_t)(falloff * falloff * (float)centerAlpha);
      if (a > 0) blendRawPixel(&row[px], col, a, sw);
    }
  }
}

void sfFillAlphaEllipse(LGFX_Sprite& spr, int cx, int cy, int rx, int ry, uint16_t col, uint8_t alpha) {
  uint16_t* buf = (uint16_t*)spr.getBuffer();
  if (!buf || rx <= 0 || ry <= 0 || alpha == 0) return;
  const int swW = spr.width(), swH = spr.height();
  const bool sw = isSwapped16(spr);
  int32_t clX, clY, clW, clH;
  spr.getClipRect(&clX, &clY, &clW, &clH);
  const int clX1 = clX + clW, clY1 = clY + clH;

  const float ry2 = (float)(ry * ry);
  for (int dy = -ry; dy <= ry; dy++) {
    int py = cy + dy;
    if (py < clY || py >= clY1 || py < 0 || py >= swH) continue;
    float f = 1.0f - ((float)(dy * dy) / ry2);
    if (f <= 0.0f) continue;
    int dxMax = (int)((float)rx * sqrtf(f));
    int x0 = cx - dxMax, x1 = cx + dxMax;
    if (x0 < clX) x0 = clX; if (x0 < 0) x0 = 0;
    if (x1 >= clX1) x1 = clX1 - 1; if (x1 >= swW) x1 = swW - 1;
    uint16_t* row = buf + py * swW;
    for (int px = x0; px <= x1; px++) {
      blendRawPixel(&row[px], col, alpha, sw);
    }
  }
}

void sfFillGradHBar(LGFX_Sprite& spr, int x, int y, int w, int h, int r, uint16_t colL, uint16_t colR) {
  uint16_t* buf = (uint16_t*)spr.getBuffer();
  if (!buf || w <= 0 || h <= 0) return;
  const int swW = spr.width(), swH = spr.height();
  const bool sw = isSwapped16(spr);
  if (r > h / 2) r = h / 2;
  if (r > w / 2) r = w / 2;

  for (int dy = 0; dy < h; dy++) {
    int py = y + dy;
    if (py < 0 || py >= swH) continue;
    int ins = 0;
    if (r > 0 && (dy < r || dy >= h - r)) {
      float ry = (float)r - (float)(dy < r ? dy : (h - 1 - dy)) - 0.5f;
      ins = (int)floorf((float)r - sqrtf(fmaxf(0.0f, (float)(r * r) - ry * ry)) + 0.5f);
    }
    int lx = x + ins, rx = x + w - 1 - ins;
    if (lx > rx) continue;
    uint16_t* row = buf + py * swW;
    for (int px = lx; px <= rx; px++) {
      if (px < 0 || px >= swW) continue;
      uint8_t t = (w > 1) ? (uint8_t)(((px - x) * 255) / (w - 1)) : 128;
      uint16_t c = blend565_255(colL, colR, t);
      row[px] = nativeToRaw(c, sw);
    }
  }
}

void sfFillAreaUnderCurve(LGFX_Sprite& spr, const int* xs, const int* ys, int n,
                          int baseY, uint16_t col, uint8_t topAlpha) {
  uint16_t* buf = (uint16_t*)spr.getBuffer();
  if (!buf || !xs || !ys || n < 2 || topAlpha == 0) return;
  const int swW = spr.width(), swH = spr.height();
  const bool sw = isSwapped16(spr);

  int minY = baseY;
  for (int i = 0; i < n; i++) if (ys[i] < minY) minY = ys[i];
  const int spanY = (baseY - minY) > 1 ? (baseY - minY) : 1;

  for (int i = 0; i < n - 1; i++) {
    int x0 = xs[i], y0 = ys[i];
    int x1 = xs[i + 1], y1 = ys[i + 1];
    if (x0 > x1) { int t = x0; x0 = x1; x1 = t; t = y0; y0 = y1; y1 = t; }
    int dx = x1 - x0;
    if (dx <= 0) continue;
    int pxEnd = (i == n - 2) ? x1 : (x1 - 1);
    for (int px = x0; px <= pxEnd; px++) {
      if (px < 0 || px >= swW) continue;
      int cy = y0 + ((y1 - y0) * (px - x0)) / dx;
      if (cy < 0) cy = 0;
      if (cy > baseY) continue;
      for (int py = cy; py <= baseY; py++) {
        if (py < 0 || py >= swH) continue;
        int a = ((baseY - py) * (int)topAlpha) / spanY;
        if (a > 0) blendRawPixel(&buf[py * swW + px], col, (uint8_t)a, sw);
      }
    }
  }
}

// ----- Векторные мини-значки -----
void sfIconSun(LGFX_Sprite& spr, int cx, int cy, int r, uint16_t col) {
  int core = r * 55 / 100;
  if (core < 2) core = 2;
  spr.fillCircle(cx, cy, core, col);
  for (int i = 0; i < 8; i++) {
    float a = i * 0.785398f;
    int x1 = cx + (int)lroundf(cosf(a) * (core + 2));
    int y1 = cy + (int)lroundf(sinf(a) * (core + 2));
    int x2 = cx + (int)lroundf(cosf(a) * r);
    int y2 = cy + (int)lroundf(sinf(a) * r);
    spr.drawLine(x1, y1, x2, y2, col);
  }
}

void sfIconMoon(LGFX_Sprite& spr, int cx, int cy, int r, uint16_t col) {
  spr.fillArc(cx, cy, r, r / 2, 115, 355, col);
}

void sfIconDrop(LGFX_Sprite& spr, int cx, int cy, int h, uint16_t col) {
  int r = h * 30 / 100;
  if (r < 2) r = 2;
  int topY = cy - h / 2;
  int botY = cy + h / 2 - r;
  spr.fillTriangle(cx, topY, cx - r, botY, cx + r, botY, col);
  spr.fillCircle(cx, botY, r, col);
}

void sfIconCloud(LGFX_Sprite& spr, int cx, int cy, int r, uint16_t col) {
  if (r < 3) r = 3;
  spr.fillCircle(cx - r * 2 / 3, cy + r / 5, r * 3 / 5, col);
  spr.fillCircle(cx, cy - r / 4, r * 4 / 5, col);
  spr.fillCircle(cx + r * 2 / 3, cy + r / 5, r / 2, col);
  spr.fillRoundRect(cx - r, cy + r / 8, r * 2, r * 3 / 5, r / 4, col);
}

void sfIconCheck(LGFX_Sprite& spr, int x, int y, int sz, uint16_t col) {
  int x1 = x, y1 = y + sz / 2;
  int x2 = x + sz * 38 / 100, y2 = y + sz - 1;
  int x3 = x + sz, y3 = y + 1;
  spr.drawLine(x1, y1, x2, y2, col);
  spr.drawLine(x1, y1 + 1, x2, y2 + 1, col);
  spr.drawLine(x2, y2, x3, y3, col);
  spr.drawLine(x2, y2 + 1, x3, y3 + 1, col);
}

void sfIconHouse(LGFX_Sprite& spr, int x, int y, int sz, uint16_t col) {
  int mid = x + sz / 2;
  int roofY = y + sz * 45 / 100;
  spr.drawLine(x, roofY, mid, y, col);
  spr.drawLine(mid, y, x + sz, roofY, col);
  spr.drawLine(x + 1, roofY, mid, y + 1, col);
  spr.drawLine(mid, y + 1, x + sz - 1, roofY, col);
  spr.drawRect(x + 2, roofY, sz - 4, sz - (roofY - y), col);
  spr.fillRect(mid - 2, y + sz - 5, 4, 5, col);
}

// ---------- Всплывающая навигационная плашка при свайпе ----------
static char     g_navTitle[48] = "";
static int      g_navIdx       = 0;
static int      g_navTotal     = 0;
static uint16_t g_navAccent    = 0x3DFD;
static uint32_t g_navUntilMs   = 0;

static constexpr int NAV_X = 210, NAV_Y = 6, NAV_W = 380, NAV_H = 44;

void sfNavToastShow(const char* title, int activeIdx, int totalDots,
                    uint16_t accentCol, uint32_t durationMs) {
  strlcpy(g_navTitle, title ? title : "", sizeof(g_navTitle));
  g_navIdx     = activeIdx;
  g_navTotal   = totalDots;
  g_navAccent  = accentCol;
  g_navUntilMs = millis() + durationMs;
  if (g_navUntilMs == 0) g_navUntilMs = 1;
}

bool sfNavToastActive() {
  if (!g_navUntilMs) return false;
  if ((int32_t)(millis() - g_navUntilMs) >= 0) {
    g_navUntilMs = 0;
    return false;
  }
  return true;
}

void sfNavToastClear() {
  g_navUntilMs = 0;
}

void sfNavToastRect(int& x, int& y, int& w, int& h) {
  x = NAV_X; y = NAV_Y; w = NAV_W; h = NAV_H;
}

static void drawNavDots(lgfx::LovyanGFX& dst, int cx, int cy, int active, int total, uint16_t acc) {
  if (total <= 1) return;
  const int dotW = 6, actW = 18, gap = 7, h = 5;
  const int totW = (total - 1) * (dotW + gap) + actW;
  int x = cx - totW / 2;
  const uint16_t cOff = 0x52AA;  // RGB(82, 85, 82) -> slate gray
  for (int i = 0; i < total; i++) {
    int w = (i == active) ? actW : dotW;
    dst.fillRoundRect(x, cy - h / 2, w, h, 2, (i == active) ? acc : cOff);
    x += w + gap;
  }
}

void sfNavToastDrawSprite(LGFX_Sprite& spr) {
  if (!sfNavToastActive()) return;
  sfFillGlassRoundRect(spr, NAV_X, NAV_Y, NAV_W, NAV_H, 22, 0x0842, 222, g_navAccent, 215);
  sfDrawFit(spr, g_navTitle, NAV_X + NAV_W / 2, NAV_Y + 17, NAV_W - 28,
            0xFFFF, SF_MC, SF15, SF12, SF12);
  drawNavDots(spr, NAV_X + NAV_W / 2, NAV_Y + 35, g_navIdx, g_navTotal, g_navAccent);
}

void sfNavToastDrawDirect(lgfx::LovyanGFX& dst) {
  if (!sfNavToastActive()) return;
  const uint16_t cBg = 0x0863;  // тёмный сланец
  dst.fillRoundRect(NAV_X, NAV_Y, NAV_W, NAV_H, 22, cBg);
  dst.drawRoundRect(NAV_X, NAV_Y, NAV_W, NAV_H, 22, g_navAccent);
  dst.drawRoundRect(NAV_X + 1, NAV_Y + 1, NAV_W - 2, NAV_H - 2, 21, g_navAccent);
  sfDrawFitOnBg(dst, g_navTitle, NAV_X + NAV_W / 2, NAV_Y + 17, NAV_W - 28,
                0xFFFF, cBg, SF_MC, SF15, SF12, SF12);
  drawNavDots(dst, NAV_X + NAV_W / 2, NAV_Y + 35, g_navIdx, g_navTotal, g_navAccent);
}
