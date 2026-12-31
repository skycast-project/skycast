#include "ui_rooms.h"
#include "ui_fonts.h"
#include "ui_style.h"
#include "lgfx_crowpanel.h"
#include "config.h"
#include "wsensors.h"
#include "sensors.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#define R_RGB16(r, g, b) ((uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3)))

static const uint16_t C_BG   = R_RGB16(6, 9, 16);
static const uint16_t C_CARD = R_RGB16(15, 22, 36);
static const uint16_t C_LINE = R_RGB16(36, 48, 68);
static const uint16_t C_TEXT = R_RGB16(248, 250, 252);
static const uint16_t C_DIM  = R_RGB16(148, 163, 184);
static const uint16_t C_MUTE = R_RGB16(96, 112, 136);
static const uint16_t C_OK   = R_RGB16(52, 211, 153);
static const uint16_t C_WARN = R_RGB16(251, 191, 36);
static const uint16_t C_COLD = R_RGB16(56, 189, 248);
static const uint16_t C_ERR  = R_RGB16(248, 113, 113);

static LGFX_Sprite spr(&gfx);
static bool        sprReady = false;
static uint32_t    lastCheckMs = 0;
static uint32_t    lastSig = 0;

struct RoomCard {
  char  label[36];
  float temp;
  float hum;
  float presHpa;
  float battV;
  int   rssi;
  uint32_t ageSec;
  bool  stale;
  bool  isOutdoor;
};

static int collectRooms(RoomCard* out, int maxN) {
  int n = 0;
  int cnt = wsensorsCount();
  for (int i = 0; i < cnt && n < maxN; i++) {
    String key, label;
    if (!wsensorsInfo(i, key, label)) continue;
    float t = NAN, h = NAN, p = NAN, batt = NAN;
    int rssi = 0;
    uint32_t ageMs = 0;
    wsensorsValues(i, t, h, p, ageMs);
    wsensorsExtra(i, batt, rssi);

    RoomCard& c = out[n++];
    strlcpy(c.label, label.length() ? label.c_str() : key.c_str(), sizeof(c.label));
    c.temp    = t;
    c.hum     = h;
    c.presHpa = p;
    c.battV   = batt;
    c.rssi    = rssi;
    c.ageSec  = ageMs / 1000UL;
    c.stale   = (!isfinite(t) && !isfinite(h) && !isfinite(p)) || (ageMs == 0 && !isfinite(t));
    c.isOutdoor = (key.indexOf("ulic") >= 0 || label.indexOf("Улиц") >= 0 || label.indexOf("улиц") >= 0);
  }
  if (detectedSensor != SensorType::NONE && n < maxN) {
    RoomCard& c = out[n++];
    strlcpy(c.label, "Станция (встроенный)", sizeof(c.label));
    c.temp    = sensorFresh() ? homeTemp : NAN;
    c.hum     = (sensorFresh() && detectedSensor != SensorType::BMP280) ? homeHumidity : NAN;
    c.presHpa = (sensorFresh() && isfinite(homePressure)) ? homePressure : NAN;
    c.battV   = NAN;
    c.rssi    = 0;
    c.ageSec  = 0;
    c.stale   = !sensorFresh();
    c.isOutdoor = false;
  }
  return n;
}

static void comfortBadge(const RoomCard& c, const char*& txt, uint16_t& col) {
  if (c.stale || !isfinite(c.temp)) { txt = "НЕТ ДАННЫХ"; col = C_ERR; return; }
  if (c.isOutdoor) {
    if (c.temp <= -10.0f)     { txt = "МОРОЗ"; col = C_COLD; }
    else if (c.temp <= 0.5f)  { txt = "ЗАМОРОЗКИ"; col = R_RGB16(125, 211, 252); }
    else if (c.temp >= 28.0f) { txt = "ЖАРА"; col = C_ERR; }
    else                      { txt = "УЛИЦА"; col = C_OK; }
    return;
  }
  if (c.temp < 19.0f)                        { txt = "ПРОХЛАДНО"; col = C_COLD; }
  else if (c.temp > 26.5f)                   { txt = "ЖАРКО"; col = C_ERR; }
  else if (isfinite(c.hum) && c.hum < 30.0f) { txt = "СУХО"; col = C_WARN; }
  else if (isfinite(c.hum) && c.hum > 65.0f) { txt = "СЫРО"; col = C_COLD; }
  else                                       { txt = "КОМФОРТ"; col = C_OK; }
}

