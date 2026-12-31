#include "ui_v4.h"
#include "ui_v3.h"
#include "ui_style.h"
#include "ui_fonts.h"
#include "lgfx_crowpanel.h"
#include "v4_data.h"
#include "telegram.h"
#include "settings.h"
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
static const uint16_t C_PURP = V4_RGB16(168, 85, 247);

static uint32_t v4TimeSig() {
  tm t{};
  uint32_t tmPart = localTimeNow(&t) ? (uint32_t)(t.tm_hour * 60 + t.tm_min) : 0xFFFFU;
  return tmPart ^ (uiStyleSig() << 16);
}

// ============================================================================
// 26: СЕМЕЙНЫЙ СПИСОК ПОКУПОК (тач + Telegram)
// ============================================================================
static uint32_t s_shopSig = 0;
static uint32_t s_shopSentMs = 0;

static void drawShop() {
  if (!uiV3EnsureSprite()) return;
  uiV3DrawHeader("Список покупок");

  // Кнопки в шапке: «В Telegram» (286..422) и «Очистить» (432..552)
  bool sentNow = s_shopSentMs && (uint32_t)(millis() - s_shopSentMs) < 2500UL;
  g_v3Spr.fillRoundRect(286, 16, 136, 32, 16, sentNow ? V4_RGB16(14, 52, 40) : C_BTN);
  g_v3Spr.drawRoundRect(286, 16, 136, 32, 16, sentNow ? C_OK : C_CYAN);
  sfDraw(g_v3Spr, SF12, sentNow ? "Отправлено!" : "В Telegram", 354, 32, sentNow ? C_OK : C_CYAN, SF_MC);

  g_v3Spr.fillRoundRect(432, 16, 120, 32, 16, C_BTN);
  g_v3Spr.drawRoundRect(432, 16, 120, 32, 16, C_LINE);
  sfDraw(g_v3Spr, SF12, "Очистить", 492, 32, C_DIM, SF_MC);

  int cnt = v4ShopCount();
  if (cnt == 0) {
    uiStyleCard(g_v3Spr, 76, 142, 648, 224, 18);
    sfDraw(g_v3Spr, SF26, "Список покупок пуст", 400, 206, C_OK, SF_MC);
    sfDraw(g_v3Spr, SF15, "Добавляйте товары из Telegram или /settings/v4:", 400, 256, C_DIM, SF_MC);
    sfDraw(g_v3Spr, SF20, "/buy молоко, хлеб, сыр", 400, 298, C_CYAN, SF_MC);
  } else {
    const int cols = 2, rows = 8;
    const int cw = 370, ch = 41, gapX = 12, gapY = 6;
    for (int i = 0; i < cnt && i < cols * rows; i++) {
      V4ShopItem it;
      if (!v4ShopGet(i, it)) continue;
      int c = i % cols, r = i / cols;
      int x = 24 + c * (cw + gapX);
      int y = 72 + r * (ch + gapY);
      uiStyleCard(g_v3Spr, x, y, cw, ch, 10, it.bought ? C_OK : 0, it.bought ? V4_RGB16(12, 26, 22) : 0);
      int bx = x + 12, by = y + (ch - 22) / 2;
      if (it.bought) {
        g_v3Spr.fillRoundRect(bx, by, 22, 22, 6, C_OK);
        sfIconCheck(g_v3Spr, bx + 5, by + 5, 12, C_BG);
      } else {
        g_v3Spr.drawRoundRect(bx, by, 22, 22, 6, C_CYAN);
      }
      int tw = sfDrawFit(g_v3Spr, it.text, x + 44, y + ch / 2, cw - 56,
                         it.bought ? C_MUTE : C_TEXT, SF_ML, SF15, SF15, SF12);
      if (it.bought && tw > 0) {
        g_v3Spr.drawFastHLine(x + 44, y + ch / 2, min(tw, cw - 56), C_MUTE);
      }
    }
  }

  char foot[144];
  snprintf(foot, sizeof(foot), "Осталось купить: %d из %d  •  Тап по товару — отметить", v4ShopActiveCount(), cnt);
  sfDrawFit(g_v3Spr, foot, 400, 460, 760, C_MUTE, SF_TC, SF12, SF12, SF12);

  sfNavToastDrawSprite(g_v3Spr);
  gfxPushSpriteDiff(g_v3Spr);
}

