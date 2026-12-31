#include "ui_v3.h"
#include "ui_fonts.h"
#include "ui_style.h"
#include "lgfx_crowpanel.h"
#include "settings.h"
#include "extra_data.h"
#include "integrations.h"
#include "wsensors.h"
#include "telegram.h"
#include "audio_engine.h"
#include <WiFi.h>
#include <esp_heap_caps.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#define V3_RGB16(r, g, b) ((uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3)))

// Разделяемый PSRAM-спрайт и хелперы из ui_v3_a.cpp
// Общий PSRAM-спрайт объявлен в ui_v3.h

static const uint16_t C_BG   = V3_RGB16(6, 9, 16);
static const uint16_t C_CARD = V3_RGB16(15, 22, 36);
static const uint16_t C_BTN  = V3_RGB16(24, 34, 54);
static const uint16_t C_LINE = V3_RGB16(36, 48, 68);
static const uint16_t C_TEXT = V3_RGB16(248, 250, 252);
static const uint16_t C_DIM  = V3_RGB16(148, 163, 184);
static const uint16_t C_MUTE = V3_RGB16(96, 112, 136);
static const uint16_t C_CYAN = V3_RGB16(56, 189, 248);
static const uint16_t C_GOLD = V3_RGB16(251, 191, 36);
static const uint16_t C_OK   = V3_RGB16(52, 211, 153);
static const uint16_t C_ERR  = V3_RGB16(248, 113, 113);

static uint32_t v3TimeSigB() {
  tm t;
  uint32_t tmPart = localTimeNow(&t) ? (uint32_t)(t.tm_hour * 60 + t.tm_min) : 0xFFFFU;
  return tmPart ^ (uiStyleSig() << 16);
}

// ============================================================================
// 16: КАМЕРА / ДОМОФОН (до 3 локальных HTTP JPEG-камер)
// ============================================================================
static uint32_t s_camLastSig = 0;

static bool parseJpegSize(const uint8_t* data, size_t len, int& w, int& h) {
  if (!data || len < 16 || data[0] != 0xFF || data[1] != 0xD8) return false;
  size_t i = 2;
  while (i + 9 < len) {
    if (data[i] != 0xFF) { i++; continue; }
    while (i < len && data[i] == 0xFF) i++;
    if (i >= len) break;
    uint8_t marker = data[i++];
    if (marker == 0xD8 || marker == 0xD9 || marker == 0x01 || (marker >= 0xD0 && marker <= 0xD7)) continue;
    if (i + 2 > len) break;
    uint16_t segLen = (uint16_t)((data[i] << 8) | data[i + 1]);
    if (segLen < 2 || i + segLen > len) break;
    if ((marker >= 0xC0 && marker <= 0xC3) || (marker >= 0xC5 && marker <= 0xC7) ||
        (marker >= 0xC9 && marker <= 0xCB) || (marker >= 0xCD && marker <= 0xCF)) {
      if (segLen >= 7) {
        h = (data[i + 3] << 8) | data[i + 4];
        w = (data[i + 5] << 8) | data[i + 6];
        return (w > 0 && h > 0);
      }
    }
    i += segLen;
  }
  return false;
}

static void drawCam() {
  if (!uiV3EnsureSprite()) return;
  int active = extraCamActiveIdx();
  CamCfg cfg;
  extraCamGetCfg(active, cfg);
  char title[48];
  snprintf(title, sizeof(title), "Камера: %s", cfg.name[0] ? cfg.name : "Домофон");
  uiV3DrawHeader(title);

  // Область кадра: (24, 68, 752, 336)
  const int vx = 24, vy = 68, vw = 752, vh = 336;
  g_v3Spr.fillRoundRect(vx, vy, vw, vh, 14, V3_RGB16(8, 12, 20));
  g_v3Spr.drawRoundRect(vx, vy, vw, vh, 14, C_LINE);

  size_t len = 0; uint32_t seq = 0; char err[64] = "";
  const uint8_t* jpg = extraCamLockFrame(len, seq, err, sizeof(err));
  bool drew = false;
  if (jpg && len > 32) {
    int jw = 0, jh = 0;
    float sc = 1.0f;
    int dx = vx + 4, dy = vy + 4;
    if (parseJpegSize(jpg, len, jw, jh)) {
      float sx = (float)(vw - 8) / (float)jw;
      float sy = (float)(vh - 8) / (float)jh;
      sc = (sx < sy) ? sx : sy;
      if (sc > 2.0f) sc = 2.0f;
      int rw = (int)lroundf(jw * sc);
      int rh = (int)lroundf(jh * sc);
      dx = vx + (vw - rw) / 2;
      dy = vy + (vh - rh) / 2;
    }
    g_v3Spr.setClipRect(vx + 4, vy + 4, vw - 8, vh - 8);
    drew = g_v3Spr.drawJpg(jpg, (uint32_t)len, dx, dy, vw - 8, vh - 8, 0, 0, sc, sc);
    g_v3Spr.clearClipRect();
  }
  extraCamUnlockFrame();

  if (!drew) {
    sfDraw(g_v3Spr, SF26, cfg.url[0] ? "Ожидание кадра..." : "Камера не настроена",
           400, 198, cfg.url[0] ? C_CYAN : C_GOLD, SF_MC);
    if (err[0]) {
      sfDrawFit(g_v3Spr, err, 400, 240, 680, C_ERR, SF_MC, SF15, SF12, SF12);
    } else if (!cfg.url[0]) {
      sfDraw(g_v3Spr, SF15, "Укажите HTTP JPEG URL камеры в /settings/v3", 400, 242, C_DIM, SF_MC);
      sfDraw(g_v3Spr, SF12, "Поддерживаются ESP32-CAM, Frigate, Home Assistant snapshot, IP-камеры", 400, 274, C_MUTE, SF_MC);
    } else {
      sfDrawFit(g_v3Spr, cfg.url, 400, 242, 680, C_MUTE, SF_MC, SF12, SF12, SF12);
    }
  } else {
    // Бейдж LIVE
    g_v3Spr.fillRoundRect(vx + 14, vy + 12, 74, 24, 12, V3_RGB16(180, 32, 32));
    sfDraw(g_v3Spr, SF12, "LIVE", vx + 51, vy + 24, C_TEXT, SF_MC);
  }

  // Нижняя панель выбора 3 камер + кнопка Обновить (y=414..468)
  const int by = 414, bh = 52;
  for (int i = 0; i < V3_CAM_MAX; i++) {
    CamCfg c; extraCamGetCfg(i, c);
    int bx = 24 + i * 194;
    bool sel = (i == active);
    uiStyleCard(g_v3Spr, bx, by, 184, bh, 12, sel ? C_CYAN : 0, sel ? V3_RGB16(20, 44, 72) : 0);
    char lb[28];
    if (c.name[0]) strlcpy(lb, c.name, sizeof(lb));
    else snprintf(lb, sizeof(lb), "Камера %d", i + 1);
    sfDrawFit(g_v3Spr, lb, bx + 92, by + bh / 2, 168, sel ? C_TEXT : C_DIM, SF_MC, SF15, SF12, SF12);
  }
  g_v3Spr.fillRoundRect(606, by, 170, bh, 12, C_BTN);
  g_v3Spr.drawRoundRect(606, by, 170, bh, 12, C_CYAN);
  sfDraw(g_v3Spr, SF15, "Обновить кадр", 691, by + bh / 2, C_CYAN, SF_MC);

  sfNavToastDrawSprite(g_v3Spr);
  gfxPushSpriteDiff(g_v3Spr);
}

