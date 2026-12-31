#include "ui_alarms.h"
#include "ui_fonts.h"
#include "ui_style.h"
#include "lgfx_crowpanel.h"
#include "settings.h"
#include "alarm.h"
#include "audio_engine.h"
#include <stdio.h>
#include <string.h>
#include <time.h>

#define AL_RGB16(r, g, b) ((uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3)))

static const uint16_t C_BG   = AL_RGB16(6, 9, 16);
static const uint16_t C_CARD = AL_RGB16(15, 22, 36);
static const uint16_t C_BTN  = AL_RGB16(24, 36, 58);
static const uint16_t C_LINE = AL_RGB16(36, 48, 68);
static const uint16_t C_TEXT = AL_RGB16(248, 250, 252);
static const uint16_t C_DIM  = AL_RGB16(148, 163, 184);
static const uint16_t C_MUTE = AL_RGB16(96, 112, 136);
static const uint16_t C_OK   = AL_RGB16(52, 211, 153);
static const uint16_t C_GOLD = AL_RGB16(251, 191, 36);
static const uint16_t C_CYAN = AL_RGB16(56, 189, 248);
static const uint16_t C_RED  = AL_RGB16(248, 113, 113);

// Отображаем в порядке Пн..Вс, но в g_set индексы tm_wday: 0=Вс, 1=Пн..6=Сб
static const uint8_t kDayOrder[7] = {1, 2, 3, 4, 5, 6, 0};
static const char* const kDayShort[7] = {"Пн", "Вт", "Ср", "Чт", "Пт", "Сб", "Вс"};
static const char* const kDayFull[7]  = {
  "ПОНЕДЕЛЬНИК", "ВТОРНИК", "СРЕДА", "ЧЕТВЕРГ", "ПЯТНИЦА", "СУББОТА", "ВОСКРЕСЕНЬЕ"
};

static LGFX_Sprite spr(&gfx);
static bool        sprReady = false;
static int         selIdx   = 0;  // индекс в kDayOrder (0..6)
static int         lastMin  = -1;
static uint32_t    lastRem  = 0xFFFFFFFFUL;
static bool        lastToast = false;
static char        noteMsg[48] = "";
static uint32_t    noteUntil = 0;

