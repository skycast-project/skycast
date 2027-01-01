#include "ui_v4.h"
#include "ui_v3.h"
#include "ui_style.h"
#include "ui_fonts.h"
#include "lgfx_crowpanel.h"
#include "v4_data.h"
#include "settings.h"
#include "smart_home.h"
#include "integrations.h"
#include "telegram.h"
#include "net_worker.h"
#include "ota.h"
#include "wsensors.h"
#include "audio_engine.h"
#include "extra_data.h"
#include "alarm.h"
#include <WiFi.h>
#include <esp_heap_caps.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#define V4_RGB16(r, g, b) ((uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3)))

static const uint16_t C_BG   = V4_RGB16(6, 9, 16);
static const uint16_t C_CARD = V4_RGB16(15, 22, 36);
static const uint16_t C_BTN  = V4_RGB16(24, 34, 54);
static const uint16_t C_LINE = V4_RGB16(36, 48, 68);
static const uint16_t C_TEXT = V4_RGB16(248, 250, 252);
static const uint16_t C_DIM  = V4_RGB16(148, 163, 184);
static const uint16_t C_MUTE = V4_RGB16(96, 112, 136);
static const uint16_t C_CYAN = V4_RGB16(56, 189, 248);
static const uint16_t C_GOLD = V4_RGB16(251, 191, 36);
static const uint16_t C_OK   = V4_RGB16(52, 211, 153);
static const uint16_t C_ERR  = V4_RGB16(248, 113, 113);
static const uint16_t C_ORG  = V4_RGB16(249, 115, 22);
static const uint16_t C_PURP = V4_RGB16(168, 85, 247);

static uint32_t v4TimeSigB() {
  tm t{};
  uint32_t tmPart = localTimeNow(&t) ? (uint32_t)(t.tm_hour * 60 + t.tm_min) : 0xFFFFU;
  return tmPart ^ (uiStyleSig() << 16);
}

// ============================================================================
// 30: УПРАВЛЕНИЕ КЛИМАТОМ / ТЕРМОСТАТОМ HA (ДО 2 ЗОН)
// ============================================================================
static uint32_t s_climSig = 0;

static void drawClimateZone(int idx, int x, int y, int w, int h) {
  V4Climate cl; v4ClimateGet(idx, cl);
  bool cfgOk = cl.name[0] || cl.curTempTopic[0] || cl.cmdTempTopic[0];

  bool isHeat = (strcmp(cl.mode, "heat") == 0);
  bool isCool = (strcmp(cl.mode, "cool") == 0);
  bool isAuto = (strcmp(cl.mode, "auto") == 0 || strcmp(cl.mode, "heat_cool") == 0);
  bool isOff  = (!isHeat && !isCool && !isAuto);

  uint16_t acc = isHeat ? C_ORG : (isCool ? C_CYAN : (isAuto ? C_OK : C_LINE));
  uiStyleCard(g_v3Spr, x, y, w, h, 18, cfgOk ? acc : 0);

  char ttl[32];
  if (cl.name[0]) strlcpy(ttl, cl.name, sizeof(ttl));
  else snprintf(ttl, sizeof(ttl), "Зона климата %d", idx + 1);
  sfDrawFit(g_v3Spr, ttl, x + 20, y + 26, w - 130, C_TEXT, SF_ML, SF20, SF15, SF12);

  // Текущая температура справа сверху
  char curB[28];
  if (cl.hasCur && isfinite(cl.curTemp)) snprintf(curB, sizeof(curB), "Сейчас %+.1f°", (double)cl.curTemp);
  else strlcpy(curB, "Сейчас —", sizeof(curB));
  sfDraw(g_v3Spr, SF15, curB, x + w - 18, y + 26, C_DIM, SF_MR);

  // Кнопки «-» и «+» вокруг крупной уставки (y + 132)
  int cy = y + 136;
  g_v3Spr.fillCircle(x + 56, cy, 34, C_BTN);
  g_v3Spr.drawCircle(x + 56, cy, 34, C_CYAN);
  sfDraw(g_v3Spr, SF34, "-", x + 56, cy - 2, C_CYAN, SF_MC);

  g_v3Spr.fillCircle(x + w - 56, cy, 34, C_BTN);
  g_v3Spr.drawCircle(x + w - 56, cy, 34, C_ORG);
  sfDraw(g_v3Spr, SF34, "+", x + w - 56, cy - 2, C_ORG, SF_MC);

  char tgB[20]; snprintf(tgB, sizeof(tgB), "%.1f°", (double)cl.targetTemp);
  sfDraw(g_v3Spr, SF68, tgB, x + w / 2, cy, isOff ? C_DIM : C_TEXT, SF_MC);
  sfDraw(g_v3Spr, SF12, "ЦЕЛЕВАЯ ТЕМПЕРАТУРА", x + w / 2, cy + 48, C_MUTE, SF_MC);

  // 4 кнопки режимов (2x2 внизу карточки)
  static const char* MODES[4]  = {"heat", "cool", "auto", "off"};
  static const char* MLBLS[4]  = {"Обогрев", "Охлажд.", "Авто", "Выкл"};
  static const uint16_t MCOL[4]= {C_ORG, C_CYAN, C_OK, C_DIM};
  const int bw = (w - 48) / 2, bh = 52;
  for (int m = 0; m < 4; m++) {
    int bx = x + 18 + (m % 2) * (bw + 12);
    int by = y + 236 + (m / 2) * (bh + 12);
    bool on = (m == 0 && isHeat) || (m == 1 && isCool) || (m == 2 && isAuto) || (m == 3 && isOff);
    g_v3Spr.fillRoundRect(bx, by, bw, bh, 12, on ? V4_RGB16(24, 42, 62) : C_BTN);
    g_v3Spr.drawRoundRect(bx, by, bw, bh, 12, on ? MCOL[m] : C_LINE);
    sfDraw(g_v3Spr, SF15, MLBLS[m], bx + bw / 2, by + bh / 2, on ? MCOL[m] : C_DIM, SF_MC);
    (void)MODES;
  }
}

