#include "ui_hourly.h"
#include "ui_fonts.h"
#include "ui_style.h"
#include "lgfx_crowpanel.h"
#include "settings.h"
#include "moon.h"
#include "net_worker.h"
#include <esp_heap_caps.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#define H_RGB16(r, g, b) ((uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3)))

static const uint16_t C_BG   = H_RGB16(6, 9, 16);
static const uint16_t C_CARD = H_RGB16(15, 22, 36);
static const uint16_t C_LINE = H_RGB16(36, 48, 68);
static const uint16_t C_TEXT = H_RGB16(248, 250, 252);
static const uint16_t C_DIM  = H_RGB16(148, 163, 184);
static const uint16_t C_MUTE = H_RGB16(96, 112, 136);
static const uint16_t C_CYAN = H_RGB16(56, 189, 248);
static const uint16_t C_GOLD = H_RGB16(251, 191, 36);
static const uint16_t C_OK   = H_RGB16(52, 211, 153);
static const uint16_t C_ERR  = H_RGB16(248, 113, 113);

static LGFX_Sprite spr(&gfx);
static bool        sprReady = false;
static bool        dirty = true;
static uint32_t    lastSig = 0;

static void drawMiniWxIcon(const char* code, int cx, int cy, int r) {
  bool night = code && code[2] == 'n';
  if (!code || strncmp(code, "01", 2) == 0) {
    if (night) sfIconMoon(spr, cx, cy, r, H_RGB16(191, 219, 254));
    else       sfIconSun(spr, cx, cy, r, C_GOLD);
  } else if (strncmp(code, "02", 2) == 0) {
    if (night) sfIconMoon(spr, cx - r / 2, cy - r / 3, r * 2 / 3, H_RGB16(191, 219, 254));
    else       spr.fillCircle(cx - r / 2, cy - r / 3, r * 2 / 3, C_GOLD);
    sfIconCloud(spr, cx + 2, cy + 3, r, H_RGB16(226, 232, 240));
  } else if (strncmp(code, "09", 2) == 0 || strncmp(code, "10", 2) == 0) {
    sfIconCloud(spr, cx, cy - 2, r, H_RGB16(186, 204, 224));
    spr.drawLine(cx - 4, cy + r - 1, cx - 6, cy + r + 5, C_CYAN);
    spr.drawLine(cx + 1, cy + r - 1, cx - 1, cy + r + 5, C_CYAN);
    spr.drawLine(cx + 6, cy + r - 1, cx + 4, cy + r + 5, C_CYAN);
  } else if (strncmp(code, "11", 2) == 0) {
    sfIconCloud(spr, cx, cy - 2, r, H_RGB16(148, 163, 184));
    spr.fillTriangle(cx + 2, cy + 3, cx - 4, cy + r + 4, cx + 3, cy + r + 4, C_GOLD);
  } else if (strncmp(code, "13", 2) == 0) {
    sfIconCloud(spr, cx, cy - 2, r, H_RGB16(215, 228, 242));
    spr.fillCircle(cx - 5, cy + r + 3, 2, H_RGB16(224, 242, 254));
    spr.fillCircle(cx + 1, cy + r + 5, 2, H_RGB16(224, 242, 254));
    spr.fillCircle(cx + 7, cy + r + 3, 2, H_RGB16(224, 242, 254));
  } else {
    sfIconCloud(spr, cx, cy, r, H_RGB16(196, 210, 226));
  }
}

static const char* moonPhaseNameRu(double phase) {
  if (phase < 0.03 || phase >= 0.97) return "Новолуние";
  if (phase < 0.22)                  return "Растущий серп";
  if (phase < 0.28)                  return "Первая четверть";
  if (phase < 0.47)                  return "Растущая Луна";
  if (phase < 0.53)                  return "Полнолуние";
  if (phase < 0.72)                  return "Убывающая Луна";
  if (phase < 0.78)                  return "Последняя четверть";
  return "Стареющий серп";
}

