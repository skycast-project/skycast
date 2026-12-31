#include "ui_v3.h"
#include "ui_fonts.h"
#include "ui_style.h"
#include "lgfx_crowpanel.h"
#include "settings.h"
#include "extra_data.h"
#include "v4_data.h"
#include "smart_home.h"
#include "wsensors.h"
#include "sensors.h"
#include <esp_heap_caps.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#define V3_RGB16(r, g, b) ((uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3)))

// Общий PSRAM-спрайт 800×480 для ВСЕХ v3-экранов (0 байт когда закрыты, 768 КБ PSRAM когда открыты)
LGFX_Sprite g_v3Spr(&gfx);
bool        g_v3SprReady = false;

bool uiV3EnsureSprite() {
  if (!g_v3SprReady) {
    g_v3Spr.setPsram(true);
    g_v3Spr.setColorDepth(16);
    g_v3SprReady = g_v3Spr.createSprite(800, 480) != nullptr;
  }
  return g_v3SprReady;
}

void uiV3CloseAll() {
  extraCamSetScreenActive(false);
  extraRadarSetScreenActive(false);
  if (g_v3SprReady) {
    g_v3Spr.deleteSprite();
    g_v3SprReady = false;
  }
}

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

void uiV3DrawHeader(const char* title, const char* rightBtn) {
  uiStyleHeader(g_v3Spr, title, rightBtn, ST_CYAN);
}

static uint32_t v3TimeSig() {
  tm t;
  uint32_t tmPart = localTimeNow(&t) ? (uint32_t)(t.tm_hour * 60 + t.tm_min) : 0xFFFFU;
  return tmPart ^ (uiStyleSig() << 16);
}

// ============================================================================
// 14: СПИСОК ДЕЛ И ЗАМЕТКИ (тач чек-лист)
// ============================================================================
static uint32_t s_notesSig = 0;

static void drawNotes() {
  if (!uiV3EnsureSprite()) return;
  uiV3DrawHeader("Дела и заметки");

  // Кнопка «Очистить вып.» в шапке (x=420..580, y=16..48)
  g_v3Spr.fillRoundRect(430, 16, 146, 32, 16, C_BTN);
  g_v3Spr.drawRoundRect(430, 16, 146, 32, 16, C_LINE);
  sfDraw(g_v3Spr, SF12, "Очистить вып.", 503, 32, C_DIM, SF_MC);

  int yTop = 70;
  V4Sticker stk; v4StickerGet(stk);
  if (stk.active && stk.text[0]) {
    g_v3Spr.fillRoundRect(24, yTop, 752, 46, 12, V3_RGB16(48, 36, 10));
    g_v3Spr.drawRoundRect(24, yTop, 752, 46, 12, C_GOLD);
    char lb[180]; snprintf(lb, sizeof(lb), "%s: %s", stk.sender[0] ? stk.sender : "Стикер", stk.text);
    sfDrawFit(g_v3Spr, lb, 38, yTop + 23, 586, V3_RGB16(254, 243, 199), SF_ML, SF15, SF15, SF12);
    g_v3Spr.fillRoundRect(634, yTop + 7, 134, 32, 10, C_OK);
    sfDraw(g_v3Spr, SF12, "Прочитано", 701, yTop + 23, C_BG, SF_MC);
    yTop += 54;
  }
  char pin[96]; extraGetPinnedNote(pin, sizeof(pin));
  if (pin[0]) {
    g_v3Spr.fillRoundRect(24, yTop, 752, 42, 12, V3_RGB16(36, 28, 12));
    g_v3Spr.drawRoundRect(24, yTop, 752, 42, 12, C_GOLD);
    sfDraw(g_v3Spr, SF12, "ЗАМЕТКА:", 38, yTop + 21, C_GOLD, SF_ML);
    sfDrawFit(g_v3Spr, pin, 126, yTop + 21, 634, V3_RGB16(254, 243, 199), SF_ML, SF20, SF15, SF12);
    yTop += 52;
  }

  int cnt = extraTodoCount();
  if (cnt == 0) {
    uiStyleCard(g_v3Spr, 80, 156, 640, 210, 18);
    sfDraw(g_v3Spr, SF26, "Список дел пуст", 400, 218, C_OK, SF_MC);
    sfDraw(g_v3Spr, SF15, "Добавьте задачи из веб-дашборда или в Telegram:", 400, 266, C_DIM, SF_MC);
    sfDraw(g_v3Spr, SF20, "/todo Купить хлеб", 400, 306, C_CYAN, SF_MC);
  } else {
    // 2 колонки по 5 строк (до 10 задач на экране)
    const int cols = 2, rows = (pin[0] ? 5 : 6);
    const int cw = 370, gapX = 12, gapY = 8;
    const int ch = (446 - yTop - (rows - 1) * gapY) / rows;
    for (int i = 0; i < cnt && i < cols * rows; i++) {
      TodoItem it;
      if (!extraTodoGet(i, it)) continue;
      int c = i % cols, r = i / cols;
      int x = 24 + c * (cw + gapX);
      int y = yTop + r * (ch + gapY);
      uiStyleCard(g_v3Spr, x, y, cw, ch, 12, it.done ? C_OK : 0, it.done ? V3_RGB16(12, 26, 22) : 0);
      // Чекбокс
      int bx = x + 14, by = y + ch / 2 - 12;
      if (it.done) {
        g_v3Spr.fillRoundRect(bx, by, 24, 24, 6, C_OK);
        sfIconCheck(g_v3Spr, bx + 6, by + 6, 12, C_BG);
      } else {
        g_v3Spr.drawRoundRect(bx, by, 24, 24, 6, C_CYAN);
      }
      sfDrawFit(g_v3Spr, it.text, x + 50, y + ch / 2, cw - 64,
                it.done ? C_MUTE : C_TEXT, SF_ML, SF20, SF15, SF12);
      if (it.done) {
        int tw = sfTextWidth(SF15, it.text);
        if (tw > cw - 68) tw = cw - 68;
        g_v3Spr.drawFastHLine(x + 50, y + ch / 2, tw, C_MUTE);
      }
    }
  }
  sfDraw(g_v3Spr, SF12, "Тап по задаче — отметить  •  Добавить: /todo в Telegram или дашборд", 400, 458, C_MUTE, SF_TC);
  sfNavToastDrawSprite(g_v3Spr);
  gfxPushSpriteDiff(g_v3Spr);
}