void uiShopOpen() { s_shopSig = 0xFFFFFFFFUL; drawShop(); }
void uiShopTick() {
  if (!g_v3SprReady) return;
  bool sent = s_shopSentMs && (uint32_t)(millis() - s_shopSentMs) < 2500UL;
  uint32_t sig = (v4Version() << 10) ^ (v4TimeSig() & 0x1FF) ^ (sent ? 0x200U : 0U) ^ uiStyleSig() ^ (sfNavToastActive() ? 0x400U : 0U);
  if (sig != s_shopSig) { s_shopSig = sig; drawShop(); }
}
bool uiShopTouch(int x, int y) {
  if (y <= 60) {
    if (x >= 680) return true;
    if (x >= 282 && x <= 426) {
      telegramSend(v4ShopTextRu());
      s_shopSentMs = millis() ? millis() : 1;
      s_shopSig = 0xFFFFFFFFUL;
      drawShop();
      return false;
    }
    if (x >= 430 && x <= 558) {
      v4ShopClearBought();
      s_shopSig = 0xFFFFFFFFUL;
      drawShop();
      return false;
    }
    return false;
  }
  int cnt = v4ShopCount();
  if (cnt <= 0 || y < 70 || y > 450) return false;
  int col = (x < 400) ? 0 : 1;
  int row = (y - 72) / 47;
  if (row >= 0 && row < 8) {
    int idx = row * 2 + col;
    if (idx < cnt) {
      v4ShopToggle(idx);
      s_shopSig = 0xFFFFFFFFUL;
      drawShop();
    }
  }
  return false;
}

// ============================================================================
// 27: КТО ДОМА (СЕМЬЯ ИЗ HOME ASSISTANT person.*)
// ============================================================================
static uint32_t s_famSig = 0;

static void firstUtf8Char(const char* src, char* out, size_t n) {
  if (!src || !src[0] || n < 2) { if (out && n) out[0] = 0; return; }
  uint8_t c = (uint8_t)src[0];
  size_t len = (c < 0x80) ? 1 : ((c & 0xE0) == 0xC0 ? 2 : ((c & 0xF0) == 0xE0 ? 3 : 1));
  if (len >= n) len = n - 1;
  memcpy(out, src, len);
  out[len] = 0;
}

static void formatHaPersonState(const char* raw, char* out, size_t n, uint16_t& col, bool& isHome) {
  String s(raw ? raw : ""); s.trim(); s.toLowerCase();
  isHome = false;
  if (!s.length()) { strlcpy(out, "Нет данных", n); col = C_MUTE; }
  else if (s == "home" || s == "дома" || s == "on" || s == "1") { strlcpy(out, "ДОМА", n); col = C_OK; isHome = true; }
  else if (s == "not_home" || s == "away" || s == "off" || s == "0") { strlcpy(out, "Вне дома", n); col = C_GOLD; }
  else if (s == "work" || s == "работа") { strlcpy(out, "На работе", n); col = C_CYAN; }
  else if (s == "school" || s == "школа") { strlcpy(out, "В школе", n); col = C_PURP; }
  else { strlcpy(out, raw, n); col = C_CYAN; }
}