void uiCamOpen(int camIdx) {
  if (camIdx >= 0 && camIdx < V3_CAM_MAX) extraCamSetActive(camIdx);
  extraCamSetScreenActive(true);
  extraCamRequestFetch(true);
  s_camLastSig = 0xFFFFFFFFUL;
  drawCam();
}

void uiCamTick() {
  size_t len = 0; uint32_t seq = 0; char err[16] = "";
  extraCamLockFrame(len, seq, err, sizeof(err));
  extraCamUnlockFrame();
  uint32_t sig = (seq << 12) ^ (extraCamActiveIdx() << 8) ^ (v3TimeSigB() & 0xFF) ^ (err[0] << 16) ^ uiStyleSig();
  if (sig != s_camLastSig) {
    s_camLastSig = sig;
    drawCam();
  }
}

bool uiCamTouch(int x, int y) {
  if (x >= 680 && y <= 60) return true;
  if (y >= 410) {
    for (int i = 0; i < V3_CAM_MAX; i++) {
      int bx = 24 + i * 194;
      if (x >= bx && x <= bx + 184) {
        extraCamSetActive(i);
        s_camLastSig = 0xFFFFFFFFUL;
        drawCam();
        return false;
      }
    }
    if (x >= 606) {
      extraCamRequestFetch(true);
      s_camLastSig = 0xFFFFFFFFUL;
      drawCam();
      return false;
    }
  }
  return false;
}

// ============================================================================
// 17: ПРИКРОВАТНЫЙ НОЧНИК / ЛАМПА
// ============================================================================
static uint8_t  s_lampMode    = 0;     // 0=Янтарь, 1=Свеча, 2=Закат, 3=Океан, 4=Радуга
static uint8_t  s_lampSleep   = 0;     // 0=Выкл, 1=15м, 2=30м, 3=60м
static uint32_t s_lampOffAtMs = 0;
static bool     s_lampHud     = true;
static uint32_t s_lampLastMs  = 0;
static uint8_t  s_lampPhase   = 0;
static uint32_t s_lampSig     = 0;

static const uint16_t LAMP_SWATCH[5] = {
  V3_RGB16(255, 176, 64),   // Янтарь
  V3_RGB16(255, 118, 28),   // Свеча
  V3_RGB16(232, 82, 128),   // Закат
  V3_RGB16(36, 168, 212),   // Океан
  V3_RGB16(168, 96, 255)    // Радуга
};
static const char* const LAMP_NAMES[5] = { "Янтарь", "Свеча", "Закат", "Океан", "Радуга" };

static void drawLamp() {
  if (!uiV3EnsureSprite()) return;
  uint16_t cTop, cMid, cBot, glowCol;
  switch (s_lampMode) {
    case 0: // Тёплый янтарь
      cTop = V3_RGB16(110, 56, 12); cMid = V3_RGB16(188, 108, 24); cBot = V3_RGB16(238, 152, 42);
      glowCol = V3_RGB16(255, 208, 110);
      break;
    case 1: { // Свеча (мягкое дыхание раз в 2 с)
      int d = (s_lampPhase % 4 == 0) ? 10 : ((s_lampPhase % 4 == 2) ? -10 : 0);
      cTop = V3_RGB16(82, 26, 6);
      cMid = V3_RGB16(196 + d, 78 + d / 2, 14);
      cBot = V3_RGB16(245, 134 + d, 28);
      glowCol = V3_RGB16(255, 196, 84);
      break;
    }
    case 2: // Закат
      cTop = V3_RGB16(54, 18, 72); cMid = V3_RGB16(178, 56, 98); cBot = V3_RGB16(245, 136, 62);
      glowCol = V3_RGB16(255, 178, 112);
      break;
    case 3: // Океан
      cTop = V3_RGB16(6, 28, 56); cMid = V3_RGB16(14, 78, 126); cBot = V3_RGB16(28, 148, 168);
      glowCol = V3_RGB16(102, 232, 248);
      break;
    default: { // Мягкая радуга / аврора
      static const uint16_t rTop[4] = { V3_RGB16(56, 22, 110), V3_RGB16(16, 72, 118), V3_RGB16(18, 92, 76), V3_RGB16(112, 32, 78) };
      static const uint16_t rMid[4] = { V3_RGB16(138, 48, 178), V3_RGB16(36, 142, 196), V3_RGB16(48, 172, 116), V3_RGB16(204, 72, 112) };
      static const uint16_t rBot[4] = { V3_RGB16(220, 112, 152), V3_RGB16(96, 212, 218), V3_RGB16(148, 216, 96), V3_RGB16(242, 154, 82) };
      uint8_t idx = s_lampPhase & 3;
      cTop = rTop[idx]; cMid = rMid[idx]; cBot = rBot[idx];
      glowCol = V3_RGB16(255, 244, 220);
      break;
    }
  }
  sfFillGradient(g_v3Spr, 0, 0, 800, 480, cTop, cMid, cBot, false);
  sfFillRadialGlow(g_v3Spr, 400, 220, 260, glowCol, 92);

  // Мягкие часы в левом верхнем углу (удобно ночью без ослепления)
  tm t;
  if (localTimeNow(&t)) {
    char tb[12]; snprintf(tb, sizeof(tb), "%02d:%02d", t.tm_hour, t.tm_min);
    sfDraw(g_v3Spr, SF68, tb, 32, 22, V3_RGB16(255, 248, 232), SF_TL);
  }
  if (s_lampOffAtMs > 0) {
    int32_t rem = (int32_t)(s_lampOffAtMs - millis()) / 1000;
    if (rem > 0) {
      char sb[32]; snprintf(sb, sizeof(sb), "Сон через %d:%02d", (int)(rem / 60), (int)(rem % 60));
      sfFillGlassRoundRect(g_v3Spr, 540, 28, 236, 38, 19, V3_RGB16(0, 0, 0), 96, V3_RGB16(255, 255, 255), 50);
      sfDraw(g_v3Spr, SF15, sb, 658, 47, C_TEXT, SF_MC);
    }
  }

  if (s_lampHud) {
    // Нижняя полупрозрачная панель управления (y=402..468)
    sfFillGlassRoundRect(g_v3Spr, 20, 402, 760, 64, 18, V3_RGB16(10, 12, 18), 160, V3_RGB16(255, 255, 255), 52);
    for (int i = 0; i < 5; i++) {
      int bx = 32 + i * 95;
      bool sel = (i == s_lampMode);
      g_v3Spr.fillRoundRect(bx, 412, 87, 44, 12, sel ? V3_RGB16(255, 255, 255) : V3_RGB16(24, 28, 38));
      g_v3Spr.fillCircle(bx + 14, 434, 7, LAMP_SWATCH[i]);
      sfDraw(g_v3Spr, SF12, LAMP_NAMES[i], bx + 53, 434, sel ? C_BG : C_TEXT, SF_MC);
    }
    // Кнопка таймера сна (x=512..668)
    static const char* const sleepLbl[4] = { "Сон: выкл", "Сон: 15 м", "Сон: 30 м", "Сон: 60 м" };
    g_v3Spr.fillRoundRect(514, 412, 152, 44, 12, s_lampSleep ? V3_RGB16(32, 64, 96) : V3_RGB16(24, 28, 38));
    g_v3Spr.drawRoundRect(514, 412, 152, 44, 12, s_lampSleep ? C_CYAN : C_LINE);
    sfDraw(g_v3Spr, SF15, sleepLbl[s_lampSleep], 590, 434, C_TEXT, SF_MC);

    // Кнопка выхода (x=676..766)
    g_v3Spr.fillRoundRect(676, 412, 92, 44, 12, V3_RGB16(36, 42, 54));
    sfDraw(g_v3Spr, SF15, "Выход", 722, 434, C_TEXT, SF_MC);
  }

  sfNavToastDrawSprite(g_v3Spr);
  gfxPushSpriteDiff(g_v3Spr);
}