static void drawClimate() {
  if (!uiV3EnsureSprite()) return;
  uiV3DrawHeader("Климат и термостат");
  drawClimateZone(0, 24,  76, 370, 376);
  drawClimateZone(1, 406, 76, 370, 376);
  sfNavToastDrawSprite(g_v3Spr);
  gfxPushSpriteDiff(g_v3Spr);
}

void uiClimateOpen() { s_climSig = 0xFFFFFFFFUL; drawClimate(); }
void uiClimateTick() {
  if (!g_v3SprReady) return;
  uint32_t sig = (v4Version() << 10) ^ (v4TimeSigB() & 0x3FF) ^ uiStyleSig() ^ (sfNavToastActive() ? 0x400U : 0U);
  if (sig != s_climSig) { s_climSig = sig; drawClimate(); }
}
bool uiClimateTouch(int x, int y) {
  if (x >= 680 && y <= 60) return true;
  if (y < 76 || y > 456) return false;
  int idx = (x < 400) ? 0 : 1;
  int bx0 = idx == 0 ? 24 : 406;
  int lx = x - bx0, ly = y - 76;
  if (lx < 0 || lx > 370) return false;
  // Кнопки - и + (cy = 136, r = 40)
  if (ly >= 92 && ly <= 184) {
    if (lx <= 104) { v4ClimateAdjustTemp(idx, -0.5f); s_climSig = 0xFFFFFFFFUL; drawClimate(); return false; }
    if (lx >= 266) { v4ClimateAdjustTemp(idx, +0.5f); s_climSig = 0xFFFFFFFFUL; drawClimate(); return false; }
  }
  // 4 кнопки режимов (ly = 236..352)
  if (ly >= 232 && ly <= 360) {
    static const char* MODES[4] = {"heat", "cool", "auto", "off"};
    int col = (lx < 185) ? 0 : 1;
    int row = (ly < 296) ? 0 : 1;
    v4ClimateSetMode(idx, MODES[row * 2 + col]);
    s_climSig = 0xFFFFFFFFUL;
    drawClimate();
  }
  return false;
}

// ============================================================================
// 31: МИРОВОЕ ВРЕМЯ (4 ГОРОДА) + «СЕГОДНЯ VS ВЧЕРА» + РЕКОРДЫ
// ============================================================================
static uint32_t s_worldSig = 0;