static void drawFamily() {
  if (!uiV3EnsureSprite()) return;
  uiV3DrawHeader("Кто дома");

  int homeN = v4FamilyHomeCount();
  char pill[32]; snprintf(pill, sizeof(pill), "Дома: %d", homeN);
  g_v3Spr.fillRoundRect(442, 16, 114, 32, 16, homeN > 0 ? V4_RGB16(14, 48, 36) : C_CARD);
  g_v3Spr.drawRoundRect(442, 16, 114, 32, 16, homeN > 0 ? C_OK : C_LINE);
  sfDraw(g_v3Spr, SF15, pill, 499, 32, homeN > 0 ? C_OK : C_DIM, SF_MC);

  int configured = 0;
  for (int i = 0; i < V4_FAMILY_MAX; i++) {
    V4FamilyMember fm; v4FamilyGet(i, fm);
    if (fm.name[0]) configured++;
  }

  if (configured == 0) {
    uiStyleCard(g_v3Spr, 76, 146, 648, 210, 18);
    sfDraw(g_v3Spr, SF26, "Семья ещё не настроена", 400, 210, C_GOLD, SF_MC);
    sfDraw(g_v3Spr, SF15, "Укажите имена и MQTT-топики Home Assistant (person.*)", 400, 260, C_DIM, SF_MC);
    sfDraw(g_v3Spr, SF20, "в браузере на странице /settings/v4", 400, 300, C_CYAN, SF_MC);
  } else {
    const int cw = 242, ch = 176, gapX = 13, gapY = 14;
    static const uint16_t AV_COLS[6] = {
      V4_RGB16(56, 189, 248), V4_RGB16(244, 114, 182), V4_RGB16(52, 211, 153),
      V4_RGB16(251, 191, 36), V4_RGB16(168, 85, 247), V4_RGB16(249, 115, 22)
    };
    const uint32_t now = millis();
    for (int i = 0; i < V4_FAMILY_MAX; i++) {
      V4FamilyMember fm; v4FamilyGet(i, fm);
      int col = i % 3, row = i / 3;
      int x = 24 + col * (cw + gapX);
      int y = 76 + row * (ch + gapY);
      if (!fm.name[0]) {
        g_v3Spr.fillRoundRect(x, y, cw, ch, 16, V4_RGB16(10, 14, 24));
        g_v3Spr.drawRoundRect(x, y, cw, ch, 16, V4_RGB16(24, 32, 48));
        sfDraw(g_v3Spr, SF12, "Свободный слот", x + cw / 2, y + ch / 2, C_MUTE, SF_MC);
        continue;
      }
      char stTxt[28]; uint16_t stCol = C_DIM; bool isHome = false;
      formatHaPersonState(fm.state, stTxt, sizeof(stTxt), stCol, isHome);

      uiStyleCard(g_v3Spr, x, y, cw, ch, 16, isHome ? C_OK : 0, isHome ? V4_RGB16(12, 32, 26) : 0);

      // Круглый аватар с инициалом
      int ax = x + 36, ay = y + 38;
      g_v3Spr.fillCircle(ax, ay, 22, AV_COLS[i % 6]);
      char ini[8]; firstUtf8Char(fm.name, ini, sizeof(ini));
      sfDraw(g_v3Spr, SF20, ini, ax, ay, C_BG, SF_MC);

      // Имя
      sfDrawFit(g_v3Spr, fm.name, x + 68, y + 38, cw - 80, C_TEXT, SF_ML, SF20, SF15, SF12);

      // Бейдж статуса
      g_v3Spr.fillRoundRect(x + 14, y + 74, cw - 28, 36, 10, V4_RGB16(18, 26, 42));
      g_v3Spr.drawRoundRect(x + 14, y + 74, cw - 28, 36, 10, stCol);
      sfDrawFit(g_v3Spr, stTxt, x + cw / 2, y + 92, cw - 40, stCol, SF_MC, SF20, SF15, SF12);

      // Батарея телефона
      if (fm.battery >= 0) {
        uint16_t bc = (fm.battery <= 20) ? C_ERR : (fm.battery <= 45 ? C_GOLD : C_OK);
        char bb[24]; snprintf(bb, sizeof(bb), "Телефон: %d%%", (int)fm.battery);
        sfDraw(g_v3Spr, SF12, bb, x + 16, y + 128, bc, SF_ML);
        g_v3Spr.fillRoundRect(x + 16, y + 142, cw - 32, 8, 4, V4_RGB16(20, 28, 42));
        int fw = (cw - 32) * fm.battery / 100;
        if (fw > 2) g_v3Spr.fillRoundRect(x + 16, y + 142, fw, 8, 4, bc);
      } else {
        sfDraw(g_v3Spr, SF12, "Батарея: —", x + 16, y + 132, C_MUTE, SF_ML);
      }
      if (fm.updatedMs > 0) {
        uint32_t mAgo = (uint32_t)(now - fm.updatedMs) / 60000UL;
        char ag[28];
        if (mAgo == 0) strlcpy(ag, "только что", sizeof(ag));
        else snprintf(ag, sizeof(ag), "%u мин назад", (unsigned)mAgo);
        sfDraw(g_v3Spr, SF12, ag, x + cw - 16, y + 162, C_MUTE, SF_MR);
      }
    }
  }

  sfNavToastDrawSprite(g_v3Spr);
  gfxPushSpriteDiff(g_v3Spr);
}

void uiFamilyOpen() { s_famSig = 0xFFFFFFFFUL; drawFamily(); }
void uiFamilyTick() {
  if (!g_v3SprReady) return;
  uint32_t sig = (v4Version() << 10) ^ (v4TimeSig() & 0x3FF) ^ uiStyleSig() ^ (sfNavToastActive() ? 0x400U : 0U);
  if (sig != s_famSig) { s_famSig = sig; drawFamily(); }
}
bool uiFamilyTouch(int x, int y) {
  return (x >= 680 && y <= 60);
}

