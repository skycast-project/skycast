#include "ui_settings.h"
#include "ui_v3.h"
#include "ui_style.h"
#include "ui_fonts.h"
#include "alarm.h"
#include "chime.h"
#include "settings.h"
#include "icons.h"
#include "integrations.h"
#include "wsensors.h"
#include "v4_data.h"
#include "lgfx_crowpanel.h"
#include <WiFi.h>
#include <time.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

// ============================================================================
// SKYCAST v4.0.0 — Современное экранное меню настроек (800×480, PSRAM спрайт)
// Левая боковая панель с 7 подписанными разделами, плавные шрифты ui_fonts,
// дифф-вывод без мерцания, поддержка Красного ночного фильтра и удалённого тача,
// встроенная калибровка давления по высоте и координатам через Open-Meteo!
// ============================================================================

#define S_RGB16(r, g, b) ((uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3)))

static const uint16_t C_BG    = S_RGB16(6, 9, 16);
static const uint16_t C_SIDE  = S_RGB16(11, 16, 28);
static const uint16_t C_CARD  = S_RGB16(15, 22, 36);
static const uint16_t C_BTN   = S_RGB16(24, 35, 56);
static const uint16_t C_LINE  = S_RGB16(36, 48, 68);
static const uint16_t C_TEXT  = S_RGB16(248, 250, 252);
static const uint16_t C_DIM   = S_RGB16(148, 163, 184);
static const uint16_t C_MUTE  = S_RGB16(96, 112, 136);
static const uint16_t C_CYAN  = S_RGB16(56, 189, 248);
static const uint16_t C_GOLD  = S_RGB16(251, 191, 36);
static const uint16_t C_OK    = S_RGB16(52, 211, 153);
static const uint16_t C_ERR   = S_RGB16(248, 113, 113);
static const uint16_t C_PURP  = S_RGB16(168, 85, 247);

static const int SIDE_W = 186;
static const int HEAD_H = 56;
static const int NPAGES = 7;
static const uint32_t IDLE_MS = 90000UL;

static const char* const PAGE_NAMES[NPAGES] = {
  "Экран и вид",
  "Часы и цвета",
  "Давление",
  "Звук и голос",
  "Будильники",
  "Строки/Иконки",
  "Режимы v4"
};

static const char* const DAY_NAMES[7]   = {"Пн", "Вт", "Ср", "Чт", "Пт", "Сб", "Вс"};
static const char* const VOICE_NAMES[4] = {"Женский", "Мужской", "Куранты", "Камин"};
static const uint32_t PALETTE[8] = {
  0xF0F4FA, 0xFACD5A, 0x78BEEB, 0x78DC8C, 0xFF9646, 0xFF6E64, 0xF082DC, 0xAA96FF
};

static int      s_page       = 0;
static int      s_selDay     = 0;   // 0=Пн .. 6=Вс
static int      s_subClk     = 0;   // 0=параметры часов, 1=цвета часов
static int      s_subLn      = 0;   // 0=бегущая строка, 1=иконки погоды
static bool     s_wasDown    = true;
static bool     s_closeReq   = false;
static uint32_t s_lastActMs  = 0;
static uint32_t s_rebootArm  = 0;
static uint32_t s_lastV4Ver  = 0;
static int      s_lastMin    = -1;
static bool     s_lastAlTest = false;
static bool     s_lastChTest = false;

// Автоповтор при удержании кнопок -/+
static int      s_holdPage   = -1;
static int      s_holdRow    = -1;
static int      s_holdDir    = 0;
static uint32_t s_nextRepMs  = 0;

static int wdayOf(int uiDay) { return (uiDay + 1) % 7; }
static uint16_t rgb24(uint32_t c) { return S_RGB16((c >> 16) & 0xFF, (c >> 8) & 0xFF, c & 0xFF); }

// ---------- общие UI-элементы в спрайте ----------
static void drawPillBtn(int x, int y, int w, int h, const char* lbl, bool active, uint16_t acc = C_CYAN) {
  g_v3Spr.fillRoundRect(x, y, w, h, 10, active ? acc : C_BTN);
  g_v3Spr.drawRoundRect(x, y, w, h, 10, active ? acc : C_LINE);
  sfDrawFit(g_v3Spr, lbl, x + w / 2, y + h / 2, w - 10, active ? C_BG : C_TEXT, SF_MC, SF15, SF15, SF12);
}

static void drawStepRow(int y, const char* label, const char* val, int rh = 46) {
  uiStyleCard(g_v3Spr, SIDE_W + 14, y, 586, rh, 12);
  sfDrawFit(g_v3Spr, label, SIDE_W + 28, y + rh / 2, 276, C_TEXT, SF_ML, SF15, SF15, SF12);
  // Кнопка "-" (x=508..558)
  uiStyleBtn(g_v3Spr, 508, y + 4, 50, rh - 8, 10, false, C_CYAN);
  sfDraw(g_v3Spr, SF26, "-", 533, y + rh / 2 - 1, C_CYAN, SF_MC);
  // Значение (x=560..730)
  sfDrawFit(g_v3Spr, val, 645, y + rh / 2, 168, C_GOLD, SF_MC, SF15, SF15, SF12);
  // Кнопка "+" (x=734..784)
  uiStyleBtn(g_v3Spr, 734, y + 4, 50, rh - 8, 10, false, C_CYAN);
  sfDraw(g_v3Spr, SF26, "+", 759, y + rh / 2 - 1, C_CYAN, SF_MC);
}