static void drawWorld() {
  if (!uiV3EnsureSprite()) return;
  uiV3DrawHeader("Мир и рекорды");

  time_t utcNow = time(nullptr);
  bool hasTime = utcNow > 1600000000L;

  // Верхняя половина: 4 города мирового времени (y=74..248)
  const int cw = 180, ch = 172, gap = 10;
  for (int i = 0; i < V4_WORLD_MAX; i++) {
    V4WorldCity wc; v4WorldGet(i, wc);
    int x = 24 + i * (cw + gap);
    int y = 74;
    uiStyleCard(g_v3Spr, x, y, cw, ch, 16, 0, wc.enabled ? 0 : V4_RGB16(10, 14, 24));
    if (!wc.enabled || !wc.name[0]) {
      sfDraw(g_v3Spr, SF12, "Отключено", x + cw / 2, y + ch / 2, C_MUTE, SF_MC);
      continue;
    }
    sfDrawFit(g_v3Spr, wc.name, x + 12, y + 24, cw - 40, C_TEXT, SF_ML, SF15, SF12, SF12);

    if (hasTime) {
      time_t cityT = utcNow + (time_t)wc.tzHalfHours * 1800L;
      tm ct{}; gmtime_r(&cityT, &ct);
      bool isDay = (ct.tm_hour >= 7 && ct.tm_hour < 20);
      if (isDay) sfIconSun(g_v3Spr, x + cw - 20, y + 24, 7, C_GOLD);
      else       sfIconMoon(g_v3Spr, x + cw - 20, y + 24, 7, C_CYAN);

      char tb[12]; snprintf(tb, sizeof(tb), "%02d:%02d", ct.tm_hour, ct.tm_min);
      sfDraw(g_v3Spr, SF34, tb, x + cw / 2, y + 86, isDay ? C_TEXT : C_CYAN, SF_MC);

      char db[20]; snprintf(db, sizeof(db), "%02d.%02d", ct.tm_mday, ct.tm_mon + 1);
      sfDraw(g_v3Spr, SF15, db, x + 14, y + 144, C_DIM, SF_ML);

      float dH = (float)wc.tzHalfHours * 0.5f - (float)g_set.tzHours;
      char df[20];
      if (fabsf(dH) < 0.1f) strlcpy(df, "местное", sizeof(df));
      else if (fabsf(dH - roundf(dH)) < 0.1f) snprintf(df, sizeof(df), "%+.0f ч", (double)dH);
      else snprintf(df, sizeof(df), "%+.1f ч", (double)dH);
      sfDraw(g_v3Spr, SF12, df, x + cw - 14, y + 144, C_GOLD, SF_MR);
    } else {
      sfDraw(g_v3Spr, SF26, "--:--", x + cw / 2, y + 86, C_MUTE, SF_MC);
    }
  }

  // Нижняя половина (y=260..458): Слева «Сегодня vs Вчера», Справа «Рекорды»
  V4DayRecords rc; v4RecordsGet(rc);

  // Левая карточка: Сегодня vs Вчера (x=24..414)
  uiStyleCard(g_v3Spr, 24, 260, 390, 198, 16, C_CYAN);
  sfDraw(g_v3Spr, SF15, "СЕГОДНЯ  VS  ВЧЕРА", 42, 284, C_CYAN, SF_ML);

  char deltaBuf[96];
  if (v4YesterdayDeltaText(deltaBuf, sizeof(deltaBuf))) {
    float diff = rc.lastOutT - rc.yestAvg;
    uint16_t dc = (diff > 0.4f) ? C_GOLD : (diff < -0.4f ? C_CYAN : C_OK);
    sfDrawFit(g_v3Spr, deltaBuf, 42, 342, 354, dc, SF_ML, SF26, SF20, SF15);
    char cmp[112];
    snprintf(cmp, sizeof(cmp), "Сейчас: %+.1f°   •   Вчера ср.: %+.1f°", (double)rc.lastOutT, (double)rc.yestAvg);
    sfDrawFit(g_v3Spr, cmp, 42, 398, 354, C_DIM, SF_ML, SF15, SF12, SF12);
  } else {
    sfDraw(g_v3Spr, SF20, "Накопление за сутки...", 42, 340, C_DIM, SF_ML);
    if (rc.todayCnt > 0) {
      char cb[112]; snprintf(cb, sizeof(cb), "Сегодня ср.: %+.1f° (%d замеров)", (double)(rc.todaySum / rc.todayCnt), rc.todayCnt);
      sfDrawFit(g_v3Spr, cb, 42, 392, 354, C_MUTE, SF_ML, SF15, SF12, SF12);
    }
  }
  sfDraw(g_v3Spr, SF12, "Обновляется каждые сутки автоматически", 42, 436, C_MUTE, SF_ML);

  // Правая карточка: Рекорды (x=428..776)
  uiStyleCard(g_v3Spr, 428, 260, 348, 198, 16, C_GOLD);
  sfDraw(g_v3Spr, SF15, "РЕКОРДЫ СТАНЦИИ", 446, 284, C_GOLD, SF_ML);

  // Кнопка «Сброс» (x=686..764, y=270..298)
  g_v3Spr.fillRoundRect(686, 270, 78, 28, 8, C_BTN);
  g_v3Spr.drawRoundRect(686, 270, 78, 28, 8, C_LINE);
  sfDraw(g_v3Spr, SF12, "Сброс", 725, 284, C_DIM, SF_MC);

  char r1[112], r2[112], r3[112];
  if (rc.hasOut) snprintf(r1, sizeof(r1), "Улица:  %+.1f° (%s) .. %+.1f° (%s)",
                          (double)rc.outMin, rc.outMinDate, (double)rc.outMax, rc.outMaxDate);
  else strlcpy(r1, "Улица:  накопление...", sizeof(r1));
  if (rc.hasHome) snprintf(r2, sizeof(r2), "Дома:   %+.1f°  ..  %+.1f°C", (double)rc.homeMin, (double)rc.homeMax);
  else strlcpy(r2, "Дома:   нет датчика", sizeof(r2));
  if (rc.hasPres) snprintf(r3, sizeof(r3), "Давл.:  %d  ..  %d мм рт. ст.", rc.presMin, rc.presMax);
  else strlcpy(r3, "Давл.:  накопление...", sizeof(r3));

  sfDrawFit(g_v3Spr, r1, 446, 334, 316, C_TEXT, SF_ML, SF15, SF15, SF12);
  sfDrawFit(g_v3Spr, r2, 446, 378, 316, C_CYAN, SF_ML, SF15, SF15, SF12);
  sfDrawFit(g_v3Spr, r3, 446, 422, 316, C_OK,   SF_ML, SF15, SF15, SF12);

  sfNavToastDrawSprite(g_v3Spr);
  gfxPushSpriteDiff(g_v3Spr);
}

