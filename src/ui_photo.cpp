#include <FS.h>
#include <SD.h>
#include "ui_photo.h"
#include "ui_fonts.h"
#include "ui_style.h"
#include "audio_engine.h"
#include "lgfx_crowpanel.h"
#include <esp_heap_caps.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#define P_RGB16(r, g, b) ((uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3)))

static const int MAX_PHOTOS = 32;
static char (*g_photos)[64] = nullptr;
static int  g_photoCount = 0;
static int  g_photoIdx   = 0;
static bool g_scanned    = false;

static LGFX_Sprite spr(&gfx);
static bool        sprReady = false;
static bool        needDraw = true;
static uint32_t    lastSwitchMs = 0;
static int         lastMin = -1;
static int         lastT10 = -9999;
static bool        lastToast = false;

static const char* const MONTH_GEN[] = {
  "янв", "фев", "мар", "апр", "май", "июн",
  "июл", "авг", "сен", "окт", "ноя", "дек"
};
static const char* const WD_SHORT[] = {"Вс", "Пн", "Вт", "Ср", "Чт", "Пт", "Сб"};

static bool isPhotoName(const char* name) {
  if (!name || name[0] == '.') return false;
  const char* dot = strrchr(name, '.');
  if (!dot) return false;
  return strcasecmp(dot, ".jpg") == 0 || strcasecmp(dot, ".jpeg") == 0 || strcasecmp(dot, ".bmp") == 0;
}

static void scanPhotos() {
  if (!g_photos) {
    g_photos = (char (*)[64])heap_caps_calloc(MAX_PHOTOS, 64, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!g_photos) return;
  }
  g_photoCount = 0;
  g_scanned = true;
  if (!audioSdReady()) return;
  File dir = SD.open("/photos");
  if (!dir || !dir.isDirectory()) return;
  File f = dir.openNextFile();
  while (f && g_photoCount < MAX_PHOTOS) {
    if (!f.isDirectory()) {
      const char* nm = f.name();
      const char* base = strrchr(nm, '/');
      base = base ? (base + 1) : nm;
      if (isPhotoName(base)) {
        snprintf(g_photos[g_photoCount], 64, "/photos/%s", base);
        g_photoCount++;
      }
    }
    f.close();
    f = dir.openNextFile();
  }
  dir.close();
  Serial.printf("photos: найдено %d файлов на SD\n", g_photoCount);
}

static void drawOverlay(const tm* t, bool hasTemp, float tempC) {
  // Полупрозрачная карточка часов + погоды в правом нижнем углу
  sfFillGlassRoundRect(spr, 536, 368, 244, 92, 18, P_RGB16(6, 10, 20), 178, TFT_WHITE, 64);
  if (t) {
    char tb[12]; snprintf(tb, sizeof(tb), "%02d:%02d", t->tm_hour, t->tm_min);
    sfDraw(spr, SF34, tb, 554, 380, TFT_WHITE, SF_TL);
    char db[24]; snprintf(db, sizeof(db), "%s, %d %s", WD_SHORT[t->tm_wday], t->tm_mday, MONTH_GEN[t->tm_mon]);
    sfDraw(spr, SF15, db, 554, 428, P_RGB16(203, 213, 225), SF_TL);
  }
  if (hasTemp) {
    char tb[16];
    float tv = fabsf(tempC) < 0.05f ? 0.0f : tempC;
    snprintf(tb, sizeof(tb), tv > 0.05f ? "+%.1f°" : "%.1f°", (double)tv);
    sfDraw(spr, SF26, tb, 764, 392, tv < 0.0f ? P_RGB16(125, 211, 252) : P_RGB16(251, 191, 36), SF_TR);
  }

  // Номер фото в левом нижнем углу
  if (g_photoCount > 0) {
    char cb[24]; snprintf(cb, sizeof(cb), "%d / %d", g_photoIdx + 1, g_photoCount);
    int w = sfTextWidth(SF12, cb) + 20;
    sfFillGlassRoundRect(spr, 20, 430, w, 28, 14, P_RGB16(6, 10, 20), 160, TFT_WHITE, 48);
    sfDraw(spr, SF12, cb, 20 + w / 2, 444, P_RGB16(226, 232, 240), SF_MC);
  }

  sfNavToastDrawSprite(spr);
}

