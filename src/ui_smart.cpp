#include "ui_smart.h"
#include "ui_fonts.h"
#include "ui_style.h"
#include "smart_home.h"
#include "integrations.h"
#include "alarm.h"
#include "lgfx_crowpanel.h"
#include "config.h"
#include <string.h>
#include <time.h>

#define RGB16(r, g, b) ((uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3)))
static inline uint16_t rgb24to16(uint32_t c) {
  return RGB16((c >> 16) & 0xFF, (c >> 8) & 0xFF, c & 0xFF);
}

static const uint16_t C_BG   = RGB16(6, 9, 16);
static const uint16_t C_TEXT = RGB16(248, 250, 252);
static const uint16_t C_DIM  = RGB16(148, 163, 184);
static const uint16_t C_MUTE = RGB16(92, 108, 132);
static const uint16_t C_LINE = RGB16(36, 48, 68);
static const uint16_t C_CARD = RGB16(15, 22, 36);
static const uint16_t C_OK   = RGB16(52, 211, 153);
static const uint16_t C_ACC  = RGB16(251, 191, 36);
static const uint16_t C_ERR  = RGB16(248, 113, 113);

static LGFX_Sprite spr(&gfx);
static bool        sprReady = false;
static uint32_t    lastDrawMs = 0;
static uint32_t    seenSmartVer = 0;
static char        toastText[48] = "";
static uint32_t    toastUntilMs = 0;

// Геометрия 6 плиток (3 × 2) + полоса 4 инфо-плиток HA + панель таймера
static const int BX0 = 24, BY0 = 66, BW = 240, BH = 96, BGAP = 10;
static const int IY  = 278, IH = 62;
static const int TY  = 350, TH = 82;

static void drawTile(int idx, const SmartBtn& b, uint32_t now) {
  int col = idx % 3;
  int row = idx / 3;
  int x = BX0 + col * (BW + BGAP);
  int y = BY0 + row * (BH + BGAP);

  bool flash = (b.lastPressMs != 0 && (uint32_t)(now - b.lastPressMs) < 550);
  uint16_t acc = rgb24to16(b.color);
  uint16_t bg  = flash ? RGB16(28, 46, 72) : (b.stateOn ? RGB16(20, 34, 54) : 0);
  uiStyleCard(spr, x, y, BW, BH, 16, (flash || b.stateOn) ? acc : 0, bg);
  if (b.stateOn || flash) {
    sfFillGlassRoundRect(spr, x, y, BW, BH, 16, acc, flash ? 46 : 22, acc, 220);
  }

  // Верхняя цветная полоска акцента
  spr.fillRoundRect(x + 16, y + 12, 54, 5, 2, acc);

  // Индикатор состояния справа сверху (с мягким свечением при ВКЛ)
  if (b.stateOn) sfFillAlphaCircle(spr, x + BW - 22, y + 20, 9, C_OK, 85);
  spr.fillCircle(x + BW - 22, y + 20, 5, b.stateOn ? C_OK : RGB16(54, 68, 90));

  // Подпись кнопки (гладкий Segoe UI с авто-подбором размера)
  const char* lbl = b.label[0] ? b.label : "Кнопка";
  sfDrawFit(spr, lbl, x + BW / 2, y + 48, BW - 22, C_TEXT, SF_MC, SF26, SF20, SF15);

  // Статус внизу плитки
  if (flash) {
    int tw = sfTextWidth(SF12, "Отправлено");
    int sx = x + BW / 2 - (tw + 14) / 2;
    sfIconCheck(spr, sx, y + BH - 20, 10, C_OK);
    sfDraw(spr, SF12, "Отправлено", sx + 14, y + BH - 15, C_OK, SF_ML);
  } else {
    sfDraw(spr, SF12, b.stateOn ? "ВКЛЮЧЕНО" : "Нажмите", x + BW / 2, y + BH - 15,
           b.stateOn ? C_OK : C_MUTE, SF_MC);
  }
}

static void drawInfoStrip() {
  const int gap = 10;
  const int w = (752 - gap * 3) / 4;  // 180
  for (int i = 0; i < SMART_INFO_COUNT; i++) {
    SmartInfo inf;
    if (!smartGetInfo(i, inf)) continue;
    int x = 24 + i * (w + gap);
    uiStyleCard(spr, x, IY, w, IH, 12, inf.hasVal ? RGB16(56, 189, 248) : 0);
    sfDrawFit(spr, inf.label[0] ? inf.label : "Датчик HA", x + 10, IY + 8, w - 20, C_DIM, SF_TL, SF12, SF12, SF12);
    char vb[44];
    if (inf.hasVal && inf.value[0]) {
      if (inf.unit[0]) snprintf(vb, sizeof(vb), "%s %s", inf.value, inf.unit);
      else             strlcpy(vb, inf.value, sizeof(vb));
      sfDrawFit(spr, vb, x + 10, IY + 30, w - 20, C_TEXT, SF_TL, SF20, SF15, SF12);
    } else {
      sfDraw(spr, SF15, "—", x + 10, IY + 32, C_MUTE, SF_TL);
    }
  }
}