void uiLampOpen() {
  s_lampHud = true;
  s_lampSig = 0xFFFFFFFFUL;
  s_lampLastMs = millis();
  drawLamp();
}

void uiLampTick() {
  uint32_t now = millis();
  if (s_lampOffAtMs > 0 && (int32_t)(now - s_lampOffAtMs) >= 0) {
    s_lampOffAtMs = 0;
    s_lampSleep = 0;
    extraSetAway(true, false); // мягко гасим экран по таймеру сна
    return;
  }
  uint32_t animPeriod = (s_lampMode == 1) ? 2200UL : ((s_lampMode == 4) ? 3500UL : 15000UL);
  if ((uint32_t)(now - s_lampLastMs) >= animPeriod) {
    s_lampLastMs = now;
    if (s_lampMode == 1 || s_lampMode == 4) s_lampPhase++;
  }
  uint32_t remMin = s_lampOffAtMs ? ((uint32_t)((int32_t)(s_lampOffAtMs - now) / 1000) / 10) : 0;
  uint32_t sig = (v3TimeSigB() << 16) ^ ((uint32_t)s_lampMode << 12) ^ ((uint32_t)s_lampPhase << 4) ^
                 ((uint32_t)s_lampHud << 2) ^ (remMin << 8);
  if (sig != s_lampSig) {
    s_lampSig = sig;
    drawLamp();
  }
}

bool uiLampTouch(int x, int y) {
  if (s_lampHud && y >= 398) {
    if (x >= 676) return true; // Выход
    if (x >= 514 && x < 672) {
      s_lampSleep = (s_lampSleep + 1) % 4;
      static const uint32_t mins[4] = { 0, 15, 30, 60 };
      s_lampOffAtMs = mins[s_lampSleep] ? (millis() + mins[s_lampSleep] * 60000UL) : 0;
      s_lampSig = 0xFFFFFFFFUL;
      drawLamp();
      return false;
    }
    for (int i = 0; i < 5; i++) {
      int bx = 32 + i * 95;
      if (x >= bx && x <= bx + 87) {
        s_lampMode = i;
        s_lampSig = 0xFFFFFFFFUL;
        drawLamp();
        return false;
      }
    }
    return false;
  }
  // Тап по основной области: показать/скрыть панель
  s_lampHud = !s_lampHud;
  s_lampSig = 0xFFFFFFFFUL;
  drawLamp();
  return false;
}

// ============================================================================
// 18: МОНИТОР ДОМА, СЕТИ И БАТАРЕЕК
// ============================================================================
static uint32_t s_netSig = 0;