void uiWorldOpen() { s_worldSig = 0xFFFFFFFFUL; drawWorld(); }
void uiWorldTick() {
  if (!g_v3SprReady) return;
  uint32_t sig = (v4Version() << 10) ^ (v4TimeSigB() & 0x3FF) ^ uiStyleSig() ^ (sfNavToastActive() ? 0x400U : 0U);
  if (sig != s_worldSig) { s_worldSig = sig; drawWorld(); }
}
bool uiWorldTouch(int x, int y) {
  if (x >= 680 && y <= 60) return true;
  if (x >= 680 && x <= 770 && y >= 266 && y <= 304) {
    v4RecordsReset();
    s_worldSig = 0xFFFFFFFFUL;
    drawWorld();
  }
  return false;
}

// ============================================================================
// 32: ДИАГНОСТИКА СТАНЦИИ (ТАЧ + КНОПКИ ОБНОВИТЬ / БЭКАП В TG / ПЕРЕЗАГРУЗКА)
// ============================================================================
static uint32_t s_diagSig = 0;
static uint32_t s_diagMsgUntil = 0;
static char     s_diagMsg[128] = "";
static uint32_t s_diagRebootArmMs = 0;

static void drawDiag() {
  if (!uiV3EnsureSprite()) return;
  uiV3DrawHeader("Диагностика станции");

  auto card = [&](int x, int y, int w, int h, const char* title, uint16_t acc) {
    uiStyleCard(g_v3Spr, x, y, w, h, 14);
    sfDraw(g_v3Spr, SF12, title, x + 14, y + 15, acc, SF_ML);
  };

  char b[128];
  // 1) Сеть и железо (24..394, 72..212)
  card(24, 72, 370, 140, "СЕТЬ, WI-FI И ЭКРАН", C_CYAN);
  snprintf(b, sizeof(b), "Wi-Fi: %s  (%d дБм)", WiFi.SSID().c_str(), WiFi.RSSI());
  sfDrawFit(g_v3Spr, b, 38, 108, 342, C_TEXT, SF_ML, SF15, SF12, SF12);
  snprintf(b, sizeof(b), "IP: %s  •  v%s", WiFi.localIP().toString().c_str(), FW_VERSION);
  sfDraw(g_v3Spr, SF15, b, 38, 136, C_DIM, SF_ML);
  uint32_t up = millis() / 1000UL;
  snprintf(b, sizeof(b), "Аптайм: %uд %02u:%02u:%02u", (unsigned)(up / 86400UL),
           (unsigned)((up % 86400UL) / 3600UL), (unsigned)((up % 3600UL) / 60UL), (unsigned)(up % 60UL));
  sfDraw(g_v3Spr, SF15, b, 38, 164, C_OK, SF_ML);
  static const char* const kPclkLbl[LCD_PCLK_COUNT] = {"12.0МГц", "13.3МГц", "15.0МГц", "10.0МГц", "8.6МГц"};
  static const char* const kTxLbl[WIFI_TX_COUNT]    = {"8.5дБм", "11дБм", "15дБм", "19.5дБм"};
  snprintf(b, sizeof(b), "PCLK: %s  •  TX: %s",
           kPclkLbl[g_lcdPclkIdx < LCD_PCLK_COUNT ? g_lcdPclkIdx : 0],
           kTxLbl[g_wifiTxIdx < WIFI_TX_COUNT ? g_wifiTxIdx : 2]);
  sfDraw(g_v3Spr, SF12, b, 38, 193, C_MUTE, SF_ML);

  // 2) Память и OTA (406..776, 72..212)
  card(406, 72, 370, 140, "ПАМЯТЬ (DRAM / PSRAM) И OTA", C_GOLD);
  size_t dramFree = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) / 1024;
  size_t dramMin  = heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) / 1024;
  size_t psFree   = heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024;
  snprintf(b, sizeof(b), "DRAM: %u КБ  (мин %u КБ)", (unsigned)dramFree, (unsigned)dramMin);
  sfDraw(g_v3Spr, SF15, b, 420, 108, dramFree >= 24 ? C_OK : C_ERR, SF_ML);
  snprintf(b, sizeof(b), "PSRAM свободно: %u КБ", (unsigned)psFree);
  sfDraw(g_v3Spr, SF15, b, 420, 136, C_TEXT, SF_ML);
  snprintf(b, sizeof(b), "Слот: %s  •  OTA: %s", otaPartitionLabel(), otaIsConfirmed() ? "OK" : "проверка");
  sfDraw(g_v3Spr, SF15, b, 420, 164, otaIsConfirmed() ? C_OK : C_GOLD, SF_ML);
  sfDrawFit(g_v3Spr, otaResetReasonRu(), 420, 193, 342, C_MUTE, SF_ML, SF12, SF12, SF12);

  // 3) Службы и режимы (24..394, 222..362)
  card(24, 222, 370, 140, "СЛУЖБЫ, СТЕКИ И РЕЖИМЫ", C_OK);
  String mq = integrationsMqttStatus();
  if (mq.startsWith("подключено")) strlcpy(b, "MQTT: подключено", sizeof(b));
  else snprintf(b, sizeof(b), "MQTT: %s", mq.c_str());
  sfDrawFit(g_v3Spr, b, 38, 258, 342, mq.startsWith("подключено") ? C_OK : C_DIM, SF_ML, SF15, SF12, SF12);
  snprintf(b, sizeof(b), "Стеки: TG %s  •  Net %s",
           telegramStackInDram() ? "DRAM OK" : "PSRAM",
           netWorkerStackInDram() ? "DRAM OK" : "PSRAM");
  sfDrawFit(g_v3Spr, b, 38, 286, 342, (telegramStackInDram() && netWorkerStackInDram()) ? C_OK : C_GOLD, SF_ML, SF15, SF12, SF12);
  snprintf(b, sizeof(b), "SD-карта: %s  •  Окно: %s",
           audioSdReady() ? "подключена" : "нет",
           v4WindowIsOpen() ? "ОТКРЫТО" : "закрыто");
  sfDrawFit(g_v3Spr, b, 38, 314, 342, C_DIM, SF_ML, SF15, SF12, SF12);
  snprintf(b, sizeof(b), "Тихий: %s • Красн.: %s • Замок: %s",
           v4IsDndActive() ? "ВКЛ" : "выкл",
           v4IsRedNightActive() ? "ВКЛ" : "выкл",
           v4IsChildLocked() ? "ВКЛ" : "выкл");
  sfDrawFit(g_v3Spr, b, 38, 342, 342, C_CYAN, SF_ML, SF12, SF12, SF12);

  // 4) Активные датчики Wi-Fi (406..776, 222..362)
  card(406, 222, 370, 140, "ДАТЧИКИ WI-FI", C_PURP);
  int wc = wsensorsCount(), shown = 0;
  for (int i = 0; i < wc && shown < 4; i++) {
    String k, lbl;
    if (!wsensorsInfo(i, k, lbl)) continue;
    float st = NAN, sh = NAN, sp = NAN, bv = NAN; int rssi = 0; uint32_t age = 0;
    wsensorsValues(i, st, sh, sp, age);
    wsensorsExtra(i, bv, rssi);
    char lb[112];
    if (age == 0) snprintf(lb, sizeof(lb), "%s: нет данных", lbl.length() ? lbl.c_str() : k.c_str());
    else          snprintf(lb, sizeof(lb), "%s: %+.1f° (%lum, %ddBm)",
                           lbl.length() ? lbl.c_str() : k.c_str(),
                           isfinite(st) ? (double)st : 0.0, (unsigned long)(age / 60000UL), rssi);
    sfDrawFit(g_v3Spr, lb, 420, 258 + shown * 26, 342, age > 0 && age < 2100000UL ? C_TEXT : C_MUTE, SF_ML, SF15, SF12, SF12);
    shown++;
  }
  if (shown == 0) sfDraw(g_v3Spr, SF15, "Wi-Fi датчики не обнаружены", 420, 286, C_MUTE, SF_ML);

  // Нижняя панель из 3 кнопок (y=378..444)
  bool armRb = s_diagRebootArmMs && (uint32_t)(millis() - s_diagRebootArmMs) < 5000UL;
  g_v3Spr.fillRoundRect(24,  378, 240, 62, 14, C_BTN);
  g_v3Spr.drawRoundRect(24,  378, 240, 62, 14, C_CYAN);
  sfDraw(g_v3Spr, SF20, "Обновить всё", 144, 409, C_CYAN, SF_MC);

  g_v3Spr.fillRoundRect(280, 378, 240, 62, 14, C_BTN);
  g_v3Spr.drawRoundRect(280, 378, 240, 62, 14, C_OK);
  sfDraw(g_v3Spr, SF20, "Бэкап в TG", 400, 409, C_OK, SF_MC);

  g_v3Spr.fillRoundRect(536, 378, 240, 62, 14, armRb ? V4_RGB16(96, 20, 20) : C_BTN);
  g_v3Spr.drawRoundRect(536, 378, 240, 62, 14, C_ERR);
  sfDraw(g_v3Spr, armRb ? SF15 : SF20, armRb ? "Точно? Нажмите!" : "Перезагрузка", 656, 409, C_ERR, SF_MC);

  if (s_diagMsgUntil && (int32_t)(millis() - s_diagMsgUntil) < 0 && s_diagMsg[0]) {
    sfDraw(g_v3Spr, SF12, s_diagMsg, 400, 458, C_GOLD, SF_TC);
  } else {
    sfDraw(g_v3Spr, SF12, "Веб-лог: /logs  •  SD-менеджер: /sd  •  Настройки: /settings/v4", 400, 458, C_MUTE, SF_TC);
  }

  sfNavToastDrawSprite(g_v3Spr);
  gfxPushSpriteDiff(g_v3Spr);
}

