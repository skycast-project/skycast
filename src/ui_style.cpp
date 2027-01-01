#include "ui_style.h"
#include "ui_fonts.h"
#include "settings.h"
#include "lgfx_crowpanel.h"
#include "config.h"
#include "v4_data.h"
#include "alarm.h"
#include "transport.h"
#include "audio_engine.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

enum UiSkyKind : uint8_t {
  USK_CLOUD = 0, USK_SUN, USK_NIGHT, USK_PART, USK_RAIN, USK_STORM, USK_SNOW
};

static char      s_wxIcon[4] = "03d";
static UiSkyKind s_skyKind   = USK_CLOUD;

static UiSkyKind classifySky(const char* code) {
  if (!code || !code[0]) return USK_CLOUD;
  bool night = (code[2] == 'n');
  if (strncmp(code, "01", 2) == 0) return night ? USK_NIGHT : USK_SUN;
  if (strncmp(code, "02", 2) == 0) return night ? USK_NIGHT : USK_PART;
  if (strncmp(code, "09", 2) == 0 || strncmp(code, "10", 2) == 0) return USK_RAIN;
  if (strncmp(code, "11", 2) == 0) return USK_STORM;
  if (strncmp(code, "13", 2) == 0) return USK_SNOW;
  return USK_CLOUD;
}

void uiStyleSetWeatherIcon(const char* code) {
  if (!code || !code[0]) return;
  strlcpy(s_wxIcon, code, sizeof(s_wxIcon));
  s_skyKind = classifySky(s_wxIcon);
}

uint32_t uiStyleSig() {
  uint32_t s = ((uint32_t)g_uiTheme & 0x07U);
  if (g_uiTheme == 1) s |= ((uint32_t)s_skyKind << 4);
  if (g_nightRedActive) s |= 0x80000000U;
  if (v4DynamicIslandEnabled()) {
    uint32_t rem = 0, tot = 0;
    if (audioIsSpeaking()) s |= 0x0100U;
    if (timerIsRunning(rem, tot)) s ^= ((rem & 0xFFFU) << 12) | 0x0200U;
    else if (timerIsRinging()) s |= 0x0400U;
  }
  return s;
}

uint16_t uiStyleBgBaseCol() {
  if (g_uiTheme == 2) return ST_RGB16(5, 7, 12);
  return ST_RGB16(8, 14, 26);
}