static void drawNet() {
  if (!uiV3EnsureSprite()) return;
  uiV3DrawHeader("Сеть и батарейки");

  // Кнопка «Пинг сейчас» в шапке (x=410..558)
  g_v3Spr.fillRoundRect(410, 16, 148, 32, 16, C_BTN);
  g_v3Spr.drawRoundRect(410, 16, 148, 32, 16, C_CYAN);
  sfDraw(g_v3Spr, SF12, "Проверить сеть", 484, 32, C_CYAN, SF_MC);

  // Левая колонка: Сетевые хосты (x=24..414, y=72..460)
  uiStyleCard(g_v3Spr, 24, 72, 390, 388, 16);
  sfDraw(g_v3Spr, SF15, "УЗЛЫ ЛОКАЛЬНОЙ СЕТИ", 42, 86, C_CYAN, SF_TL);

  for (int i = 0; i < V3_HOST_MAX; i++) {
    NetHost h;
    if (!extraHostGet(i, h)) continue;
    int ry = 114 + i * 54;
    bool cfgd = (h.host[0] != 0);
    g_v3Spr.fillRoundRect(36, ry, 366, 46, 10, V3_RGB16(12, 18, 30));
    g_v3Spr.drawRoundRect(36, ry, 366, 46, 10, cfgd ? (h.online ? V3_RGB16(24, 72, 54) : V3_RGB16(82, 28, 34)) : C_LINE);
    uint16_t dot = !cfgd ? C_MUTE : (h.online ? C_OK : C_ERR);
    g_v3Spr.fillCircle(54, ry + 23, 6, dot);

    char nm[32];
    if (h.name[0]) strlcpy(nm, h.name, sizeof(nm));
    else if (cfgd) strlcpy(nm, h.host, sizeof(nm));
    else snprintf(nm, sizeof(nm), "Слот %d (пусто)", i + 1);
    sfDrawFit(g_v3Spr, nm, 70, ry + 15, 200, cfgd ? C_TEXT : C_MUTE, SF_ML, SF15, SF12, SF12);
    if (cfgd) {
      char hp[64]; snprintf(hp, sizeof(hp), "%s:%u", h.host, (unsigned)h.port);
      sfDrawFit(g_v3Spr, hp, 70, ry + 34, 210, C_MUTE, SF_ML, SF12, SF12, SF12);
      char ms[24];
      if (h.online && h.pingMs >= 0) snprintf(ms, sizeof(ms), "%d мс", (int)h.pingMs);
      else strlcpy(ms, "офлайн", sizeof(ms));
      sfDraw(g_v3Spr, SF15, ms, 390, ry + 23, h.online ? C_OK : C_ERR, SF_MR);
    }
  }

  // Правая колонка: Датчики Wi-Fi и батарейки (x=428..776, y=72..460)
  uiStyleCard(g_v3Spr, 428, 72, 348, 388, 16);
  sfDraw(g_v3Spr, SF15, "ДАТЧИКИ Wi-Fi И БАТАРЕЙКИ", 446, 86, C_GOLD, SF_TL);

  int cnt = wsensorsCount();
  if (cnt == 0) {
    sfDraw(g_v3Spr, SF20, "Датчики Wi-Fi не найдены", 602, 232, C_DIM, SF_MC);
    sfDraw(g_v3Spr, SF12, "Настройте в /settings/sensors", 602, 266, C_MUTE, SF_MC);
  } else {
    int maxShow = (cnt > 6) ? 6 : cnt;
    for (int i = 0; i < maxShow; i++) {
      String key, lbl;
      wsensorsInfo(i, key, lbl);
      float t = NAN, h = NAN, p = NAN, batt = NAN;
      uint32_t age = 0; int rssi = 0;
      bool fresh = wsensorsValues(i, t, h, p, age);
      wsensorsExtra(i, batt, rssi);
      int ry = 114 + i * 54;
      bool lowB = (!isnan(batt) && batt > 0.5f && batt < 3.50f);
      g_v3Spr.fillRoundRect(440, ry, 324, 46, 10, V3_RGB16(12, 18, 30));
      g_v3Spr.drawRoundRect(440, ry, 324, 46, 10, lowB ? C_ERR : (fresh ? C_LINE : V3_RGB16(72, 34, 34)));
      g_v3Spr.fillCircle(456, ry + 23, 5, fresh ? C_OK : C_ERR);
      sfDrawFit(g_v3Spr, lbl.length() ? lbl.c_str() : key.c_str(), 470, ry + 15, 162, C_TEXT, SF_ML, SF15, SF12, SF12);

      char sub[48];
      if (fresh) {
        int mins = (int)(age / 60000UL);
        if (rssi < 0) snprintf(sub, sizeof(sub), "%d мин • %d дБм", mins, rssi);
        else snprintf(sub, sizeof(sub), "%d мин назад", mins);
      } else {
        strlcpy(sub, "нет связи", sizeof(sub));
      }
      sfDraw(g_v3Spr, SF12, sub, 470, ry + 34, fresh ? C_MUTE : C_ERR, SF_ML);

      // Батарея или температура справа
      if (!isnan(batt) && batt > 0.5f) {
        char bv[20]; snprintf(bv, sizeof(bv), "%.2f В", (double)batt);
        uint16_t bc = lowB ? C_ERR : (batt < 3.70f ? C_GOLD : C_OK);
        sfDraw(g_v3Spr, SF15, bv, 752, ry + 16, bc, SF_MR);
        // Полоска заряда 3.2..4.2V
        int pct = constrain((int)lroundf((batt - 3.20f) * 100.0f), 0, 100);
        g_v3Spr.drawRoundRect(688, ry + 29, 64, 9, 3, C_LINE);
        int fw = (60 * pct) / 100;
        if (fw > 0) g_v3Spr.fillRoundRect(690, ry + 31, fw, 5, 2, bc);
      } else if (fresh && !isnan(t)) {
        char tv[20]; snprintf(tv, sizeof(tv), "%+.1f°", (double)t);
        sfDraw(g_v3Spr, SF15, tv, 752, ry + 23, C_CYAN, SF_MR);
      } else {
        sfDraw(g_v3Spr, SF12, "—", 752, ry + 23, C_MUTE, SF_MR);
      }
    }
  }

  sfNavToastDrawSprite(g_v3Spr);
  gfxPushSpriteDiff(g_v3Spr);
}

void uiNetOpen() {
  extraRequestNetScan();
  s_netSig = 0xFFFFFFFFUL;
  drawNet();
}

void uiNetTick() {
  uint32_t sig = (extraVersion() << 10) ^ (v3TimeSigB() & 0x3FF) ^ (wsensorsCount() << 24) ^ uiStyleSig();
  if (sig != s_netSig) {
    s_netSig = sig;
    drawNet();
  }
}

bool uiNetTouch(int x, int y) {
  if (x >= 680 && y <= 60) return true;
  if (x >= 404 && x <= 564 && y <= 60) {
    extraRequestNetScan();
    s_netSig = 0xFFFFFFFFUL;
    drawNet();
    return false;
  }
  return false;
}

// ============================================================================
// 21: ТРЕКЕР ПРИВЫЧЕК И БЫТОВЫХ ДЕЛ ДОМА (6 карточек)
// ============================================================================
static uint32_t s_habSig = 0;

static void drawHabits() {
  if (!uiV3EnsureSprite()) return;
  uiV3DrawHeader("Привычки и дела дома");

  time_t nowEpoch = time(nullptr);
  const int cw = 242, ch = 178, gapX = 13, gapY = 14;
  for (int i = 0; i < V3_HABIT_MAX; i++) {
    HabitItem h;
    if (!extraHabitGet(i, h)) continue;
    int col = i % 3, row = i / 3;
    int x = 24 + col * (cw + gapX);
    int y = 76 + row * (ch + gapY);

    bool active = (h.name[0] != 0 && h.intervalH > 0);
    float ratio = 1.0f;
    char ago[32] = "Не отмечено";
    bool overdue = true;
    if (h.lastDoneEpoch > 1600000000UL && nowEpoch > (time_t)h.lastDoneEpoch) {
      uint32_t diffS = (uint32_t)(nowEpoch - (time_t)h.lastDoneEpoch);
      uint32_t diffH = diffS / 3600UL;
      uint32_t diffM = (diffS % 3600UL) / 60UL;
      if (diffH == 0) snprintf(ago, sizeof(ago), "%u мин назад", (unsigned)diffM);
      else if (diffH < 48) snprintf(ago, sizeof(ago), "%u ч назад", (unsigned)diffH);
      else snprintf(ago, sizeof(ago), "%u дн назад", (unsigned)(diffH / 24));
      if (h.intervalH > 0) {
        ratio = (float)diffS / ((float)h.intervalH * 3600.0f);
        overdue = (ratio >= 1.0f);
      }
    } else if (h.lastDoneEpoch > 0 && nowEpoch <= (time_t)h.lastDoneEpoch) {
      strlcpy(ago, "Только что", sizeof(ago));
      ratio = 0.0f; overdue = false;
    }

    uint16_t brd = !active ? C_LINE : (overdue ? C_ERR : (ratio > 0.75f ? C_GOLD : C_OK));
    uint16_t bg  = !active ? V3_RGB16(12, 16, 26) : (overdue ? V3_RGB16(38, 16, 20) : (ratio > 0.75f ? V3_RGB16(36, 28, 14) : V3_RGB16(12, 30, 24)));
    g_v3Spr.fillRoundRect(x, y, cw, ch, 16, bg);
    g_v3Spr.drawRoundRect(x, y, cw, ch, 16, brd);

    // Заголовок привычки
    sfDrawFit(g_v3Spr, active ? h.name : "Не настроено", x + 16, y + 26, cw - 32, active ? C_TEXT : C_MUTE, SF_ML, SF20, SF15, SF12);

    // Интервал
    char iv[32];
    if (h.intervalH >= 24 && (h.intervalH % 24) == 0) snprintf(iv, sizeof(iv), "Раз в %u дн.", (unsigned)(h.intervalH / 24));
    else snprintf(iv, sizeof(iv), "Раз в %u ч", (unsigned)h.intervalH);
    sfDraw(g_v3Spr, SF12, active ? iv : "Настройка в /settings/v3", x + 16, y + 54, C_DIM, SF_ML);

    // Статус времени
    sfDraw(g_v3Spr, SF20, active ? ago : "—", x + 16, y + 96, active ? brd : C_MUTE, SF_ML);

    // Полоска свежести
    g_v3Spr.fillRoundRect(x + 16, y + 124, cw - 32, 8, 4, V3_RGB16(20, 28, 42));
    float remain = 1.0f - (ratio > 1.0f ? 1.0f : (ratio < 0.0f ? 0.0f : ratio));
    int fw = (int)lroundf((cw - 32) * remain);
    if (active && fw > 2) g_v3Spr.fillRoundRect(x + 16, y + 124, fw, 8, 4, brd);

    // Кнопка-подсказка внизу карточки
    g_v3Spr.fillRoundRect(x + 16, y + 142, cw - 32, 26, 8, V3_RGB16(22, 34, 52));
    sfDraw(g_v3Spr, SF12, overdue ? "Нажмите: Сделано!" : "Обновить отметку", x + cw / 2, y + 155, C_TEXT, SF_MC);
  }

  sfNavToastDrawSprite(g_v3Spr);
  gfxPushSpriteDiff(g_v3Spr);
}