static void drawToggleRow(int y, const char* label, bool on, uint16_t acc = C_OK, int rh = 46) {
  uiStyleCard(g_v3Spr, SIDE_W + 14, y, 586, rh, 12, on ? acc : 0);
  sfDrawFit(g_v3Spr, label, SIDE_W + 28, y + rh / 2, 420, C_TEXT, SF_ML, SF15, SF15, SF12);
  // Современный свитч-пилюля (x=686..782)
  uiStyleBtn(g_v3Spr, 686, y + 6, 96, rh - 12, 16, on, acc);
  sfDraw(g_v3Spr, SF15, on ? "ВКЛ" : "ВЫКЛ", 734, y + rh / 2, on ? C_BG : C_DIM, SF_MC);
}

static void drawSubTabs(const char* t0, const char* t1, int active) {
  drawPillBtn(SIDE_W + 14,  66, 286, 34, t0, active == 0, C_CYAN);
  drawPillBtn(SIDE_W + 314, 66, 286, 34, t1, active == 1, C_CYAN);
}

// ---------- отрисовка каждой страницы ----------
static void drawPageScreen() {
  char b[36];
  snprintf(b, sizeof(b), "%d%%", g_set.brDay);
  drawStepRow(62,  "Яркость днём", b, 44);
  snprintf(b, sizeof(b), "%d%%", g_set.brNight);
  drawStepRow(112, "Яркость ночью", b, 44);
  snprintf(b, sizeof(b), "%02d:%02d", g_set.nightStart / 60, g_set.nightStart % 60);
  drawStepRow(162, "Ночь начинается", b, 44);
  snprintf(b, sizeof(b), "%02d:%02d", g_set.nightEnd / 60, g_set.nightEnd % 60);
  drawStepRow(212, "Ночь заканчивается", b, 44);
  drawToggleRow(262, "Плавная яркость день / ночь", g_smoothNightBr, C_OK, 44);
  drawStepRow(312, "Стиль экрана погоды", WEATHER_THEME_NAMES[g_weatherTheme < WEATHER_THEME_COUNT ? g_weatherTheme : 0], 44);
  drawStepRow(362, "Стиль остальных экранов", UI_THEME_NAMES[g_uiTheme < UI_THEME_COUNT ? g_uiTheme : 0], 44);
  if (g_autoCarouselSec == 0) strlcpy(b, "Выкл", sizeof(b));
  else snprintf(b, sizeof(b), "%u сек", (unsigned)g_autoCarouselSec);
  drawStepRow(412, "Автосмена экранов", b, 44);
}

static void drawPageClock() {
  drawSubTabs("Вид и раскладка", "Цвета часов", s_subClk);
  if (s_subClk == 0) {
    drawToggleRow(112, "Ночью показывать часы", g_set.clockAtNight);
    drawStepRow(168, "Раскладка часов", CLOCK_LAYOUT_NAMES[g_clockLayout < CLOCK_LAYOUT_COUNT ? g_clockLayout : 0]);
    drawStepRow(224, "Стиль цифр часов", CLOCK_FONT_NAMES[g_clockFont < CLOCK_FONT_COUNT ? g_clockFont : 0]);
    drawStepRow(280, "Шрифт бегущей строки", TEXT_FONT_NAMES[g_textFont < TEXT_FONT_COUNT ? g_textFont : 0]);
    g_v3Spr.fillRoundRect(SIDE_W + 14, 344, 586, 98, 14, C_CARD);
    g_v3Spr.drawRoundRect(SIDE_W + 14, 344, 586, 98, 14, C_LINE);
    sfDraw(g_v3Spr, SF15, "Новые раскладки v4:", SIDE_W + 28, 368, C_GOLD, SF_ML);
    sfDraw(g_v3Spr, SF12, "• 5 · Никси ИН-14 — ламповые газоразрядные часы с секундами", SIDE_W + 28, 396, C_DIM, SF_ML);
    sfDraw(g_v3Spr, SF12, "• 6 · Словами — русская матрица времени (стиль QLOCKTWO)", SIDE_W + 28, 420, C_DIM, SF_ML);
  } else {
    static const char* const CL_NM[5] = {"Цифры часов", "Число (дата)", "День недели", "Месяц", "Секунды"};
    uint32_t vals[5] = {g_clockColor, g_dateColor, g_weekdayColor, g_monthColor, g_secColor};
    for (int r = 0; r < 5; r++) {
      int y = 112 + r * 66;
      g_v3Spr.fillRoundRect(SIDE_W + 14, y, 586, 56, 12, C_CARD);
      g_v3Spr.drawRoundRect(SIDE_W + 14, y, 586, 56, 12, C_LINE);
      sfDraw(g_v3Spr, SF15, CL_NM[r], SIDE_W + 26, y + 28, C_TEXT, SF_ML);
      for (int k = 0; k < 8; k++) {
        int cx = 362 + k * 54;
        g_v3Spr.fillCircle(cx, y + 28, 18, rgb24(PALETTE[k]));
        if ((vals[r] & 0xFFFFFF) == PALETTE[k]) {
          g_v3Spr.drawCircle(cx, y + 28, 22, C_TEXT);
          g_v3Spr.drawCircle(cx, y + 28, 21, C_TEXT);
        }
      }
    }
  }
}

