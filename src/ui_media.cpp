#include "ui_media.h"
#include "ui_fonts.h"
#include "ui_style.h"
#include "smart_home.h"
#include "integrations.h"
#include "lgfx_crowpanel.h"
#include "config.h"
#include <stdio.h>
#include <string.h>
#include <time.h>

#define M_RGB16(r, g, b) ((uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3)))

static const uint16_t C_BG   = M_RGB16(6, 9, 16);
static const uint16_t C_CARD = M_RGB16(15, 22, 36);
static const uint16_t C_BTN  = M_RGB16(24, 36, 58);
static const uint16_t C_LINE = M_RGB16(36, 48, 68);
static const uint16_t C_TEXT = M_RGB16(248, 250, 252);
static const uint16_t C_DIM  = M_RGB16(148, 163, 184);
static const uint16_t C_MUTE = M_RGB16(96, 112, 136);
static const uint16_t C_PURP = M_RGB16(167, 139, 250);
static const uint16_t C_CYAN = M_RGB16(56, 189, 248);
static const uint16_t C_OK   = M_RGB16(52, 211, 153);
static const uint16_t C_GOLD = M_RGB16(251, 191, 36);

static LGFX_Sprite spr(&gfx);
static bool        sprReady = false;
static uint32_t    seenVer = 0;
static int         lastMin = -1;
static bool        lastToast = false;
static char        cmdToast[40] = "";
static uint32_t    cmdToastUntil = 0;

static void drawVinylDisc(int cx, int cy, int r, bool playing) {
  sfFillRadialGlow(spr, cx, cy, r + 14, playing ? C_PURP : C_CYAN, playing ? 78 : 36);
  spr.fillCircle(cx, cy, r, M_RGB16(14, 18, 28));
  spr.drawCircle(cx, cy, r, M_RGB16(58, 72, 96));
  for (int rr = r - 10; rr > r * 42 / 100; rr -= 8) {
    spr.drawCircle(cx, cy, rr, M_RGB16(26, 34, 48));
  }
  uint16_t lblCol = playing ? C_PURP : M_RGB16(46, 62, 88);
  spr.fillCircle(cx, cy, r * 36 / 100, lblCol);
  spr.fillCircle(cx, cy, 8, C_BG);
  spr.drawCircle(cx, cy, 10, C_TEXT);
}