void uiHabitsOpen() {
  s_habSig = 0xFFFFFFFFUL;
  drawHabits();
}

void uiHabitsTick() {
  uint32_t sig = (extraVersion() << 10) ^ (v3TimeSigB() & 0x3FF) ^ uiStyleSig();
  if (sig != s_habSig) {
    s_habSig = sig;
    drawHabits();
  }
}

bool uiHabitsTouch(int x, int y) {
  if (x >= 680 && y <= 60) return true;
  const int cw = 242, ch = 178, gapX = 13, gapY = 14;
  for (int i = 0; i < V3_HABIT_MAX; i++) {
    int col = i % 3, row = i / 3;
    int cx = 24 + col * (cw + gapX);
    int cy = 76 + row * (ch + gapY);
    if (x >= cx && x <= cx + cw && y >= cy && y <= cy + ch) {
      extraHabitMarkDone(i);
      s_habSig = 0xFFFFFFFFUL;
      drawHabits();
      return false;
    }
  }
  return false;
}

// ============================================================================
// 22: КУРСЫ ВАЛЮТ ЦБ РФ И КРИПТО (USD / EUR / CNY / BTC)
// ============================================================================
static uint32_t s_finSig = 0;

static void drawFinCard(int x, int y, int w, int h, const char* code, const char* sub,
                        float val, float prev, const char* unit, uint16_t accent, bool valid) {
  uiStyleCard(g_v3Spr, x, y, w, h, 16, valid ? accent : 0);
  sfDraw(g_v3Spr, SF26, code, x + 22, y + 20, accent, SF_TL);
  sfDraw(g_v3Spr, SF12, sub, x + w - 20, y + 28, C_DIM, SF_MR);

  if (!valid || val <= 0.0f) {
    sfDraw(g_v3Spr, SF26, "Загрузка...", x + 22, y + 96, C_MUTE, SF_ML);
    return;
  }

  char vb[32];
  if (val >= 1000.0f) {
    int iv = (int)lroundf(val);
    snprintf(vb, sizeof(vb), "%d %03d %s", iv / 1000, iv % 1000, unit);
  } else {
    snprintf(vb, sizeof(vb), "%.2f %s", (double)val, unit);
  }
  sfDrawFit(g_v3Spr, vb, x + 22, y + 96, w - 44, C_TEXT, SF_ML, SF34, SF26, SF20);

  if (prev > 0.0f) {
    float diff = val - prev;
    float pct = (diff / prev) * 100.0f;
    uint16_t dc = (fabsf(diff) < 0.005f) ? C_DIM : (diff > 0 ? C_OK : C_ERR);
    char db[48];
    snprintf(db, sizeof(db), "За сутки: %+.2f  (%+.2f%%)", (double)diff, (double)pct);
    sfDraw(g_v3Spr, SF15, db, x + 22, y + 144, dc, SF_ML);
  } else {
    sfDraw(g_v3Spr, SF12, "Актуальный курс", x + 22, y + 144, C_DIM, SF_ML);
  }
}

static void drawFinance() {
  if (!uiV3EnsureSprite()) return;
  uiV3DrawHeader("Курсы валют и BTC");

  FinanceData f;
  extraGetFinance(f);

  drawFinCard(24,  76, 368, 174, "USD", "Доллар США • ЦБ РФ", f.usd, f.usdPrev, "руб", C_OK, f.hasCbr);
  drawFinCard(408, 76, 368, 174, "EUR", "Евро • ЦБ РФ",       f.eur, f.eurPrev, "руб", C_CYAN, f.hasCbr);
  drawFinCard(24,  266, 368, 174, "CNY", "Юань • ЦБ РФ",      f.cny, f.cnyPrev, "руб", C_GOLD, f.hasCbr);
  drawFinCard(408, 266, 368, 174, "BTC", "Bitcoin • Coinbase", f.btcUsd, f.btcPrev, "$", V3_RGB16(249, 115, 22), f.hasBtc);

  // Нижняя строка статуса + быстрый переход на QR Wi-Fi
  char foot[128];
  if (f.updatedMs > 0) {
    uint32_t m = (millis() - f.updatedMs) / 60000UL;
    snprintf(foot, sizeof(foot), "Обновлено %u мин назад • cbr-xml-daily.ru, Coinbase", (unsigned)m);
  } else {
    strlcpy(foot, "Ожидание первого обновления курсов (до 60 с)...", sizeof(foot));
  }
  sfDraw(g_v3Spr, SF12, foot, 26, 460, C_MUTE, SF_ML);

  g_v3Spr.fillRoundRect(594, 446, 182, 28, 14, C_BTN);
  g_v3Spr.drawRoundRect(594, 446, 182, 28, 14, C_CYAN);
  sfDraw(g_v3Spr, SF12, "Гостевой Wi-Fi QR", 685, 460, C_CYAN, SF_MC);

  sfNavToastDrawSprite(g_v3Spr);
  gfxPushSpriteDiff(g_v3Spr);
}