void uiStyleBg(LGFX_Sprite& spr, uint16_t glowAcc) {
  const int W = spr.width();
  const int H = spr.height();

  if (g_uiTheme == 2) {
    // 2: «Тёмная кабина OLED» — глубокий тёмный фон + деликатная приборная сетка 40×40
    spr.fillScreen(ST_RGB16(5, 7, 12));
    const uint16_t cGrid = ST_RGB16(10, 16, 26);
    for (int x = 40; x < W; x += 40) spr.drawFastVLine(x, 0, H, cGrid);
    for (int y = 40; y < H; y += 40) spr.drawFastHLine(0, y, W, cGrid);
    return;
  }

  if (g_uiTheme == 1) {
    // 1: «Живой фон по погоде» — сбалансированная тёмно-атмосферная палитра под текущее небо
    uint16_t cTop, cMid, cBot, cGlow;
    switch (s_skyKind) {
      case USK_SUN:
        cTop = ST_RGB16(12, 52, 96);  cMid = ST_RGB16(18, 72, 126); cBot = ST_RGB16(14, 38, 68);
        cGlow = ST_RGB16(251, 191, 36);
        break;
      case USK_NIGHT:
        cTop = ST_RGB16(5, 8, 22);    cMid = ST_RGB16(10, 18, 42);  cBot = ST_RGB16(14, 24, 52);
        cGlow = ST_RGB16(96, 165, 250);
        break;
      case USK_PART:
        cTop = ST_RGB16(14, 42, 78);  cMid = ST_RGB16(24, 62, 102); cBot = ST_RGB16(14, 30, 52);
        cGlow = ST_RGB16(251, 191, 36);
        break;
      case USK_RAIN:
        cTop = ST_RGB16(12, 24, 40);  cMid = ST_RGB16(20, 38, 60);  cBot = ST_RGB16(12, 22, 36);
        cGlow = ST_RGB16(56, 189, 248);
        break;
      case USK_STORM:
        cTop = ST_RGB16(12, 12, 30);  cMid = ST_RGB16(26, 20, 54);  cBot = ST_RGB16(14, 16, 36);
        cGlow = ST_RGB16(168, 85, 247);
        break;
      case USK_SNOW:
        cTop = ST_RGB16(16, 30, 52);  cMid = ST_RGB16(26, 46, 74);  cBot = ST_RGB16(14, 24, 42);
        cGlow = ST_RGB16(186, 230, 253);
        break;
      default: // USK_CLOUD
        cTop = ST_RGB16(18, 28, 46);  cMid = ST_RGB16(28, 42, 66);  cBot = ST_RGB16(14, 22, 36);
        cGlow = ST_RGB16(125, 211, 252);
        break;
    }
    sfFillGradient(spr, 0, 0, W, H, cTop, cMid, cBot, true);
    sfFillRadialGlow(spr, W * 18 / 100, 62, 210, glowAcc ? glowAcc : cGlow, s_skyKind == USK_SUN ? 62 : 44);
    if (s_skyKind == USK_NIGHT) {
      // Тонкий звёздный декор в верхней части фона
      static const int16_t kStars[][2] = {
        {74,28},{168,54},{292,22},{438,44},{572,26},{684,52},{746,34},{112,118},{636,104}
      };
      for (size_t i = 0; i < sizeof(kStars)/sizeof(kStars[0]); i++) {
        sfFillAlphaCircle(spr, kStars[i][0], kStars[i][1], (i & 1) ? 2 : 1, ST_RGB16(224, 242, 254), 140);
      }
    } else if (s_skyKind == USK_CLOUD || s_skyKind == USK_RAIN || s_skyKind == USK_SNOW) {
      sfFillAlphaEllipse(spr, 190, 48, 120, 24, ST_RGB16(203, 213, 225), 16);
      sfFillAlphaEllipse(spr, 610, 74, 145, 26, ST_RGB16(203, 213, 225), 14);
    }
    return;
  }

  // 0 (по умолчанию): «Атмосферное стекло» — глубокий сапфировый градиент + мягкое свечение
  sfFillGradient(spr, 0, 0, W, H, ST_RGB16(13, 24, 46), ST_RGB16(9, 16, 33), ST_RGB16(5, 9, 18), true);
  sfFillRadialGlow(spr, 160, 52, 220, glowAcc ? glowAcc : ST_RGB16(42, 138, 218), 46);
  sfFillRadialGlow(spr, 690, 420, 210, ST_RGB16(52, 76, 152), 34);
}

void uiStyleCard(LGFX_Sprite& spr, int x, int y, int w, int h, int r,
                 uint16_t borderAcc, uint16_t tintFill) {
  if (g_uiTheme == 2) {
    // Строгий OLED
    uint16_t bg  = tintFill ? tintFill : ST_RGB16(11, 16, 27);
    uint16_t brd = borderAcc ? borderAcc : ST_RGB16(36, 48, 68);
    spr.fillRoundRect(x, y, w, h, r, bg);
    spr.drawRoundRect(x, y, w, h, r, brd);
    return;
  }

  // Атмосферное стекло / Живой фон по погоде
  const uint16_t fill = tintFill ? tintFill : ST_RGB16(8, 14, 26);
  const uint8_t  fAlp = (g_uiTheme == 1) ? (tintFill ? 178 : 162) : (tintFill ? 172 : 152);
  const uint16_t brd  = borderAcc ? borderAcc : TFT_WHITE;
  const uint8_t  bAlp = borderAcc ? 196 : 44;
  sfFillGlassRoundRect(spr, x, y, w, h, r, fill, fAlp, brd, bAlp);

  // Тонкий 1px верхний световой блик (эффект гранёного стекла)
  if (w > r * 2 + 12 && h > 16) {
    uint16_t hiCol = borderAcc ? borderAcc : ST_RGB16(186, 214, 246);
    sfFillGlassRoundRect(spr, x + r, y + 1, w - r * 2, 1, 0, hiCol, borderAcc ? 90 : 48, 0, 0);
  }
}