static void drawPagePressure() {
  V4PresCal pc; v4PresGet(pc);
  float rawHpa = NAN;
  bool hasRaw = wsensorsRawPressureHpa(rawHpa);
  float corrHpa = hasRaw ? v4PresAdjustHpa(rawHpa) : NAN;

  // Информационная карточка статуса (y=66..196)
  uiStyleCard(g_v3Spr, SIDE_W + 14, 66, 586, 132, 14, pc.mode > 0 ? C_CYAN : 0);

  char ln[160];
  snprintf(ln, sizeof(ln), "Координаты: %.4f, %.4f  (%s)", (double)g_set.lat, (double)g_set.lon, g_set.city);
  sfDrawFit(g_v3Spr, ln, SIDE_W + 28, 86, 558, C_CYAN, SF_ML, SF15, SF15, SF12);

  if (isfinite(pc.elevM)) {
    snprintf(ln, sizeof(ln), "Высота (интернет): %.0f м  + этаж %+d м = %.0f м",
             (double)pc.elevM, (int)pc.floorM, (double)(pc.elevM + pc.floorM));
  } else {
    snprintf(ln, sizeof(ln), "Высота: не получена (нажмите кнопку ниже)");
  }
  sfDrawFit(g_v3Spr, ln, SIDE_W + 28, 114, 558, C_TEXT, SF_ML, SF15, SF12, SF12);

  if (isfinite(pc.inetMslHpa)) {
    snprintf(ln, sizeof(ln), "Эталон (море): %.1f мм  •  Поверхность: %.1f мм",
             (double)(pc.inetMslHpa * 0.750062f),
             isfinite(pc.inetSurfHpa) ? (double)(pc.inetSurfHpa * 0.750062f) : 0.0);
  } else {
    strlcpy(ln, "Эталон Open-Meteo: ожидает запроса", sizeof(ln));
  }
  sfDrawFit(g_v3Spr, ln, SIDE_W + 28, 142, 558, C_GOLD, SF_ML, SF15, SF12, SF12);

  if (hasRaw) {
    snprintf(ln, sizeof(ln), "Датчик: %.1f мм -> с поправкой %.1f мм (%+.1f мм)",
             (double)(rawHpa * 0.750062f), (double)(corrHpa * 0.750062f),
             (double)((corrHpa - rawHpa) * 0.750062f));
  } else {
    snprintf(ln, sizeof(ln), "Поправка: %+.1f мм  •  Wi-Fi датчик давления не найден",
             (double)v4PresExpectedDeltaMm(1000.0f));
  }
  sfDrawFit(g_v3Spr, ln, SIDE_W + 28, 172, 558, hasRaw ? C_OK : C_DIM, SF_ML, SF15, SF12, SF12);

  // 3 режима корректировки (y=210..256)
  static const char* const MODES[3] = {"Выкл", "По высоте (море)", "Эталон (интернет)"};
  for (int m = 0; m < 3; m++) {
    drawPillBtn(SIDE_W + 14 + m * 198, 210, 190, 44, MODES[m], pc.mode == m, m == 0 ? C_DIM : C_CYAN);
  }

  // Настройки этажа и ручной тонкой поправки (y=268, y=324)
  char fb[40];
  int flNum = pc.floorM / 3;
  if (pc.floorM != 0) snprintf(fb, sizeof(fb), "%+d м (~%d эт)", (int)pc.floorM, flNum);
  else                strlcpy(fb, "0 м (земля)", sizeof(fb));
  drawStepRow(268, "Поправка высоты / этаж", fb);

  snprintf(fb, sizeof(fb), "%+.1f мм", (double)pc.manualMm);
  drawStepRow(324, "Ручная тонкая поправка", fb);

  // Большая кнопка «Калибровать через интернет сейчас» (y=384..444)
  g_v3Spr.fillRoundRect(SIDE_W + 14, 384, 586, 58, 14, pc.busy ? S_RGB16(46, 36, 12) : S_RGB16(14, 52, 42));
  g_v3Spr.drawRoundRect(SIDE_W + 14, 384, 586, 58, 14, pc.busy ? C_GOLD : C_OK);
  sfDraw(g_v3Spr, SF20, pc.busy ? "Запрос Open-Meteo..." : "Определить высоту и откалибровать",
         SIDE_W + 307, 404, pc.busy ? C_GOLD : C_OK, SF_MC);
  sfDrawFit(g_v3Spr, pc.status, SIDE_W + 307, 428, 560, C_DIM, SF_MC, SF12, SF12, SF12);
}