void uiDiagOpen() { s_diagSig = 0xFFFFFFFFUL; s_diagRebootArmMs = 0; drawDiag(); }
void uiDiagTick() {
  if (!g_v3SprReady) return;
  uint32_t sec2 = millis() / 2000UL;
  uint32_t sig = sec2 ^ (v4Version() << 12) ^ uiStyleSig() ^ (sfNavToastActive() ? 0x400U : 0U);
  if (sig != s_diagSig) { s_diagSig = sig; drawDiag(); }
}
bool uiDiagTouch(int x, int y) {
  if (x >= 680 && y <= 60) return true;
  if (y >= 374 && y <= 448) {
    if (x >= 20 && x <= 268) {
      netWorkerTriggerWeather();
      strlcpy(s_diagMsg, "Запрошено обновление погоды и данных...", sizeof(s_diagMsg));
      s_diagMsgUntil = millis() + 3000UL;
      v4Log("UI", "Диагностика: ручное обновление данных");
      s_diagSig = 0xFFFFFFFFUL; drawDiag();
      return false;
    }
    if (x >= 276 && x <= 524) {
      telegramRequestBackup();
      strlcpy(s_diagMsg, "Полный JSON-бэкап отправляется в Telegram...", sizeof(s_diagMsg));
      s_diagMsgUntil = millis() + 4000UL;
      v4Log("BACKUP", "Запрошен бэкап в Telegram с экрана");
      s_diagSig = 0xFFFFFFFFUL; drawDiag();
      return false;
    }
    if (x >= 532 && x <= 780) {
      uint32_t now = millis();
      if (s_diagRebootArmMs && (uint32_t)(now - s_diagRebootArmMs) < 5000UL) {
        integrationsQueueCommand(IG_CMD_REBOOT, 0);
      } else {
        s_diagRebootArmMs = now ? now : 1;
        s_diagSig = 0xFFFFFFFFUL; drawDiag();
      }
      return false;
    }
  }
  return false;
}