void uiStyleBtn(LGFX_Sprite& spr, int x, int y, int w, int h, int r, bool active, uint16_t acc) {
  if (g_uiTheme == 2) {
    spr.fillRoundRect(x, y, w, h, r, active ? acc : ST_RGB16(20, 30, 48));
    spr.drawRoundRect(x, y, w, h, r, active ? acc : ST_LINE);
    return;
  }
  if (active) {
    sfFillGlassRoundRect(spr, x, y, w, h, r, acc, 224, TFT_WHITE, 70);
  } else {
    sfFillGlassRoundRect(spr, x, y, w, h, r, ST_RGB16(22, 34, 56), 166, TFT_WHITE, 48);
  }
}

void uiStyleHeader(LGFX_Sprite& spr, const char* title, const char* rightBtn, uint16_t acc) {
  uiStyleBg(spr, acc);

  // Живая капсула событий Dynamic Island в свободной центральной зоне шапки (рисуем сначала, чтобы заголовок подстроился)
  bool hasIsland = uiStyleDrawDynamicIsland(spr, true);

  // Деликатная акцентная метка слева от заголовка
  spr.fillRoundRect(24, 19, 5, 24, 2, acc ? acc : ST_CYAN);
  if (hasIsland) {
    sfDrawFit(spr, title, 38, 31, 294, ST_TEXT, SF_ML, SF26, SF20, SF15);
  } else {
    sfDrawFit(spr, title, 38, 31, 530, ST_TEXT, SF_ML, SF26, SF20, SF15);
  }

  tm t{};
  if (localTimeNow(&t)) {
    char tb[12];
    snprintf(tb, sizeof(tb), "%02d:%02d", t.tm_hour, t.tm_min);
    sfDraw(spr, SF26, tb, 672, 17, ST_TEXT, SF_TR);
  }

  // Стеклянная кнопка «< назад»
  if (rightBtn && rightBtn[0]) {
    uiStyleBtn(spr, 686, 15, 90, 32, 16, false, acc);
    sfDraw(spr, SF15, rightBtn, 731, 31, ST_SUB, SF_MC);
  }

  // Тонкая стеклянная линия-разделитель под шапкой
  if (g_uiTheme == 2) {
    spr.drawFastHLine(24, 59, 752, ST_LINE);
  } else {
    sfFillGlassRoundRect(spr, 24, 59, 752, 1, 0, TFT_WHITE, 42, 0, 0);
  }
}