// ============================================================================
// 28: МОНИТОР ЭЛЕКТРИЧЕСТВА И СЧЁТЧИКОВ ЖКХ (HA)
// ============================================================================
static uint32_t s_enSig = 0;

static void drawMeterCard(int x, int y, int w, int h, const char* title, bool has, float val, const char* unit, uint16_t acc) {
  uiStyleCard(g_v3Spr, x, y, w, h, 16, has ? acc : 0);
  sfDraw(g_v3Spr, SF15, title, x + 16, y + 20, acc, SF_ML);
  if (has) {
    char vb[32]; snprintf(vb, sizeof(vb), "%.2f %s", (double)val, unit);
    sfDrawFit(g_v3Spr, vb, x + 16, y + 76, w - 32, C_TEXT, SF_ML, SF26, SF20, SF15);
  } else {
    sfDraw(g_v3Spr, SF20, "нет данных", x + 16, y + 76, C_MUTE, SF_ML);
  }
  sfDraw(g_v3Spr, SF12, "MQTT Home Assistant", x + 16, y + h - 18, C_MUTE, SF_ML);
}

static void drawEnergy() {
  if (!uiV3EnsureSprite()) return;
  uiV3DrawHeader("Энергия и счётчики");

  V4EnergyCfg cfg; V4EnergyLive lv;
  v4EnergyGet(cfg, lv);

  // Главная карточка текущей мощности (x=24..416, y=76..298)
  bool peak = (cfg.peakAlertW > 0 && lv.hasPower && lv.powerW >= (float)cfg.peakAlertW);
  uint16_t pCol = !lv.hasPower ? C_DIM : (peak || lv.powerW >= 3500.0f ? C_ERR : (lv.powerW >= 1800.0f ? C_GOLD : C_OK));
  uiStyleCard(g_v3Spr, 24, 76, 392, 222, 18, lv.hasPower ? pCol : 0, peak ? V4_RGB16(46, 16, 18) : 0);
  sfDraw(g_v3Spr, SF15, "ТЕКУЩАЯ НАГРУЗКА СЕТИ", 42, 98, C_DIM, SF_ML);

  if (lv.hasPower) {
    char pb[32];
    if (lv.powerW >= 1000.0f) snprintf(pb, sizeof(pb), "%.2f кВт", (double)(lv.powerW / 1000.0f));
    else                      snprintf(pb, sizeof(pb), "%.0f Вт", (double)lv.powerW);
    sfDrawFit(g_v3Spr, pb, 42, 166, 356, pCol, SF_ML, SF68, SF34, SF26);

    // Полоса нагрузки
    float maxW = (cfg.peakAlertW > 500) ? (float)cfg.peakAlertW : 5000.0f;
    float frac = lv.powerW / maxW;
    if (frac < 0.0f) frac = 0.0f;
    if (frac > 1.0f) frac = 1.0f;
    g_v3Spr.fillRoundRect(42, 226, 356, 18, 9, V4_RGB16(20, 28, 44));
    int fw = (int)lroundf(356.0f * frac);
    if (fw > 4) g_v3Spr.fillRoundRect(42, 226, fw, 18, 9, pCol);

    char sb[112];
    if (cfg.peakAlertW > 0) snprintf(sb, sizeof(sb), "Порог пика: %d Вт  •  Тариф %.2f р.", cfg.peakAlertW, (double)cfg.tariffRub);
    else                    snprintf(sb, sizeof(sb), "Шкала до 5 кВт  •  Тариф %.2f р./кВтч", (double)cfg.tariffRub);
    sfDrawFit(g_v3Spr, sb, 42, 266, 356, C_DIM, SF_ML, SF12, SF12, SF12);
  } else {
    sfDraw(g_v3Spr, SF26, "Ожидание MQTT...", 42, 162, C_MUTE, SF_ML);
    sfDraw(g_v3Spr, SF12, "Настройте топики в /settings/v4", 42, 214, C_DIM, SF_ML);
  }

  // Правая колонка: Сегодня (y=76..180) и Месяц (y=192..298)
  auto drawKwhCard = [&](int y, const char* title, bool has, float kwh, uint16_t acc) {
    uiStyleCard(g_v3Spr, 432, y, 344, 104, 16, has ? acc : 0);
    sfDraw(g_v3Spr, SF15, title, 450, y + 22, acc, SF_ML);
    if (has) {
      char kb[32]; snprintf(kb, sizeof(kb), "%.1f кВтч", (double)kwh);
      sfDraw(g_v3Spr, SF34, kb, 450, y + 66, C_TEXT, SF_ML);
      float cost = kwh * cfg.tariffRub;
      char cb[28]; snprintf(cb, sizeof(cb), "~%.0f руб", (double)cost);
      sfDraw(g_v3Spr, SF20, cb, 758, y + 66, C_GOLD, SF_MR);
    } else {
      sfDraw(g_v3Spr, SF20, "нет данных", 450, y + 66, C_MUTE, SF_ML);
    }
  };
  drawKwhCard(76,  "ЗА СЕГОДНЯ", lv.hasKwhDay, lv.kwhDay, C_CYAN);
  drawKwhCard(194, "ЗА МЕСЯЦ",   lv.hasKwhMon, lv.kwhMon, C_GOLD);

  // Нижний ряд: Холодная вода, Горячая вода, Газ (y=314..456)
  drawMeterCard(24,  314, 242, 142, "Холодная вода", lv.hasCold, lv.coldM3, "м3", C_CYAN);
  drawMeterCard(279, 314, 242, 142, "Горячая вода",  lv.hasHot,  lv.hotM3,  "м3", V4_RGB16(249, 115, 22));
  drawMeterCard(534, 314, 242, 142, "Газ",           lv.hasGas,  lv.gasM3,  "м3", C_OK);

  sfNavToastDrawSprite(g_v3Spr);
  gfxPushSpriteDiff(g_v3Spr);
}

