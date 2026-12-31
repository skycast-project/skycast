#pragma once
#include <Arduino.h>
#include <LovyanGFX.hpp>

// Встроенные 4-битные сглаженные шрифты Segoe UI (ASCII + полная кириллица + символы)
enum SfFontId : uint8_t {
  SF12 = 0,  // 12px Bold (подписи карточек, бейджи, компас С/Ю/В/З, оси графиков)
  SF15 = 1,  // 15px SemiBold (даты, капсулы, восход/закат, 5-дневный список)
  SF20 = 2,  // 20px Bold (описание погоды, кнопки Умного дома, мин/макс прогноза)
  SF26 = 3,  // 26px Bold (город, заголовки экранов, температура дома)
  SF34 = 4,  // 34px Bold (барометр, крупные показатели дома, номера маршрутов)
  SF68 = 5,  // 66px Bold (цифры Hero-температуры на Живом Небе, Кабине PRO, Дома)
  SF96 = 6   // 94px Light (гигантская тонкая температура на Скандинавской открытке)
};

enum SfAlign : uint8_t {
  SF_TL = 0, SF_TC, SF_TR,
  SF_ML,     SF_MC, SF_MR,
  SF_BL,     SF_BC, SF_BR
};

// Измерение и сглаженная отрисовка текста (альфа-смешивание прямо в буфере LGFX_Sprite)
int sfTextWidth(SfFontId fid, const char* s);
int sfLineHeight(SfFontId fid);

int sfDraw(LGFX_Sprite& spr, SfFontId fid, const char* s, int x, int y,
           uint16_t fg, SfAlign align = SF_TL);

int sfDrawFit(LGFX_Sprite& spr, const char* s, int x, int y, int maxW,
              uint16_t fg, SfAlign align, SfFontId f1, SfFontId f2, SfFontId f3);

// Отрисовка прямо на gfx с гладким смешиванием к цвету фона bg (для экранов без спрайта)
int sfDrawOnBg(lgfx::LovyanGFX& dst, SfFontId fid, const char* s, int x, int y,
               uint16_t fg, uint16_t bg, SfAlign align = SF_TL);

int sfDrawFitOnBg(lgfx::LovyanGFX& dst, const char* s, int x, int y, int maxW,
                  uint16_t fg, uint16_t bg, SfAlign align, SfFontId f1, SfFontId f2, SfFontId f3);

// ----- Графические примитивы высокого качества для LGFX_Sprite (PSRAM) -----

// Плавный 1px градиент с 2x2 дизерингом (без горизонтальных «ступенек» RGB565)
void sfFillGradient(LGFX_Sprite& spr, int x, int y, int w, int h,
                    uint16_t cTop, uint16_t cMid, uint16_t cBot, bool diagonal = false);

// Полупрозрачная «стеклянная» карточка со скруглением и тонкой светлой рамкой
void sfFillGlassRoundRect(LGFX_Sprite& spr, int x, int y, int w, int h, int r,
                          uint16_t fillCol, uint8_t fillAlpha,
                          uint16_t brdCol, uint8_t brdAlpha);

// Полупрозрачный круг / радиальное свечение / эллипс
void sfFillAlphaCircle(LGFX_Sprite& spr, int cx, int cy, int r, uint16_t col, uint8_t alpha);
void sfFillRadialGlow(LGFX_Sprite& spr, int cx, int cy, int r, uint16_t col, uint8_t centerAlpha);
void sfFillAlphaEllipse(LGFX_Sprite& spr, int cx, int cy, int rx, int ry, uint16_t col, uint8_t alpha);

// Горизонтальная градиентная капсула (например, голубой -> янтарный для прогноза 5 дней)
void sfFillGradHBar(LGFX_Sprite& spr, int x, int y, int w, int h, int r, uint16_t colL, uint16_t colR);

// Вертикальная полупрозрачная заливка под ломаной кривой (метеограф 24ч, графики «Дома»)
void sfFillAreaUnderCurve(LGFX_Sprite& spr, const int* xs, const int* ys, int n,
                          int baseY, uint16_t col, uint8_t topAlpha);

// Чёткие векторные мини-значки (заменяют отсутствующие в шрифтах ☀ ☾ 💧 ☁ ✓)
void sfIconSun(LGFX_Sprite& spr, int cx, int cy, int r, uint16_t col);
void sfIconMoon(LGFX_Sprite& spr, int cx, int cy, int r, uint16_t col);
void sfIconDrop(LGFX_Sprite& spr, int cx, int cy, int h, uint16_t col);
void sfIconCloud(LGFX_Sprite& spr, int cx, int cy, int r, uint16_t col);
void sfIconCheck(LGFX_Sprite& spr, int x, int y, int sz, uint16_t col);
void sfIconHouse(LGFX_Sprite& spr, int x, int y, int sz, uint16_t col);

// Всплывающая навигационная плашка при свайпе экранов / тем погоды (автоскрытие)
void sfNavToastShow(const char* title, int activeIdx, int totalDots,
                    uint16_t accentCol, uint32_t durationMs = 1500);
bool sfNavToastActive();
void sfNavToastClear();
void sfNavToastRect(int& x, int& y, int& w, int& h);
void sfNavToastDrawSprite(LGFX_Sprite& spr);
void sfNavToastDrawDirect(lgfx::LovyanGFX& dst);