void uiNotesOpen() { s_notesSig = 0; drawNotes(); }
void uiNotesTick() {
  if (!g_v3SprReady) return;
  uint32_t sig = (v3TimeSig() << 12) ^ (extraVersion() * 31UL) ^ (v4Version() * 17UL) ^ uiStyleSig() ^ (sfNavToastActive() ? 1UL : 0UL);
  if (sig != s_notesSig) { s_notesSig = sig; drawNotes(); }
}
bool uiNotesTouch(int x, int y) {
  if (y < 62) {
    if (x >= 424 && x <= 584) { extraTodoClearDone(); s_notesSig = 0; drawNotes(); return false; }
    return true;
  }
  int yTop = 70;
  V4Sticker stk; v4StickerGet(stk);
  if (stk.active && stk.text[0]) {
    if (y >= yTop && y <= yTop + 48 && x >= 624) {
      v4StickerAck();
      s_notesSig = 0; drawNotes();
      return false;
    }
    yTop += 54;
  }
  char pin[96]; extraGetPinnedNote(pin, sizeof(pin));
  if (pin[0]) yTop += 52;
  if (y < yTop || y > 448) return false;
  const int rows = pin[0] ? 5 : 6;
  const int gapY = 8;
  const int ch = (446 - yTop - (rows - 1) * gapY) / rows;
  int r = (y - yTop) / (ch + gapY);
  int c = (x >= 400) ? 1 : 0;
  int idx = r * 2 + c;
  if (idx >= 0 && idx < extraTodoCount()) {
    extraTodoToggle(idx);
    s_notesSig = 0;
    drawNotes();
  }
  return false;
}

// ============================================================================
// 15: КАЧЕСТВО ВОЗДУХА, УФ, БАРОМЕТР И РЕКОРДЫ
// ============================================================================
static uint32_t s_airSig = 0;