bool uiStyleDrawDynamicIsland(LGFX_Sprite& spr, bool compactHeader) {
  if (!v4DynamicIslandEnabled() || sfNavToastActive()) return false;

  char leftTxt[68] = "";
  char rightTxt[28] = "";
  uint16_t dotCol = ST_CYAN;
  uint16_t rCol   = ST_GOLD;

  uint32_t rem = 0, tot = 0;
  char tLbl[32] = "";
  if (audioIsSpeaking()) {
    strlcpy(leftTxt, "Голосовой брифинг", sizeof(leftTxt));
    strlcpy(rightTxt, "ЭФИР", sizeof(rightTxt));
    dotCol = ST_CYAN;
    rCol   = ST_CYAN;
  } else if (timerIsRinging()) {
    strlcpy(leftTxt, timerLabel()[0] ? timerLabel() : "Таймер", sizeof(leftTxt));
    strlcpy(rightTxt, "ГОТОВО!", sizeof(rightTxt));
    dotCol = ST_ERR;
    rCol   = ST_ERR;
  } else if (timerIsRunning(rem, tot, tLbl, sizeof(tLbl))) {
    snprintf(leftTxt, sizeof(leftTxt), "Таймер%s%s", tLbl[0] ? " · " : "", tLbl);
    snprintf(rightTxt, sizeof(rightTxt), "%02lu:%02lu",
             (unsigned long)(rem / 60UL), (unsigned long)(rem % 60UL));
    dotCol = ST_ORG;
    rCol   = ST_GOLD;
  } else {
    int snoozeSec = 0;
    if (alarmIsSnoozed(snoozeSec)) {
      strlcpy(leftTxt, "Будильник отложен", sizeof(leftTxt));
      snprintf(rightTxt, sizeof(rightTxt), "%02d:%02d", snoozeSec / 60, snoozeSec % 60);
      dotCol = ST_GOLD;
      rCol   = ST_GOLD;
    } else {
      char bNum[16] = "", bStop[32] = "";
      int bMin = 999;
      if (transportNextBus(bNum, sizeof(bNum), bStop, sizeof(bStop), bMin) && bMin <= 5) {
        if (compactHeader) snprintf(leftTxt, sizeof(leftTxt), "Авт. %s", bNum);
        else               snprintf(leftTxt, sizeof(leftTxt), "Авт. %s · %s", bNum, bStop);
        if (bMin <= 0) strlcpy(rightTxt, "прибывает", sizeof(rightTxt));
        else           snprintf(rightTxt, sizeof(rightTxt), "через %d мин", bMin);
        dotCol = ST_OK;
        rCol   = ST_CYAN;
      } else {
        V4Sticker stk;
        v4StickerGet(stk);
        if (stk.active && stk.text[0]) {
          snprintf(leftTxt, sizeof(leftTxt), "%s: %s",
                   stk.sender[0] ? stk.sender : "Стикер", stk.text);
          strlcpy(rightTxt, stk.timeStr[0] ? stk.timeStr : "TG", sizeof(rightTxt));
          dotCol = ST_GOLD;
          rCol   = ST_OK;
        }
      }
    }
  }

  if (!leftTxt[0]) return false;

  const int h = compactHeader ? 28 : 34;
  const int y = compactHeader ? 16 : 10;
  int maxW = compactHeader ? 236 : 510;
  int rw = sfTextWidth(compactHeader ? SF12 : SF15, rightTxt);
  int lw = sfTextWidth(compactHeader ? SF12 : SF15, leftTxt);
  int w = 34 + lw + 18 + rw + 16;
  if (w > maxW) w = maxW;
  if (w < (compactHeader ? 164 : 280)) w = compactHeader ? 164 : 280;
  int x = compactHeader ? (460 - w / 2) : (400 - w / 2);
  if (compactHeader && x < 342) x = 342;
  if (compactHeader && x + w > 584) w = 584 - x;

  sfFillGlassRoundRect(spr, x, y, w, h, h / 2, ST_RGB16(5, 9, 18), 228, dotCol, 196);
  const int cy = y + h / 2;
  sfFillAlphaCircle(spr, x + 15, cy, 7, dotCol, 90);
  spr.fillCircle(x + 15, cy, 4, dotCol);

  SfFontId f = compactHeader ? SF12 : SF15;
  int rUsed = sfDraw(spr, f, rightTxt, x + w - 13, cy, rCol, SF_MR);
  int lMaxW = w - 34 - rUsed - 16;
  if (lMaxW > 30) {
    spr.setClipRect(x + 25, y + 2, lMaxW, h - 4);
    sfDrawFit(spr, leftTxt, x + 26, cy, lMaxW, ST_TEXT, SF_ML, f, SF12, SF12);
    spr.clearClipRect();
  }
  return true;
}

// ---------- Богатые многослойные векторные иконки погоды ----------
static void drawCloudLayered(LGFX_Sprite& spr, int cx, int cy, int r, uint16_t colBot, uint16_t colTop) {
  spr.fillCircle(cx - r * 72 / 100, cy + r * 14 / 100, r * 66 / 100, colBot);
  spr.fillCircle(cx + r * 74 / 100, cy + r * 16 / 100, r * 58 / 100, colBot);
  spr.fillRoundRect(cx - r * 95 / 100, cy + r * 8 / 100, r * 190 / 100, r * 68 / 100, max(2, r / 3), colBot);
  spr.fillCircle(cx, cy - r * 28 / 100, r * 84 / 100, colTop);
  spr.fillCircle(cx - r * 66 / 100, cy + r * 4 / 100, r * 58 / 100, colTop);
  spr.fillCircle(cx + r * 66 / 100, cy + r * 6 / 100, r * 50 / 100, colTop);
  spr.fillRoundRect(cx - r * 88 / 100, cy - r * 2 / 100, r * 176 / 100, r * 56 / 100, max(2, r / 3), colTop);
}