void uiFinanceOpen() {
  s_finSig = 0xFFFFFFFFUL;
  drawFinance();
}

void uiFinanceTick() {
  uint32_t sig = (extraVersion() << 10) ^ (v3TimeSigB() & 0x3FF) ^ uiStyleSig();
  if (sig != s_finSig) {
    s_finSig = sig;
    drawFinance();
  }
}

bool uiFinanceTouch(int x, int y) {
  if (x >= 680 && y <= 60) return true;
  if (x >= 590 && y >= 440) {
    integrationsQueueCommand(IG_CMD_QR, 0);
    return false;
  }
  return false;
}

// ============================================================================
// 23: ГОСТЕВОЙ Wi-Fi (QR-КОД)
// ============================================================================
static bool     s_qrShowPass = false;
static uint32_t s_qrSig      = 0;

static String qrEscape(const char* s) {
  String o;
  for (; *s; s++) {
    if (*s == '\\' || *s == ';' || *s == ',' || *s == ':' || *s == '"') o += '\\';
    o += *s;
  }
  return o;
}

static void drawQr() {
  if (!uiV3EnsureSprite()) return;
  uiV3DrawHeader("Гостевой Wi-Fi");

  char ssid[36] = "", pass[68] = "";
  extraGetGuestWifi(ssid, sizeof(ssid), pass, sizeof(pass));
  bool configured = (ssid[0] != 0);
  if (!configured && WiFi.status() == WL_CONNECTED) {
    strlcpy(ssid, WiFi.SSID().c_str(), sizeof(ssid));
  }

  // Белая подложка с QR-кодом слева (x=36..376, y=82..422)
  g_v3Spr.fillRoundRect(36, 82, 340, 340, 18, V3_RGB16(255, 255, 255));
  if (ssid[0]) {
    String payload = "WIFI:T:";
    payload += (pass[0] ? "WPA" : "nopass");
    payload += ";S:" + qrEscape(ssid) + ";";
    if (pass[0]) payload += "P:" + qrEscape(pass) + ";";
    payload += ";";
    g_v3Spr.qrcode(payload.c_str(), 56, 102, 300, 1, false);
  } else {
    sfDraw(g_v3Spr, SF20, "SSID не задан", 206, 252, C_BG, SF_MC);
  }

  // Правая информационная карточка (x=402..776, y=82..422)
  uiStyleCard(g_v3Spr, 402, 82, 374, 340, 18);

  sfDraw(g_v3Spr, SF26, "Подключение по QR", 426, 104, C_TEXT, SF_TL);
  sfDrawFit(g_v3Spr, "Наведите камеру смартфона на код,", 426, 146, 330, C_DIM, SF_TL, SF15, SF12, SF12);
  sfDrawFit(g_v3Spr, "чтобы подключиться без ввода пароля.", 426, 170, 330, C_DIM, SF_TL, SF15, SF12, SF12);

  g_v3Spr.drawFastHLine(426, 206, 326, C_LINE);

  sfDraw(g_v3Spr, SF12, "ИМЯ СЕТИ (SSID)", 426, 222, C_CYAN, SF_TL);
  sfDrawFit(g_v3Spr, ssid[0] ? ssid : "Не указано", 426, 252, 326, C_TEXT, SF_ML, SF26, SF20, SF15);

  sfDraw(g_v3Spr, SF12, "ПАРОЛЬ", 426, 286, C_GOLD, SF_TL);
  if (!pass[0]) {
    sfDraw(g_v3Spr, SF15, configured ? "Открытая сеть (без пароля)" : "Задайте гостевую сеть в /settings/v3",
           426, 314, C_MUTE, SF_ML);
  } else {
    sfDrawFit(g_v3Spr, s_qrShowPass ? pass : "••••••••••••", 426, 314, 326, C_TEXT, SF_ML, SF20, SF15, SF12);
    // Кнопка показать/скрыть пароль
    g_v3Spr.fillRoundRect(426, 352, 220, 44, 12, C_BTN);
    g_v3Spr.drawRoundRect(426, 352, 220, 44, 12, C_CYAN);
    sfDraw(g_v3Spr, SF15, s_qrShowPass ? "Скрыть пароль" : "Показать пароль", 536, 374, C_CYAN, SF_MC);
  }

  sfDraw(g_v3Spr, SF12, "Настройка гостевого Wi-Fi: /settings/v3", 400, 452, C_MUTE, SF_MC);

  sfNavToastDrawSprite(g_v3Spr);
  gfxPushSpriteDiff(g_v3Spr);
}

void uiQrOpen() {
  s_qrShowPass = false;
  s_qrSig = 0xFFFFFFFFUL;
  drawQr();
}

void uiQrTick() {
  uint32_t sig = (extraVersion() << 10) ^ (v3TimeSigB() & 0x3FF) ^ (s_qrShowPass ? 0x40000000UL : 0) ^ uiStyleSig();
  if (sig != s_qrSig) {
    s_qrSig = sig;
    drawQr();
  }
}

bool uiQrTouch(int x, int y) {
  if (x >= 680 && y <= 60) return true;
  if (x >= 420 && x <= 650 && y >= 346 && y <= 404) {
    s_qrShowPass = !s_qrShowPass;
    s_qrSig = 0xFFFFFFFFUL;
    drawQr();
    return false;
  }
  return false;
}

// ============================================================================
// 24: ЗАПИСКА ПАЛЬЦЕМ (ДОСКА РИСОВАНИЯ + ОТПРАВКА В TELEGRAM)
// ============================================================================
static const int DOODLE_X = 24;
static const int DOODLE_Y = 74;
static const int DOODLE_W = 752;
static const int DOODLE_H = 384;
static const uint16_t DOODLE_PAL[6] = {
  V3_RGB16(12, 18, 30),    // 0: фон доски
  V3_RGB16(248, 250, 252), // 1: белый
  V3_RGB16(56, 189, 248),  // 2: голубой
  V3_RGB16(251, 191, 36),  // 3: золотой
  V3_RGB16(248, 113, 113), // 4: коралл
  V3_RGB16(52, 211, 153)   // 5: мятный
};

static uint8_t* s_doodleBuf   = nullptr; // 752×384 = 288 КБ PSRAM (сохраняется между заходами!)
static uint8_t  s_doodleCol   = 1;
static uint8_t  s_doodleRad   = 4;
static int      s_doodleLastX = -1;
static int      s_doodleLastY = -1;
static uint32_t s_doodleSentMs = 0;