static void drawAll() {
  if (!sprReady) return;
  const uint32_t now = millis();
  uiStyleHeader(spr, "Будильники и таймер", "< назад", ST_GOLD);

  // 1) Верхняя полоса 7 дней недели (y = 70..136)
  const int pillW = 100, pillGap = 8, pillX0 = 24;
  for (int i = 0; i < 7; i++) {
    int d = kDayOrder[i];
    int x = pillX0 + i * (pillW + pillGap);
    bool sel = (i == selIdx);
    bool en  = g_set.alarmEn[d];
    uiStyleCard(spr, x, 70, pillW, 66, 12, sel ? C_CYAN : (en ? C_OK : 0), sel ? AL_RGB16(24, 40, 68) : 0);
    if (sel) spr.drawRoundRect(x + 1, 71, pillW - 2, 64, 11, C_CYAN);

    spr.fillCircle(x + pillW - 14, 84, 5, en ? C_OK : AL_RGB16(46, 58, 78));
    sfDraw(spr, SF20, kDayShort[i], x + 12, 78, i >= 5 ? C_RED : C_TEXT, SF_TL);

    char ab[10]; snprintf(ab, sizeof(ab), "%02d:%02d", g_set.alarmH[d], g_set.alarmM[d]);
    sfDraw(spr, SF15, ab, x + pillW / 2, 116, en ? C_TEXT : C_MUTE, SF_MC);
  }

  // 2) Центральный редактор выбранного дня (y = 148..336)
  const int wd = kDayOrder[selIdx];
  const bool en = g_set.alarmEn[wd];
  uiStyleCard(spr, 24, 148, 752, 188, 16, en ? C_OK : 0);

  // Левая половина: название дня, переключатель ВКЛ/ВЫКЛ, «На Пн–Пт», «Тест звука»
  sfDraw(spr, SF20, kDayFull[selIdx], 44, 164, selIdx >= 5 ? C_RED : C_CYAN, SF_TL);

  // Кнопка ВКЛ / ВЫКЛ (44..288, 200..256)
  spr.fillRoundRect(44, 200, 244, 56, 14, en ? AL_RGB16(18, 74, 56) : C_BTN);
  spr.drawRoundRect(44, 200, 244, 56, 14, en ? C_OK : C_LINE);
  spr.fillCircle(72, 228, 9, en ? C_OK : C_MUTE);
  sfDraw(spr, SF20, en ? "ВКЛЮЧЁН" : "ВЫКЛЮЧЕН", 94, 228, en ? C_TEXT : C_DIM, SF_ML);

  // Кнопка «На Пн–Пт» (44..186, 272..318) и «Тест звука» (196..340, 272..318)
  spr.fillRoundRect(44, 272, 142, 46, 10, C_BTN);
  spr.drawRoundRect(44, 272, 142, 46, 10, C_LINE);
  sfDraw(spr, SF15, "На Пн–Пт", 115, 295, C_TEXT, SF_MC);

  spr.fillRoundRect(196, 272, 144, 46, 10, C_BTN);
  spr.drawRoundRect(196, 272, 144, 46, 10, C_GOLD);
  sfDraw(spr, SF15, isAudioPlaying() ? "Стоп звук" : "Тест звука", 268, 295, C_GOLD, SF_MC);

  // Правая половина: крупное время ЧЧ : ММ + кнопки + / -
  // Часы: x=416..536, Минуты: x=604..724
  auto drawStepBtn = [&](int x, int y, int w, int h, const char* txt) {
    spr.fillRoundRect(x, y, w, h, 10, C_BTN);
    spr.drawRoundRect(x, y, w, h, 10, C_LINE);
    sfDraw(spr, SF20, txt, x + w / 2, y + h / 2, C_TEXT, SF_MC);
  };
  drawStepBtn(416, 162, 120, 42, "+1 ч");
  drawStepBtn(604, 162, 120, 42, "+5 м");
  drawStepBtn(416, 282, 120, 42, "-1 ч");
  drawStepBtn(604, 282, 120, 42, "-5 м");

  char hhB[4], mmB[4];
  snprintf(hhB, sizeof(hhB), "%02d", g_set.alarmH[wd]);
  snprintf(mmB, sizeof(mmB), "%02d", g_set.alarmM[wd]);
  sfDraw(spr, SF68, hhB, 476, 244, en ? C_TEXT : C_DIM, SF_MC);
  sfDraw(spr, SF68, ":", 570, 240, en ? C_GOLD : C_MUTE, SF_MC);
  sfDraw(spr, SF68, mmB, 664, 244, en ? C_TEXT : C_DIM, SF_MC);

  // 3) Нижняя панель: Кухонный таймер (y = 348..438)
  uint32_t rem = 0, tot = 0;
  char lbl[48] = "";
  bool run = timerIsRunning(rem, tot, lbl, sizeof(lbl));
  uiStyleCard(spr, 24, 348, 752, 90, 16, run ? C_GOLD : 0);

  if (!run) {
    sfDraw(spr, SF20, "Таймер:", 44, 393, C_DIM, SF_ML);
    const int mins[4] = {5, 10, 15, 30};
    for (int i = 0; i < 4; i++) {
      int bx = 160 + i * 150;
      spr.fillRoundRect(bx, 366, 136, 54, 12, C_BTN);
      spr.drawRoundRect(bx, 366, 136, 54, 12, C_LINE);
      char tb[16]; snprintf(tb, sizeof(tb), "%d мин", mins[i]);
      sfDraw(spr, SF20, tb, bx + 68, 393, C_TEXT, SF_MC);
    }
  } else {
    char tb[16]; snprintf(tb, sizeof(tb), "%02lu:%02lu", (unsigned long)(rem / 60), (unsigned long)(rem % 60));
    sfDraw(spr, SF34, tb, 44, 393, C_GOLD, SF_ML);
    spr.fillRoundRect(176, 394, 360, 14, 7, AL_RGB16(28, 40, 62));
    int fw = tot > 0 ? (int)((uint64_t)rem * 360ULL / tot) : 0;
    if (fw > 360) fw = 360;
    if (fw > 6) sfFillGradHBar(spr, 176, 394, fw, 14, 7, AL_RGB16(245, 158, 11), C_GOLD);
    sfDraw(spr, SF15, lbl[0] ? lbl : "Кухонный таймер", 176, 366, C_DIM, SF_TL);

    spr.fillRoundRect(554, 366, 96, 54, 12, C_BTN);
    spr.drawRoundRect(554, 366, 96, 54, 12, C_GOLD);
    sfDraw(spr, SF15, "+5 мин", 602, 393, C_TEXT, SF_MC);

    spr.fillRoundRect(662, 366, 98, 54, 12, AL_RGB16(126, 28, 36));
    spr.drawRoundRect(662, 366, 98, 54, 12, C_RED);
    sfDraw(spr, SF15, "Стоп", 711, 393, C_TEXT, SF_MC);
  }

  if (noteMsg[0] && (int32_t)(noteUntil - now) > 0) {
    sfDraw(spr, SF15, noteMsg, 400, 455, C_OK, SF_TC);
  } else {
    noteMsg[0] = 0;
    sfDraw(spr, SF12, "Выберите день сверху  •  Настройки сохраняются автоматически", 400, 456, C_MUTE, SF_TC);
  }

  sfNavToastDrawSprite(spr);
  gfxPushSpriteDiff(spr);
}