static void drawPageSound() {
  char b[24];
  snprintf(b, sizeof(b), "%d / 21", g_set.volAlarmDay);
  drawStepRow(66,  "Громкость будильника (день)", b);
  snprintf(b, sizeof(b), "%d / 21", g_set.volAlarmNight);
  drawStepRow(118, "Громкость будильника (ночь)", b);
  snprintf(b, sizeof(b), "%d мин", g_set.alarmAutoStopMin);
  drawStepRow(170, "Автостоп будильника", b);
  drawToggleRow(222, "Озвучивать время днём", g_set.chimeDay);
  drawToggleRow(274, "Озвучивать время ночью", g_set.chimeNight);
  snprintf(b, sizeof(b), "%d / 21", g_set.volChimeDay);
  drawStepRow(326, "Громкость озвучки (день)", b);
  // Голос + Тест внизу (y=382)
  g_v3Spr.fillRoundRect(SIDE_W + 14, 382, 396, 56, 12, C_CARD);
  g_v3Spr.drawRoundRect(SIDE_W + 14, 382, 396, 56, 12, C_LINE);
  sfDraw(g_v3Spr, SF12, "ГОЛОС (ТАП ДЛЯ СМЕНЫ)", SIDE_W + 28, 398, C_DIM, SF_ML);
  sfDraw(g_v3Spr, SF20, VOICE_NAMES[g_set.chimeVoice < 4 ? g_set.chimeVoice : 0], SIDE_W + 28, 422, C_GOLD, SF_ML);

  bool chPlay = chimeTestActive();
  drawPillBtn(SIDE_W + 422, 382, 178, 56, chPlay ? "СТОП" : "Тест голоса", chPlay, chPlay ? C_ERR : C_CYAN);
}

static void drawPageAlarms() {
  // 7 дней недели (y=66..110)
  for (int i = 0; i < 7; i++) {
    int bx = SIDE_W + 14 + i * 84;
    bool sel = (i == s_selDay);
    bool en  = g_set.alarmEn[wdayOf(i)];
    g_v3Spr.fillRoundRect(bx, 66, 78, 44, 10, sel ? C_CYAN : C_CARD);
    g_v3Spr.drawRoundRect(bx, 66, 78, 44, 10, sel ? C_CYAN : (en ? C_GOLD : C_LINE));
    sfDraw(g_v3Spr, SF15, DAY_NAMES[i], bx + 39, 88, sel ? C_BG : (en ? C_GOLD : C_DIM), SF_MC);
    if (en) g_v3Spr.fillCircle(bx + 66, 76, 4, sel ? C_BG : C_GOLD);
  }
  int wd = wdayOf(s_selDay);
  drawToggleRow(124, "Будильник включён в этот день", g_set.alarmEn[wd]);
  char b[24];
  snprintf(b, sizeof(b), "%02d ч", g_set.alarmH[wd]);
  drawStepRow(180, "Часы", b);
  snprintf(b, sizeof(b), "%02d мин", g_set.alarmM[wd]);
  drawStepRow(236, "Минуты", b);
  snprintf(b, sizeof(b), "%03u.mp3", (unsigned)g_set.alarmTrack[wd]);
  drawStepRow(292, "Мелодия (/alarms/NNN.mp3)", b);

  bool playing = alarmTestActive();
  drawPillBtn(SIDE_W + 14, 366, 586, 56, playing ? "Остановить проверку мелодии" : "Проверить мелодию будильника",
              playing, playing ? C_ERR : C_OK);
}

static void drawPageLinesIcons() {
  drawSubTabs("Бегущая строка (часы)", "Стиль иконок погоды", s_subLn);
  if (s_subLn == 0) {
    for (int i = 0; i < CLOCK_LINE_COUNT; i++) {
      int y = 112 + i * 112;
      const LineCfg& L = g_set.line[i];
      g_v3Spr.fillRoundRect(SIDE_W + 14, y, 586, 102, 14, C_CARD);
      g_v3Spr.drawRoundRect(SIDE_W + 14, y, 586, 102, 14, L.en ? C_LINE : S_RGB16(24, 32, 48));
      sfDraw(g_v3Spr, SF15, CLOCK_LINE_NAMES[i], SIDE_W + 28, y + 26, C_TEXT, SF_ML);
      drawPillBtn(SIDE_W + 190, y + 8, 86, 36, L.en ? "ВКЛ" : "ВЫКЛ", L.en, C_OK);
      drawPillBtn(SIDE_W + 304, y + 8, 48, 36, "-", false);
      char sb[24]; snprintf(sb, sizeof(sb), "ск. %d", L.speed);
      sfDraw(g_v3Spr, SF15, sb, SIDE_W + 402, y + 26, C_GOLD, SF_MC);
      drawPillBtn(SIDE_W + 452, y + 8, 48, 36, "+", false);
      for (int k = 0; k < 8; k++) {
        int cx = SIDE_W + 48 + k * 72;
        g_v3Spr.fillRoundRect(cx - 26, y + 58, 52, 30, 10, rgb24(PALETTE[k]));
        if ((L.rgb & 0xFFFFFF) == PALETTE[k]) g_v3Spr.drawRoundRect(cx - 29, y + 55, 58, 36, 12, C_TEXT);
      }
    }
  } else {
    for (int i = 0; i < ICON_STYLE_COUNT; i++) {
      int y = 114 + i * 82;
      bool sel = (g_iconStyle == i);
      g_v3Spr.fillRoundRect(SIDE_W + 14, y, 586, 72, 14, sel ? S_RGB16(18, 40, 62) : C_CARD);
      g_v3Spr.drawRoundRect(SIDE_W + 14, y, 586, 72, 14, sel ? C_CYAN : C_LINE);
      sfDraw(g_v3Spr, SF20, ICON_STYLE_NAMES[i], SIDE_W + 36, y + 36, sel ? C_CYAN : C_TEXT, SF_ML);
      g_v3Spr.fillCircle(756, y + 36, 14, sel ? C_CYAN : C_BTN);
      if (sel) sfIconCheck(g_v3Spr, 750, 30 + y, 12, C_BG);
    }
  }
}