static void render(const tm* t, bool hasTemp, float tempC) {
  if (!sprReady) return;
  spr.fillScreen(P_RGB16(8, 12, 22));

  if (!audioSdReady() || g_photoCount <= 0) {
    uiStyleBg(spr, ST_CYAN);
    uiStyleCard(spr, 100, 124, 600, 210, 20, ST_CYAN);
    sfDraw(spr, SF26, "Фоторамка с SD-карты", 400, 166, TFT_WHITE, SF_MC);
    sfDraw(spr, SF15, audioSdReady() ? "Папка /photos пуста или не создана" : "SD-карта не вставлена",
           400, 216, P_RGB16(251, 191, 36), SF_MC);
    sfDraw(spr, SF15, "Скопируйте JPEG/BMP фото (800x480) в папку /photos на SD",
           400, 258, P_RGB16(186, 202, 222), SF_MC);
    sfDraw(spr, SF12, "Тап по краям листает фото  •  Свайп влево/вправо — экраны",
           400, 302, P_RGB16(148, 163, 184), SF_MC);
    drawOverlay(t, hasTemp, tempC);
    gfxPushSpriteDiff(spr);
    return;
  }

  const char* path = g_photos[g_photoIdx % g_photoCount];
  const char* dot = strrchr(path, '.');
  bool ok = false;
  if (dot && strcasecmp(dot, ".bmp") == 0) {
    ok = spr.drawBmpFile(static_cast<fs::FS&>(SD), path, 0, 0, 800, 480, 0, 0, 0.0f, 0.0f, datum_t::middle_center);
  } else {
    ok = spr.drawJpgFile(static_cast<fs::FS&>(SD), path, 0, 0, 800, 480, 0, 0, 0.0f, 0.0f, datum_t::middle_center);
  }
  if (!ok) {
    sfDraw(spr, SF20, "Не удалось открыть фото:", 400, 210, P_RGB16(248, 113, 113), SF_MC);
    sfDraw(spr, SF15, path, 400, 248, P_RGB16(148, 163, 184), SF_MC);
  }
  drawOverlay(t, hasTemp, tempC);
  gfxPushSpriteDiff(spr);
}

void uiPhotoOpen() {
  if (!sprReady) {
    spr.setPsram(true);
    spr.setColorDepth(16);
    sprReady = spr.createSprite(800, 480) != nullptr;
    if (!sprReady) return;
  }
  if (!g_scanned) scanPhotos();
  needDraw = true;
  lastSwitchMs = millis();
}

void uiPhotoClose() {
  if (sprReady) {
    spr.deleteSprite();
    sprReady = false;
  }
}

void uiPhotoTick(const tm* t, bool hasTemp, float tempC) {
  if (!sprReady) return;
  uint32_t now = millis();
  if (g_photoCount > 1 && (uint32_t)(now - lastSwitchMs) >= 60000UL) {
    g_photoIdx = (g_photoIdx + 1) % g_photoCount;
    lastSwitchMs = now;
    needDraw = true;
  }
  static uint32_t lastStSig = 0xFFFFFFFFUL;
  int m = t ? t->tm_min : -2;
  int t10 = hasTemp ? (int)lroundf(tempC * 10.0f) : -9999;
  bool ta = sfNavToastActive();
  uint32_t stSig = uiStyleSig();
  if (needDraw || m != lastMin || t10 != lastT10 || ta != lastToast || stSig != lastStSig) {
    needDraw = false;
    lastMin = m;
    lastT10 = t10;
    lastToast = ta;
    lastStSig = stSig;
    render(t, hasTemp, tempC);
  }
}

bool uiPhotoTouch(int x, int y) {
  if (y < 64) return true;
  if (g_photoCount > 1) {
    if (x < 260) {
      g_photoIdx = (g_photoIdx + g_photoCount - 1) % g_photoCount;
      lastSwitchMs = millis();
      needDraw = true;
      return false;
    }
    if (x > 540) {
      g_photoIdx = (g_photoIdx + 1) % g_photoCount;
      lastSwitchMs = millis();
      needDraw = true;
      return false;
    }
  }
  // Тап по центру пересканирует /photos если SD вставили позже
  if (g_photoCount == 0) { scanPhotos(); needDraw = true; return false; }
  return true;
}