void uiAlarmsOpen() {
  if (!sprReady) {
    spr.setPsram(true);
    spr.setColorDepth(16);
    sprReady = spr.createSprite(800, 480) != nullptr;
    if (!sprReady) return;
  }
  tm t;
  if (localTimeNow(&t)) {
    for (int i = 0; i < 7; i++) if (kDayOrder[i] == t.tm_wday) { selIdx = i; break; }
    lastMin = t.tm_min;
  }
  lastRem = 0xFFFFFFFFUL;
  lastToast = sfNavToastActive();
  drawAll();
}

void uiAlarmsClose() {
  if (sprReady) {
    spr.deleteSprite();
    sprReady = false;
  }
}

void uiAlarmsTick() {
  if (!sprReady) return;
  static uint32_t lastStSig = 0xFFFFFFFFUL;
  uint32_t now = millis();
  uint32_t rem = 0, tot = 0;
  bool run = timerIsRunning(rem, tot);
  tm t;
  int m = localTimeNow(&t) ? t.tm_min : -2;
  bool ta = sfNavToastActive();
  uint32_t stSig = uiStyleSig();
  bool noteExp = (noteMsg[0] && (int32_t)(noteUntil - now) <= 0);
  if (m != lastMin || ta != lastToast || stSig != lastStSig || noteExp ||
      (run && rem != lastRem) || (!run && lastRem != 0xFFFFFFFFUL)) {
    lastMin = m;
    lastToast = ta;
    lastStSig = stSig;
    lastRem = run ? rem : 0xFFFFFFFFUL;
    drawAll();
  }
}