static void blitMoonToSprite(const uint16_t* src, int srcW, int srcH, int dx, int dy, int dw, int dh) {
  if (!src || srcW <= 0 || srcH <= 0) return;
  uint16_t* buf = (uint16_t*)spr.getBuffer();
  if (!buf) return;
  const int sw = spr.width(), sh = spr.height();
  const bool swapped = (spr.getColorDepth() == lgfx::color_depth_t::rgb565_2Byte);
  for (int y = 0; y < dh; y++) {
    int py = dy + y;
    if (py < 0 || py >= sh) continue;
    const uint16_t* srow = src + (y * srcH / dh) * srcW;
    uint16_t* drow = buf + py * sw;
    for (int x = 0; x < dw; x++) {
      int px = dx + x;
      if (px < 0 || px >= sw) continue;
      uint16_t p = srow[x * srcW / dw];
      if (p == 0x0000) continue;  // прозрачный чёрный фон вокруг диска Луны
      drow[px] = swapped ? (uint16_t)((p >> 8) | (p << 8)) : p;
    }
  }
}

static uint32_t calcSig(const tm* t, const Weather& wx, float effOutT, int effOutH, float kp, bool hasKp) {
  uint32_t h = 2166136261UL;
  auto mix = [&](uint32_t v) { h ^= v; h *= 16777619UL; };
  mix(uiStyleSig());
  mix(t ? (uint32_t)(t->tm_yday * 1440 + t->tm_hour * 60 + t->tm_min) : 0xFFFFU);
  mix((uint32_t)wx.updated);
  mix(isfinite(effOutT) ? (uint32_t)lroundf(effOutT * 10.0f) : 0x7FFF0001UL);
  mix((uint32_t)effOutH);
  mix(hasKp ? (uint32_t)lroundf(kp * 10.0f) : 0x7FFF0002UL);
  mix(sfNavToastActive() ? 1U : 0U);
  return h;
}