static void drawAir(const Weather& wx) {
  if (!uiV3EnsureSprite()) return;
  uiV3DrawHeader("Воздух, УФ и Барометр");

  AirData a; extraGetAir(a);
  WeatherRecords rec; extraGetRecords(rec);

  // Левая карточка: Улица (AQI + PM2.5 + PM10 + UV) (x=24..400, y=72..276)
  uiStyleCard(g_v3Spr, 24, 72, 376, 204, 16);
  sfDraw(g_v3Spr, SF12, "УЛИЦА · OPEN-METEO AIR QUALITY", 40, 84, C_CYAN, SF_TL);

  if (a.hasOut) {
    uint16_t ac = a.aqi <= 20 ? C_OK : a.aqi <= 40 ? V3_RGB16(132, 204, 22) :
                  a.aqi <= 60 ? C_GOLD : a.aqi <= 80 ? V3_RGB16(251, 146, 60) : C_ERR;
    const char* aq = a.aqi <= 20 ? "Отлично" : a.aqi <= 40 ? "Хорошо" :
                     a.aqi <= 60 ? "Умеренно" : a.aqi <= 80 ? "Нездорово" : "Плохо";
    // Кольцо AQI
    g_v3Spr.drawCircle(96, 162, 46, V3_RGB16(28, 38, 56));
    g_v3Spr.drawCircle(96, 162, 45, ac);
    g_v3Spr.drawCircle(96, 162, 44, ac);
    g_v3Spr.drawCircle(96, 162, 43, ac);
    char ab[12]; snprintf(ab, sizeof(ab), "%d", a.aqi);
    sfDraw(g_v3Spr, SF34, ab, 96, 154, ac, SF_MC);
    sfDraw(g_v3Spr, SF12, "AQI", 96, 184, C_DIM, SF_MC);
    sfDraw(g_v3Spr, SF20, aq, 96, 232, ac, SF_MC);

    // Справа от кольца: PM2.5, PM10, УФ-индекс
    char b[48];
    sfDraw(g_v3Spr, SF12, "PM2.5 (мелкая пыль)", 164, 114, C_MUTE, SF_TL);
    snprintf(b, sizeof(b), "%.1f мкг/м3", (double)a.pm25);
    sfDraw(g_v3Spr, SF20, b, 164, 132, C_TEXT, SF_TL);

    sfDraw(g_v3Spr, SF12, "PM10 (крупная пыль)", 164, 166, C_MUTE, SF_TL);
    snprintf(b, sizeof(b), "%.1f мкг/м3", (double)a.pm10);
    sfDraw(g_v3Spr, SF20, b, 164, 184, C_TEXT, SF_TL);

    sfDraw(g_v3Spr, SF12, "УФ-ИНДЕКС", 164, 218, C_MUTE, SF_TL);
    uint16_t uvc = a.uv < 3.0f ? C_OK : a.uv < 6.0f ? C_GOLD : C_ERR;
    const char* uvt = a.uv < 3.0f ? "низкий" : a.uv < 6.0f ? "умеренный" : "высокий!";
    snprintf(b, sizeof(b), "%.1f · %s", (double)a.uv, uvt);
    sfDraw(g_v3Spr, SF20, b, 164, 236, uvc, SF_TL);
  } else {
    sfDraw(g_v3Spr, SF15, "Загрузка данных Open-Meteo...", 212, 174, C_MUTE, SF_MC);
  }

  // Правая карточка: Дом CO2 / PM2.5 (Home Assistant MQTT) (x=412..776, y=72..276)
  uiStyleCard(g_v3Spr, 412, 72, 364, 204, 16, a.hasIn && a.co2 >= 1200 ? C_ERR : 0);
  sfDraw(g_v3Spr, SF12, "ВОЗДУХ В ДОМЕ (MQTT skycast/air)", 428, 84, C_GOLD, SF_TL);

  if (a.hasIn && a.co2 > 0) {
    uint16_t cc = a.co2 < 800 ? C_OK : a.co2 < 1200 ? C_GOLD : C_ERR;
    char cb[24]; snprintf(cb, sizeof(cb), "%d", a.co2);
    int w = sfDraw(g_v3Spr, SF68, cb, 428, 114, cc, SF_TL);
    sfDraw(g_v3Spr, SF20, "ppm CO2", 434 + w, 148, C_DIM, SF_TL);
    // Шкала CO2 (400..1800)
    g_v3Spr.fillRoundRect(428, 194, 332, 14, 7, V3_RGB16(24, 34, 52));
    int fw = constrain((a.co2 - 400) * 332 / 1400, 12, 332);
    sfFillGradHBar(g_v3Spr, 428, 194, fw, 14, 7, C_OK, cc);
    const char* recTxt = a.co2 < 800 ? "Свежий воздух — отлично!" :
                         a.co2 < 1200 ? "Нормально, скоро проветрить" : "Душно! Пора проветрить комнату";
    sfDraw(g_v3Spr, SF15, recTxt, 428, 222, cc, SF_TL);
    if (isfinite(a.inPm25)) {
      snprintf(cb, sizeof(cb), "Дом PM2.5: %.1f мкг/м3", (double)a.inPm25);
      sfDraw(g_v3Spr, SF12, cb, 428, 248, C_DIM, SF_TL);
    }
  } else {
    sfDraw(g_v3Spr, SF20, "Ожидание датчика CO2", 594, 152, C_DIM, SF_MC);
    sfDraw(g_v3Spr, SF12, "Топик: skycast/air  {\"co2\":650,\"pm25\":8}", 594, 190, C_MUTE, SF_MC);
    sfDraw(g_v3Spr, SF12, "Алерт в Telegram при CO2 >= 1200 ppm", 594, 218, C_CYAN, SF_MC);
  }

  // Нижняя карточка: Барометр-синоптик + Рекорды и Вчера ↔ Сегодня (x=24..776, y=288..448)
  uiStyleCard(g_v3Spr, 24, 288, 752, 160, 16);
  sfDraw(g_v3Spr, SF12, "БАРОМЕТР-СИНОПТИК", 40, 300, C_CYAN, SF_TL);
  if (isfinite(a.presDelta3h)) {
    char db[32]; snprintf(db, sizeof(db), "%+.1f мм за 3 ч", (double)a.presDelta3h);
    sfDraw(g_v3Spr, SF15, db, 760, 298, fabsf(a.presDelta3h) >= 2.0f ? C_GOLD : C_OK, SF_TR);
  }
  sfDrawFit(g_v3Spr, a.baroText, 40, 322, 720, C_TEXT, SF_TL, SF20, SF15, SF12);

  g_v3Spr.drawFastHLine(40, 358, 720, V3_RGB16(28, 40, 58));
  sfDraw(g_v3Spr, SF12, "АРХИВ РЕКОРДОВ И СРАВНЕНИЕ СО ВЧЕРА", 40, 368, C_GOLD, SF_TL);

  char rb[144];
  if (rec.has) {
    snprintf(rb, sizeof(rb), "Мин: %+.1f° (%s)   •   Макс: %+.1f° (%s)   •   Давление: %d–%d мм",
             (double)rec.minTemp, rec.minTempDate[0] ? rec.minTempDate : "—",
             (double)rec.maxTemp, rec.maxTempDate[0] ? rec.maxTempDate : "—",
             rec.minPres < 9000 ? rec.minPres : 0, rec.maxPres);
    sfDrawFit(g_v3Spr, rb, 40, 392, 720, C_TEXT, SF_TL, SF15, SF12, SF12);
  } else {
    sfDraw(g_v3Spr, SF15, "Рекорды накапливаются автоматически...", 40, 392, C_MUTE, SF_TL);
  }
  if (rec.hasYest && isfinite(rec.yestTemp) && wx.hasCur) {
    float diff = wx.cur.temp - rec.yestTemp;
    snprintf(rb, sizeof(rb), "Вчера в среднем %+.1f°  /  Сегодня %+.1f° (%s на %.1f°)",
             (double)rec.yestTemp, (double)wx.cur.temp, diff >= 0 ? "теплее" : "холоднее", (double)fabsf(diff));
    sfDrawFit(g_v3Spr, rb, 40, 418, 720, diff >= 0 ? C_GOLD : C_CYAN, SF_TL, SF15, SF12, SF12);
  } else {
    sfDraw(g_v3Spr, SF12, "Сравнение (вчера / сегодня) появится после смены суток", 40, 420, C_MUTE, SF_TL);
  }

  sfDraw(g_v3Spr, SF12, "Касание — назад  •  Свайп влево/вправо — экраны", 400, 458, C_MUTE, SF_TC);
  sfNavToastDrawSprite(g_v3Spr);
  gfxPushSpriteDiff(g_v3Spr);
}