// ============================================================================
// ШТОРКА БЫСТРОГО УПРАВЛЕНИЯ СВЕРХУ ВНИЗ (800×344 PSRAM СПРАЙТ)
// ============================================================================
static const int DRW_H = 344;
static LGFX_Sprite s_drwSpr(&gfx);
static bool        s_drwOpen = false;
static uint32_t    s_drwSig  = 0;

static void drawDrawer() {
  if (!s_drwOpen) return;
  if (!s_drwSpr.getBuffer()) {
    s_drwSpr.setPsram(true);
    s_drwSpr.setColorDepth(16);
    if (!s_drwSpr.createSprite(800, DRW_H)) return;
  }

  uiStyleBg(s_drwSpr, ST_CYAN);
  s_drwSpr.drawFastHLine(0, DRW_H - 2, 800, C_CYAN);
  s_drwSpr.drawFastHLine(0, DRW_H - 1, 800, V4_RGB16(20, 60, 96));

  // Верхняя шапка шторки (y=8..44)
  sfDraw(s_drwSpr, SF20, "Быстрое управление", 24, 26, C_TEXT, SF_ML);
  tm t{};
  if (localTimeNow(&t)) {
    char tb[12]; snprintf(tb, sizeof(tb), "%02d:%02d", t.tm_hour, t.tm_min);
    sfDraw(s_drwSpr, SF20, tb, 650, 26, C_CYAN, SF_MR);
  }
  s_drwSpr.fillRoundRect(674, 10, 104, 32, 14, C_BTN);
  s_drwSpr.drawRoundRect(674, 10, 104, 32, 14, C_LINE);
  sfDraw(s_drwSpr, SF15, "Закрыть", 726, 26, C_DIM, SF_MC);

  // Полоса яркости (x=24..776, y=54..100)
  int br = brightnessCurrentPercent();
  uiStyleCard(s_drwSpr, 24, 54, 752, 46, 14);
  int barX = 144, barW = 516;
  s_drwSpr.fillRoundRect(barX, 70, barW, 14, 7, V4_RGB16(22, 32, 50));
  int fw = barW * constrain(br, 5, 100) / 100;
  s_drwSpr.fillRoundRect(barX, 70, max(12, fw), 14, 7, C_GOLD);
  s_drwSpr.fillCircle(barX + max(8, fw), 77, 11, C_TEXT);
  sfDraw(s_drwSpr, SF15, "Яркость", 42, 77, C_DIM, SF_ML);
  char brB[12]; snprintf(brB, sizeof(brB), "%d%%", br);
  sfDraw(s_drwSpr, SF20, brB, 760, 77, C_GOLD, SF_MR);

  // Ряд 1 (y=112..172): 4 переключателя режимов (Ночник | Тихий DND | Красный ночь | Замок Дети)
  auto tile = [&](int x, int y, int w, int h, const char* lbl, bool on, uint16_t acc) {
    uiStyleCard(s_drwSpr, x, y, w, h, 14, on ? acc : 0, on ? V4_RGB16(20, 42, 62) : 0);
    if (on) s_drwSpr.fillCircle(x + w - 16, y + 16, 5, acc);
    sfDrawFit(s_drwSpr, lbl, x + w / 2, y + h / 2, w - 16, on ? acc : C_TEXT, SF_MC, SF15, SF15, SF12);
  };
  const int w4 = 180, g4 = 10;
  tile(24 + 0 * (w4 + g4), 112, w4, 60, "Ночник",        false,                C_GOLD);
  tile(24 + 1 * (w4 + g4), 112, w4, 60, "Тихий (DND)",   v4IsDndActive(),      C_PURP);
  tile(24 + 2 * (w4 + g4), 112, w4, 60, "Красный ночь",  v4IsRedNightActive(), C_ERR);
  tile(24 + 3 * (w4 + g4), 112, w4, 60, "Замок (Дети)",  v4IsChildLocked(),    C_GOLD);

  // Ряд 2 (y=182..242): 6 быстрых кнопок (Тайм 5м | 10м | Голос | Салют | Я ушёл | Обнов.)
  uint32_t rem = 0, tot = 0; bool tmRun = timerIsRunning(rem, tot);
  const int w6 = 118, g6 = 8;
  tile(24 + 0 * (w6 + g6), 182, w6, 60, tmRun ? "Стоп" : "Тайм 5м", tmRun, C_CYAN);
  tile(24 + 1 * (w6 + g6), 182, w6, 60, "Тайм 10м", false, C_CYAN);
  tile(24 + 2 * (w6 + g6), 182, w6, 60, "Голос",    audioIsSpeaking(), C_OK);
  tile(24 + 3 * (w6 + g6), 182, w6, 60, "Салют",    false, C_GOLD);
  tile(24 + 4 * (w6 + g6), 182, w6, 60, "Я ушёл",   extraIsAway(), C_GOLD);
  tile(24 + 5 * (w6 + g6), 182, w6, 60, "Обнов.",   false, C_OK);

  // Ряд 3 (y=252..314): 2 главные кнопки Умного дома (HA)
  for (int i = 0; i < 2; i++) {
    SmartBtn sb; smartGetBtn(i, sb);
    int bx = 24 + i * 382;
    uint16_t acc = V4_RGB16((sb.color >> 16) & 0xFF, (sb.color >> 8) & 0xFF, sb.color & 0xFF);
    if (acc == 0) acc = C_CYAN;
    uiStyleCard(s_drwSpr, bx, 252, 370, 62, 14, sb.stateOn ? acc : 0, sb.stateOn ? V4_RGB16(18, 42, 58) : 0);
    s_drwSpr.fillRoundRect(bx + 12, 260, 6, 46, 3, acc);
    s_drwSpr.fillCircle(bx + 350, 283, 6, sb.stateOn ? C_OK : C_MUTE);
    char lb[40]; strlcpy(lb, sb.label[0] ? sb.label : (i == 0 ? "Умный дом 1" : "Умный дом 2"), sizeof(lb));
    sfDrawFit(s_drwSpr, lb, bx + 32, 283, 302, C_TEXT, SF_ML, SF20, SF15, SF12);
  }

  // Язычок-ручка снизу
  s_drwSpr.fillRoundRect(356, 326, 88, 6, 3, C_DIM);

  gfxPushBandFast(s_drwSpr, 0);
}