static void drawPageV4() {
  V4Flags fl; v4FlagsGet(fl);
  drawToggleRow(66,  "Тихий режим (Не беспокоить / DND)", fl.dndManual, C_PURP);
  drawToggleRow(120, "Красный ночной фильтр («кабина»)", fl.redManual, C_ERR);
  drawToggleRow(174, "Авто-красный фильтр ночью", fl.redAutoNight, C_ERR);
  drawToggleRow(228, "Защита от детей (блокировка тача)", fl.childLock, C_GOLD);
  drawToggleRow(282, "Расписание экранов (Утро/День/Ночь)", fl.schedEn, C_CYAN);
  drawToggleRow(336, "Еженедельный бэкап в Telegram", fl.tgAutoBackupEn, C_OK);

  // Нижняя строка: IP + безопасная 2-шаговая перезагрузка
  bool armed = s_rebootArm && (uint32_t)(millis() - s_rebootArm) < 5000UL;
  g_v3Spr.fillRoundRect(SIDE_W + 14, 394, 344, 52, 12, C_CARD);
  g_v3Spr.drawRoundRect(SIDE_W + 14, 394, 344, 52, 12, C_LINE);
  char ipb[64]; snprintf(ipb, sizeof(ipb), "Веб: http://%s", WiFi.localIP().toString().c_str());
  sfDrawFit(g_v3Spr, ipb, SIDE_W + 26, 420, 320, C_DIM, SF_ML, SF15, SF12, SF12);

  g_v3Spr.fillRoundRect(SIDE_W + 370, 394, 230, 52, 12, armed ? S_RGB16(100, 22, 22) : C_BTN);
  g_v3Spr.drawRoundRect(SIDE_W + 370, 394, 230, 52, 12, C_ERR);
  sfDraw(g_v3Spr, SF15, armed ? "Точно? Нажмите!" : "Перезагрузить", SIDE_W + 485, 420, C_ERR, SF_MC);
}

static void drawAll() {
  if (!uiV3EnsureSprite()) return;
  uiStyleBg(g_v3Spr, ST_CYAN);

  // Левая боковая панель (стеклянная в темах 0/1, тёмная в OLED)
  if (g_uiTheme == 2) {
    g_v3Spr.fillRect(0, 0, SIDE_W, 480, C_SIDE);
    g_v3Spr.drawFastVLine(SIDE_W, 0, 480, C_LINE);
  } else {
    sfFillGlassRoundRect(g_v3Spr, 0, 0, SIDE_W, 480, 0, S_RGB16(7, 12, 24), 178, 0, 0);
    sfFillGlassRoundRect(g_v3Spr, SIDE_W, 0, 1, 480, 0, TFT_WHITE, 44, 0, 0);
  }
  sfDraw(g_v3Spr, SF15, "НАСТРОЙКИ", 16, 19, C_CYAN, SF_ML);
  sfDraw(g_v3Spr, SF12, "SKYCAST v" FW_VERSION, 16, 39, C_MUTE, SF_ML);
  g_v3Spr.drawFastHLine(12, HEAD_H - 1, SIDE_W - 24, C_LINE);

  for (int i = 0; i < NPAGES; i++) {
    int y = 66 + i * 58;
    bool act = (i == s_page);
    if (act) {
      uiStyleCard(g_v3Spr, 10, y, SIDE_W - 20, 48, 12, C_CYAN, S_RGB16(18, 44, 70));
      g_v3Spr.fillRoundRect(12, y + 10, 4, 28, 2, C_CYAN);
    }
    sfDrawFit(g_v3Spr, PAGE_NAMES[i], 24, y + 24, SIDE_W - 36, act ? C_TEXT : C_DIM, SF_ML, SF15, SF15, SF12);
  }

  // Правая шапка
  sfDraw(g_v3Spr, SF26, PAGE_NAMES[s_page], SIDE_W + 18, 28, C_TEXT, SF_ML);
  tm t{};
  if (localTimeNow(&t)) {
    char tb[12]; snprintf(tb, sizeof(tb), "%02d:%02d", t.tm_hour, t.tm_min);
    sfDraw(g_v3Spr, SF20, tb, 662, 28, C_DIM, SF_MR);
  }
  drawPillBtn(678, 10, 108, 36, "Готово", true, C_OK);
  g_v3Spr.drawFastHLine(SIDE_W + 14, HEAD_H - 1, 586, C_LINE);

  switch (s_page) {
    case 0: drawPageScreen(); break;
    case 1: drawPageClock(); break;
    case 2: drawPagePressure(); break;
    case 3: drawPageSound(); break;
    case 4: drawPageAlarms(); break;
    case 5: drawPageLinesIcons(); break;
    case 6: drawPageV4(); break;
  }

  gfxPushSpriteDiff(g_v3Spr);
}