void uiAirOpen() { s_airSig = 0; }
void uiAirTick(const Weather& wx) {
  if (!uiV3EnsureSprite()) return;
  uint32_t sig = (v3TimeSig() << 12) ^ (extraVersion() * 31UL) ^ (uint32_t)wx.updated ^ uiStyleSig() ^ (sfNavToastActive() ? 1UL : 0UL);
  if (sig != s_airSig) { s_airSig = sig; drawAir(wx); }
}
bool uiAirTouch(int x, int y) { (void)x; (void)y; return true; }

// ============================================================================
// 19: ЖИВОЙ МЕТЕО-РАДАР ОСАДКОВ (RainViewer PNG + анимация 4 кадров)
// ============================================================================
static int      s_radIdx = 0;
static bool     s_radPlay = true;
static uint32_t s_radLastStepMs = 0;
static uint32_t s_radSig = 0;

static void drawRadar(const Weather& wx) {
  if (!uiV3EnsureSprite()) return;
  uiV3DrawHeader("Метео-радар осадков");

  // Левая область радара: 368×368 (x=24..392, y=72..440)
  const int rx = 24, ry = 72, rs = 368;
  g_v3Spr.fillRoundRect(rx, ry, rs, rs, 16, V3_RGB16(8, 16, 28));
  g_v3Spr.drawRoundRect(rx, ry, rs, rs, 16, C_CYAN);

  // Картографическая сетка радара
  for (int i = 1; i < 4; i++) {
    g_v3Spr.drawFastVLine(rx + i * rs / 4, ry + 4, rs - 8, V3_RGB16(18, 30, 48));
    g_v3Spr.drawFastHLine(rx + 4, ry + i * rs / 4, rs - 8, V3_RGB16(18, 30, 48));
  }

  int cnt = extraRadarFrameCount();
  if (cnt > 0 && s_radIdx >= cnt) s_radIdx = cnt - 1;
  size_t len = 0; time_t ts = 0; int cpx = 128, cpy = 128; uint32_t seq = 0;
  const uint8_t* png = extraRadarLockTile(s_radIdx, len, ts, cpx, cpy, seq);

  // Отрисовываем реальный RainViewer PNG тайл 256×256 масштабом 1.4x (358×358) в область радара!
  const int ox = rx + 5, oy = ry + 5;
  const float scale = 358.0f / 256.0f;
  if (png && len > 0) {
    g_v3Spr.setClipRect(ox, oy, 358, 358);
    g_v3Spr.drawPng(png, len, ox, oy, 358, 358, 0, 0, scale, scale);
    g_v3Spr.clearClipRect();
  }
  extraRadarUnlockTile();

  // Кольца дальности вокруг точных координат города
  int cx = ox + (int)(cpx * scale);
  int cy = oy + (int)(cpy * scale);
  g_v3Spr.setClipRect(ox, oy, 358, 358);
  g_v3Spr.drawCircle(cx, cy, 46, V3_RGB16(46, 86, 118));
  g_v3Spr.drawCircle(cx, cy, 94, V3_RGB16(32, 62, 88));
  g_v3Spr.drawCircle(cx, cy, 146, V3_RGB16(24, 46, 68));
  g_v3Spr.drawFastHLine(cx - 12, cy, 24, C_GOLD);
  g_v3Spr.drawFastVLine(cx, cy - 12, 24, C_GOLD);
  g_v3Spr.fillCircle(cx, cy, 4, C_GOLD);
  g_v3Spr.drawCircle(cx, cy, 6, TFT_WHITE);
  g_v3Spr.clearClipRect();

  // Подписи сторон света
  sfDraw(g_v3Spr, SF12, "С", rx + rs / 2, ry + 10, C_DIM, SF_TC);
  sfDraw(g_v3Spr, SF12, "Ю", rx + rs / 2, ry + rs - 20, C_DIM, SF_TC);
  sfDraw(g_v3Spr, SF12, "З", rx + 10, ry + rs / 2, C_DIM, SF_ML);
  sfDraw(g_v3Spr, SF12, "В", rx + rs - 10, ry + rs / 2, C_DIM, SF_MR);

  if (cnt == 0) {
    sfFillGlassRoundRect(g_v3Spr, rx + 34, ry + 150, 300, 66, 12, C_BG, 190, C_CYAN, 150);
    sfDraw(g_v3Spr, SF15, "Загрузка тайлов RainViewer...", rx + rs / 2, ry + 183, C_CYAN, SF_MC);
  }

  // Правая панель управления и легенды (x=408..776, y=72..440)
  const int px = 408, pw = 368;
  uiStyleCard(g_v3Spr, px, 72, pw, 122, 16);
  sfDraw(g_v3Spr, SF12, "КАДР РАДАРА · RAINVIEWER", px + 16, 84, C_CYAN, SF_TL);

  if (cnt > 0 && ts > 1600000000L) {
    tm lt{}; localtime_r(&ts, &lt);
    char tb[24]; snprintf(tb, sizeof(tb), "%02d:%02d", lt.tm_hour, lt.tm_min);
    sfDraw(g_v3Spr, SF34, tb, px + 16, 108, C_TEXT, SF_TL);
    char fb[24]; snprintf(fb, sizeof(fb), "Кадр %d / %d", s_radIdx + 1, cnt);
    sfDraw(g_v3Spr, SF15, fb, px + pw - 16, 122, C_GOLD, SF_TR);
    // Индикаторы кадров
    for (int i = 0; i < cnt; i++) {
      int bx = px + 16 + i * 84;
      g_v3Spr.fillRoundRect(bx, 162, 76, 10, 5, i == s_radIdx ? C_CYAN : V3_RGB16(28, 40, 58));
    }
  } else {
    sfDraw(g_v3Spr, SF20, g_set.city, px + 16, 120, C_TEXT, SF_TL);
  }

  // Кнопки управления (y=206..260)
  auto btn = [&](int x, int w, const char* lbl, uint16_t brd) {
    g_v3Spr.fillRoundRect(x, 206, w, 52, 12, C_BTN);
    g_v3Spr.drawRoundRect(x, 206, w, 52, 12, brd);
    sfDraw(g_v3Spr, SF15, lbl, x + w / 2, 232, C_TEXT, SF_MC);
  };
  btn(px, 76, "<", C_LINE);
  btn(px + 84, 118, s_radPlay ? "Пауза" : "Играть", C_CYAN);
  btn(px + 210, 76, ">", C_LINE);
  btn(px + 294, 74, "Обн.", C_GOLD);

  // Легенда осадков + текущие осадки (y=272..440)
  uiStyleCard(g_v3Spr, px, 272, pw, 168, 16);
  sfDraw(g_v3Spr, SF12, "ИНТЕНСИВНОСТЬ ОСАДКОВ", px + 16, 284, C_DIM, SF_TL);
  const uint16_t lc[5] = { V3_RGB16(56, 189, 248), V3_RGB16(34, 197, 94), V3_RGB16(250, 204, 21), V3_RGB16(249, 115, 22), V3_RGB16(239, 68, 68) };
  const char*    ln[5] = { "Слаб.", "Умер.", "Дождь", "Ливень", "Гроза" };
  for (int i = 0; i < 5; i++) {
    int lx = px + 16 + i * 68;
    g_v3Spr.fillRoundRect(lx, 308, 60, 12, 4, lc[i]);
    sfDraw(g_v3Spr, SF12, ln[i], lx + 30, 326, C_DIM, SF_TC);
  }
  g_v3Spr.drawFastHLine(px + 16, 354, pw - 32, V3_RGB16(28, 40, 58));
  char pb[128];
  snprintf(pb, sizeof(pb), "Город: %s  (радиус ~250 км)", g_set.city);
  sfDrawFit(g_v3Spr, pb, px + 16, 368, pw - 32, C_GOLD, SF_TL, SF15, SF12, SF12);
  if (wx.hasCur) {
    snprintf(pb, sizeof(pb), "Вероятность осадков: %d%%  •  Ветер %.0f м/с", wx.popNow, (double)wx.cur.wind);
    sfDrawFit(g_v3Spr, pb, px + 16, 398, pw - 32, C_TEXT, SF_TL, SF15, SF12, SF12);
  }

  sfDraw(g_v3Spr, SF12, "Тап по шапке — назад  •  Свайп влево/вправо — экраны", 400, 458, C_MUTE, SF_TC);
  sfNavToastDrawSprite(g_v3Spr);
  gfxPushSpriteDiff(g_v3Spr);
}