void uiStyleDrawWxIcon(LGFX_Sprite& spr, const char* code, int cx, int cy, int size) {
  UiSkyKind sk = classifySky(code);
  int r = size * 31 / 100;
  if (r < 6) r = 6;

  if (sk == USK_SUN) {
    sfFillRadialGlow(spr, cx, cy, size * 48 / 100, ST_GOLD, 130);
    spr.fillCircle(cx, cy, r * 78 / 100, ST_RGB16(253, 224, 71));
    spr.fillCircle(cx - r / 5, cy - r / 5, r * 42 / 100, ST_RGB16(254, 240, 138));
    uint16_t cRay = ST_RGB16(253, 224, 71);
    for (int i = 0; i < 8; i++) {
      float a = i * 0.785398f;
      int x1 = cx + (int)lroundf(cosf(a) * (r * 0.96f));
      int y1 = cy + (int)lroundf(sinf(a) * (r * 0.96f));
      int x2 = cx + (int)lroundf(cosf(a) * (r * 1.32f));
      int y2 = cy + (int)lroundf(sinf(a) * (r * 1.32f));
      spr.drawLine(x1, y1, x2, y2, cRay);
      if (size >= 48) {
        spr.drawLine(x1 + 1, y1, x2 + 1, y2, cRay);
        spr.drawLine(x1, y1 + 1, x2, y2 + 1, cRay);
      }
    }
  } else if (sk == USK_NIGHT) {
    sfFillRadialGlow(spr, cx, cy, size * 44 / 100, ST_RGB16(147, 197, 253), 75);
    spr.fillArc(cx, cy, r * 92 / 100, r * 46 / 100, 118, 355, ST_RGB16(191, 219, 254));
    spr.fillCircle(cx + r * 84 / 100, cy - r * 70 / 100, size >= 54 ? 3 : 2, ST_RGB16(254, 240, 138));
    spr.fillCircle(cx - r * 88 / 100, cy - r * 54 / 100, size >= 54 ? 2 : 1, ST_RGB16(254, 240, 138));
  } else if (sk == USK_PART) {
    sfFillRadialGlow(spr, cx - r * 48 / 100, cy - r * 44 / 100, r, ST_GOLD, 110);
    spr.fillCircle(cx - r * 48 / 100, cy - r * 44 / 100, r * 68 / 100, ST_GOLD);
    drawCloudLayered(spr, cx + r / 6, cy + r / 5, r, ST_RGB16(196, 212, 232), ST_RGB16(248, 250, 252));
  } else if (sk == USK_CLOUD) {
    drawCloudLayered(spr, cx - r * 26 / 100, cy - r * 22 / 100, r * 78 / 100, ST_RGB16(100, 116, 139), ST_RGB16(148, 163, 184));
    drawCloudLayered(spr, cx + r * 18 / 100, cy + r * 16 / 100, r, ST_RGB16(148, 163, 184), ST_RGB16(226, 232, 240));
  } else if (sk == USK_RAIN) {
    drawCloudLayered(spr, cx, cy - r * 22 / 100, r, ST_RGB16(100, 116, 139), ST_RGB16(203, 213, 225));
    for (int i = -1; i <= 1; i++) {
      int dx = cx + i * (r * 62 / 100);
      int dy = cy + r * 56 / 100 + ((i == 0) ? 4 : 0);
      spr.drawLine(dx, dy, dx - 3, dy + r * 46 / 100, ST_CYAN);
      spr.drawLine(dx + 1, dy, dx - 2, dy + r * 46 / 100, ST_CYAN);
    }
  } else if (sk == USK_STORM) {
    drawCloudLayered(spr, cx, cy - r * 28 / 100, r, ST_RGB16(71, 85, 105), ST_RGB16(148, 163, 184));
    uint16_t cBolt = ST_RGB16(250, 204, 21);
    spr.fillTriangle(cx + r / 6, cy + r / 5, cx - r * 46 / 100, cy + r, cx + 1, cy + r, cBolt);
    spr.fillTriangle(cx + 1, cy + r - 2, cx - r * 30 / 100, cy + r * 155 / 100, cx + r * 52 / 100, cy + r - 2, cBolt);
  } else { // USK_SNOW
    drawCloudLayered(spr, cx, cy - r * 22 / 100, r, ST_RGB16(148, 163, 184), ST_RGB16(226, 232, 240));
    uint16_t cSn = ST_RGB16(224, 242, 254);
    for (int i = -1; i <= 1; i++) {
      int dx = cx + i * (r * 64 / 100);
      int dy = cy + r * 62 / 100 + ((i == 0) ? 5 : 0);
      spr.fillCircle(dx, dy, size >= 54 ? 3 : 2, cSn);
    }
  }
}