// ---------- применение шага +/- ----------
static int stepInt(int v, int dir, int lo, int hi, int st, bool wrap) {
  v += dir * st;
  if (v > hi) v = wrap ? lo : hi;
  if (v < lo) v = wrap ? hi : lo;
  return v;
}

static void applyStep(int page, int row, int dir) {
  if (page == 0) {
    if (row == 0) { g_set.brDay = (uint8_t)stepInt(g_set.brDay, dir, 5, 100, 5, false); brightnessSetPercent(g_set.brDay); }
    else if (row == 1) { g_set.brNight = (uint8_t)stepInt(g_set.brNight, dir, 5, 100, 5, false); brightnessSetPercent(g_set.brNight); }
    else if (row == 2) g_set.nightStart = (uint16_t)stepInt(g_set.nightStart, dir, 0, 1410, 30, true);
    else if (row == 3) g_set.nightEnd   = (uint16_t)stepInt(g_set.nightEnd,   dir, 0, 1410, 30, true);
    else if (row == 5) g_weatherTheme   = (uint8_t)stepInt(g_weatherTheme, dir, 0, WEATHER_THEME_COUNT - 1, 1, true);
    else if (row == 6) g_uiTheme        = (uint8_t)stepInt(g_uiTheme,      dir, 0, UI_THEME_COUNT - 1,      1, true);
    else if (row == 7) {
      int cur = g_autoCarouselSec;
      if (dir > 0) cur = (cur == 0) ? 15 : min(300, cur + 15);
      else         cur = (cur <= 15) ? 0 : cur - 15;
      g_autoCarouselSec = (uint16_t)cur;
    }
  } else if (page == 1 && s_subClk == 0) {
    if (row == 1) g_clockLayout = (uint8_t)stepInt(g_clockLayout, dir, 0, CLOCK_LAYOUT_COUNT - 1, 1, true);
    else if (row == 2) g_clockFont = (uint8_t)stepInt(g_clockFont, dir, 0, CLOCK_FONT_COUNT - 1, 1, true);
    else if (row == 3) g_textFont  = (uint8_t)stepInt(g_textFont,  dir, 0, TEXT_FONT_COUNT - 1, 1, true);
  } else if (page == 2) {
    V4PresCal pc; v4PresGet(pc);
    if (row == 0) v4PresSetCfg(pc.mode, (int16_t)stepInt(pc.floorM, dir, -50, 300, 3, false), pc.manualMm);
    else if (row == 1) {
      float m = pc.manualMm + dir * 0.5f;
      if (m < -30.0f) m = -30.0f;
      if (m > 30.0f)  m = 30.0f;
      v4PresSetCfg(pc.mode, pc.floorM, m);
    }
  } else if (page == 3) {
    if (row == 0) g_set.volAlarmDay = (uint8_t)stepInt(g_set.volAlarmDay, dir, 0, 21, 1, false);
    else if (row == 1) g_set.volAlarmNight = (uint8_t)stepInt(g_set.volAlarmNight, dir, 0, 21, 1, false);
    else if (row == 2) g_set.alarmAutoStopMin = (uint8_t)stepInt(g_set.alarmAutoStopMin, dir, 1, 60, 1, false);
    else if (row == 5) g_set.volChimeDay = (uint8_t)stepInt(g_set.volChimeDay, dir, 0, 21, 1, false);
  } else if (page == 4) {
    int wd = wdayOf(s_selDay);
    if (row == 1) g_set.alarmH[wd] = (uint8_t)stepInt(g_set.alarmH[wd], dir, 0, 23, 1, true);
    else if (row == 2) g_set.alarmM[wd] = (uint8_t)stepInt(g_set.alarmM[wd], dir, 0, 59, 1, true);
    else if (row == 3) g_set.alarmTrack[wd] = (uint16_t)stepInt(g_set.alarmTrack[wd], dir, 1, 999, 1, true);
  } else if (page == 5 && s_subLn == 0 && row >= 0 && row < CLOCK_LINE_COUNT) {
    g_set.line[row].speed = (uint8_t)stepInt(g_set.line[row].speed, dir, 1, 10, 1, false);
  }
  drawAll();
}

static bool handleStepHit(int x, int y, int rowY, int page, int rowIdx, int rh = 46) {
  if (y < rowY || y > rowY + rh) return false;
  if (x >= 500 && x <= 572) { applyStep(page, rowIdx, -1); s_holdPage = page; s_holdRow = rowIdx; s_holdDir = -1; return true; }
  if (x >= 724 && x <= 794) { applyStep(page, rowIdx, +1); s_holdPage = page; s_holdRow = rowIdx; s_holdDir = +1; return true; }
  return false;
}