void uiRadarOpen() {
  extraRadarSetScreenActive(true);
  s_radIdx = 0;
  s_radPlay = true;
  s_radLastStepMs = millis();
  s_radSig = 0;
}
void uiRadarTick(const Weather& wx) {
  if (!uiV3EnsureSprite()) return;
  uint32_t now = millis();
  int cnt = extraRadarFrameCount();
  if (s_radPlay && cnt > 1 && (uint32_t)(now - s_radLastStepMs) >= 1400UL) {
    s_radLastStepMs = now;
    s_radIdx = (s_radIdx + 1) % cnt;
  }
  uint32_t sig = (v3TimeSig() << 14) ^ ((uint32_t)s_radIdx << 8) ^ (s_radPlay ? 4U : 0U) ^ uiStyleSig() ^
                 (extraVersion() * 31UL) ^ (sfNavToastActive() ? 1U : 0U);
  if (sig != s_radSig) { s_radSig = sig; drawRadar(wx); }
}
bool uiRadarTouch(int x, int y) {
  if (y < 62) return true;
  if (y >= 202 && y <= 264 && x >= 404) {
    int cnt = extraRadarFrameCount();
    if (x < 488 && cnt > 0)      { s_radPlay = false; s_radIdx = (s_radIdx + cnt - 1) % cnt; s_radSig = 0; }
    else if (x < 614)            { s_radPlay = !s_radPlay; s_radLastStepMs = millis(); s_radSig = 0; }
    else if (x < 698 && cnt > 0) { s_radPlay = false; s_radIdx = (s_radIdx + 1) % cnt; s_radSig = 0; }
    else                         { extraRadarRequestFetch(); s_radSig = 0; }
    return false;
  }
  return false;
}