void uiStyleDrawSunArc(LGFX_Sprite& spr, int x, int y, int w, int h, time_t sr, time_t ss) {
  int cx   = x + w / 2;
  int base = y + h - 18;
  int rx   = w * 42 / 100;
  int ry   = h - 28;
  if (ry < 14) ry = 14;

  spr.drawFastHLine(x + 8, base, w - 16, ST_RGB16(82, 102, 128));

  time_t nowT = time(nullptr);
  float prog = -1.0f;
  bool isDay = false;
  if (sr > 0 && ss > sr) {
    if (nowT >= sr && nowT <= ss) { prog = (float)(nowT - sr) / (float)(ss - sr); isDay = true; }
    else if (nowT > ss) prog = 1.0f;
    else prog = 0.0f;
  }

  const int STEPS = 72;
  int prevX = 0, prevY = 0;
  for (int i = 0; i <= STEPS; i++) {
    float f = (float)i / (float)STEPS;
    float a = 3.1415926f + f * 3.1415926f;
    int px = cx + (int)lroundf(cosf(a) * (float)rx);
    int py = base + (int)lroundf(sinf(a) * (float)ry);
    if (i > 0) {
      bool passed = (isDay && f <= prog);
      uint16_t col = passed ? ST_GOLD : ST_RGB16(136, 118, 72);
      spr.drawLine(prevX, prevY, px, py, col);
      spr.drawLine(prevX, prevY - 1, px, py - 1, col);
      if (passed) spr.drawLine(prevX, prevY + 1, px, py + 1, ST_RGB16(253, 224, 71));
    }
    prevX = px;
    prevY = py;
  }

  if (isDay && prog > 0.01f && prog < 0.99f) {
    float a = 3.1415926f + prog * 3.1415926f;
    int sx = cx + (int)lroundf(cosf(a) * (float)rx);
    int sy = base + (int)lroundf(sinf(a) * (float)ry);
    sfFillRadialGlow(spr, sx, sy, 14, ST_RGB16(253, 224, 71), 175);
    spr.fillCircle(sx, sy, 5, ST_RGB16(254, 240, 138));
    spr.fillCircle(sx, sy, 2, TFT_WHITE);
  }

  char b1[12] = "--:--", b2[12] = "--:--";
  if (sr > 0) { tm lt; localtime_r(&sr, &lt); snprintf(b1, sizeof(b1), "%02d:%02d", lt.tm_hour, lt.tm_min); }
  if (ss > 0) { tm lt; localtime_r(&ss, &lt); snprintf(b2, sizeof(b2), "%02d:%02d", lt.tm_hour, lt.tm_min); }

  const int ty = y + h - 7;
  sfIconSun(spr, x + 14, ty, 5, ST_GOLD);
  sfDraw(spr, SF12, b1, x + 24, ty, ST_SUB, SF_ML);

  sfIconMoon(spr, x + w - 14, ty, 5, ST_RGB16(147, 197, 253));
  sfDraw(spr, SF12, b2, x + w - 24, ty, ST_SUB, SF_MR);
}

int uiStyleDrawSourceBadge(LGFX_Sprite& spr, int x, int y, bool fromSensor, const char* label) {
  char txt[36];
  if (fromSensor) snprintf(txt, sizeof(txt), "%s", (label && label[0]) ? label : "ДАТЧИК");
  else            snprintf(txt, sizeof(txt), "%s", (label && label[0]) ? label : "ИНТЕРНЕТ");

  int tw = sfTextWidth(SF12, txt);
  int w  = tw + (fromSensor ? 32 : 34);
  int h  = 24;

  if (fromSensor) {
    sfFillGlassRoundRect(spr, x, y, w, h, 12, ST_RGB16(16, 185, 129), 64, ST_OK, 230);
    sfFillAlphaCircle(spr, x + 11, y + h / 2, 6, ST_OK, 85);
    spr.fillCircle(x + 11, y + h / 2, 3, ST_RGB16(110, 231, 183));
    sfDraw(spr, SF12, txt, x + 21, y + h / 2, ST_RGB16(110, 231, 183), SF_ML);
  } else {
    sfFillGlassRoundRect(spr, x, y, w, h, 12, ST_DIM, 44, ST_DIM, 125);
    sfIconCloud(spr, x + 12, y + h / 2 + 1, 5, ST_SUB);
    sfDraw(spr, SF12, txt, x + 23, y + h / 2, ST_SUB, SF_ML);
  }
  return w;
}