static void handlePress(int x, int y) {
  // Кнопка «Готово» в правом верхнем углу
  if (y <= HEAD_H && x >= 668) { s_closeReq = true; return; }

  // Левая боковая панель
  if (x < SIDE_W && y >= 62) {
    int np = (y - 66) / 58;
    if (np >= 0 && np < NPAGES && np != s_page) {
      s_page = np;
      s_rebootArm = 0;
      alarmTestStop();
      chimeTestStop();
      brightnessAuto(false);
      drawAll();
    }
    return;
  }
  if (x < SIDE_W) return;

  if (s_page == 0) {
    if (handleStepHit(x, y, 62,  0, 0, 44)) return;
    if (handleStepHit(x, y, 112, 0, 1, 44)) return;
    if (handleStepHit(x, y, 162, 0, 2, 44)) return;
    if (handleStepHit(x, y, 212, 0, 3, 44)) return;
    if (y >= 262 && y <= 306 && x >= 640) { g_smoothNightBr = !g_smoothNightBr; drawAll(); return; }
    if (handleStepHit(x, y, 312, 0, 5, 44)) return;
    if (handleStepHit(x, y, 362, 0, 6, 44)) return;
    if (handleStepHit(x, y, 412, 0, 7, 44)) return;
  } else if (s_page == 1) {
    if (y >= 62 && y <= 104) { s_subClk = (x < SIDE_W + 307) ? 0 : 1; drawAll(); return; }
    if (s_subClk == 0) {
      if (y >= 112 && y <= 158 && x >= 640) { g_set.clockAtNight = !g_set.clockAtNight; drawAll(); return; }
      if (handleStepHit(x, y, 168, 1, 1)) return;
      if (handleStepHit(x, y, 224, 1, 2)) return;
      if (handleStepHit(x, y, 280, 1, 3)) return;
    } else {
      for (int r = 0; r < 5; r++) {
        int ry = 112 + r * 66;
        if (y >= ry && y <= ry + 56) {
          for (int k = 0; k < 8; k++) {
            int cx = 362 + k * 54;
            if (abs(x - cx) <= 24) {
              if (r == 0) g_clockColor = PALETTE[k];
              else if (r == 1) g_dateColor = PALETTE[k];
              else if (r == 2) g_weekdayColor = PALETTE[k];
              else if (r == 3) g_monthColor = PALETTE[k];
              else             g_secColor = PALETTE[k];
              drawAll();
              return;
            }
          }
        }
      }
    }
  } else if (s_page == 2) {
    V4PresCal pc; v4PresGet(pc);
    // 3 кнопки режима (y=210..254)
    if (y >= 206 && y <= 258) {
      int m = (x - (SIDE_W + 14)) / 198;
      if (m >= 0 && m <= 2) { v4PresSetCfg((uint8_t)m, pc.floorM, pc.manualMm); drawAll(); }
      return;
    }
    if (handleStepHit(x, y, 268, 2, 0)) return;
    if (handleStepHit(x, y, 324, 2, 1)) return;
    if (y >= 380 && y <= 448) {
      v4PresRequestFetch();
      drawAll();
      return;
    }
  } else if (s_page == 3) {
    if (handleStepHit(x, y, 66,  3, 0)) return;
    if (handleStepHit(x, y, 118, 3, 1)) return;
    if (handleStepHit(x, y, 170, 3, 2)) return;
    if (y >= 222 && y <= 268 && x >= 640) { g_set.chimeDay = !g_set.chimeDay; drawAll(); return; }
    if (y >= 274 && y <= 320 && x >= 640) { g_set.chimeNight = !g_set.chimeNight; drawAll(); return; }
    if (handleStepHit(x, y, 326, 3, 5)) return;
    if (y >= 380 && y <= 442) {
      if (x < SIDE_W + 416) {
        g_set.chimeVoice = (uint8_t)((g_set.chimeVoice + 1) % 4);
        drawAll();
      } else {
        tm tt{}; chimeTestToggle(localTimeNow(&tt) ? tt.tm_hour : 12);
        drawAll();
      }
    }
  } else if (s_page == 4) {
    if (y >= 64 && y <= 114) {
      int d = (x - (SIDE_W + 14)) / 84;
      if (d >= 0 && d < 7 && d != s_selDay) { s_selDay = d; alarmTestStop(); drawAll(); }
      return;
    }
    int wd = wdayOf(s_selDay);
    if (y >= 124 && y <= 170 && x >= 640) { g_set.alarmEn[wd] = !g_set.alarmEn[wd]; drawAll(); return; }
    if (handleStepHit(x, y, 180, 4, 1)) return;
    if (handleStepHit(x, y, 236, 4, 2)) return;
    if (handleStepHit(x, y, 292, 4, 3)) return;
    if (y >= 362 && y <= 426) { alarmTestToggle(wd); drawAll(); return; }
  } else if (s_page == 5) {
    if (y >= 62 && y <= 104) { s_subLn = (x < SIDE_W + 307) ? 0 : 1; drawAll(); return; }
    if (s_subLn == 0) {
      for (int i = 0; i < CLOCK_LINE_COUNT; i++) {
        int ry = 112 + i * 112;
        if (y >= ry && y <= ry + 48) {
          if (x >= SIDE_W + 186 && x <= SIDE_W + 282) { g_set.line[i].en = !g_set.line[i].en; drawAll(); return; }
          if (x >= SIDE_W + 298 && x <= SIDE_W + 358) { applyStep(5, i, -1); s_holdPage = 5; s_holdRow = i; s_holdDir = -1; return; }
          if (x >= SIDE_W + 446 && x <= SIDE_W + 506) { applyStep(5, i, +1); s_holdPage = 5; s_holdRow = i; s_holdDir = +1; return; }
        } else if (y >= ry + 54 && y <= ry + 96) {
          for (int k = 0; k < 8; k++) {
            int cx = SIDE_W + 48 + k * 72;
            if (abs(x - cx) <= 30) { g_set.line[i].rgb = PALETTE[k]; drawAll(); return; }
          }
        }
      }
    } else {
      for (int i = 0; i < ICON_STYLE_COUNT; i++) {
        int ry = 114 + i * 82;
        if (y >= ry && y <= ry + 72) { iconsSetStyle((uint8_t)i); drawAll(); return; }
      }
    }
  } else if (s_page == 6) {
    V4Flags fl; v4FlagsGet(fl);
    bool chg = false;
    if (y >= 66 && y <= 112 && x >= 640)       { fl.dndManual = !fl.dndManual; chg = true; }
    else if (y >= 120 && y <= 166 && x >= 640) { fl.redManual = !fl.redManual; chg = true; }
    else if (y >= 174 && y <= 220 && x >= 640) { fl.redAutoNight = !fl.redAutoNight; chg = true; }
    else if (y >= 228 && y <= 274 && x >= 640) { fl.childLock = !fl.childLock; chg = true; }
    else if (y >= 282 && y <= 328 && x >= 640) { fl.schedEn = !fl.schedEn; chg = true; }
    else if (y >= 336 && y <= 382 && x >= 640) { fl.tgAutoBackupEn = !fl.tgAutoBackupEn; chg = true; }
    else if (y >= 390 && y <= 450 && x >= SIDE_W + 366) {
      uint32_t now = millis();
      if (s_rebootArm && (uint32_t)(now - s_rebootArm) < 5000UL) {
        settingsSave();
        v4FlushIfNeeded();
        ESP.restart();
      } else {
        s_rebootArm = now ? now : 1;
        drawAll();
      }
      return;
    }
    if (chg) {
      v4FlagsSet(fl);
      g_nightRedActive = v4IsRedNightActive();
      drawAll();
    }
  }
}