static void drawAll() {
  if (!sprReady) return;
  const uint32_t now = millis();
  SmartMedia m;
  smartGetMedia(m);
  bool playing = (strcmp(m.state, "playing") == 0);

  uiStyleHeader(spr, "Сейчас играет", "< назад", ST_PURP);

  const char* stTxt = playing ? "ВОСПРОИЗВЕДЕНИЕ" : (strcmp(m.state, "paused") == 0 ? "ПАУЗА" : "ОЖИДАНИЕ HA");
  uint16_t stCol = playing ? C_OK : (strcmp(m.state, "paused") == 0 ? C_GOLD : C_DIM);
  int sw = sfTextWidth(SF12, stTxt) + 24;
  sfFillGlassRoundRect(spr, 274, 18, sw, 26, 13, stCol, 42, stCol, 190);
  sfDraw(spr, SF12, stTxt, 274 + sw / 2, 31, stCol, SF_MC);

  // Основная карточка (y=74..332)
  uiStyleCard(spr, 24, 74, 752, 258, 20, playing ? C_PURP : 0);

  drawVinylDisc(148, 202, 92, playing);

  const int tx = 276, tw = 480;
  // Источник (Яндекс.Станция / ТВ / Spotify)
  const char* src = m.source[0] ? m.source : "Home Assistant Media";
  int bw = sfTextWidth(SF12, src) + 22;
  sfFillGlassRoundRect(spr, tx, 94, bw, 26, 13, C_CYAN, 40, C_CYAN, 160);
  sfDraw(spr, SF12, src, tx + 11, 107, C_CYAN, SF_ML);

  if (m.hasData && m.title[0]) {
    sfDrawFit(spr, m.title, tx, 134, tw, C_TEXT, SF_TL, SF34, SF26, SF20);
    sfDrawFit(spr, m.artist[0] ? m.artist : "—", tx, 184, tw, C_DIM, SF_TL, SF20, SF15, SF12);
  } else {
    sfDraw(spr, SF26, "Ничего не воспроизводится", tx, 138, C_DIM, SF_TL);
    sfDrawFit(spr, "Топик HA: skycast/media  (JSON: title, artist, state)",
              tx, 184, tw, C_MUTE, SF_TL, SF12, SF12, SF12);
  }

  // Прогресс-бар трека
  sfDraw(spr, SF12, "ПРОГРЕСС", tx, 232, C_MUTE, SF_TL);
  char pb[16]; snprintf(pb, sizeof(pb), "%d%%", m.progress);
  sfDraw(spr, SF12, pb, tx + tw, 232, C_DIM, SF_TR);
  spr.fillRoundRect(tx, 252, tw, 12, 6, M_RGB16(26, 36, 54));
  int pw = constrain(m.progress, 0, 100) * tw / 100;
  if (pw > 6) sfFillGradHBar(spr, tx, 252, pw, 12, 6, C_CYAN, C_PURP);

  // Полоса громкости
  sfDraw(spr, SF12, "ГРОМКОСТЬ", tx, 278, C_MUTE, SF_TL);
  snprintf(pb, sizeof(pb), "%d%%", m.volume);
  sfDraw(spr, SF12, pb, tx + tw, 278, C_GOLD, SF_TR);
  spr.fillRoundRect(tx, 298, tw, 10, 5, M_RGB16(26, 36, 54));
  int vw = constrain(m.volume, 0, 100) * tw / 100;
  if (vw > 5) sfFillGradHBar(spr, tx, 298, vw, 10, 5, C_OK, C_GOLD);

  // Панель управления 5 крупных кнопок (y = 348..436)
  struct Ctrl { int x, w; const char* lbl; uint16_t brd; };
  const Ctrl ctrls[5] = {
    { 24, 134, "Громк. -", C_LINE },
    {170, 134, "<< Пред",  C_LINE },
    {316, 168, playing ? "|| Пауза" : "> Играть", C_PURP },
    {496, 134, "След >>",  C_LINE },
    {642, 134, "Громк. +", C_LINE }
  };
  for (int i = 0; i < 5; i++) {
    bool mainBtn = (i == 2);
    uiStyleCard(spr, ctrls[i].x, 348, ctrls[i].w, 86, 16, mainBtn ? C_PURP : 0, mainBtn ? M_RGB16(44, 34, 82) : 0);
    sfDraw(spr, SF20, ctrls[i].lbl, ctrls[i].x + ctrls[i].w / 2, 391, C_TEXT, SF_MC);
  }

  if (cmdToast[0] && (int32_t)(cmdToastUntil - now) > 0) {
    sfDraw(spr, SF15, cmdToast, 400, 455, C_CYAN, SF_TC);
  } else {
    cmdToast[0] = 0;
    sfDraw(spr, SF12, "Команды уходят в MQTT skycast/media/cmd  •  Свайп — экраны", 400, 456, C_MUTE, SF_TC);
  }

  sfNavToastDrawSprite(spr);
  gfxPushSpriteDiff(spr);
  seenVer = smartVersion();
}

void uiMediaOpen() {
  if (!sprReady) {
    spr.setPsram(true);
    spr.setColorDepth(16);
    sprReady = spr.createSprite(800, 480) != nullptr;
    if (!sprReady) return;
  }
  tm t;
  lastMin = localTimeNow(&t) ? t.tm_min : -2;
  lastToast = sfNavToastActive();
  drawAll();
}

void uiMediaClose() {
  if (sprReady) {
    spr.deleteSprite();
    sprReady = false;
  }
}

void uiMediaTick() {
  if (!sprReady) return;
  static uint32_t lastStSig = 0xFFFFFFFFUL;
  uint32_t now = millis();
  tm t;
  int m = localTimeNow(&t) ? t.tm_min : -2;
  bool ta = sfNavToastActive();
  uint32_t stSig = uiStyleSig();
  bool exp = (cmdToast[0] && (int32_t)(cmdToastUntil - now) <= 0);
  if (smartVersion() != seenVer || m != lastMin || ta != lastToast || stSig != lastStSig || exp) {
    lastMin = m;
    lastToast = ta;
    lastStSig = stSig;
    drawAll();
  }
}

bool uiMediaTouch(int x, int y) {
  if (y < 64) return true;
  if (y >= 344 && y <= 440) {
    const char* cmd = nullptr;
    const char* msg = nullptr;
    if (x >= 24 && x <= 158)       { cmd = "vol_down";   msg = "Громкость -5%"; }
    else if (x >= 170 && x <= 304) { cmd = "prev";       msg = "Предыдущий трек"; }
    else if (x >= 316 && x <= 484) { cmd = "play_pause"; msg = "Пауза / Воспроизведение"; }
    else if (x >= 496 && x <= 630) { cmd = "next";       msg = "Следующий трек"; }
    else if (x >= 642 && x <= 776) { cmd = "vol_up";     msg = "Громкость +5%"; }
    if (cmd) {
      bool ok = smartMediaCmd(cmd);
      snprintf(cmdToast, sizeof(cmdToast), "%s%s", msg, ok ? "" : " (нет MQTT)");
      cmdToastUntil = millis() + 1800;
      drawAll();
    }
    return false;
  }
  return false;
}