void uiEnergyOpen() { s_enSig = 0xFFFFFFFFUL; drawEnergy(); }
void uiEnergyTick() {
  if (!g_v3SprReady) return;
  uint32_t sig = (v4Version() << 10) ^ (v4TimeSig() & 0x3FF) ^ uiStyleSig() ^ (sfNavToastActive() ? 0x400U : 0U);
  if (sig != s_enSig) { s_enSig = sig; drawEnergy(); }
}
bool uiEnergyTouch(int x, int y) {
  return (x >= 680 && y <= 60);
}

// ============================================================================
// 29: ПЛАНЫ, ОБРАТНЫЙ ОТСЧЁТ, ПЛАТЕЖИ ЖКХ И НЕДЕЛЯ Пн–Вс (3 ТАЧ-ВКЛАДКИ)
// ============================================================================
static uint8_t  s_schedTab = 0;  // 0=Отсчёт, 1=Платежи, 2=Неделя
static uint32_t s_schedSig = 0;

static void drawSchedule() {
  if (!uiV3EnsureSprite()) return;
  uiV3DrawHeader("Планы и платежи");

  // 3 вкладки (y=70..108)
  static const char* TABS[3] = {"Обратный отсчёт", "Платежи ЖКХ", "Неделя Пн-Вс"};
  for (int i = 0; i < 3; i++) {
    int tx = 24 + i * 254;
    bool on = (s_schedTab == i);
    g_v3Spr.fillRoundRect(tx, 70, 244, 38, 12, on ? V4_RGB16(18, 46, 72) : C_CARD);
    g_v3Spr.drawRoundRect(tx, 70, 244, 38, 12, on ? C_CYAN : C_LINE);
    sfDraw(g_v3Spr, SF15, TABS[i], tx + 122, 89, on ? C_TEXT : C_DIM, SF_MC);
  }

  tm nowT{}; bool haveT = localTimeNow(&nowT);

  if (s_schedTab == 0) {
    // ВКЛАДКА 0: Обратный отсчёт (2x3)
    int shown = 0;
    for (int i = 0; i < V4_COUNTDOWN_MAX; i++) {
      V4Countdown c; v4CountdownGet(i, c);
      if (c.year && c.title[0]) shown++;
    }
    if (shown == 0) {
      uiStyleCard(g_v3Spr, 80, 170, 640, 200, 18);
      sfDraw(g_v3Spr, SF26, "Событий пока нет", 400, 232, C_GOLD, SF_MC);
      sfDraw(g_v3Spr, SF15, "Добавьте до 6 дат (отпуск, ДР, поездка) в /settings/v4", 400, 286, C_DIM, SF_MC);
    } else {
      const int cw = 370, ch = 104, gapX = 12, gapY = 10;
      for (int i = 0; i < V4_COUNTDOWN_MAX; i++) {
        V4Countdown c; v4CountdownGet(i, c);
        int col = i % 2, row = i / 2;
        int x = 24 + col * (cw + gapX);
        int y = 120 + row * (ch + gapY);
        if (!c.year || !c.title[0]) {
          g_v3Spr.fillRoundRect(x, y, cw, ch, 14, V4_RGB16(10, 14, 24));
          g_v3Spr.drawRoundRect(x, y, cw, ch, 14, V4_RGB16(24, 32, 48));
          continue;
        }
        int dl = haveT ? v4CountdownDaysLeft(c, &nowT) : -9999;
        uint16_t ac = (dl == 0) ? C_GOLD : (dl > 0 && dl <= 7 ? C_OK : (dl > 0 ? C_CYAN : C_MUTE));
        uiStyleCard(g_v3Spr, x, y, cw, ch, 14, ac);
        sfDrawFit(g_v3Spr, c.title, x + 16, y + 32, 224, C_TEXT, SF_ML, SF20, SF15, SF12);
        char dt[20]; snprintf(dt, sizeof(dt), "%02u.%02u.%04u", c.day, c.month, c.year);
        sfDraw(g_v3Spr, SF15, dt, x + 16, y + 72, C_DIM, SF_ML);

        char rb[24];
        if (dl == -9999) strlcpy(rb, "—", sizeof(rb));
        else if (dl == 0) strlcpy(rb, "СЕГОДНЯ!", sizeof(rb));
        else if (dl > 0)  snprintf(rb, sizeof(rb), "%d дн.", dl);
        else              snprintf(rb, sizeof(rb), "%d дн. назад", -dl);
        sfDrawFit(g_v3Spr, rb, x + cw - 16, y + 52, 126, ac, SF_MR, SF26, SF20, SF15);
      }
    }
  } else if (s_schedTab == 1) {
    // ВКЛАДКА 1: Регулярные платежи (2x4, тап = Оплачено)
    int shown = 0;
    for (int i = 0; i < V4_BILL_MAX; i++) {
      V4Bill b; v4BillGet(i, b);
      if (b.dueDay && b.title[0]) shown++;
    }
    if (shown == 0) {
      uiStyleCard(g_v3Spr, 80, 170, 640, 200, 18);
      sfDraw(g_v3Spr, SF26, "Платежи не заданы", 400, 232, C_GOLD, SF_MC);
      sfDraw(g_v3Spr, SF15, "Добавьте ЖКХ, интернет, мобильную связь в /settings/v4", 400, 286, C_DIM, SF_MC);
    } else {
      const int cw = 370, ch = 76, gapX = 12, gapY = 8;
      for (int i = 0; i < V4_BILL_MAX; i++) {
        V4Bill b; v4BillGet(i, b);
        int col = i % 2, row = i / 2;
        int x = 24 + col * (cw + gapX);
        int y = 120 + row * (ch + gapY);
        if (!b.dueDay || !b.title[0]) {
          g_v3Spr.fillRoundRect(x, y, cw, ch, 12, V4_RGB16(10, 14, 24));
          g_v3Spr.drawRoundRect(x, y, cw, ch, 12, V4_RGB16(24, 32, 48));
          continue;
        }
        bool paid = haveT && v4BillIsPaidThisMonth(b, &nowT);
        int diff  = haveT ? ((int)b.dueDay - nowT.tm_mday) : 10;
        bool soon = !paid && (diff <= 3);
        uint16_t brd = paid ? C_OK : (soon ? (diff < 0 ? C_ERR : C_GOLD) : C_LINE);
        g_v3Spr.fillRoundRect(x, y, cw, ch, 12, paid ? V4_RGB16(12, 28, 22) : (soon ? V4_RGB16(38, 24, 14) : C_CARD));
        g_v3Spr.drawRoundRect(x, y, cw, ch, 12, brd);

        sfDrawFit(g_v3Spr, b.title, x + 14, y + 24, 220, paid ? C_DIM : C_TEXT, SF_ML, SF20, SF15, SF12);
        char sub[48];
        if (b.amountRub > 0) snprintf(sub, sizeof(sub), "до %u-го  •  %lu руб", b.dueDay, (unsigned long)b.amountRub);
        else                 snprintf(sub, sizeof(sub), "до %u-го числа", b.dueDay);
        sfDraw(g_v3Spr, SF12, sub, x + 14, y + 54, C_DIM, SF_ML);

        // Кнопка статуса справа
        g_v3Spr.fillRoundRect(x + cw - 118, y + 20, 106, 36, 10, paid ? C_OK : V4_RGB16(24, 34, 54));
        const char* stLbl = paid ? "Оплачено" : (diff < 0 ? "Просроч!" : (soon ? "Скоро!" : "Отметить"));
        sfDraw(g_v3Spr, SF12, stLbl, x + cw - 65, y + 38, paid ? C_BG : (soon ? C_GOLD : C_TEXT), SF_MC);
      }
      sfDraw(g_v3Spr, SF12, "Тап по платежу — отметить оплату в текущем месяце", 400, 462, C_MUTE, SF_TC);
    }
  } else {
    // ВКЛАДКА 2: Недельное расписание (Пн–Вс)
    static const char* DN[7] = {"Пн", "Вт", "Ср", "Чт", "Пт", "Сб", "Вс"};
    int todayM = haveT ? v4TmWdayToMon0(nowT.tm_wday) : -1;
    int tomM   = (todayM >= 0) ? ((todayM + 1) % 7) : -1;
    for (int d = 0; d < 7; d++) {
      int y = 120 + d * 48;
      bool isTd = (d == todayM);
      bool isTm = (d == tomM);
      uiStyleCard(g_v3Spr, 24, y, 752, 42, 10, isTd ? C_CYAN : (isTm ? C_GOLD : 0), isTd ? V4_RGB16(16, 38, 60) : 0);
      // День недели
      g_v3Spr.fillRoundRect(32, y + 6, 48, 30, 8, isTd ? C_CYAN : (isTm ? V4_RGB16(56, 42, 14) : C_BTN));
      sfDraw(g_v3Spr, SF15, DN[d], 56, y + 21, isTd ? C_BG : (isTm ? C_GOLD : C_TEXT), SF_MC);

      char txt[96]; v4WeekGet(d, txt, sizeof(txt));
      if (txt[0]) {
        sfDrawFit(g_v3Spr, txt, 94, y + 21, 580, isTd ? C_TEXT : C_DIM, SF_ML, SF15, SF15, SF12);
      } else {
        sfDraw(g_v3Spr, SF12, "Свободный день  (настройка в /settings/v4)", 94, y + 21, C_MUTE, SF_ML);
      }
      if (isTd)      sfDraw(g_v3Spr, SF12, "СЕГОДНЯ", 760, y + 21, C_CYAN, SF_MR);
      else if (isTm) sfDraw(g_v3Spr, SF12, "ЗАВТРА",  760, y + 21, C_GOLD, SF_MR);
    }
  }

  sfNavToastDrawSprite(g_v3Spr);
  gfxPushSpriteDiff(g_v3Spr);
}