void uiSettingsOpen() {
  s_page = 0;
  s_closeReq = false;
  s_wasDown = true;
  s_holdPage = -1;
  s_rebootArm = 0;
  s_lastActMs = millis();
  s_lastV4Ver = v4Version();
  tm t{}; s_lastMin = localTimeNow(&t) ? t.tm_min : -1;
  drawAll();
}

bool uiSettingsLoop() {
  uint32_t now = millis();
  int32_t x = 0, y = 0;
  bool down = gfx.getTouch(&x, &y);

  // Также принимаем удалённый тач из браузера!
  if (!down) {
    int rx = 0, ry = 0;
    if (integrationsTakeTouch(rx, ry)) {
      s_lastActMs = now;
      handlePress(rx, ry);
    }
  }

  if (down) {
    s_lastActMs = now;
    if (!s_wasDown) {
      handlePress(x, y);
      s_nextRepMs = now + 420UL;
    } else if (s_holdPage >= 0 && (int32_t)(now - s_nextRepMs) >= 0) {
      applyStep(s_holdPage, s_holdRow, s_holdDir);
      s_nextRepMs = now + 110UL;
    }
  } else {
    s_holdPage = -1;
  }
  s_wasDown = down;

  // Автообновление экрана при ответе Open-Meteo, смене минуты или окончании теста звука
  bool needRedraw = false;
  uint32_t curV4 = v4Version();
  if (curV4 != s_lastV4Ver) { s_lastV4Ver = curV4; needRedraw = true; }
  tm t{}; int cm = localTimeNow(&t) ? t.tm_min : -1;
  if (cm != s_lastMin) { s_lastMin = cm; needRedraw = true; }
  bool ta = alarmTestActive(), tc = chimeTestActive();
  if (ta != s_lastAlTest || tc != s_lastChTest) { s_lastAlTest = ta; s_lastChTest = tc; needRedraw = true; }
  if (s_rebootArm && (uint32_t)(now - s_rebootArm) >= 5000UL) { s_rebootArm = 0; needRedraw = true; }
  if (needRedraw && !s_closeReq) drawAll();

  if (s_closeReq || (uint32_t)(now - s_lastActMs) > IDLE_MS) {
    alarmTestStop();
    chimeTestStop();
    uiV3CloseAll();
    return false;
  }
  return true;
}