void uiDrawerOpen() {
  s_drwOpen = true;
  s_drwSig  = 0xFFFFFFFFUL;
  drawDrawer();
}

void uiDrawerClose() {
  s_drwOpen = false;
  if (s_drwSpr.getBuffer()) s_drwSpr.deleteSprite();
}

bool uiDrawerIsOpen() { return s_drwOpen; }

void uiDrawerTick() {
  if (!s_drwOpen) return;
  uint32_t rem = 0, tot = 0; bool tmRun = timerIsRunning(rem, tot);
  uint32_t sig = (v4Version() << 10) ^ (smartVersion() << 4) ^ (uint32_t)brightnessCurrentPercent() ^
                 (tmRun ? 0x2000U : 0U) ^ uiStyleSig();
  if (sig != s_drwSig) { s_drwSig = sig; drawDrawer(); }
}

DrawerAction uiDrawerTouch(int x, int y) {
  if (!s_drwOpen) return DRW_NONE;
  // Тап ниже шторки или по «Закрыть»
  if (y > DRW_H || (y <= 48 && x >= 666)) {
    return DRW_CLOSE;
  }
  // Полоса яркости (y=50..104)
  if (y >= 50 && y <= 104 && x >= 120 && x <= 684) {
    int pct = constrain((x - 144) * 100 / 516, 5, 100);
    pct = ((pct + 2) / 5) * 5;
    if (pct < 5) pct = 5;
    if (pct > 100) pct = 100;
    brightnessSetPercent(pct);
    if (nightNow()) g_set.brNight = (uint8_t)pct;
    else            g_set.brDay   = (uint8_t)pct;
    settingsRequestSave();
    s_drwSig = 0xFFFFFFFFUL; drawDrawer();
    return DRW_NONE;
  }
  // Ряд 1 (y=110..176): 4 переключателя
  if (y >= 110 && y <= 176 && x >= 24 && x <= 776) {
    int idx = (x - 24) / 190;
    if (idx == 0) return DRW_OPEN_LAMP;
    if (idx == 1) { v4SetDndManual(!v4IsDndActive()); s_drwSig = 0xFFFFFFFFUL; drawDrawer(); return DRW_NONE; }
    if (idx == 2) { v4SetRedManual(!v4IsRedNightActive()); return DRW_TOGGLE_RED; }
    if (idx == 3) { v4SetChildLock(!v4IsChildLocked()); return DRW_CLOSE; }
  }
  // Ряд 2 (y=180..246): 6 действий
  if (y >= 180 && y <= 246 && x >= 24 && x <= 776) {
    int idx = (x - 24) / 126;
    if (idx == 0) {
      uint32_t rem = 0, tot = 0;
      if (timerIsRunning(rem, tot)) timerStop();
      else timerStart(5 * 60, "Таймер 5 мин");
      return DRW_CLOSE;
    }
    if (idx == 1) { timerStart(10 * 60, "Таймер 10 мин"); return DRW_CLOSE; }
    if (idx == 2) return DRW_SPEAK_BRIEF;
    if (idx == 3) return DRW_FIREWORKS;
    if (idx == 4) return DRW_TOGGLE_AWAY;
    if (idx == 5) return DRW_REFRESH_ALL;
  }
  // Ряд 3 (y=250..320): 2 кнопки Умного дома
  if (y >= 250 && y <= 320) {
    int idx = (x < 400) ? 0 : 1;
    smartPressBtn(idx);
    s_drwSig = 0xFFFFFFFFUL; drawDrawer();
    return DRW_NONE;
  }
  return DRW_NONE;
}