// ============================================================================
// 20: ИНТЕРАКТИВНЫЙ ПЛАН КОМНАТ (3x2 архитектурная схема с кликом по свету)
// ============================================================================
static uint32_t s_planSig = 0;

static void drawPlan() {
  if (!uiV3EnsureSprite()) return;
  uiV3DrawHeader("План комнат");

  // Архитектурный контур дома
  g_v3Spr.fillRoundRect(24, 70, 752, 376, 18, V3_RGB16(10, 15, 26));
  g_v3Spr.drawRoundRect(24, 70, 752, 376, 18, V3_RGB16(64, 86, 118));
  g_v3Spr.drawRoundRect(25, 71, 750, 374, 17, V3_RGB16(42, 58, 82));

  const int rw = 240, rh = 174, gap = 8;
  for (int i = 0; i < V3_PLAN_MAX; i++) {
    PlanRoom pr;
    if (!extraPlanGet(i, pr)) continue;
    int col = i % 3, row = i / 3;
    int x = 32 + col * (rw + gap);
    int y = 78 + row * (rh + gap);

    SmartBtn lb{};
    bool hasLight = (pr.lightBtn >= 0 && pr.lightBtn < SMART_BTN_COUNT && smartGetBtn(pr.lightBtn, lb));
    bool lightOn = hasLight && lb.stateOn;

    uint16_t bg = lightOn ? V3_RGB16(36, 32, 18) : C_CARD;
    uint16_t brd = lightOn ? C_GOLD : C_LINE;
    g_v3Spr.fillRoundRect(x, y, rw, rh, 12, bg);
    g_v3Spr.drawRoundRect(x, y, rw, rh, 12, brd);

    // Символический дверной проём между комнатами
    if (col < 2) g_v3Spr.fillRect(x + rw - 1, y + rh / 2 - 14, 10, 28, V3_RGB16(10, 15, 26));
    if (row == 0) g_v3Spr.fillRect(x + rw / 2 - 16, y + rh - 1, 32, 10, V3_RGB16(10, 15, 26));

    // Название комнаты
    sfDrawFit(g_v3Spr, pr.name[0] ? pr.name : "Комната", x + 14, y + 12, 160,
              lightOn ? C_GOLD : C_CYAN, SF_TL, SF20, SF15, SF12);

    // Иконка лампочки (справа сверху)
    if (hasLight) {
      int lx = x + rw - 24, ly = y + 24;
      if (lightOn) sfFillRadialGlow(g_v3Spr, lx, ly, 16, C_GOLD, 120);
      g_v3Spr.fillCircle(lx, ly, 9, lightOn ? C_GOLD : V3_RGB16(46, 58, 78));
      g_v3Spr.fillRect(lx - 4, ly + 8, 8, 4, C_DIM);
    }

    // Показания датчика комнаты
    float t = NAN, h = NAN, p = NAN; uint32_t age = 0;
    bool ok = false;
    if (pr.sensorIdx < 0) {
      ok = wsensorsHome(t, h, p);
      if (!ok && detectedSensor != SensorType::NONE && sensorFresh()) {
        t = homeTemp; h = homeHumidity; ok = true;
      }
    } else {
      ok = wsensorsValues(pr.sensorIdx, t, h, p, age) && isfinite(t);
    }
    if (ok && isfinite(t)) {
      char tb[16]; snprintf(tb, sizeof(tb), t > 0.05f ? "+%.1f°" : "%.1f°", (double)(fabsf(t) < 0.05f ? 0.0f : t));
      sfDraw(g_v3Spr, SF34, tb, x + 14, y + 58, t < 5.0f ? C_CYAN : C_TEXT, SF_TL);
      if (isfinite(h) && h > 0) {
        char hb[16]; snprintf(hb, sizeof(hb), "%d%%", (int)lroundf(h));
        sfDraw(g_v3Spr, SF20, hb, x + rw - 14, y + 72, C_CYAN, SF_TR);
      }
    } else {
      sfDraw(g_v3Spr, SF26, "--.-°", x + 14, y + 66, C_MUTE, SF_TL);
    }

    // Статус света внизу комнаты
    if (hasLight) {
      sfDraw(g_v3Spr, SF12, lightOn ? "СВЕТ ВКЛ · тап выкл" : "Свет выкл · тап вкл",
             x + 14, y + rh - 24, lightOn ? C_GOLD : C_MUTE, SF_TL);
    } else {
      sfDraw(g_v3Spr, SF12, "Настройка в /settings/v3", x + 14, y + rh - 24, C_MUTE, SF_TL);
    }
  }

  sfDraw(g_v3Spr, SF12, "Тап по комнате — переключить свет (MQTT)  •  Шапка — назад", 400, 458, C_MUTE, SF_TC);
  sfNavToastDrawSprite(g_v3Spr);
  gfxPushSpriteDiff(g_v3Spr);
}