static void doodleEnsureBuf() {
  if (!s_doodleBuf) {
    s_doodleBuf = (uint8_t*)heap_caps_calloc((size_t)DOODLE_W * DOODLE_H, 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  }
}

static void doodleStamp(int cx, int cy, uint8_t colIdx, int rad) {
  if (!s_doodleBuf) return;
  int r2 = rad * rad;
  int y0 = cy - rad, y1 = cy + rad;
  int x0 = cx - rad, x1 = cx + rad;
  if (y0 < 0) y0 = 0; if (y1 >= DOODLE_H) y1 = DOODLE_H - 1;
  if (x0 < 0) x0 = 0; if (x1 >= DOODLE_W) x1 = DOODLE_W - 1;
  for (int yy = y0; yy <= y1; yy++) {
    int dy = yy - cy;
    uint8_t* row = s_doodleBuf + (size_t)yy * DOODLE_W;
    for (int xx = x0; xx <= x1; xx++) {
      int dx = xx - cx;
      if (dx * dx + dy * dy <= r2) row[xx] = colIdx;
    }
  }
}

static void drawDoodle() {
  if (!uiV3EnsureSprite()) return;
  doodleEnsureBuf();
  g_v3Spr.fillScreen(C_BG);

  // Компактная панель инструментов вверху (y=12..56)
  sfDraw(g_v3Spr, SF20, "Записка", 24, 34, C_TEXT, SF_ML);

  // 5 кнопок цветов (x=122..294)
  for (int i = 1; i <= 5; i++) {
    int cx = 136 + (i - 1) * 35;
    bool sel = (s_doodleCol == i);
    if (sel) g_v3Spr.fillCircle(cx, 34, 16, C_TEXT);
    g_v3Spr.fillCircle(cx, 34, sel ? 12 : 11, DOODLE_PAL[i]);
  }

  // Размер кисти S / L (x=306..394)
  g_v3Spr.fillRoundRect(306, 16, 88, 36, 12, C_BTN);
  g_v3Spr.drawRoundRect(306, 16, 88, 36, 12, C_LINE);
  sfDraw(g_v3Spr, SF15, (s_doodleRad <= 4) ? "Кисть S" : "Кисть L", 350, 34, C_TEXT, SF_MC);

  // Очистить (x=404..512)
  g_v3Spr.fillRoundRect(404, 16, 108, 36, 12, V3_RGB16(46, 20, 24));
  g_v3Spr.drawRoundRect(404, 16, 108, 36, 12, C_ERR);
  sfDraw(g_v3Spr, SF15, "Очистить", 458, 34, C_ERR, SF_MC);

  // Отправить в Telegram (x=522..674)
  bool sent = (s_doodleSentMs != 0 && (uint32_t)(millis() - s_doodleSentMs) < 3000UL);
  g_v3Spr.fillRoundRect(522, 16, 152, 36, 12, sent ? V3_RGB16(16, 52, 38) : V3_RGB16(18, 44, 72));
  g_v3Spr.drawRoundRect(522, 16, 152, 36, 12, sent ? C_OK : C_CYAN);
  sfDraw(g_v3Spr, SF15, sent ? "Отправлено!" : "В Telegram", 598, 34, sent ? C_OK : C_CYAN, SF_MC);

  // < назад (x=684..776)
  g_v3Spr.fillRoundRect(684, 16, 92, 36, 16, C_CARD);
  g_v3Spr.drawRoundRect(684, 16, 92, 36, 16, C_LINE);
  sfDraw(g_v3Spr, SF15, "< назад", 730, 34, C_DIM, SF_MC);

  g_v3Spr.drawFastHLine(24, 62, 752, C_LINE);

  // Отрисовка сохранённого холста в спрайт
  g_v3Spr.fillRoundRect(DOODLE_X - 2, DOODLE_Y - 2, DOODLE_W + 4, DOODLE_H + 4, 12, DOODLE_PAL[0]);
  g_v3Spr.drawRoundRect(DOODLE_X - 2, DOODLE_Y - 2, DOODLE_W + 4, DOODLE_H + 4, 12, C_LINE);

  if (s_doodleBuf) {
    uint16_t* dst = (uint16_t*)g_v3Spr.getBuffer();
    if (dst) {
      // В LovyanGFX 16-bit спрайт хранит byte-swapped RGB565 (big-endian)
      uint16_t palSwap[6];
      for (int i = 0; i < 6; i++) {
        uint16_t c = DOODLE_PAL[i];
        palSwap[i] = (uint16_t)((c >> 8) | (c << 8));
      }
      for (int row = 0; row < DOODLE_H; row++) {
        const uint8_t* src = s_doodleBuf + (size_t)row * DOODLE_W;
        uint16_t* out = dst + (size_t)(DOODLE_Y + row) * 800 + DOODLE_X;
        for (int col = 0; col < DOODLE_W; col++) {
          uint8_t idx = src[col];
          if (idx > 0 && idx < 6) out[col] = palSwap[idx];
        }
      }
    }
  }

  sfNavToastDrawSprite(g_v3Spr);
  gfxPushSpriteDiff(g_v3Spr);
}

void uiDoodleOpen() {
  s_doodleLastX = -1;
  s_doodleLastY = -1;
  drawDoodle();
}

void uiDoodleTick() {
  if (s_doodleSentMs != 0 && (uint32_t)(millis() - s_doodleSentMs) >= 3000UL) {
    s_doodleSentMs = 0;
    drawDoodle();
  }
}

bool uiDoodleDrag(int x, int y, bool first) {
  if (x < DOODLE_X || x >= DOODLE_X + DOODLE_W || y < DOODLE_Y || y >= DOODLE_Y + DOODLE_H) {
    s_doodleLastX = -1;
    return false;
  }
  doodleEnsureBuf();
  int lx = x - DOODLE_X, ly = y - DOODLE_Y;
  uint16_t col = DOODLE_PAL[s_doodleCol];
  if (first || s_doodleLastX < 0) {
    doodleStamp(lx, ly, s_doodleCol, s_doodleRad);
    gfx.fillCircle(x, y, s_doodleRad, col);
  } else {
    int dx = lx - s_doodleLastX;
    int dy = ly - s_doodleLastY;
    int steps = max(abs(dx), abs(dy));
    if (steps < 1) steps = 1;
    int stepInc = max(1, (int)s_doodleRad / 2);
    for (int i = 0; i <= steps; i += stepInc) {
      int ix = s_doodleLastX + (dx * i) / steps;
      int iy = s_doodleLastY + (dy * i) / steps;
      doodleStamp(ix, iy, s_doodleCol, s_doodleRad);
      gfx.fillCircle(DOODLE_X + ix, DOODLE_Y + iy, s_doodleRad, col);
    }
    doodleStamp(lx, ly, s_doodleCol, s_doodleRad);
    gfx.fillCircle(x, y, s_doodleRad, col);
  }
  s_doodleLastX = lx;
  s_doodleLastY = ly;
  return true;
}

bool uiDoodleTouch(int x, int y) {
  s_doodleLastX = -1;
  if (y > 64) return false;
  if (x >= 682) return true; // < назад
  // Цвета
  for (int i = 1; i <= 5; i++) {
    int cx = 136 + (i - 1) * 35;
    if (abs(x - cx) <= 17) {
      s_doodleCol = (uint8_t)i;
      drawDoodle();
      return false;
    }
  }
  // Кисть S/L
  if (x >= 304 && x <= 396) {
    s_doodleRad = (s_doodleRad <= 4) ? 7 : 4;
    drawDoodle();
    return false;
  }
  // Очистить
  if (x >= 402 && x <= 514) {
    if (s_doodleBuf) memset(s_doodleBuf, 0, (size_t)DOODLE_W * DOODLE_H);
    drawDoodle();
    return false;
  }
  // В Telegram
  if (x >= 520 && x <= 676) {
    telegramRequestShot();
    s_doodleSentMs = millis();
    if (s_doodleSentMs == 0) s_doodleSentMs = 1;
    drawDoodle();
    return false;
  }
  return false;
}

// ============================================================================
// 25: ФОКУС / ПОМОДОРО + ЗВУКИ ПРИРОДЫ С SD + КНОПКА «КАРТОЧКА УТРА»
// ============================================================================
static uint32_t s_focSig = 0;

static void drawFocus() {
  if (!uiV3EnsureSprite()) return;
  uiV3DrawHeader("Фокус / Помодоро");

  PomodoroState p;
  extraGetPomodoro(p);

  // Левая карточка с круговым прогресс-баром (x=24..414, y=76..458)
  uiStyleCard(g_v3Spr, 24, 76, 390, 382, 18, p.onBreak ? C_OK : (p.running ? C_CYAN : 0));

  const int cx = 219, cy = 250, rOut = 132, rIn = 114;
  // Фоновое кольцо
  g_v3Spr.fillArc(cx, cy, rOut, rIn, 0, 360, V3_RGB16(24, 34, 52));
  float frac = (p.totalSec > 0) ? ((float)p.remSec / (float)p.totalSec) : 0.0f;
  if (frac < 0.0f) frac = 0.0f;
  if (frac > 1.0f) frac = 1.0f;
  uint16_t ringCol = p.onBreak ? C_OK : (p.running ? C_CYAN : C_GOLD);
  if (frac > 0.005f) {
    float deg = frac * 360.0f;
    g_v3Spr.fillArc(cx, cy, rOut, rIn, 270.0f, 270.0f + deg, ringCol);
  }

  sfDraw(g_v3Spr, SF15, p.onBreak ? "ОТДЫХ" : "ФОКУС", cx, cy - 52, ringCol, SF_MC);
  char tb[16];
  snprintf(tb, sizeof(tb), "%02u:%02u", (unsigned)(p.remSec / 60), (unsigned)(p.remSec % 60));
  sfDraw(g_v3Spr, SF68, tb, cx, cy + 4, C_TEXT, SF_MC);

  char cyc[36];
  snprintf(cyc, sizeof(cyc), "Циклов выполнено: %u", (unsigned)p.cycles);
  sfDraw(g_v3Spr, SF15, cyc, cx, 424, C_DIM, SF_MC);

  // Правая панель управления (x=432..776, y=76..458)
  // 1) Старт / Пауза (y=76..162)
  g_v3Spr.fillRoundRect(432, 76, 344, 86, 16, p.running ? V3_RGB16(56, 38, 12) : V3_RGB16(14, 52, 40));
  g_v3Spr.drawRoundRect(432, 76, 344, 86, 16, p.running ? C_GOLD : C_OK);
  sfDraw(g_v3Spr, SF26, p.running ? "Пауза" : "Старт", 604, 119, p.running ? C_GOLD : C_OK, SF_MC);

  // 2) Сброс и Работа/Отдых (y=176..256)
  uiStyleCard(g_v3Spr, 432, 176, 164, 80, 14);
  sfDraw(g_v3Spr, SF20, "Сброс", 514, 216, C_DIM, SF_MC);

  uiStyleCard(g_v3Spr, 610, 176, 166, 80, 14, C_CYAN);
  sfDraw(g_v3Spr, SF15, p.onBreak ? "25м Фокус" : "5м Отдых", 693, 216, C_CYAN, SF_MC);

  // 3) Звуки природы с SD (y=270..356)
  bool sdOk = audioSdReady();
  uiStyleCard(g_v3Spr, 432, 270, 344, 86, 16, p.ambientOn ? C_CYAN : 0, p.ambientOn ? V3_RGB16(18, 42, 68) : 0);
  sfDraw(g_v3Spr, SF20, p.ambientOn ? "Звук природы: ВКЛ" : "Звук природы (SD)", 604, 304, p.ambientOn ? C_CYAN : C_TEXT, SF_MC);
  sfDraw(g_v3Spr, SF12, sdOk ? "SD:/ambient/rain.mp3 (или /ambient/001.mp3)" : "Вставьте SD-карту с /ambient/rain.mp3",
         604, 334, C_MUTE, SF_MC);

  // 4) Кнопка «Карточка утра» (y=372..458)
  g_v3Spr.fillRoundRect(432, 372, 344, 86, 16, V3_RGB16(36, 28, 14));
  g_v3Spr.drawRoundRect(432, 372, 344, 86, 16, C_GOLD);
  sfDraw(g_v3Spr, SF20, "Карточка утра", 604, 406, C_GOLD, SF_MC);
  sfDraw(g_v3Spr, SF12, "Погода, дела, воздух и совет дня", 604, 434, C_DIM, SF_MC);

  sfNavToastDrawSprite(g_v3Spr);
  gfxPushSpriteDiff(g_v3Spr);
}

void uiFocusOpen() {
  s_focSig = 0xFFFFFFFFUL;
  drawFocus();
}

void uiFocusTick() {
  PomodoroState p;
  extraGetPomodoro(p);
  uint32_t sig = (p.remSec << 12) ^ ((uint32_t)p.running << 8) ^ ((uint32_t)p.onBreak << 7) ^
                 ((uint32_t)p.ambientOn << 6) ^ ((uint32_t)p.cycles << 2) ^ (v3TimeSigB() & 0x3) ^ uiStyleSig();
  if (sig != s_focSig) {
    s_focSig = sig;
    drawFocus();
  }
}

bool uiFocusTouch(int x, int y) {
  if (x >= 680 && y <= 60) return true;
  if (x >= 430) {
    if (y >= 74 && y <= 166) {
      extraPomodoroStartStop();
      s_focSig = 0xFFFFFFFFUL;
      drawFocus();
      return false;
    }
    if (y >= 174 && y <= 260) {
      if (x < 602) extraPomodoroReset();
      else extraPomodoroToggleMode();
      s_focSig = 0xFFFFFFFFUL;
      drawFocus();
      return false;
    }
    if (y >= 268 && y <= 360) {
      extraPomodoroToggleAmbient();
      s_focSig = 0xFFFFFFFFUL;
      drawFocus();
      return false;
    }
    if (y >= 368 && y <= 462) {
      integrationsQueueCommand(IG_CMD_MORNING, 0);
      return false;
    }
  }
  return false;
}