static void drawRssiBars(int x, int y, int rssi) {
  int lvl = (rssi >= -60) ? 4 : (rssi >= -70 ? 3 : (rssi >= -80 ? 2 : 1));
  for (int i = 0; i < 4; i++) {
    int bh = 4 + i * 3;
    uint16_t col = (i < lvl) ? C_OK : R_RGB16(44, 56, 76);
    spr.fillRect(x + i * 5, y + 13 - bh, 3, bh, col);
  }
}

static void fmtAge(uint32_t s, bool stale, char* out, size_t n) {
  if (stale)          strlcpy(out, "нет связи", n);
  else if (s < 10)    strlcpy(out, "только что", n);
  else if (s < 60)    snprintf(out, n, "%lu с назад", (unsigned long)s);
  else if (s < 3600)  snprintf(out, n, "%lu мин назад", (unsigned long)(s / 60));
  else                snprintf(out, n, "%lu ч назад", (unsigned long)(s / 3600));
}

static void drawCard(const RoomCard& c, int x, int y, int w, int h) {
  const char* bTxt = "";
  uint16_t bCol = C_OK;
  comfortBadge(c, bTxt, bCol);

  uint16_t brd = c.stale ? R_RGB16(180, 62, 68) : (c.isOutdoor ? ST_OK : 0);
  uiStyleCard(spr, x, y, w, h, 16, brd);
  spr.fillRoundRect(x + 14, y + 10, 46, 4, 2, bCol);

  // Название комнаты + бейдж комфорта справа
  int bw = sfTextWidth(SF12, bTxt) + 16;
  int bx = x + w - bw - 12;
  sfFillGlassRoundRect(spr, bx, y + 16, bw, 24, 12, bCol, 42, bCol, 190);
  sfDraw(spr, SF12, bTxt, bx + bw / 2, y + 28, bCol, SF_MC);
  sfDrawFit(spr, c.label, x + 14, y + 18, bx - x - 20, C_TEXT, SF_TL, SF20, SF15, SF12);

  // Основная температура + влажность + давление
  const bool bigCard = (w >= 340);
  int valY = y + (h >= 165 ? 64 : 52);

  if (isfinite(c.temp)) {
    char tb[16];
    float tv = fabsf(c.temp) < 0.05f ? 0.0f : c.temp;
    snprintf(tb, sizeof(tb), tv > 0.05f ? "+%.1f°" : "%.1f°", (double)tv);
    uint16_t tCol = (tv < 0.0f) ? C_COLD : (tv >= 27.0f ? C_WARN : C_TEXT);
    SfFontId fMain = bigCard ? SF68 : SF34;
    SfFontId fFall = bigCard ? SF34 : SF26;
    sfDrawFit(spr, tb, x + 16, valY, w - (isfinite(c.hum) ? 105 : 32), tCol, SF_TL, fMain, fFall, SF20);
  } else {
    sfDraw(spr, bigCard ? SF34 : SF26, "--.-°", x + 16, valY + 8, C_MUTE, SF_TL);
  }

  if (isfinite(c.hum)) {
    char hb[16];
    snprintf(hb, sizeof(hb), "%d%%", (int)lroundf(c.hum));
    sfDraw(spr, bigCard ? SF34 : SF26, hb, x + w - 16, valY + (bigCard ? 12 : 4), C_COLD, SF_TR);
    sfDraw(spr, SF12, "влажн.", x + w - 16, valY + (bigCard ? 50 : 34), C_DIM, SF_TR);
  }

  // Нижняя строка: давление / батарея / RSSI / свежесть
  int botY = y + h - 22;
  spr.drawFastHLine(x + 14, botY - 10, w - 28, R_RGB16(24, 34, 52));

  char foot[48] = "";
  if (isfinite(c.presHpa) && c.presHpa > 500.0f) {
    snprintf(foot, sizeof(foot), "%d мм рт.ст.", (int)lroundf(c.presHpa * 0.750062f));
  } else if (isfinite(c.battV) && c.battV > 0.5f) {
    snprintf(foot, sizeof(foot), "%.2f В", (double)c.battV);
  }
  if (foot[0]) sfDraw(spr, SF12, foot, x + 14, botY, C_DIM, SF_ML);

  char age[24];
  fmtAge(c.ageSec, c.stale, age, sizeof(age));
  int rx = x + w - 14;
  if (c.rssi < 0 && !c.stale) {
    drawRssiBars(rx - 20, botY - 7, c.rssi);
    rx -= 28;
  }
  sfDraw(spr, SF12, age, rx, botY, c.stale ? C_ERR : C_MUTE, SF_MR);
}