// ============================================================================
// ЗАЩИТА ОТ ДЕТЕЙ: БАННЕР УДЕРЖАНИЯ И PIN-КЛАВИАТУРА
// ============================================================================
static bool s_pinOpen = false;
static char s_pinBuf[8] = "";
static bool s_pinWrong = false;

void uiChildLockBanner(int holdPct) {
  const int bx = 170, by = 414, bw = 460, bh = 48;
  gfx.fillRoundRect(bx, by, bw, bh, 14, gfxTintCol(V4_RGB16(18, 24, 38)));
  gfx.drawRoundRect(bx, by, bw, bh, 14, gfxTintCol(C_GOLD));
  if (holdPct > 0) {
    int fw = (bw - 12) * constrain(holdPct, 0, 100) / 100;
    if (fw > 4) gfx.fillRoundRect(bx + 6, by + bh - 8, fw, 4, 2, gfxTintCol(C_GOLD));
  }
  sfDrawOnBg(gfx, SF15, holdPct > 0 ? "Удерживайте для разблокировки..." : "Экран заблокирован (держите 3 сек)",
             400, by + 20, gfxTintCol(C_GOLD), gfxTintCol(V4_RGB16(18, 24, 38)), SF_MC);
}

static void drawPinPad() {
  if (!uiV3EnsureSprite()) return;
  g_v3Spr.fillScreen(C_BG);
  g_v3Spr.fillRoundRect(220, 26, 360, 428, 20, C_CARD);
  g_v3Spr.drawRoundRect(220, 26, 360, 428, 20, s_pinWrong ? C_ERR : C_GOLD);

  sfDraw(g_v3Spr, SF20, "Введите PIN-код", 400, 58, s_pinWrong ? C_ERR : C_GOLD, SF_MC);
  // 4 точки PIN
  int len = (int)strlen(s_pinBuf);
  for (int i = 0; i < 4; i++) {
    int cx = 334 + i * 44;
    if (i < len) g_v3Spr.fillCircle(cx, 102, 10, C_CYAN);
    else         g_v3Spr.drawCircle(cx, 102, 10, C_DIM);
  }
  // Цифровая клавиатура 3x4
  static const char* KEYS[12] = {"1","2","3","4","5","6","7","8","9","C","0","Выход"};
  for (int i = 0; i < 12; i++) {
    int col = i % 3, row = i / 3;
    int kx = 250 + col * 104;
    int ky = 136 + row * 74;
    uint16_t bc = (i == 9) ? C_GOLD : (i == 11 ? C_ERR : C_LINE);
    g_v3Spr.fillRoundRect(kx, ky, 92, 62, 12, C_BTN);
    g_v3Spr.drawRoundRect(kx, ky, 92, 62, 12, bc);
    sfDraw(g_v3Spr, i == 11 ? SF15 : SF26, KEYS[i], kx + 46, ky + 31, i == 11 ? C_ERR : C_TEXT, SF_MC);
  }
  gfxPushSpriteDiff(g_v3Spr);
}

void uiChildPinOpen() {
  s_pinOpen = true;
  s_pinBuf[0] = 0;
  s_pinWrong = false;
  drawPinPad();
}

void uiChildPinClose() {
  s_pinOpen = false;
  s_pinBuf[0] = 0;
  uiV3CloseAll();
}

bool uiChildPinIsOpen() { return s_pinOpen; }

int uiChildPinTouch(int x, int y) {
  if (!s_pinOpen) return 0;
  if (x < 220 || x > 580 || y < 26 || y > 454) return 1; // тап мимо -> отмена
  if (y < 134 || y > 432 || x < 246 || x > 558) return 0;
  int col = (x - 250) / 104;
  int row = (y - 136) / 74;
  if (col < 0 || col > 2 || row < 0 || row > 3) return 0;
  int k = row * 3 + col;
  s_pinWrong = false;
  if (k == 11) return 1; // Выход
  if (k == 9) { s_pinBuf[0] = 0; drawPinPad(); return 0; } // Сброс
  char ch = (k == 10) ? '0' : (char)('1' + k);
  size_t len = strlen(s_pinBuf);
  if (len < 4) {
    s_pinBuf[len] = ch;
    s_pinBuf[len + 1] = 0;
    if (len + 1 == 4) {
      if (v4CheckChildPin(s_pinBuf)) {
        v4SetChildLock(false);
        return 2; // разблокировано!
      } else {
        s_pinWrong = true;
        s_pinBuf[0] = 0;
      }
    }
    drawPinPad();
  }
  return 0;
}