static void drawTimerBar() {
  uint32_t rem = 0, tot = 0;
  char lbl[48] = "";
  bool running = timerIsRunning(rem, tot, lbl, sizeof(lbl));

  uiStyleCard(spr, 24, TY, 752, TH, 16, running ? C_ACC : 0);

  if (!running) {
    sfDraw(spr, SF20, "Таймер:", 42, TY + TH / 2, C_DIM, SF_ML);

    const int mins[4] = {5, 10, 15, 30};
    for (int i = 0; i < 4; i++) {
      int bx = 160 + i * 150;
      int by = TY + 15;
      int bw = 136, bh = 52;
      spr.fillRoundRect(bx, by, bw, bh, 12, RGB16(24, 36, 58));
      spr.drawRoundRect(bx, by, bw, bh, 12, C_LINE);
      char tbuf[16];
      snprintf(tbuf, sizeof(tbuf), "%d мин", mins[i]);
      sfDraw(spr, SF20, tbuf, bx + bw / 2, by + bh / 2, C_TEXT, SF_MC);
    }
  } else {
    char tbuf[24];
    uint32_t mm = rem / 60, ss = rem % 60;
    snprintf(tbuf, sizeof(tbuf), "%02lu:%02lu", (unsigned long)mm, (unsigned long)ss);
    sfDraw(spr, SF34, tbuf, 44, TY + TH / 2, C_ACC, SF_ML);

    int pw = 360, px = 176, py = TY + 42;
    spr.fillRoundRect(px, py, pw, 14, 7, RGB16(28, 40, 62));
    int fillW = tot > 0 ? (int)((uint64_t)rem * pw / tot) : 0;
    if (fillW > pw) fillW = pw;
    if (fillW > 6) sfFillGradHBar(spr, px, py, fillW, 14, 7, RGB16(245, 158, 11), RGB16(253, 224, 71));

    sfDraw(spr, SF15, lbl[0] ? lbl : "Кухонный таймер", px, TY + 16, C_DIM, SF_TL);

    // Кнопка +5 мин
    spr.fillRoundRect(554, TY + 15, 96, 52, 12, RGB16(24, 44, 72));
    spr.drawRoundRect(554, TY + 15, 96, 52, 12, C_ACC);
    sfDraw(spr, SF15, "+5 мин", 602, TY + 41, C_TEXT, SF_MC);

    // Кнопка Стоп
    spr.fillRoundRect(662, TY + 15, 98, 52, 12, RGB16(126, 28, 36));
    spr.drawRoundRect(662, TY + 15, 98, 52, 12, C_ERR);
    sfDraw(spr, SF15, "Стоп", 711, TY + 41, C_TEXT, SF_MC);
  }
}

static void drawAll() {
  if (!sprReady) return;
  const uint32_t now = millis();
  uiStyleHeader(spr, "Умный дом", "< назад", ST_OK);

  String mq = integrationsMqttStatus();
  bool mqOk = mq.startsWith("подключено");
  const char* mqTxt = mqOk ? "MQTT на связи" : "MQTT нет связи";
  int mw = sfTextWidth(SF12, mqTxt) + 28;
  sfFillGlassRoundRect(spr, 232, 18, mw, 26, 13,
                       mqOk ? RGB16(16, 185, 129) : RGB16(239, 68, 68), 46,
                       mqOk ? C_OK : C_ERR, 190);
  spr.fillCircle(245, 31, 4, mqOk ? C_OK : C_ERR);
  sfDraw(spr, SF12, mqTxt, 254, 31, mqOk ? RGB16(110, 231, 183) : RGB16(252, 165, 165), SF_ML);

  for (int i = 0; i < SMART_BTN_COUNT; i++) {
    SmartBtn b;
    if (smartGetBtn(i, b)) drawTile(i, b, now);
  }

  drawInfoStrip();
  drawTimerBar();

  // Подвал / тост
  if (toastText[0] && (int32_t)(toastUntilMs - now) > 0) {
    sfDraw(spr, SF15, toastText, 400, 448, C_ACC, SF_TC);
  } else {
    toastText[0] = 0;
    sfDraw(spr, SF12, "Нажмите плитку (MQTT) или таймер  •  Свайп влево/вправо — экраны",
           400, 450, C_MUTE, SF_TC);
  }

  sfNavToastDrawSprite(spr);
  gfxPushSpriteDiff(spr);
  lastDrawMs = now;
  seenSmartVer = smartVersion();
}