void uiPlanOpen() { s_planSig = 0; drawPlan(); }
void uiPlanTick() {
  if (!g_v3SprReady) return;
  uint32_t sig = (v3TimeSig() << 12) ^ (smartVersion() * 17UL) ^ (extraVersion() * 31UL) ^ uiStyleSig() ^ (sfNavToastActive() ? 1U : 0U);
  if (sig != s_planSig) { s_planSig = sig; drawPlan(); }
}
bool uiPlanTouch(int x, int y) {
  if (y < 62) return true;
  if (y < 76 || y > 442 || x < 28 || x > 772) return false;
  int col = (x - 32) / 248;
  int row = (y - 78) / 182;
  if (col < 0) col = 0; if (col > 2) col = 2;
  if (row < 0) row = 0; if (row > 1) row = 1;
  int idx = row * 3 + col;
  PlanRoom pr;
  if (extraPlanGet(idx, pr) && pr.lightBtn >= 0 && pr.lightBtn < SMART_BTN_COUNT) {
    smartPressBtn(pr.lightBtn);
    s_planSig = 0;
    drawPlan();
  }
  return false;
}

// ============================================================================
// ПОЛНОЭКРАННАЯ «КАРТОЧКА УТРА» (после будильника или по кнопке)
// ============================================================================
void uiMorningOpen(const Weather& wx) {
  if (!uiV3EnsureSprite()) return;
  sfFillGradient(g_v3Spr, 0, 0, 800, 480, V3_RGB16(24, 34, 68), V3_RGB16(58, 42, 74), V3_RGB16(18, 22, 36), true);

  tm t{}; bool haveT = localTimeNow(&t);
  const char* greet = (!haveT || t.tm_hour < 12) ? "Доброе утро!" : (t.tm_hour < 18 ? "Добрый день!" : "Добрый вечер!");
  sfDraw(g_v3Spr, SF34, greet, 36, 26, C_GOLD, SF_TL);
  if (haveT) {
    char tb[16]; snprintf(tb, sizeof(tb), "%02d:%02d", t.tm_hour, t.tm_min);
    sfDraw(g_v3Spr, SF34, tb, 764, 26, TFT_WHITE, SF_TR);
  }

  // Погода и совет
  sfFillGlassRoundRect(g_v3Spr, 32, 86, 736, 146, 18, V3_RGB16(10, 16, 28), 185, C_GOLD, 130);
  if (wx.hasCur) {
    char b[64];
    snprintf(b, sizeof(b), "%+.0f°C  (%s)", (double)wx.cur.temp, wx.cur.desc);
    sfDraw(g_v3Spr, SF34, b, 52, 102, TFT_WHITE, SF_TL);
    if (wx.dayCount > 0) {
      snprintf(b, sizeof(b), "Днём %+.0f…%+.0f°  •  Осадки %d%%",
               (double)wx.days[0].tmin, (double)wx.days[0].tmax, wx.days[0].pop);
      sfDraw(g_v3Spr, SF20, b, 52, 152, C_CYAN, SF_TL);
    }
    char adv[128]; weatherAdviceRu(wx, wx.cur.temp, wx.cur.humidity, adv, sizeof(adv));
    sfDrawFit(g_v3Spr, adv, 52, 190, 696, C_GOLD, SF_TL, SF20, SF15, SF12);
  } else {
    sfDraw(g_v3Spr, SF20, "Погода обновляется...", 52, 140, C_DIM, SF_TL);
  }

  // Дела, воздух, планы недели, отсчёт и платежи
  sfFillGlassRoundRect(g_v3Spr, 32, 246, 736, 138, 18, V3_RGB16(10, 16, 28), 175, C_CYAN, 110);
  AirData a; extraGetAir(a);
  int activeTd = 0;
  for (int i = 0; i < V3_TODO_MAX; i++) { TodoItem it; if (extraTodoGet(i, it) && !it.done) activeTd++; }
  int dueB = haveT ? v4BillDueSoonCount(&t) : 0;
  char lb[128];
  snprintf(lb, sizeof(lb), "Дел: %d  •  Покупок: %d  •  AQI: %s%s",
           activeTd, v4ShopActiveCount(), a.hasOut ? String(a.aqi).c_str() : "—",
           dueB > 0 ? "  •  Есть срочный платёж!" : "");
  sfDrawFit(g_v3Spr, lb, 52, 266, 696, C_TEXT, SF_TL, SF20, SF15, SF12);

  char wkToday[96] = "";
  if (haveT) v4WeekGet(v4TmWdayToMon0(t.tm_wday), wkToday, sizeof(wkToday));
  char pin[96]; extraGetPinnedNote(pin, sizeof(pin));
  if (wkToday[0]) {
    snprintf(lb, sizeof(lb), "Сегодня по плану: %s", wkToday);
    sfDrawFit(g_v3Spr, lb, 52, 302, 696, C_CYAN, SF_TL, SF15, SF15, SF12);
  } else if (pin[0]) {
    sfDrawFit(g_v3Spr, pin, 52, 302, 696, C_GOLD, SF_TL, SF20, SF15, SF12);
  } else if (activeTd > 0) {
    for (int i = 0; i < V3_TODO_MAX; i++) {
      TodoItem it; if (extraTodoGet(i, it) && !it.done) {
        snprintf(lb, sizeof(lb), "Первое дело: %s", it.text);
        sfDrawFit(g_v3Spr, lb, 52, 302, 696, C_OK, SF_TL, SF20, SF15, SF12);
        break;
      }
    }
  } else {
    sfDraw(g_v3Spr, SF15, "Срочных заметок нет — отличного дня!", 52, 304, C_OK, SF_TL);
  }
  // Ближайший обратный отсчёт или «Сегодня vs Вчера»
  char extraLn[96] = "";
  if (haveT) {
    int bestD = 99999; char bestT[36] = "";
    for (int i = 0; i < V4_COUNTDOWN_MAX; i++) {
      V4Countdown c; v4CountdownGet(i, c);
      int d = v4CountdownDaysLeft(c, &t);
      if (d >= 0 && d < bestD) { bestD = d; strlcpy(bestT, c.title, sizeof(bestT)); }
    }
    if (bestD < 99999) {
      if (bestD == 0) snprintf(extraLn, sizeof(extraLn), "Событие сегодня: %s!", bestT);
      else snprintf(extraLn, sizeof(extraLn), "До «%s» осталось %d дн.", bestT, bestD);
    }
  }
  if (!extraLn[0]) v4YesterdayDeltaText(extraLn, sizeof(extraLn));
  if (extraLn[0]) sfDrawFit(g_v3Spr, extraLn, 52, 342, 696, C_GOLD, SF_TL, SF15, SF15, SF12);

  // Кнопка закрытия
  g_v3Spr.fillRoundRect(240, 396, 320, 62, 18, C_OK);
  sfDraw(g_v3Spr, SF26, "Хорошего дня!", 400, 427, C_BG, SF_MC);
  gfxPushSpriteDiff(g_v3Spr);
}

bool uiMorningTouch(int x, int y) {
  (void)x; (void)y;
  return true;  // любое касание закрывает карточку утра
}