void uiScheduleOpen() { s_schedSig = 0xFFFFFFFFUL; drawSchedule(); }
void uiScheduleTick() {
  if (!g_v3SprReady) return;
  uint32_t sig = (v4Version() << 10) ^ ((uint32_t)s_schedTab << 8) ^ (v4TimeSig() & 0xFF) ^ uiStyleSig() ^ (sfNavToastActive() ? 0x400U : 0U);
  if (sig != s_schedSig) { s_schedSig = sig; drawSchedule(); }
}
bool uiScheduleTouch(int x, int y) {
  if (x >= 680 && y <= 60) return true;
  if (y >= 66 && y <= 112) {
    int t = (x - 24) / 254;
    if (t >= 0 && t < 3) {
      s_schedTab = (uint8_t)t;
      s_schedSig = 0xFFFFFFFFUL;
      drawSchedule();
    }
    return false;
  }
  if (s_schedTab == 1 && y >= 118 && y <= 454) {
    int col = (x < 400) ? 0 : 1;
    int row = (y - 120) / 84;
    if (row >= 0 && row < 4) {
      int idx = row * 2 + col;
      V4Bill b; tm nowT{};
      if (v4BillGet(idx, b) && b.dueDay && b.title[0] && localTimeNow(&nowT)) {
        v4BillTogglePaid(idx, &nowT);
        s_schedSig = 0xFFFFFFFFUL;
        drawSchedule();
      }
    }
  }
  return false;
}