static int      lastSmartMin   = -1;
static bool     lastSmartMqOk  = false;
static bool     lastSmartToast = false;
static uint32_t lastSmartRem   = 0xFFFFFFFFUL;
static uint32_t lastSmartStSig = 0xFFFFFFFFUL;
static uint32_t flashClearAt   = 0;

void uiSmartOpen() {
  if (!sprReady) {
    spr.setPsram(true);
    spr.setColorDepth(16);
    sprReady = spr.createSprite(800, 480);
    if (!sprReady) return;
  }
  lastSmartMin = -1;
  drawAll();
}

void uiSmartTick() {
  if (!sprReady) return;
  const uint32_t now = millis();
  uint32_t rem = 0, tot = 0;
  bool timerRun = timerIsRunning(rem, tot);
  tm t;
  int curMin = localTimeNow(&t) ? (t.tm_hour * 60 + t.tm_min) : -2;
  bool mqOk = integrationsMqttStatus().startsWith("подключено");
  bool toastActive = (toastText[0] && (int32_t)(toastUntilMs - now) > 0);
  bool toastExpired = (toastText[0] && !toastActive);
  bool flashDone = (flashClearAt != 0 && (int32_t)(now - flashClearAt) >= 0);

  uint32_t stSig = uiStyleSig();
  bool need = (smartVersion() != seenSmartVer) ||
              (curMin != lastSmartMin) ||
              (mqOk != lastSmartMqOk) ||
              (toastActive != lastSmartToast) ||
              (stSig != lastSmartStSig) ||
              toastExpired || flashDone ||
              (timerRun && rem != lastSmartRem) ||
              (!timerRun && lastSmartRem != 0xFFFFFFFFUL);
  if (need) {
    if (flashDone) flashClearAt = 0;
    lastSmartMin   = curMin;
    lastSmartMqOk  = mqOk;
    lastSmartToast = toastActive;
    lastSmartStSig = stSig;
    lastSmartRem   = timerRun ? rem : 0xFFFFFFFFUL;
    drawAll();
  }
}

bool uiSmartTouch(int x, int y) {
  if (!sprReady) return true;
  if (y < 64) return true;

  for (int i = 0; i < SMART_BTN_COUNT; i++) {
    int col = i % 3;
    int row = i / 3;
    int bx = BX0 + col * (BW + BGAP);
    int by = BY0 + row * (BH + BGAP);
    if (x >= bx && x < bx + BW && y >= by && y < by + BH) {
      SmartBtn b;
      smartGetBtn(i, b);
      bool ok = smartPressBtn(i);
      snprintf(toastText, sizeof(toastText), "%s: %s",
               b.label[0] ? b.label : "Кнопка",
               ok ? "команда отправлена" : "MQTT не подключён");
      toastUntilMs = millis() + 2500;
      flashClearAt = millis() + 600;
      drawAll();
      return false;
    }
  }

  if (y >= TY && y <= TY + TH) {
    uint32_t rem = 0, tot = 0;
    if (!timerIsRunning(rem, tot)) {
      const int mins[4] = {5, 10, 15, 30};
      for (int i = 0; i < 4; i++) {
        int bx = 160 + i * 150;
        if (x >= bx && x < bx + 136) {
          timerStart((uint32_t)mins[i] * 60UL, "Кухонный таймер");
          snprintf(toastText, sizeof(toastText), "Таймер запущен на %d мин", mins[i]);
          toastUntilMs = millis() + 2500;
          drawAll();
          return false;
        }
      }
    } else {
      if (x >= 550 && x < 655) {
        timerStart(rem + 300UL, timerLabel());
        strlcpy(toastText, "Таймер: +5 минут", sizeof(toastText));
        toastUntilMs = millis() + 2000;
        drawAll();
        return false;
      }
      if (x >= 655 && x <= 776) {
        timerStop();
        strlcpy(toastText, "Таймер остановлен", sizeof(toastText));
        toastUntilMs = millis() + 2000;
        drawAll();
        return false;
      }
    }
  }
  return false;
}

void uiSmartClose() {
  if (sprReady) {
    spr.deleteSprite();
    sprReady = false;
  }
}