static void render(const tm* t, const Weather& wx, float effOutT, int effOutH,
                   float kp, const float* kpHist, int kpN, bool hasKp) {
  uiStyleHeader(spr, "Прогноз 24ч и Астро", "< назад", ST_GOLD);

  // 1) Сетка 4×2 почасовых карточек на 24 часа (шаг 3 ч)
  const int gx0 = 24, gy0 = 68, gap = 10;
  const int cw = (752 - gap * 3) / 4;  // 180
  const int ch = 96;

  if (wx.hourCount > 0) {
    for (int i = 0; i < wx.hourCount && i < 8; i++) {
      const HourWx& hw = wx.hours[i];
      int col = i % 4, row = i / 4;
      int x = gx0 + col * (cw + gap);
      int y = gy0 + row * (ch + gap);

      uiStyleCard(spr, x, y, cw, ch, 14, i == 0 ? C_CYAN : 0, i == 0 ? H_RGB16(18, 30, 50) : 0);

      tm lt; localtime_r(&hw.ts, &lt);
      char hb[16];
      snprintf(hb, sizeof(hb), "%02d:00", lt.tm_hour);
      sfDraw(spr, SF15, hb, x + 12, y + 10, i == 0 ? C_CYAN : C_DIM, SF_TL);

      drawMiniWxIcon(hw.icon, x + cw - 28, y + 26, 12);

      // Крупная температура SF26
      int it = (int)lroundf(hw.temp);
      char tb[12]; snprintf(tb, sizeof(tb), it > 0 ? "+%d°" : "%d°", it);
      sfDraw(spr, SF26, tb, x + 12, y + 34, it < 0 ? H_RGB16(158, 224, 255) : C_TEXT, SF_TL);

      // Нижняя строка: ветер + осадки %
      char wb[20];
      snprintf(wb, sizeof(wb), "%.0f м/с", (double)hw.wind);
      sfDraw(spr, SF12, wb, x + 12, y + 72, C_DIM, SF_TL);

      if (hw.pop > 0) {
        char pb[10]; snprintf(pb, sizeof(pb), "%d%%", hw.pop);
        int pw = sfTextWidth(SF12, pb);
        uint16_t pc = hw.pop >= 45 ? C_CYAN : C_DIM;
        sfIconDrop(spr, x + cw - 12 - pw - 6, y + 78, 11, pc);
        sfDraw(spr, SF12, pb, x + cw - 12, y + 72, pc, SF_TR);
      } else {
        sfDraw(spr, SF12, "сухо", x + cw - 12, y + 72, C_MUTE, SF_TR);
      }
    }
  } else {
    uiStyleCard(spr, 24, 68, 752, 202, 16);
    sfDraw(spr, SF20, "Ожидание почасового прогноза...", 400, 169, C_DIM, SF_MC);
  }

  // 2) Нижний левый блок: Астрономия (Луна + световой день + изменение долготы дня)
  const int ay = 280, ah = 166;
  uiStyleCard(spr, 24, ay, 396, ah, 16);
  sfDraw(spr, SF12, "АСТРОНОМИЯ И СВЕТОВОЙ ДЕНЬ", 38, ay + 10, C_GOLD, SF_TL);

  double phase = 0.0;
  int illumPct = 0, phaseIdx = 0;
  if (t) {
    const time_t refNew = 947182440;
    const double synodic = 29.530588853;
    double days = (double)(time(nullptr) - refNew) / 86400.0;
    phase = fmod(days / synodic, 1.0);
    if (phase < 0) phase += 1.0;
    int cnt = moonCount();
    phaseIdx = cnt > 0 ? (int)lround((phase + 0.5) * (double)cnt) % cnt : 0;
    illumPct = (int)((1.0 - cos(2.0 * M_PI * phase)) * 50.0 + 0.5);
  }
  const uint16_t* mf = moonFrame(phaseIdx);
  if (mf) blitMoonToSprite(mf, moonW(), moonH(), 36, ay + 36, 114, 114);
  else    spr.drawCircle(93, ay + 93, 50, C_DIM);

  // Данные справа от Луны
  int tx = 164;
  sfDrawFit(spr, moonPhaseNameRu(phase), tx, ay + 34, 244, C_TEXT, SF_TL, SF20, SF15, SF12);
  char mb[48];
  snprintf(mb, sizeof(mb), "Освещённость Луны: %d%%", illumPct);
  sfDraw(spr, SF12, mb, tx, ay + 62, C_DIM, SF_TL);

  if (wx.hasCur && wx.cur.sunrise > 0 && wx.cur.sunset > wx.cur.sunrise) {
    tm sr, ss;
    localtime_r(&wx.cur.sunrise, &sr);
    localtime_r(&wx.cur.sunset, &ss);
    long durMin = (long)(wx.cur.sunset - wx.cur.sunrise) / 60L;
    int dDelta = t ? weatherDaylightDeltaMin(g_set.lat, t->tm_yday) : 0;

    char sb[48];
    snprintf(sb, sizeof(sb), "%02d:%02d", sr.tm_hour, sr.tm_min);
    sfIconSun(spr, tx + 6, ay + 94, 5, C_GOLD);
    sfDraw(spr, SF15, sb, tx + 18, ay + 94, C_TEXT, SF_ML);

    snprintf(sb, sizeof(sb), "%02d:%02d", ss.tm_hour, ss.tm_min);
    sfIconMoon(spr, tx + 126, ay + 94, 5, H_RGB16(147, 197, 253));
    sfDraw(spr, SF15, sb, tx + 138, ay + 94, C_TEXT, SF_ML);

    if (dDelta > 0)      snprintf(sb, sizeof(sb), "День: %ldч %02ldм  (+%d мин)", durMin / 60, durMin % 60, dDelta);
    else if (dDelta < 0) snprintf(sb, sizeof(sb), "День: %ldч %02ldм  (%d мин)", durMin / 60, durMin % 60, dDelta);
    else                 snprintf(sb, sizeof(sb), "День: %ldч %02ldм  (стаб.)", durMin / 60, durMin % 60);
    sfDrawFit(spr, sb, tx, ay + 122, 246, dDelta >= 0 ? C_OK : C_DIM, SF_TL, SF15, SF12, SF12);
  }

  // 3) Нижний правый блок: Геомагнитные бури (Kp NOAA) + Порывы + Совет по одежде
  const int kx = 432, kw = 344;
  uiStyleCard(spr, kx, ay, kw, ah, 16);
  sfDraw(spr, SF12, "МАГНИТОСФЕРА · NOAA", kx + 14, ay + 10, C_CYAN, SF_TL);
  if (wx.hasCur) {
    char gb[32];
    snprintf(gb, sizeof(gb), "Порывы %.0f м/с", (double)(wx.cur.windGust > wx.cur.wind ? wx.cur.windGust : wx.cur.wind));
    sfDraw(spr, SF12, gb, kx + kw - 14, ay + 10, C_DIM, SF_TR);
  }

  if (hasKp) {
    uint16_t kCol = (kp < 4.0f) ? C_OK : (kp < 5.0f ? C_GOLD : C_ERR);
    const char* kTxt = (kp < 3.0f) ? "Спокойно" :
                       (kp < 4.0f) ? "Небольшие возм." :
                       (kp < 5.0f) ? "Возмущённая (G0)" :
                       (kp < 6.0f) ? "Слабая буря (G1)" :
                       (kp < 7.0f) ? "Умеренная буря (G2)" : "Сильная буря (G3+)";
    char kb[24]; snprintf(kb, sizeof(kb), "Kp %.1f", (double)kp);
    sfDraw(spr, SF26, kb, kx + 14, ay + 30, kCol, SF_TL);
    sfDrawFit(spr, kTxt, kx + 114, ay + 38, kw - 126, kCol, SF_TL, SF15, SF12, SF12);

    // 8-столбиковый мини-график Kp за последние 24 часа (растянут равномерно по ширине карточки)
    int bx0 = kx + 14, byBot = ay + 98, bw = 32, bgap = 8;
    for (int i = 0; i < kpN && i < 8; i++) {
      float v = kpHist[i];
      int bh = constrain((int)(v * 3.4f), 4, 30);
      uint16_t bc = (v < 4.0f) ? C_OK : (v < 5.0f ? C_GOLD : C_ERR);
      spr.fillRoundRect(bx0 + i * (bw + bgap), byBot - bh, bw, bh, 4, bc);
    }
  } else {
    sfDraw(spr, SF15, "Загрузка индекса NOAA...", kx + 14, ay + 42, C_MUTE, SF_TL);
  }

  // Совет по одежде и погоде внизу правой карточки (с обрезкой по границам карточки)
  spr.drawFastHLine(kx + 14, ay + 106, kw - 28, H_RGB16(28, 40, 58));
  sfDraw(spr, SF12, "СОВЕТ НА СЕГОДНЯ", kx + 14, ay + 114, C_GOLD, SF_TL);
  char adv[128];
  weatherAdviceRu(wx, effOutT, effOutH, adv, sizeof(adv));
  spr.setClipRect(kx + 12, ay + 130, kw - 24, 32);
  sfDrawFit(spr, adv, kx + 14, ay + 135, kw - 28, C_TEXT, SF_TL, SF15, SF12, SF12);
  spr.clearClipRect();

  sfDraw(spr, SF12, "Касание — назад  •  Свайп влево/вправо — экраны", 400, 456, C_MUTE, SF_TC);
  sfNavToastDrawSprite(spr);
  gfxPushSpriteDiff(spr);
}

void uiHourlyOpen() {
  if (!sprReady) {
    spr.setPsram(true);
    spr.setColorDepth(16);
    sprReady = spr.createSprite(800, 480) != nullptr;
  }
  dirty = true;
  lastSig = 0;
}

void uiHourlyClose() {
  if (sprReady) {
    spr.deleteSprite();
    sprReady = false;
  }
}

void uiHourlyInvalidate() { dirty = true; }

void uiHourlyTick(const tm* t, const Weather& wx, float effOutT, int effOutH) {
  if (!sprReady) uiHourlyOpen();
  if (!sprReady) return;
  float kp = 0.0f, kh[8];
  int kn = 0;
  bool hasKp = netWorkerGetKp(kp, kh, kn);
  uint32_t sig = calcSig(t, wx, effOutT, effOutH, kp, hasKp);
  if (!dirty && sig == lastSig) return;
  dirty = false;
  lastSig = sig;
  render(t, wx, effOutT, effOutH, kp, kh, kn, hasKp);
}