void uiStyleDrawMoon(LGFX_Sprite& spr, const uint16_t* src, int srcW, int srcH,
                     int dx, int dy, int sz, bool withHalo) {
  if (!src || srcW <= 0 || srcH <= 0 || sz <= 0) return;
  if (withHalo) {
    sfFillRadialGlow(spr, dx + sz / 2, dy + sz / 2, sz * 58 / 100, ST_RGB16(147, 197, 253), 48);
  }
  uint16_t* buf = (uint16_t*)spr.getBuffer();
  if (!buf) return;
  const int sw = spr.width(), sh = spr.height();
  const bool swapped = (spr.getColorDepth() == lgfx::color_depth_t::rgb565_2Byte);
  for (int y = 0; y < sz; y++) {
    int py = dy + y;
    if (py < 0 || py >= sh) continue;
    const uint16_t* srow = src + (y * srcH / sz) * srcW;
    uint16_t* drow = buf + py * sw;
    for (int x = 0; x < sz; x++) {
      int px = dx + x;
      if (px < 0 || px >= sw) continue;
      uint16_t p = srow[x * srcW / sz];
      if (p == 0x0000) continue;
      // Убираем едва заметный чёрный ореол вокруг луны
      if (((p >> 11) & 0x1F) < 2 && ((p >> 5) & 0x3F) < 3 && (p & 0x1F) < 2) continue;
      drow[px] = swapped ? (uint16_t)((p >> 8) | (p << 8)) : p;
    }
  }
}

void uiStyleDrawFlipCard(LGFX_Sprite& spr, int x, int y, int w, int h, const char* twoDigits) {
  const uint16_t cTop  = (g_uiTheme == 2) ? ST_RGB16(24, 30, 44) : ST_RGB16(22, 32, 50);
  const uint16_t cBot  = (g_uiTheme == 2) ? ST_RGB16(15, 20, 30) : ST_RGB16(14, 21, 35);
  const uint16_t cEdge = ST_RGB16(82, 102, 134);
  const uint16_t cSeam = ST_RGB16(6, 9, 16);
  const uint16_t cPin  = ST_RGB16(130, 148, 174);
  const int r = h >= 88 ? 14 : 10;

  // Глубокая тень под карточкой
  sfFillGlassRoundRect(spr, x + 2, y + 4, w, h, r, ST_RGB16(2, 4, 10), 130, 0, 0);
  spr.fillRoundRect(x, y, w, h, r, cBot);
  spr.fillRoundRect(x, y, w, h / 2 + 1, r, cTop);
  spr.fillRect(x, y + h / 2 - r / 2, w, r / 2 + 1, cTop);
  spr.drawRoundRect(x, y, w, h, r, cEdge);
  // Лёгкий верхний блик на верхней створке
  sfFillGlassRoundRect(spr, x + r, y + 1, w - r * 2, 1, 0, TFT_WHITE, 64, 0, 0);

  if (twoDigits && twoDigits[0]) {
    SfFontId fid = SF68;
    if (h >= 96 && sfTextWidth(SF96, twoDigits) <= w - 8) fid = SF96;
    else if (sfTextWidth(SF68, twoDigits) > w - 8) fid = SF34;
    sfDraw(spr, fid, twoDigits, x + w / 2, y + h / 2 + (fid == SF96 ? 1 : 0), ST_TEXT, SF_MC);
  }
  // Центральный шов перекидного механизма + петли по бокам
  spr.fillRect(x + 1, y + h / 2 - 1, w - 2, 3, cSeam);
  spr.fillRoundRect(x + 1, y + h / 2 - 7, 5, 14, 2, cPin);
  spr.fillRoundRect(x + w - 6, y + h / 2 - 7, 5, 14, 2, cPin);
}