bool uiAlarmsTouch(int x, int y) {
  if (y < 64) return true;

  // Выбор дня недели
  if (y >= 68 && y <= 140) {
    int i = (x - 24) / 108;
    if (i >= 0 && i < 7) { selIdx = i; drawAll(); }
    return false;
  }

  const int wd = kDayOrder[selIdx];

  // ВКЛ / ВЫКЛ
  if (x >= 40 && x <= 292 && y >= 196 && y <= 260) {
    g_set.alarmEn[wd] = !g_set.alarmEn[wd];
    settingsRequestSave();
    strlcpy(noteMsg, g_set.alarmEn[wd] ? "Будильник включён" : "Будильник выключен", sizeof(noteMsg));
    noteUntil = millis() + 1800;
    drawAll();
    return false;
  }

  // Скопировать на Пн-Пт
  if (x >= 40 && x <= 190 && y >= 268 && y <= 324) {
    for (int d = 1; d <= 5; d++) {
      g_set.alarmEn[d] = g_set.alarmEn[wd];
      g_set.alarmH[d]  = g_set.alarmH[wd];
      g_set.alarmM[d]  = g_set.alarmM[wd];
    }
    settingsRequestSave();
    strlcpy(noteMsg, "Скопировано на будни (Пн–Пт)", sizeof(noteMsg));
    noteUntil = millis() + 2000;
    drawAll();
    return false;
  }

  // Тест звука
  if (x >= 192 && x <= 345 && y >= 268 && y <= 324) {
    if (isAudioPlaying()) {
      stopAudio();
      strlcpy(noteMsg, "Звук остановлен", sizeof(noteMsg));
    } else if (audioSdReady()) {
      setAudioVolume(g_set.volAlarmDay);
      char path[32]; snprintf(path, sizeof(path), "/alarms/%03u.mp3", (unsigned)g_set.alarmTrack[wd]);
      playAudioFile(path);
      strlcpy(noteMsg, "Воспроизведение мелодии...", sizeof(noteMsg));
    } else {
      strlcpy(noteMsg, "SD-карта не найдена", sizeof(noteMsg));
    }
    noteUntil = millis() + 2000;
    drawAll();
    return false;
  }

  // Кнопки +1ч / -1ч / +5м / -5м
  if (x >= 410 && x <= 542 && y >= 156 && y <= 212) {
    g_set.alarmH[wd] = (g_set.alarmH[wd] + 1) % 24;
    settingsRequestSave(); drawAll(); return false;
  }
  if (x >= 410 && x <= 542 && y >= 276 && y <= 332) {
    g_set.alarmH[wd] = (g_set.alarmH[wd] + 23) % 24;
    settingsRequestSave(); drawAll(); return false;
  }
  if (x >= 598 && x <= 730 && y >= 156 && y <= 212) {
    g_set.alarmM[wd] = (g_set.alarmM[wd] + 5) % 60;
    settingsRequestSave(); drawAll(); return false;
  }
  if (x >= 598 && x <= 730 && y >= 276 && y <= 332) {
    g_set.alarmM[wd] = (g_set.alarmM[wd] + 55) % 60;
    settingsRequestSave(); drawAll(); return false;
  }

  // Кухонный таймер внизу
  if (y >= 348 && y <= 442) {
    uint32_t rem = 0, tot = 0;
    if (!timerIsRunning(rem, tot)) {
      const int mins[4] = {5, 10, 15, 30};
      for (int i = 0; i < 4; i++) {
        int bx = 160 + i * 150;
        if (x >= bx && x <= bx + 136) {
          timerStart((uint32_t)mins[i] * 60UL, "Кухонный таймер");
          snprintf(noteMsg, sizeof(noteMsg), "Таймер: %d мин", mins[i]);
          noteUntil = millis() + 2000;
          drawAll();
          return false;
        }
      }
    } else {
      if (x >= 550 && x < 655) {
        timerStart(rem + 300UL, timerLabel());
        strlcpy(noteMsg, "Таймер: +5 минут", sizeof(noteMsg));
        noteUntil = millis() + 1800;
        drawAll();
        return false;
      }
      if (x >= 655 && x <= 776) {
        timerStop();
        strlcpy(noteMsg, "Таймер остановлен", sizeof(noteMsg));
        noteUntil = millis() + 1800;
        drawAll();
        return false;
      }
    }
  }
  return false;
}