static uint32_t calcSig(const RoomCard* list, int n) {
  uint32_t h = 2166136261UL;
  auto mix = [&](uint32_t v) { h ^= v; h *= 16777619UL; };
  mix(uiStyleSig());
  tm t;
  mix(localTimeNow(&t) ? (uint32_t)(t.tm_hour * 60 + t.tm_min) : 0xFFFFU);
  mix((uint32_t)n);
  mix(sfNavToastActive() ? 1U : 0U);
  for (int i = 0; i < n; i++) {
    mix(isfinite(list[i].temp) ? (uint32_t)lroundf(list[i].temp * 10.0f) : 0x7FFF0001UL);
    mix(isfinite(list[i].hum)  ? (uint32_t)lroundf(list[i].hum) : 0x7FFF0002UL);
    mix(list[i].stale ? 1U : 0U);
    mix(list[i].ageSec / 15UL);
  }
  return h;
}

static void drawAll(const RoomCard* list, int n) {
  if (!sprReady) return;
  uiStyleHeader(spr, "Все комнаты и датчики", "< назад", ST_OK);

  if (n <= 0) {
    uiStyleCard(spr, 76, 150, 648, 172, 18);
    sfDraw(spr, SF26, "Датчики не подключены", 400, 210, C_DIM, SF_MC);
    sfDraw(spr, SF15, "Добавьте Wi-Fi или MQTT датчики на /settings/sensors", 400, 256, C_MUTE, SF_MC);
  } else {
    int cols = (n <= 1) ? 1 : (n <= 4 ? 2 : 3);
    int rows = (n + cols - 1) / cols;
    const int gap = 14;
    const int x0 = 24, y0 = 72, totW = 752, totH = 372;
    int cw = (totW - gap * (cols - 1)) / cols;
    int ch = (totH - gap * (rows - 1)) / rows;
    for (int i = 0; i < n; i++) {
      int r = i / cols, c = i % cols;
      drawCard(list[i], x0 + c * (cw + gap), y0 + r * (ch + gap), cw, ch);
    }
  }

  sfDraw(spr, SF12, "Касание шапки — назад  •  Свайп влево/вправо — экраны", 400, 456, C_MUTE, SF_TC);
  sfNavToastDrawSprite(spr);
  gfxPushSpriteDiff(spr);
}

void uiRoomsOpen() {
  if (!sprReady) {
    spr.setPsram(true);
    spr.setColorDepth(16);
    sprReady = spr.createSprite(800, 480) != nullptr;
    if (!sprReady) return;
  }
  RoomCard list[6];
  int n = collectRooms(list, 6);
  lastSig = calcSig(list, n);
  lastCheckMs = millis();
  drawAll(list, n);
}

void uiRoomsClose() {
  if (sprReady) {
    spr.deleteSprite();
    sprReady = false;
  }
}

void uiRoomsTick() {
  if (!sprReady) return;
  uint32_t now = millis();
  if ((uint32_t)(now - lastCheckMs) < 1000UL) return;
  lastCheckMs = now;
  RoomCard list[6];
  int n = collectRooms(list, 6);
  uint32_t sig = calcSig(list, n);
  if (sig != lastSig) {
    lastSig = sig;
    drawAll(list, n);
  }
}

bool uiRoomsTouch(int x, int y) {
  (void)x;
  if (y < 64) return true;
  return true;
}
