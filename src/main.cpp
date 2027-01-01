// Метеостанция SKYCAST на Sunton 7" (ESP32-S3, 800x480, GT911)
// Погода: OpenWeatherMap / Pirate Weather / Роутер / прямой Open-Meteo (автофолбэк), время: NTP.
// Звук: SD + I2S (будильник с Snooze, кухонный таймер, озвучка времени).
// Экраны: Погода, Часы, Часы+погода, Часы PRO, Дома (графики 24 ч), Сводка, Транспорт, Умный дом.
// Навигация: касания, свайпы влево/вправо, веб-дашборд, Home Assistant (MQTT), Telegram.

#include <Arduino.h>
#include <WiFi.h>
#include <esp_wifi.h>
#include <ESPmDNS.h>
#include <esp_heap_caps.h>
#include <esp_task_wdt.h>
#include <soc/gdma_struct.h>
#include <soc/gdma_channel.h>
#include <math.h>
#include <time.h>
#include "alarm.h"
#include "audio_engine.h"
#include "backup.h"
#include "chime.h"
#include "config.h"
#include "extra_data.h"
#include "integrations.h"
#include "lgfx_crowpanel.h"
#include "net_worker.h"
#include "ota.h"
#include "sensors.h"
#include "settings.h"
#include "smart_home.h"
#include "telegram.h"
#include "ui.h"
#include "ui_boot.h"
#include "ui_clock.h"
#include "ui_clock_wx.h"
#include "ui_clock_pro.h"
#include "transport.h"
#include "ui_info.h"
#include "ui_anim.h"
#include "moon.h"
#include "ui_home.h"
#include "ui_smart.h"
#include "ui_rooms.h"
#include "ui_hourly.h"
#include "ui_calendar.h"
#include "ui_alarms.h"
#include "ui_media.h"
#include "ui_photo.h"
#include "ui_v3.h"
#include "ui_v4.h"
#include "v4_data.h"
#include "ui_fireworks.h"
#include "ui_fonts.h"
#include "ui_style.h"
#include "ui_weather_themes.h"
#include "ui_settings.h"
#include "weather.h"
#include "api_state.h"
#include "web_ui.h"
#include "wsensors.h"

LGFX gfx;
int8_t g_lcdGdmaCh = -1;
bool g_nightRedActive = false;

enum Mode {
  MODE_MAIN      = SCR_MAIN,
  MODE_CLOCK     = SCR_CLOCK,
  MODE_CLOCK_WX  = SCR_CLOCK_WX,
  MODE_CLOCK_PRO = SCR_CLOCK_PRO,
  MODE_HOME      = SCR_HOME,
  MODE_INFO      = SCR_INFO,
  MODE_BUS       = SCR_BUS,
  MODE_SMART     = SCR_SMART,
  MODE_ROOMS     = SCR_ROOMS,
  MODE_HOURLY    = SCR_HOURLY,
  MODE_CALENDAR  = SCR_CALENDAR,
  MODE_ALARMS    = SCR_ALARMS,
  MODE_MEDIA     = SCR_MEDIA,
  MODE_PHOTO     = SCR_PHOTO,
  MODE_NOTES     = SCR_NOTES,
  MODE_AIR       = SCR_AIR,
  MODE_CAM       = SCR_CAM,
  MODE_LAMP      = SCR_LAMP,
  MODE_NET       = SCR_NET,
  MODE_RADAR     = SCR_RADAR,
  MODE_PLAN      = SCR_PLAN,
  MODE_HABITS    = SCR_HABITS,
  MODE_FINANCE   = SCR_FINANCE,
  MODE_QR        = SCR_QR,
  MODE_DOODLE    = SCR_DOODLE,
  MODE_FOCUS     = SCR_FOCUS,
  MODE_SHOP      = SCR_SHOP,
  MODE_FAMILY    = SCR_FAMILY,
  MODE_ENERGY    = SCR_ENERGY,
  MODE_SCHEDULE  = SCR_SCHEDULE,
  MODE_CLIMATE   = SCR_CLIMATE,
  MODE_WORLD     = SCR_WORLD,
  MODE_DIAG      = SCR_DIAG
};
static const Mode kCarousel[] = {
  MODE_MAIN, MODE_ROOMS, MODE_HOURLY, MODE_HOME, MODE_SMART, MODE_SHOP, MODE_NOTES, MODE_AIR,
  MODE_RADAR, MODE_PLAN, MODE_FAMILY, MODE_ENERGY, MODE_CLIMATE, MODE_SCHEDULE, MODE_WORLD,
  MODE_HABITS, MODE_FINANCE, MODE_NET, MODE_CALENDAR, MODE_ALARMS,
  MODE_CLOCK, MODE_CLOCK_WX, MODE_CLOCK_PRO, MODE_MEDIA, MODE_INFO, MODE_BUS,
  MODE_CAM, MODE_LAMP, MODE_QR, MODE_DOODLE, MODE_FOCUS, MODE_PHOTO, MODE_DIAG
};
static const int kCarouselN = (int)(sizeof(kCarousel) / sizeof(kCarousel[0]));

static inline bool modeInCarousel(Mode m) {
  if (m == MODE_MAIN) return true;
  tm t{};
  uint64_t effMask = v4EffectiveScreenMask(g_screenMask, localTimeNow(&t) ? &t : nullptr);
  return (effMask & (1ULL << (uint8_t)m)) != 0;
}

static Mode     mode = MODE_MAIN;
static uint8_t  g_lastMainTheme = 255;
static Weather  wx;
static bool     inSettings = false;
static uint32_t portalStartedAt = 0;

// Состояние всплывающей навигационной плашки (при свайпах экранов / тем погоды)
static uint16_t* g_navBgBuf         = nullptr;
static bool      g_navToastVisible  = false;
static bool      g_navPendingDirect = false;
static bool      g_navDirectDrawn   = false;

static inline bool isSpriteScreen() {
  return (mode == MODE_MAIN && g_weatherTheme > 0) ||
         (mode == MODE_CLOCK && g_clockLayout >= 2) ||
         mode == MODE_HOME || mode == MODE_SMART || mode == MODE_BUS ||
         mode == MODE_ROOMS || mode == MODE_HOURLY || mode == MODE_CALENDAR ||
         mode == MODE_ALARMS || mode == MODE_MEDIA || mode == MODE_PHOTO ||
         (mode >= MODE_NOTES && mode <= MODE_DIAG);
}

static const char* carouselTitle(Mode m) {
  switch (m) {
    case MODE_MAIN:      return g_weatherTheme > 0 ? WEATHER_THEME_NAMES[g_weatherTheme < WEATHER_THEME_COUNT ? g_weatherTheme : 0]
                                                   : "Погода · Классика";
    case MODE_HOME:      return "Микроклимат дома";
    case MODE_SMART:     return "Умный дом";
    case MODE_ROOMS:     return "Все комнаты";
    case MODE_HOURLY:    return "24 ч и Астрономия";
    case MODE_CALENDAR:  return "Календарь";
    case MODE_ALARMS:    return "Будильники";
    case MODE_MEDIA:     return "Сейчас играет";
    case MODE_PHOTO:     return "Фоторамка SD";
    case MODE_CLOCK:     return "Часы";
    case MODE_CLOCK_WX:  return "Часы + погода";
    case MODE_CLOCK_PRO: return "Часы PRO";
    case MODE_BUS:       return "Транспорт";
    case MODE_INFO:      return "Сводка";
    default:
      if ((int)m >= 0 && (int)m < SCR_COUNT) return SCREEN_NAMES[(int)m];
      return "SKYCAST";
  }
}

static void cancelDirectNavOverlay() {
  g_navDirectDrawn   = false;
  g_navPendingDirect = false;
}

// Активное полноэкранное уведомление/тревога (HA alert / таймер / Telegram /say)
static bool     alertShown = false;
static bool     alertFromTimer = false;
static uint32_t alertAutoCloseAt = 0;

// Карточка утра и авто-всплытие камеры (30 с)
static bool     morningShown = false;
static uint32_t morningAutoCloseAt = 0;
static uint32_t camPopRestoreAt = 0;
static Mode     camPopPrevMode = MODE_MAIN;

// Последнее сообщение подвала - чтобы восстановить после настроек
static char footerMsg[96] = "";
static bool footerErr = false;

static void setFooter(const char* msg, bool err) {
  strlcpy(footerMsg, msg, sizeof(footerMsg));
  footerErr = err;
  if (mode == MODE_MAIN && !alertShown) uiFooter(footerMsg, footerErr);
}

static void applyWifiRadioPolicy() {
  static const wifi_power_t kPwr[WIFI_TX_COUNT] = {
    WIFI_POWER_8_5dBm, WIFI_POWER_11dBm, WIFI_POWER_15dBm, WIFI_POWER_19_5dBm
  };
  uint8_t idx = g_wifiTxIdx < WIFI_TX_COUNT ? g_wifiTxIdx : 2;
  // Отключаем Modem Sleep (иначе Wi-Fi включается/гаснет каждые 100 мс = 10 Гц пульсации по шине 3.3В/5В!)
  WiFi.setSleep(false);
  esp_wifi_set_ps(WIFI_PS_NONE);
  WiFi.setTxPower(kPwr[idx]);
}

static void boostLcdGdmaPriority() {
#ifdef SOC_GDMA_TRIG_PERIPH_LCD0
  for (int ch = 0; ch < 5; ch++) {
    if (GDMA.channel[ch].out.peri_sel.sel == SOC_GDMA_TRIG_PERIPH_LCD0) {
      GDMA.channel[ch].out.pri.tx_pri = 15; // максимальный аппаратный приоритет RGB LCD на шине PSRAM
      g_lcdGdmaCh = (int8_t)ch;
      Serial.printf("LCD GDMA ch%d priority -> 15 (MAX)\n", ch);
    }
  }
#endif
}

static bool connectWifi(uint32_t timeoutMs) {
  if (!g_set.wifiSsid[0] || strcmp(g_set.wifiSsid, "your-wifi") == 0) {
    Serial.println("WiFi: сеть не задана -> запуск портала настройки");
    return false;
  }

  WiFi.persistent(false);
  WiFi.mode(WIFI_STA);
  WiFi.setHostname("skycast");
  WiFi.setAutoReconnect(true);
  applyWifiRadioPolicy();

  const char* pass = g_set.wifiPass[0] ? g_set.wifiPass : nullptr;
  uint32_t animT0 = millis();
  auto waitAnim = [&](uint32_t maxMs) {
    uint32_t t0 = millis();
    while (WiFi.status() != WL_CONNECTED && (uint32_t)(millis() - t0) < maxMs) {
      uiBootWifiConnecting(millis() - animT0, g_set.wifiSsid);
      delay(45);
    }
  };

  bool staticCfg = (!g_net.dhcp && g_net.ip[0] && netApplyConfig());
  if (staticCfg) {
    Serial.printf("net: static %s gw %s mask %s\n", g_net.ip, g_net.gw, g_net.mask);
    WiFi.begin(g_set.wifiSsid, pass);
    waitAnim(20000);
    if (WiFi.status() == WL_CONNECTED) {
      applyWifiRadioPolicy();
      return true;
    }
    Serial.println("net: static failed, fallback to DHCP");
    WiFi.disconnect(true);
    WiFi.mode(WIFI_OFF);
    delay(300);
    WiFi.mode(WIFI_STA);
    WiFi.setHostname("skycast");
    WiFi.config(INADDR_NONE, INADDR_NONE, INADDR_NONE);
    WiFi.setAutoReconnect(true);
    applyWifiRadioPolicy();
  }
  WiFi.begin(g_set.wifiSsid, pass);
  waitAnim(timeoutMs);
  if (WiFi.status() == WL_CONNECTED) applyWifiRadioPolicy();
  return WiFi.status() == WL_CONNECTED;
}

// Синхронизация времени как на PixelHub75E: сначала быстрый HTTP Date (работает даже при закрытом UDP/123!),
// затем SNTP (ru.pool.ntp.org / pool.ntp.org / time.google.com).
static bool isLeapY(int y) { return (y % 4 == 0 && (y % 100 != 0 || y % 400 == 0)); }

static time_t utcToEpochBoot(int year, int mon, int day, int hh, int mm, int ss) {
  static const int mdays[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  long days = 0;
  for (int y = 1970; y < year; y++) days += isLeapY(y) ? 366 : 365;
  for (int m = 0; m < mon; m++) days += mdays[m] + ((m == 1 && isLeapY(year)) ? 1 : 0);
  days += day - 1;
  return (time_t)days * 86400 + hh * 3600 + mm * 60 + ss;
}

static bool httpDateSync(const char* host, const char* hostHdr) {
  WiFiClient c;
  if (!c.connect(host, 80, 3000)) return false;
  c.printf("GET / HTTP/1.0\r\nHost: %s\r\nConnection: close\r\n\r\n", hostHdr);
  char dateHdr[48] = {0};
  uint32_t t0 = millis();
  String line;
  while ((uint32_t)(millis() - t0) < 3500UL) {
    if (!c.available()) {
      if (!c.connected()) break;
      delay(5);
      continue;
    }
    char ch = (char)c.read();
    if (ch == '\n') {
      if (line.startsWith("Date:")) {
        int n = min(40, (int)line.length() - 5);
        if (n > 0) { memcpy(dateHdr, line.c_str() + 5, n); dateHdr[n] = 0; }
        break;
      }
      line = "";
    } else if (ch != '\r' && line.length() < 120) {
      line += ch;
    }
  }
  c.stop();
  if (!dateHdr[0]) return false;
  static const char* MONS[12] = {"Jan","Feb","Mar","Apr","May","Jun","Jul","Aug","Sep","Oct","Nov","Dec"};
  char wd[8] = {0}, mo[8] = {0};
  int d = 0, y = 0, hh = 0, mm = 0, ss = 0;
  if (sscanf(dateHdr, "%3s, %d %3s %d %d:%d:%d", wd, &d, mo, &y, &hh, &mm, &ss) < 7) return false;
  int monIdx = -1;
  for (int i = 0; i < 12; i++) if (strcmp(mo, MONS[i]) == 0) { monIdx = i; break; }
  if (monIdx < 0) return false;
  time_t utc = utcToEpochBoot(y, monIdx, d, hh, mm, ss);
  if (utc < 1600000000L) return false;
  struct timeval tv{utc, 0};
  settimeofday(&tv, nullptr);
  return true;
}

static void syncTimePixelHubStyle(const char* ipStr) {
  char tz[16];
  snprintf(tz, sizeof(tz), "UTC%d", -(int)g_set.tzHours);
  configTzTime(tz, "ru.pool.ntp.org", NTP_SERVER, "time.google.com");

  uint32_t t0 = millis();
  uiBootNtpSync(ipStr, "Проверка HTTP Date (ya.ru)...", 0);
  if (httpDateSync("ya.ru", "ya.ru") || httpDateSync("77.88.55.66", "ya.ru")) {
    Serial.println("Время синхронизировано: HTTP Date (ya.ru)");
    v4Log("TIME", "Синхронизировано по HTTP Date (ya.ru)");
    uiBootNtpSync(ipStr, "Время получено (HTTP Date OK)", millis() - t0);
    delay(450);
    return;
  }

  tm t{};
  while ((uint32_t)(millis() - t0) < 7000UL) {
    uiBootNtpSync(ipStr, "Опрос SNTP (ru.pool.ntp.org)...", millis() - t0);
    if (localTimeNow(&t)) {
      Serial.println("Время синхронизировано: SNTP");
      v4Log("TIME", "Синхронизировано по SNTP");
      uiBootNtpSync(ipStr, "Время получено (NTP OK)", millis() - t0);
      delay(450);
      return;
    }
    delay(60);
  }
  Serial.println("Время пока не получено (подтянется в фоне)");
}

// Собирает показания уличного датчика (приоритет: настройка /settings/receive -> основной Wi-Fi датчик)
// и комнатного датчика для новых тем экрана погоды и классического экрана.
static void buildMainSensors(WxThemeExtra& ex) {
  float wt = NAN, wh = NAN, wp = NAN;
  bool wOk = false, wRead = false;
  auto wifi = [&]() {
    if (!wRead) { wRead = true; wOk = wsensorsMain(wt, wh, wp); }
    return wOk;
  };

  ex = WxThemeExtra{};
  bool usedWifi = false, usedMqtt = false;

  int srcT = integrationsMainSource(MAIN_VAL_TEMP);
  if (srcT == MAIN_SRC_WIFI) {
    if (wifi() && isfinite(wt)) { ex.outT = wt; ex.outTFromSensor = true; usedWifi = true; }
  } else if (srcT > 0) {
    if (integrationsMainMqtt(MAIN_VAL_TEMP, ex.outT)) { ex.outTFromSensor = true; usedMqtt = true; }
  } else if (wifi() && isfinite(wt)) {
    // Если в /settings/sensors отмечен «Основной датчик (для экранов)» — подставляем его в улицу автоматически!
    ex.outT = wt; ex.outTFromSensor = true; usedWifi = true;
  }

  int srcH = integrationsMainSource(MAIN_VAL_HUM);
  if (srcH == MAIN_SRC_WIFI) {
    if (wifi() && isfinite(wh)) { ex.outH = wh; ex.outHFromSensor = true; usedWifi = true; }
  } else if (srcH > 0) {
    if (integrationsMainMqtt(MAIN_VAL_HUM, ex.outH)) { ex.outHFromSensor = true; usedMqtt = true; }
  } else if (wifi() && isfinite(wh)) {
    ex.outH = wh; ex.outHFromSensor = true; usedWifi = true;
  }

  int srcP = integrationsMainSource(MAIN_VAL_PRES);
  if (srcP == MAIN_SRC_WIFI) {
    if (wifi() && isfinite(wp)) { ex.outPMmHg = wp * 0.750062f; ex.outPFromSensor = true; usedWifi = true; }
  } else if (srcP > 0) {
    if (integrationsMainMqtt(MAIN_VAL_PRES, ex.outPMmHg)) { ex.outPFromSensor = true; usedMqtt = true; }
  } else if (wifi() && isfinite(wp)) {
    ex.outPMmHg = wp * 0.750062f; ex.outPFromSensor = true; usedWifi = true;
  }

  if (usedWifi)      ex.outSourceLabel = "ДАТЧИК Wi-Fi";
  else if (usedMqtt) ex.outSourceLabel = "ДАТЧИК MQTT";
  else {
    const char* ws = weatherLastSourceName();
    ex.outSourceLabel = (ws && ws[0]) ? ws : "ИНТЕРНЕТ";
  }

  // Домашний датчик
  float ht = NAN, hh = NAN, t0 = NAN, h0 = NAN, p0 = NAN;
  if (wsensorsPick(wsensorsSrc(0), t0, h0, p0)) ht = t0;
  if (wsensorsPick(wsensorsSrc(1), t0, h0, p0)) hh = h0;
  if (isnan(ht) || isnan(hh)) {
    float a = NAN, b = NAN, c = NAN;
    if (wsensorsHome(a, b, c)) {
      if (isnan(ht)) ht = a;
      if (isnan(hh)) hh = b;
    }
  }
  if (isnan(ht) && detectedSensor != SensorType::NONE && sensorFresh()) {
    ht = homeTemp;
    hh = homeHumidity;
  }
  if (isfinite(ht)) {
    ex.homeHas = true;
    ex.homeT = ht;
    ex.homeH = isfinite(hh) ? hh : NAN;
  }

  // Обновляем буфер тренда давления реальным значением (с датчика или из погоды)
  if (ex.outPFromSensor) uiWxThemePushPressure((int)lroundf(ex.outPMmHg));
  else if (wx.hasCur)    uiWxThemePushPressure(wx.cur.pressureMmHg);
}

static void syncMainValues(bool redraw) {
  WxThemeExtra ex;
  buildMainSensors(ex);
  uiSetMainTemp(ex.outTFromSensor, ex.outT, redraw);
  uiSetMainHumPres(ex.outHFromSensor, ex.outH, ex.outPFromSensor, ex.outPMmHg, redraw);
}

static void restoreScreen() {
  cancelDirectNavOverlay();
  if (mode == MODE_HOME) {
    uiHomeOpen();
  } else if (mode == MODE_SMART) {
    uiSmartOpen();
  } else if (mode == MODE_ROOMS) {
    uiRoomsOpen();
  } else if (mode == MODE_HOURLY) {
    uiHourlyOpen();
  } else if (mode == MODE_CALENDAR) {
    uiCalendarOpen();
  } else if (mode == MODE_ALARMS) {
    uiAlarmsOpen();
  } else if (mode == MODE_MEDIA) {
    uiMediaOpen();
  } else if (mode == MODE_PHOTO) {
    uiPhotoOpen();
  } else if (mode == MODE_NOTES) {
    uiNotesOpen();
  } else if (mode == MODE_AIR) {
    uiAirOpen();
  } else if (mode == MODE_CAM) {
    uiCamOpen(-1);
  } else if (mode == MODE_LAMP) {
    uiLampOpen();
  } else if (mode == MODE_NET) {
    uiNetOpen();
  } else if (mode == MODE_RADAR) {
    uiRadarOpen();
  } else if (mode == MODE_PLAN) {
    uiPlanOpen();
  } else if (mode == MODE_HABITS) {
    uiHabitsOpen();
  } else if (mode == MODE_FINANCE) {
    uiFinanceOpen();
  } else if (mode == MODE_QR) {
    uiQrOpen();
  } else if (mode == MODE_DOODLE) {
    uiDoodleOpen();
  } else if (mode == MODE_FOCUS) {
    uiFocusOpen();
  } else if (mode == MODE_SHOP) {
    uiShopOpen();
  } else if (mode == MODE_FAMILY) {
    uiFamilyOpen();
  } else if (mode == MODE_ENERGY) {
    uiEnergyOpen();
  } else if (mode == MODE_SCHEDULE) {
    uiScheduleOpen();
  } else if (mode == MODE_CLIMATE) {
    uiClimateOpen();
  } else if (mode == MODE_WORLD) {
    uiWorldOpen();
  } else if (mode == MODE_DIAG) {
    uiDiagOpen();
  } else if (mode == MODE_CLOCK) {
    uiClockOpen();
    if (wx.hasCur || wx.dayCount) uiClockSetWeather(wx);
  } else if (mode == MODE_CLOCK_WX) {
    uiClockWxOpen();
  } else if (mode == MODE_CLOCK_PRO) {
    uiClockProOpen();
  } else if (mode == MODE_BUS) {
    transportDraw();
  } else if (mode == MODE_INFO) {
    uiInfoSetWeather(wx);
    uiInfoOpen();
  } else {
    g_lastMainTheme = g_weatherTheme;
    if (g_weatherTheme > 0) {
      uiWxThemeOpen();
    } else {
      uiWxThemeClose();
      syncMainValues(false);
      uiShowMain();
      if (wx.hasCur || wx.dayCount) uiDrawWeather(wx);
      if (footerMsg[0]) uiFooter(footerMsg, footerErr);
    }
  }
}

static void closeCurrentSpriteMode() {
  if (mode == MODE_HOME)          uiHomeClose();
  else if (mode == MODE_SMART)    uiSmartClose();
  else if (mode == MODE_ROOMS)    uiRoomsClose();
  else if (mode == MODE_HOURLY)   uiHourlyClose();
  else if (mode == MODE_CALENDAR) uiCalendarClose();
  else if (mode == MODE_ALARMS)   uiAlarmsClose();
  else if (mode == MODE_MEDIA)    uiMediaClose();
  else if (mode == MODE_PHOTO)    uiPhotoClose();
  else if (mode == MODE_CLOCK)    uiClockClose();
  else if (mode == MODE_MAIN)     uiWxThemeClose();
  else if (mode == MODE_INFO || mode == MODE_CLOCK_WX || mode == MODE_CLOCK_PRO || mode == MODE_BUS || mode >= MODE_NOTES) {
    uiV3CloseAll();
  }
}

static void setMode(Mode m) {
  if (m == mode) return;
  closeCurrentSpriteMode();
  mode = m;
  restoreScreen();
}

static void stepCarousel(int dir, bool showToast = false) {
  Mode enabled[SCR_COUNT];
  int enN = 0;
  int curEn = 0;
  for (int i = 0; i < kCarouselN; i++) {
    if (modeInCarousel(kCarousel[i])) {
      if (kCarousel[i] == mode) curEn = enN;
      enabled[enN++] = kCarousel[i];
    }
  }
  if (enN <= 1) return;
  int nextEn = (curEn + dir + enN) % enN;
  if (showToast) {
    sfNavToastShow(carouselTitle(enabled[nextEn]), nextEn, enN, 0x3DFD, 1500UL);
    g_navToastVisible = true;
  } else {
    sfNavToastClear();
    g_navToastVisible = false;
  }
  setMode(enabled[nextEn]);
  if (showToast && !isSpriteScreen()) g_navPendingDirect = true;
}

static void stepWeatherTheme(int dir) {
  g_weatherTheme = (uint8_t)((g_weatherTheme + dir + WEATHER_THEME_COUNT) % WEATHER_THEME_COUNT);
  settingsRequestSave();
  char tb[48];
  snprintf(tb, sizeof(tb), "Тема: %s", WEATHER_THEME_NAMES[g_weatherTheme]);
  sfNavToastShow(tb, g_weatherTheme, WEATHER_THEME_COUNT, 0xFDE4, 1600UL);
  g_navToastVisible = true;
  if (mode != MODE_MAIN) {
    setMode(MODE_MAIN);
  } else {
    restoreScreen();
  }
  if (!isSpriteScreen()) g_navPendingDirect = true;
}

static void tickNavToastOverlay() {
  if (g_navPendingDirect && sfNavToastActive()) {
    int nx, ny, nw, nh;
    sfNavToastRect(nx, ny, nw, nh);
    if (!g_navBgBuf) {
      g_navBgBuf = (uint16_t*)heap_caps_malloc((size_t)nw * (size_t)nh * 2U, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    }
    if (g_navBgBuf) {
      gfx.readRect(nx, ny, nw, nh, (lgfx::rgb565_t*)g_navBgBuf);
    }
    sfNavToastDrawDirect(gfx);
    g_navPendingDirect = false;
    g_navDirectDrawn   = true;
    return;
  }
  if (g_navToastVisible && !sfNavToastActive()) {
    g_navToastVisible  = false;
    g_navPendingDirect = false;
    if (g_navDirectDrawn) {
      g_navDirectDrawn = false;
      if (g_navBgBuf) {
        int nx, ny, nw, nh;
        sfNavToastRect(nx, ny, nw, nh);
        gfx.pushImage(nx, ny, nw, nh, (const lgfx::rgb565_t*)g_navBgBuf);
      }
    } else {
      if (mode == MODE_MAIN && g_weatherTheme > 0) uiWxThemeInvalidate();
      else if (mode == MODE_HOME)     uiHomeOpen();
      else if (mode == MODE_SMART)    uiSmartOpen();
      else if (mode == MODE_ROOMS)    uiRoomsOpen();
      else if (mode == MODE_HOURLY)   uiHourlyInvalidate();
      else if (mode == MODE_CALENDAR) uiCalendarOpen();
      else if (mode == MODE_ALARMS)   uiAlarmsOpen();
      else if (mode == MODE_MEDIA)    uiMediaOpen();
      else if (mode == MODE_PHOTO)    uiPhotoOpen();
      else if (mode == MODE_BUS)      transportDraw();
      else if (mode >= MODE_NOTES)    restoreScreen();
    }
  }
}

// ---------------------------------------------------------------------------
// JSON-состояние станции для внешних интеграций (GET /api/state)
// ---------------------------------------------------------------------------
String apiStateJson() {
  JsonDocument d;
  JsonObject display = d["display"].to<JsonObject>();
  display["mode"] = (int)mode;
  display["brightness"] = brightnessCurrentPercent();
  display["city"] = g_set.city;
  display["zone"] = g_set.tzHours;
  display["mqtt"] = integrationsMqttStatus();
  display["epoch"] = (long)time(nullptr);
  display["ssid"] = WiFi.SSID();
  display["rssi"] = WiFi.RSSI();
  display["bushost"] = g_bus.host;
  display["busport"] = g_bus.port;
  display["buscity"] = g_bus.city;
  display["ip"] = WiFi.localIP().toString();
  display["dhcp"] = g_net.dhcp;
  display["static_ip"] = g_net.ip;
  display["wx_src"] = weatherLastSourceName();
  display["wx_theme"] = g_weatherTheme;
  display["wx_theme_name"] = WEATHER_THEME_NAMES[g_weatherTheme < WEATHER_THEME_COUNT ? g_weatherTheme : 0];
  display["ui_theme"] = g_uiTheme;
  display["ui_theme_name"] = UI_THEME_NAMES[g_uiTheme < UI_THEME_COUNT ? g_uiTheme : 0];
  display["clock_layout"] = g_clockLayout;
  display["screen_mask"] = g_screenMask;
  display["auto_carousel"] = g_autoCarouselSec;
  display["partition"] = otaPartitionLabel();
  display["ota_ok"] = otaIsConfirmed();
  display["reset_reason"] = otaResetReasonRu();
  display["away"] = extraIsAway();

  {
    JsonObject v3 = d["v3"].to<JsonObject>();
    int activeT = 0;
    for (int i = 0; i < V3_TODO_MAX; i++) { TodoItem it; if (extraTodoGet(i, it) && !it.done) activeT++; }
    v3["todo_active"] = activeT;
    AirData a; extraGetAir(a);
    if (a.hasOut) { v3["aqi"] = a.aqi; v3["uv"] = a.uv; }
    if (a.hasIn && a.co2 > 0) v3["co2"] = a.co2;
    FinanceData f; extraGetFinance(f);
    if (f.hasCbr) { v3["usd"] = f.usd; v3["eur"] = f.eur; v3["cny"] = f.cny; }
    if (f.hasBtc) v3["btc"] = f.btcUsd;
    v3["radar_frames"] = extraRadarFrameCount();
  }
  {
    JsonObject v4 = d["v4"].to<JsonObject>();
    v4["dnd"] = v4IsDndActive();
    v4["child_lock"] = v4IsChildLocked();
    v4["red_night"] = v4IsRedNightActive();
    v4["shop_active"] = v4ShopActiveCount();
    v4["family_home"] = v4FamilyHomeCount();
    V4Sticker sk; v4StickerGet(sk);
    v4["sticker"] = sk.active;
    v4["sd_ready"] = audioSdReady();
  }

  d["station"] = "SKYCAST";
  d["version"] = FW_VERSION;
  d["uptime_s"] = (uint32_t)(millis() / 1000UL);

  JsonObject w = d["weather"].to<JsonObject>();
  w["has"] = wx.hasCur;
  if (wx.hasCur) {
    w["temp"] = wx.cur.temp;
    w["feels"] = wx.cur.feels;
    w["humidity"] = wx.cur.humidity;
    w["pressure_mmhg"] = wx.cur.pressureMmHg;
    w["wind_ms"] = wx.cur.wind;
    w["wind_deg"] = wx.cur.windDeg;
    w["clouds"] = wx.cur.clouds;
    w["icon"] = wx.cur.icon;
    w["desc"] = wx.cur.desc;
    w["sunrise"] = (long)wx.cur.sunrise;
    w["sunset"] = (long)wx.cur.sunset;
  }
  w["pop_now"] = wx.popNow;
  w["updated"] = (long)wx.updated;
  if (wx.hasCur) {
    w["wind_gust"] = wx.cur.windGust;
    char adv[128];
    weatherAdviceRu(wx, wx.cur.temp, wx.cur.humidity, adv, sizeof(adv));
    w["advice"] = adv;
  }
  {
    float kp = 0.0f, kh[8]; int kn = 0;
    if (netWorkerGetKp(kp, kh, kn)) w["kp"] = kp;
  }
  JsonArray days = w["days"].to<JsonArray>();
  for (int i = 0; i < wx.dayCount; i++) {
    JsonObject o = days.add<JsonObject>();
    o["ts"] = (long)wx.days[i].ts;
    o["tmin"] = wx.days[i].tmin;
    o["tmax"] = wx.days[i].tmax;
    o["pop"] = wx.days[i].pop;
    o["icon"] = wx.days[i].icon;
  }

  JsonObject s = d["sensors"].to<JsonObject>();
  float t, h, p;
  t = h = p = NAN;
  if (wsensorsMain(t, h, p)) {
    JsonObject m = s["main"].to<JsonObject>();
    if (!isnan(t)) m["temp"] = t;
    if (!isnan(h)) m["humidity"] = h;
    if (!isnan(p)) m["pressure_hpa"] = p;
  }
  t = h = p = NAN;
  if (wsensorsHome(t, h, p)) {
    JsonObject m = s["home"].to<JsonObject>();
    if (!isnan(t)) m["temp"] = t;
    if (!isnan(h)) m["humidity"] = h;
    if (!isnan(p)) m["pressure_hpa"] = p;
  }
  JsonArray list = s["list"].to<JsonArray>();
  for (int i = 0; i < wsensorsCount(); i++) {
    String key, label;
    if (!wsensorsInfo(i, key, label)) continue;
    float st, sh, sp, batt = NAN;
    int rssi = 0;
    uint32_t age = 0;
    if (!wsensorsValues(i, st, sh, sp, age)) continue;
    wsensorsExtra(i, batt, rssi);
    JsonObject o = list.add<JsonObject>();
    o["id"] = key;
    o["label"] = label;
    if (!isnan(st)) o["temp"] = st;
    if (!isnan(sh)) o["humidity"] = sh;
    if (!isnan(sp)) o["pressure_hpa"] = sp;
    if (!isnan(batt)) o["batt_v"] = batt;
    if (rssi != 0) o["rssi"] = rssi;
    o["age_s"] = age / 1000UL;
  }

  transportFillState(d);

  String out;
  serializeJson(d, out);
  return out;
}

static bool g_wdtReady = false;

static void initWatchdog() {
  esp_task_wdt_config_t cfg{};
  cfg.timeout_ms = 30000;
  cfg.idle_core_mask = 0;
  cfg.trigger_panic = true;
  if (esp_task_wdt_reconfigure(&cfg) != ESP_OK) {
    esp_task_wdt_init(&cfg);
  }
  if (esp_task_wdt_status(NULL) == ESP_ERR_NOT_FOUND) {
    esp_task_wdt_add(NULL);
  }
  g_wdtReady = true;
}

static void flushAllPendingSaves(bool force) {
  settingsFlushIfNeeded();
  wsensorsTick();
  integrationsFlushIfNeeded();
  telegramFlushIfNeeded();
  smartTick();
  if (force) {
    extraFlushNow();
    v4FlushNow();
  } else {
    v4FlushIfNeeded();
  }
}

void setup() {
  Serial.begin(115200);
  delay(300);
  Serial.printf("\n=== SKYCAST v%s ===\nPSRAM: %u\n", FW_VERSION, ESP.getPsramSize());

  otaInitHealth();
  settingsLoad();
  wsensorsInit();
  smartInit();
  extraInit();
  v4Init();
  loadIntegrationsConfig();
  telegramInit();
  initSensor();
  static const char* const kBusStops[] = {"Микрорайон Промышленный", "Р-Фарм"};
  transportBegin(kBusStops, 2);
  uiAnimInit();
  moonInit();
  uiHomeInit();
  initAudio();

  uint32_t pclkHz = LCD_PCLK_HZ_TABLE[g_lcdPclkIdx < LCD_PCLK_COUNT ? g_lcdPclkIdx : 0];
  gfx.setPclkHz(pclkHz);
  gfx.init();
  boostLcdGdmaPriority();
  gfx.setRotation(LCD_ROTATION);
  brightnessInit();
  uiBegin();
#if SPLASH_ANIM
  uiBootAnim(SPLASH_TITLE, SPLASH_SUB);
#endif

  bool wifiOk = connectWifi(16000);
  Serial.printf("WiFi: %s\n", wifiOk ? WiFi.localIP().toString().c_str() : "нет подключения");

  if (!wifiOk) {
    webUiStartPortal();
    uiBootWifiPortal("CrowPanel-Weather", WiFi.softAPIP().toString().c_str(), 0);
    portalStartedAt = millis();
    return;
  }

  String ipStr = WiFi.localIP().toString();
  uiSetIp(ipStr.c_str());
  uiBootWifiConnected(ipStr.c_str(), WiFi.SSID().length() ? WiFi.SSID().c_str() : g_set.wifiSsid, WiFi.RSSI(), 5000UL);
  syncTimePixelHubStyle(ipStr.c_str());
  uiBootRelease();

  if (MDNS.begin("skycast")) {
    MDNS.addService("http", "tcp", 80);
    Serial.println("✅ mDNS: http://skycast.local/");
  }

  webUiBegin();
  wsensorsStartDiscovery();   // UDP 42175 маячок для датчиков без IP
  telegramStart();            // сначала Telegram (гарантированный DRAM-стек 11 КБ до старта TLS в net_worker!)
  startIntegrationsTask();    // MQTT и Народмон (Core 0, DRAM-стек 6 КБ)
  netWorkerStart();           // фоновая задача погоды, транспорта и v3 (Core 0, DRAM-стек 9 КБ)
  telegramNotifyBoot(WiFi.localIP().toString().c_str(), WiFi.RSSI());

  brightnessAuto(false);
  mode = (g_set.clockAtNight && nightNow()) ? MODE_CLOCK : MODE_MAIN;
  restoreScreen();
  initWatchdog();
}

// ---------- распознавание касаний, свайпов и долгого нажатия (GT911) ----------
struct TouchGesture {
  bool     active     = false;
  bool     consumed   = false;  // свайп или долгое нажатие уже сработали — ждём отпускания пальца
  bool     brightDrag = false;  // свайп яркости по левому краю
  int      brightStart = 80;
  int      brightLast  = 80;
  int32_t  sx = 0, sy = 0;
  int32_t  lx = 0, ly = 0;
  int32_t  maxMove    = 0;
  uint32_t downMs     = 0;
  uint32_t lastSeenMs = 0;
};
static TouchGesture g_tg;
static uint32_t     g_lastUserTouchMs = 0;
static uint32_t     g_lastAutoStepMs  = 0;

static void handleTap(int32_t tx, int32_t ty) {
  if (mode == MODE_HOME) {
    if (uiHomeTouch(tx, ty)) setMode(MODE_MAIN);
  } else if (mode == MODE_SMART) {
    if (uiSmartTouch(tx, ty)) setMode(MODE_MAIN);
  } else if (mode == MODE_ROOMS) {
    if (uiRoomsTouch(tx, ty)) setMode(MODE_MAIN);
  } else if (mode == MODE_CALENDAR) {
    if (uiCalendarTouch(tx, ty)) setMode(MODE_MAIN);
  } else if (mode == MODE_ALARMS) {
    if (uiAlarmsTouch(tx, ty)) setMode(MODE_MAIN);
  } else if (mode == MODE_MEDIA) {
    if (uiMediaTouch(tx, ty)) setMode(MODE_MAIN);
  } else if (mode == MODE_PHOTO) {
    if (uiPhotoTouch(tx, ty)) setMode(MODE_MAIN);
  } else if (mode == MODE_NOTES) {
    if (uiNotesTouch(tx, ty)) setMode(MODE_MAIN);
  } else if (mode == MODE_AIR) {
    if (uiAirTouch(tx, ty)) setMode(MODE_MAIN);
  } else if (mode == MODE_CAM) {
    camPopRestoreAt = 0;
    if (uiCamTouch(tx, ty)) setMode(MODE_MAIN);
  } else if (mode == MODE_LAMP) {
    if (uiLampTouch(tx, ty)) setMode(MODE_MAIN);
  } else if (mode == MODE_NET) {
    if (uiNetTouch(tx, ty)) setMode(MODE_MAIN);
  } else if (mode == MODE_RADAR) {
    if (uiRadarTouch(tx, ty)) setMode(MODE_MAIN);
  } else if (mode == MODE_PLAN) {
    if (uiPlanTouch(tx, ty)) setMode(MODE_MAIN);
  } else if (mode == MODE_HABITS) {
    if (uiHabitsTouch(tx, ty)) setMode(MODE_MAIN);
  } else if (mode == MODE_FINANCE) {
    if (uiFinanceTouch(tx, ty)) setMode(MODE_MAIN);
  } else if (mode == MODE_QR) {
    if (uiQrTouch(tx, ty)) setMode(MODE_MAIN);
  } else if (mode == MODE_DOODLE) {
    if (uiDoodleTouch(tx, ty)) setMode(MODE_MAIN);
  } else if (mode == MODE_FOCUS) {
    if (uiFocusTouch(tx, ty)) setMode(MODE_MAIN);
  } else if (mode == MODE_SHOP) {
    if (uiShopTouch(tx, ty)) setMode(MODE_MAIN);
  } else if (mode == MODE_FAMILY) {
    if (uiFamilyTouch(tx, ty)) setMode(MODE_MAIN);
  } else if (mode == MODE_ENERGY) {
    if (uiEnergyTouch(tx, ty)) setMode(MODE_MAIN);
  } else if (mode == MODE_SCHEDULE) {
    if (uiScheduleTouch(tx, ty)) setMode(MODE_MAIN);
  } else if (mode == MODE_CLIMATE) {
    if (uiClimateTouch(tx, ty)) setMode(MODE_MAIN);
  } else if (mode == MODE_WORLD) {
    if (uiWorldTouch(tx, ty)) setMode(MODE_MAIN);
  } else if (mode == MODE_DIAG) {
    if (uiDiagTouch(tx, ty)) setMode(MODE_MAIN);
  } else if (mode == MODE_CLOCK || mode == MODE_CLOCK_WX || mode == MODE_CLOCK_PRO ||
             mode == MODE_BUS || mode == MODE_INFO || mode == MODE_HOURLY) {
    setMode(MODE_MAIN);
  } else if (mode == MODE_MAIN && g_weatherTheme > 0 && uiWxThemeTouch(tx, ty)) {
    return;
  } else if (ty >= 440) {
    setMode(MODE_HOME);                      // подвал -> экран «Дома»
  } else if (ty >= 250 && ty < 440) {
    setMode(MODE_CLOCK_WX);                  // полоса прогноза -> часы + прогноз
  } else if (ty < 96 && tx < 250) {
    setMode(MODE_BUS);                       // город/дата -> «Транспорт»
  } else if (ty < 96 && tx >= 250 && tx < 396) {
    setMode(MODE_SMART);                     // центр шапки -> «Умный дом»
  } else if (ty < 96 && tx >= 396 && tx < 556) {
    setMode(MODE_HOME);                      // показания «Дома» -> экран «Дома»
  } else if (ty < 96 && tx >= 556 && tx < 604) {
    sfNavToastClear();
    g_navToastVisible = false;
    cancelDirectNavOverlay();
    closeCurrentSpriteMode();
    uiSettingsOpen();                        // шестерёнка -> настройки
    inSettings = true;
  } else if (ty < 96 && tx >= 604) {
    setMode(MODE_CLOCK);                     // часы справа -> большие часы
  } else if (tx < 250 && ty >= 90 && ty < 250) {
    setMode(MODE_INFO);                      // иконка погоды -> второй экран
  } else if (tx >= 516 && ty >= 90 && ty < 250) {
    setMode(MODE_CLOCK_PRO);                 // правая колонка -> Метеостанция PRO
  } else {
    netWorkerTriggerWeather();               // центр (температура) -> обновить погоду сейчас
    setFooter("Обновление погоды...", false);
  }
}

void loop() {
  uint32_t now = millis();
  if (g_wdtReady) esp_task_wdt_reset();

  // ---------- режим настройки Wi-Fi (точка доступа) ----------
  if (webUiPortalActive()) {
    webUiLoop();
    // КРИТИЧНО: сбрасываем NVS/LittleFS прямо в режиме портала — иначе сохранение Wi-Fi перед перезагрузкой терялось!
    flushAllPendingSaves(true);
    static uint32_t lastPortalDraw = 0;
    static uint32_t lastPortalActivity = 0;
    if (lastPortalActivity == 0) lastPortalActivity = portalStartedAt ? portalStartedAt : now;
    if (WiFi.softAPgetStationNum() > 0) lastPortalActivity = now;  // не сбрасываем портал, пока пользователь подключён!
    if ((uint32_t)(now - lastPortalDraw) >= 80UL) {
      lastPortalDraw = now;
      uiBootWifiPortal("CrowPanel-Weather", WiFi.softAPIP().toString().c_str(), now - portalStartedAt);
    }
    if (!settingsHasPendingSave() && (uint32_t)(now - lastPortalActivity) > 180000UL) ESP.restart();
    delay(5);
    return;
  }

  audioLoop();          // каждую итерацию для чистого воспроизведения с SD
  sensorLoop(now);

  // Безопасная отложенная запись NVS, UDP-маячок 42175, плавная яркость, OTA-подтверждение, фоновая история 24 ч
  flushAllPendingSaves(backupTakeForceFlush());
  otaTickHealth();
  {
    bool wantRed = v4IsRedNightActive();
    if (wantRed != g_nightRedActive) {
      g_nightRedActive = wantRed;
      if (!inSettings && !alertShown && !morningShown && !uiDrawerIsOpen() && !uiChildPinIsOpen()) {
        restoreScreen();
      }
    }
  }
  brightnessTick();
  uiHomeSampleTick();

  // Набор иконок сменили в веб-интерфейсе — перерисовать текущий экран
  if (iconsStyleDirty() && !inSettings && !alertShown) restoreScreen();

  // ---------- экран настроек ----------
  static uint32_t lastTouch = 0;
  if (inSettings) {
    if (!uiSettingsLoop()) {
      inSettings = false;
      settingsSave();
      brightnessAuto(false);
      restoreScreen();
      lastTouch = millis();
    }
    delay(2);
    return;
  }

  // ---------- Защита от детей: ввод PIN-кода ----------
  if (uiChildPinIsOpen()) {
    int32_t px = 0, py = 0;
    int res = 0;
    if (gfx.getTouch(&px, &py) && (uint32_t)(now - lastTouch) > 260UL) {
      res = uiChildPinTouch(px, py);
      lastTouch = now;
    } else {
      int rx = 0, ry = 0;
      if (integrationsTakeTouch(rx, ry)) res = uiChildPinTouch(rx, ry);
    }
    if (res > 0) {
      uiChildPinClose();
      restoreScreen();
      lastTouch = millis();
    }
    delay(2);
    return;
  }

  // ---------- Шторка быстрого управления сверху вниз ----------
  if (uiDrawerIsOpen()) {
    uiDrawerTick();
    int32_t dx = 0, dy = 0;
    DrawerAction act = DRW_NONE;
    if (gfx.getTouch(&dx, &dy) && (uint32_t)(now - lastTouch) > 280UL) {
      act = uiDrawerTouch(dx, dy);
      lastTouch = now;
    } else {
      int rx = 0, ry = 0;
      if (integrationsTakeTouch(rx, ry)) act = uiDrawerTouch(rx, ry);
    }
    if (act != DRW_NONE) {
      if (act == DRW_TOGGLE_RED) {
        g_nightRedActive = v4IsRedNightActive();
        uiDrawerOpen();
      } else {
        uiDrawerClose();
        if (act == DRW_OPEN_LAMP) setMode(MODE_LAMP);
        else if (act == DRW_REFRESH_ALL) { netWorkerTriggerWeather(); restoreScreen(); }
        else if (act == DRW_TOGGLE_AWAY) { extraSetAway(!extraIsAway(), true); if (!extraIsAway()) restoreScreen(); }
        else if (act == DRW_SPEAK_BRIEF) {
          restoreScreen();
          integrationsQueueCommand(IG_CMD_SPEAK, 0);
        } else if (act == DRW_FIREWORKS) {
          integrationsQueueCommand(IG_CMD_FIREWORKS, 0);
        } else restoreScreen();
      }
      lastTouch = millis();
    }
    delay(2);
    return;
  }

  // ---------- Карточка утра (после будильника или по команде) ----------
  if (morningShown) {
    int32_t mx = 0, my = 0;
    bool closeM = false;
    if (gfx.getTouch(&mx, &my) && (uint32_t)(now - lastTouch) > 450UL) {
      if (uiMorningTouch(mx, my)) closeM = true;
      lastTouch = now;
    } else {
      int rx = 0, ry = 0;
      if (integrationsTakeTouch(rx, ry) && uiMorningTouch(rx, ry)) closeM = true;
    }
    if (!closeM && morningAutoCloseAt && (int32_t)(now - morningAutoCloseAt) >= 0) closeM = true;
    if (closeM) {
      morningShown = false;
      morningAutoCloseAt = 0;
      uiV3CloseAll();
      restoreScreen();
      lastTouch = millis();
    }
    delay(2);
    return;
  }

  // ---------- Авто-возврат после 30 с показа камеры по событию домофона ----------
  if (camPopRestoreAt != 0 && (int32_t)(now - camPopRestoreAt) >= 0) {
    camPopRestoreAt = 0;
    if (mode == MODE_CAM) setMode(camPopPrevMode);
  }

  // ---------- входящее полноэкранное уведомление / тревога (HA alert, Telegram /say) ----------
  if (!alertShown && !alarmIsActive()) {
    String aTitle, aBody;
    bool aUrgent = false;
    if (integrationsTakeAlert(aTitle, aBody, aUrgent)) {
      if (!aUrgent && v4IsDndActive()) {
        v4Log("ALERT", "Подавлено в DND: %s — %s", aTitle.c_str(), aBody.c_str());
      } else {
        if (extraIsAway()) extraSetAway(false, false); // будим экран на тревогу!
        if (morningShown) { morningShown = false; uiV3CloseAll(); }
        if (uiDrawerIsOpen()) uiDrawerClose();
        alertShown = true;
        alertFromTimer = false;
        alertAutoCloseAt = aUrgent ? 0 : (now + 45000UL);  // обычное сообщение гаснет через 45 с, тревога ждёт нажатия
        brightnessSetPercent(g_set.brDay);
        uiAlertOverlay(aTitle.c_str(), aBody.c_str(), aUrgent);
        if (aUrgent && !v4IsDndActive() && audioSdReady() && !isAudioPlaying()) {
          setAudioVolume(g_set.volAlarmDay);
          playAudioFile("/alarms/001.mp3");
        }
        lastTouch = now;
      }
    }
  }

  // ---------- сработавший кухонный таймер ----------
  if (timerIsRinging() && !alertShown && !alarmIsActive()) {
    alertShown = true;
    alertFromTimer = true;
    alertAutoCloseAt = 0;
    brightnessSetPercent(g_set.brDay);
    uiAlertOverlay("⏱ ТАЙМЕР ЗАВЕРШЁН", timerLabel(), true);
    telegramNotifyTimer(timerLabel());
    lastTouch = now;
  }

  if (alertShown) {
    int32_t ax, ay;
    bool dismiss = false;
    if (gfx.getTouch(&ax, &ay) && (uint32_t)(now - lastTouch) > 500UL) {
      if (uiAlertTouch(ax, ay)) dismiss = true;
      lastTouch = now;
    } else {
      int rx = 0, ry = 0;
      if (integrationsTakeTouch(rx, ry)) {
        if (uiAlertTouch(rx, ry)) dismiss = true;
      }
    }
    if (!dismiss && alertAutoCloseAt && (int32_t)(now - alertAutoCloseAt) >= 0) {
      dismiss = true;
    } else if (!dismiss && alertFromTimer && !timerIsRinging()) {
      dismiss = true;
    }
    if (dismiss) {
      alertShown = false;
      if (alertFromTimer) timerAck();
      else if (isAudioPlaying() && !alarmIsActive()) stopAudio();
      alertFromTimer = false;
      brightnessAuto(false);
      restoreScreen();
      lastTouch = millis();
    }
    delay(2);
    return;
  }

  // ---------- Праздничный экран-заставка «Фейерверк» (800×480) ----------
  static bool s_fwWasActive = false;
  if (uiFireworksActive()) {
    s_fwWasActive = true;
    uiFireworksTick();
    int32_t fx = 0, fy = 0;
    bool dismissFw = false;
    if (gfx.getTouch(&fx, &fy) && (uint32_t)(now - lastTouch) > 500UL) {
      dismissFw = true;
      lastTouch = now;
    } else {
      int rx = 0, ry = 0;
      if (integrationsTakeTouch(rx, ry)) dismissFw = true;
    }
    if (dismissFw) uiFireworksClose();
    if (!uiFireworksActive()) {
      s_fwWasActive = false;
      brightnessAuto(false);
      restoreScreen();
      lastTouch = millis();
    }
    delay(2);
    return;
  } else if (s_fwWasActive) {
    s_fwWasActive = false;
    brightnessAuto(false);
    restoreScreen();
    lastTouch = millis();
  }

  // ---------- команды из Home Assistant / Web / Telegram ----------
  {
    int arg = 0;
    const int cmd = integrationsTakeCommand(&arg);
    if (cmd == IG_CMD_BRIGHT) {
      if (arg < 5) arg = 5;
      if (arg > 100) arg = 100;
      g_set.brDay = (uint8_t)arg;
      brightnessSetPercent(arg);
      settingsRequestSave();
      setFooter("Яркость изменена", false);
    } else if (cmd == IG_CMD_SCREEN) {
      stepCarousel(1, true);
    } else if (cmd == IG_CMD_WEATHER) {
      netWorkerTriggerWeather();
      setFooter("Обновление погоды...", false);
    } else if (cmd == IG_CMD_MAIN) {
      setMode(MODE_MAIN);
    } else if (cmd == IG_CMD_INFO) {
      setMode(MODE_INFO);
    } else if (cmd == IG_CMD_HOME) {
      setMode(MODE_HOME);
    } else if (cmd == IG_CMD_SMART) {
      setMode(MODE_SMART);
    } else if (cmd == IG_CMD_CLOCK) {
      setMode(MODE_CLOCK);
    } else if (cmd == IG_CMD_CLOCK_WX) {
      setMode(MODE_CLOCK_WX);
    } else if (cmd == IG_CMD_CLOCK_PRO) {
      setMode(MODE_CLOCK_PRO);
    } else if (cmd == IG_CMD_BUS) {
      setMode(MODE_BUS);
    } else if (cmd == IG_CMD_ROOMS) {
      setMode(MODE_ROOMS);
    } else if (cmd == IG_CMD_HOURLY) {
      setMode(MODE_HOURLY);
    } else if (cmd == IG_CMD_CALENDAR) {
      setMode(MODE_CALENDAR);
    } else if (cmd == IG_CMD_ALARMS) {
      setMode(MODE_ALARMS);
    } else if (cmd == IG_CMD_MEDIA) {
      setMode(MODE_MEDIA);
    } else if (cmd == IG_CMD_PHOTO) {
      setMode(MODE_PHOTO);
    } else if (cmd == IG_CMD_NOTES) {
      setMode(MODE_NOTES);
    } else if (cmd == IG_CMD_AIR) {
      setMode(MODE_AIR);
    } else if (cmd == IG_CMD_CAM) {
      camPopRestoreAt = 0;
      setMode(MODE_CAM);
    } else if (cmd == IG_CMD_CAM_POP) {
      if (extraIsAway()) extraSetAway(false, false);
      if (mode != MODE_CAM) camPopPrevMode = mode;
      closeCurrentSpriteMode();
      mode = MODE_CAM;
      uiCamOpen(arg);
      camPopRestoreAt = now + 30000UL;
    } else if (cmd == IG_CMD_LAMP) {
      setMode(MODE_LAMP);
    } else if (cmd == IG_CMD_NET) {
      setMode(MODE_NET);
    } else if (cmd == IG_CMD_RADAR) {
      setMode(MODE_RADAR);
    } else if (cmd == IG_CMD_PLAN) {
      setMode(MODE_PLAN);
    } else if (cmd == IG_CMD_HABITS) {
      setMode(MODE_HABITS);
    } else if (cmd == IG_CMD_FINANCE) {
      setMode(MODE_FINANCE);
    } else if (cmd == IG_CMD_QR) {
      setMode(MODE_QR);
    } else if (cmd == IG_CMD_DOODLE) {
      setMode(MODE_DOODLE);
    } else if (cmd == IG_CMD_FOCUS) {
      setMode(MODE_FOCUS);
    } else if (cmd == IG_CMD_SHOP) {
      setMode(MODE_SHOP);
    } else if (cmd == IG_CMD_FAMILY) {
      setMode(MODE_FAMILY);
    } else if (cmd == IG_CMD_ENERGY) {
      setMode(MODE_ENERGY);
    } else if (cmd == IG_CMD_SCHEDULE) {
      setMode(MODE_SCHEDULE);
    } else if (cmd == IG_CMD_CLIMATE) {
      setMode(MODE_CLIMATE);
    } else if (cmd == IG_CMD_WORLD) {
      setMode(MODE_WORLD);
    } else if (cmd == IG_CMD_DIAG) {
      setMode(MODE_DIAG);
    } else if (cmd == IG_CMD_DRAWER) {
      if (uiDrawerIsOpen()) { uiDrawerClose(); restoreScreen(); }
      else uiDrawerOpen();
    } else if (cmd == IG_CMD_SETTINGS) {
      sfNavToastClear();
      g_navToastVisible = false;
      cancelDirectNavOverlay();
      closeCurrentSpriteMode();
      uiSettingsOpen();
      inSettings = true;
    } else if (cmd == IG_CMD_DND) {
      v4SetDndManual(arg < 0 ? !v4IsDndActive() : (arg != 0));
    } else if (cmd == IG_CMD_LOCK) {
      v4SetChildLock(arg < 0 ? !v4IsChildLocked() : (arg != 0));
    } else if (cmd == IG_CMD_RED) {
      v4SetRedManual(arg < 0 ? !v4IsRedNightActive() : (arg != 0));
      g_nightRedActive = v4IsRedNightActive();
      restoreScreen();
    } else if (cmd == IG_CMD_TGBACKUP) {
      telegramRequestBackup();
      setFooter("Бэкап отправляется в Telegram...", false);
    } else if (cmd == IG_CMD_AWAY) {
      bool target = (arg < 0) ? !extraIsAway() : (arg != 0);
      extraSetAway(target, true);
    } else if (cmd == IG_CMD_MORNING) {
      if (extraIsAway()) extraSetAway(false, false);
      closeCurrentSpriteMode();
      uiMorningOpen(wx);
      morningShown = true;
      morningAutoCloseAt = now + 90000UL;
      lastTouch = now;
    } else if (cmd == IG_CMD_TIMER) {
      if (arg <= 0) timerStop();
      else timerStart((uint32_t)arg, "Кухонный таймер");
    } else if (cmd == IG_CMD_WXTHEME) {
      if (arg < 0 || arg >= WEATHER_THEME_COUNT) g_weatherTheme = (g_weatherTheme + 1) % WEATHER_THEME_COUNT;
      else g_weatherTheme = (uint8_t)arg;
      settingsRequestSave();
      if (mode == MODE_MAIN) restoreScreen();
    } else if (cmd == IG_CMD_UITHEME) {
      if (arg < 0 || arg >= UI_THEME_COUNT) g_uiTheme = (g_uiTheme + 1) % UI_THEME_COUNT;
      else g_uiTheme = (uint8_t)arg;
      settingsRequestSave();
      if (!inSettings && !alertShown && !morningShown && !uiDrawerIsOpen()) restoreScreen();
    } else if (cmd == IG_CMD_CLKLAY) {
      if (arg < 0 || arg >= CLOCK_LAYOUT_COUNT) g_clockLayout = (g_clockLayout + 1) % CLOCK_LAYOUT_COUNT;
      else g_clockLayout = (uint8_t)arg;
      settingsRequestSave();
      if (mode == MODE_CLOCK) restoreScreen();
    } else if (cmd == IG_CMD_FIREWORKS) {
      if (extraIsAway()) extraSetAway(false, false);
      if (morningShown) { morningShown = false; uiV3CloseAll(); }
      if (uiDrawerIsOpen()) uiDrawerClose();
      closeCurrentSpriteMode();
      V4Flags fl; v4FlagsGet(fl);
      uint32_t durMs = (arg >= 5 && arg <= 600) ? ((uint32_t)arg * 1000UL) : ((uint32_t)fl.fwDurSec * 1000UL);
      brightnessSetPercent(g_set.brDay);
      uiFireworksOpen(durMs);
      lastTouch = now;
    } else if (cmd == IG_CMD_SPEAK) {
      tm st{}; bool hasT = localTimeNow(&st);
      WxThemeExtra sex; buildMainSensors(sex);
      bool isEv = (arg == 1) || (arg == 0 && hasT && st.tm_hour >= 18);
      v4SpeakBriefing(wx, hasT ? &st : nullptr, isEv,
                      sex.outTFromSensor, sex.outT,
                      sex.homeHas, sex.homeT, sex.homeH, true);
    } else if (cmd == IG_CMD_IOS_STYLE) {
      uint8_t st = (arg < 0 || arg > 2) ? (uint8_t)((v4IosGetStyle() + 1) % 3) : (uint8_t)arg;
      v4IosSetStyle(st);
      if (g_weatherTheme != 5) { g_weatherTheme = 5; settingsRequestSave(); }
      if (mode != MODE_MAIN) setMode(MODE_MAIN);
      else uiWxThemeInvalidate();
    } else if (cmd == IG_CMD_IOS_NIGHT) {
      bool target = (arg < 0) ? !v4IsIosNightActive() : (arg != 0);
      v4IosNightSetManual(target);
      if (target) brightnessSetPercent(g_set.brNight);
      else        brightnessAuto(false);
      uiWxThemeInvalidate();
      restoreScreen();
    } else if (cmd == IG_CMD_REBOOT) {
      setFooter("Перезагрузка по команде...", false);
      delay(700);
      ESP.restart();
    }
  }

  // ---------- баннер от Telegram: нажали кнопку в боте ----------
  static uint32_t bannerUntil = 0;
  {
    char tb[48];
    if (telegramTakeBanner(tb, sizeof(tb))) {
      uiBanner(tb);
      bannerUntil = millis() + 3000;
    } else if (bannerUntil && (int32_t)(millis() - bannerUntil) >= 0) {
      bannerUntil = 0;
      restoreScreen();
      lastTouch = millis();
    }
  }

  // ---------- раз в секунду: Wi-Fi watchdog, день/ночь (плавно), будильник, таймер, озвучка ----------
  static uint32_t lastSecond = 0;
  static int lastNight = -1;
  if (now - lastSecond >= 1000) {
    lastSecond = now;

    // Неблокирующий сторож Wi-Fi: самовосстановление после перезагрузки роутера и обновление IP/mDNS
    {
      static bool      wifiInit    = false;
      static bool      wifiWasConn = true;
      static uint32_t  wifiLostAt  = 0;
      static uint32_t  wifiRetryAt = 0;
      static IPAddress wifiLastIp;
      if (WiFi.status() == WL_CONNECTED) {
        IPAddress curIp = WiFi.localIP();
        if (!wifiInit) {
          wifiInit = true;
          wifiWasConn = true;
          wifiLastIp = curIp;
        } else if (!wifiWasConn || curIp != wifiLastIp) {
          wifiWasConn = true;
          wifiLastIp = curIp;
          applyWifiRadioPolicy();
          String ipS = curIp.toString();
          uiSetIp(ipS.c_str());
          MDNS.end();
          if (MDNS.begin("skycast")) MDNS.addService("http", "tcp", 80);
          Serial.printf("WiFi: связь восстановлена, IP %s (%d дБм)\n", ipS.c_str(), WiFi.RSSI());
          v4Log("WIFI", "На связи: %s (%d дБм)", ipS.c_str(), WiFi.RSSI());
        }
      } else {
        if (!wifiInit || wifiWasConn) {
          wifiInit = true;
          wifiWasConn = false;
          wifiLostAt = now;
          wifiRetryAt = now;
          Serial.println("WiFi: связь потеряна, жду автопереподключения...");
          v4Log("WIFI", "Связь потеряна — автопереподключение");
        } else if ((uint32_t)(now - wifiRetryAt) >= 30000UL) {
          wifiRetryAt = now;
          if ((uint32_t)(now - wifiLostAt) >= 90000UL) {
            Serial.println("WiFi: перезапуск STA (WiFi.begin)...");
            WiFi.disconnect(false);
            if (!g_net.dhcp && g_net.ip[0]) netApplyConfig();
            const char* wp = g_set.wifiPass[0] ? g_set.wifiPass : nullptr;
            WiFi.begin(g_set.wifiSsid, wp);
          } else {
            Serial.println("WiFi: WiFi.reconnect()...");
            WiFi.reconnect();
          }
        }
      }
    }

    integrationsUpdateSnapshot();
    int n = nightNow() ? 1 : 0;
    if (n != lastNight) {
      bool first = (lastNight < 0);
      lastNight = n;
      brightnessAuto(!first);  // плавное затухание/розжиг при смене день <-> ночь
      if (!first && g_set.clockAtNight && !alarmIsActive()) setMode(n ? MODE_CLOCK : MODE_MAIN);
    }

    tm t;
    bool haveT = localTimeNow(&t);
    if (haveT) {
      alarmTick(t);
      chimeTick(t);
    }
    extraTick(wx, haveT ? &t : nullptr);
    {
      WxThemeExtra v4ex; buildMainSensors(v4ex);
      AirData v4air; extraGetAir(v4air);
      float effOut = v4ex.outTFromSensor ? v4ex.outT : (wx.hasCur ? wx.cur.temp : NAN);
      float effHome = v4ex.homeHas ? v4ex.homeT : NAN;
      int effP = v4ex.outPFromSensor ? (int)lroundf(v4ex.outPMmHg) : (wx.hasCur ? wx.cur.pressureMmHg : 0);
      v4Tick(wx, haveT ? &t : nullptr, effOut, effHome, effP, v4air.presDelta3h);
    }
    bool isEvBrief = false;
    if (extraTakeScheduledBriefing(isEvBrief)) {
      telegramSend(extraBriefingTextRu(wx, isEvBrief));
    }
    bool isEvVoice = false;
    if (v4TakeVoiceBriefingDue(isEvVoice)) {
      WxThemeExtra vex; buildMainSensors(vex);
      v4SpeakBriefing(wx, haveT ? &t : nullptr, isEvVoice,
                      vex.outTFromSensor, vex.outT,
                      vex.homeHas, vex.homeT, vex.homeH, false);
    }
    // Автозапуск праздничного фейерверка ровно в 00:00 (или в начале окна времени праздника)
    {
      static int8_t prevFwEligible = -1;
      int8_t curFwEl = (haveT && v4HolidayAutoEligible()) ? 1 : 0;
      if (prevFwEligible == 0 && curFwEl == 1 && !alarmIsActive() && !alertShown && !uiFireworksActive()) {
        V4Flags fl; v4FlagsGet(fl);
        if (extraIsAway()) extraSetAway(false, false);
        closeCurrentSpriteMode();
        brightnessSetPercent(g_set.brDay);
        uiFireworksOpen((uint32_t)fl.fwDurSec * 1000UL);
        lastTouch = now;
      }
      prevFwEligible = curFwEl;
    }
    timerTick();

    // Значок активного таймера или отложенного будильника в подвале главного экрана
    uint32_t rem = 0, tot = 0;
    int snSec = 0;
    if (timerIsRunning(rem, tot)) {
      char b[24];
      snprintf(b, sizeof(b), "T %02lu:%02lu", (unsigned long)(rem / 60), (unsigned long)(rem % 60));
      uiSetTimerBadge(b);
    } else if (alarmIsSnoozed(snSec)) {
      char b[24];
      snprintf(b, sizeof(b), "Snooze %02d:%02d", snSec / 60, snSec % 60);
      uiSetTimerBadge(b);
    } else {
      uiSetTimerBadge("");
    }
  }

  // ---------- сработавший будильник (кнопки Отложить 5/10 мин и ВЫКЛ) ----------
  static bool alarmShown = false;
  bool alarmNow = alarmIsActive();
  if (alarmNow != alarmShown) {
    alarmShown = alarmNow;
    if (alarmNow) {
      int h, m;
      alarmInfo(h, m);
      uiAlarmShow(h, m);
      brightnessSetPercent(g_set.brDay);
      telegramNotifyAlarm(h, m);
      lastTouch = now;
    } else {
      brightnessAuto(false);
      int snTmp = 0;
      if (!alarmIsSnoozed(snTmp) && extraMorningAfterAlarm()) {
        closeCurrentSpriteMode();
        uiMorningOpen(wx);
        morningShown = true;
        morningAutoCloseAt = now + 90000UL;
      } else {
        restoreScreen();
      }
      if (!alarmIsSnoozed(snTmp) && v4VoiceAfterAlarmEnabled()) {
        tm st{}; bool hasT = localTimeNow(&st);
        WxThemeExtra vex; buildMainSensors(vex);
        v4SpeakBriefing(wx, hasT ? &st : nullptr, false,
                        vex.outTFromSensor, vex.outT,
                        vex.homeHas, vex.homeT, vex.homeH, false);
      }
      lastTouch = millis();
    }
  }
  if (alarmNow) {
    int32_t ax, ay;
    if (gfx.getTouch(&ax, &ay) && (uint32_t)(now - lastTouch) > 700UL) {
      lastTouch = now;
      int res = uiAlarmTouch(ax, ay);
      if (res == 5 || res == 10) {
        alarmSnooze(res);
      } else {
        alarmStop();
      }
    }
    delay(2);
    return;
  }

  // ---------- результат фонового обновления погоды (не блокирует loop!) ----------
  {
    bool ok = false;
    String err;
    if (netWorkerTakeWeather(wx, ok, err)) {
      Serial.printf("Погода [%s]: %s%s%s, дней %d\n",
                    weatherLastSourceName(),
                    ok ? "ok" : "ошибка",
                    err.length() ? " - " : "",
                    err.length() ? err.c_str() : "",
                    wx.dayCount);
      if (ok) {
        v4Log("WX", "Обновлено [%s]: %.1f°C, дней %d", weatherLastSourceName(), wx.hasCur ? (double)wx.cur.temp : 0.0, wx.dayCount);
        if (wx.hasCur) {
          integrationsSetWeather(wx.cur.temp, (float)wx.cur.humidity, wx.cur.pressureMmHg * 1.33322f, wx.cur.wind);
          integrationsSetWeatherEx(wx.cur.feels, wx.cur.clouds, wx.cur.windDeg,
                                   wx.dayCount ? wx.days[0].tmin : 0.0f,
                                   wx.dayCount ? wx.days[0].tmax : 0.0f,
                                   (long)wx.cur.sunrise, (long)wx.cur.sunset,
                                   wx.cur.desc, wx.cur.icon);
          uiClockProPushPressure(wx.cur.pressureMmHg);
          uiWxThemePushPressure(wx.cur.pressureMmHg);
          uiStyleSetWeatherIcon(wx.cur.icon);
          extraOnWeather(wx.cur.temp, wx.cur.pressureMmHg, nullptr, 0);
        }
        telegramSetWeather(wx);
        if (mode == MODE_MAIN) {
          if (g_weatherTheme > 0) uiWxThemeInvalidate();
          else uiDrawWeather(wx);
        }
        else if (mode == MODE_CLOCK) uiClockSetWeather(wx);
        else if (mode == MODE_CLOCK_WX) uiClockWxInvalidate();
        else if (mode == MODE_CLOCK_PRO) uiClockProInvalidate();
        else if (mode == MODE_HOURLY) uiHourlyInvalidate();
        else if (mode == MODE_INFO) { uiInfoSetWeather(wx); uiInfoOpen(); }

        tm t;
        time_t u = wx.updated;
        localtime_r(&u, &t);
        char msg[96];
        snprintf(msg, sizeof(msg), "Обновлено %02d:%02d", t.tm_hour, t.tm_min);
        setFooter(msg, false);
      } else {
        char msg[96];
        snprintf(msg, sizeof(msg), "Погода: %s", err.length() ? err.c_str() : "нет связи");
        setFooter(msg, true);
      }
    }

    // ---------- фоновая 16-часовая история давления для тренда и барографов ----------
    float pHist[16];
    int pCnt = 0;
    if (netWorkerTakePressureHist(pHist, 16, pCnt) && pCnt >= 3) {
      uiWxThemeSeedPressure(pHist, pCnt);
      uiInfoSeedPressure(pHist, pCnt);
      extraOnWeather(NAN, 0, pHist, pCnt);
      for (int i = pCnt - 1; i >= 0; i--) {
        uiClockProPushPressure((int)lroundf(pHist[i]));
      }
      if (mode == MODE_MAIN && g_weatherTheme > 0) uiWxThemeInvalidate();
      else if (mode == MODE_CLOCK_PRO) uiClockProInvalidate();
      else if (mode == MODE_INFO) uiInfoOpen();
    }
  }

  // Диагностика набора иконок (один раз)
  static bool animMsg = false;
  if (!animMsg) {
    animMsg = true;
    Serial.printf("\nИконки: %s\n", uiAnimReady() ? "набор загружен" : "НАБОРА НЕТ - статичные");
    if (!uiAnimReady()) setFooter("Набор иконок не загружен - статика", true);
  }

  // Срок годности погоды (3 часа)
  static uint32_t weatherExpire = 0;
  if (weatherExpire == 0 && wx.updated) weatherExpire = millis();
  if (wx.updated && (uint32_t)(now - weatherExpire) >= 3UL * 3600UL * 1000UL) {
    if (wx.hasCur) {
      wx.hasCur = false;
      Serial.println("Погода устарела (>3 ч)");
      restoreScreen();
    }
    weatherExpire = now;
  }
  if (wx.updated == 0) weatherExpire = now;

  // ---------- Умная ночная шторка iOS StandBy Ночь + авто-затухание после 30 с пробуждения ----------
  static bool s_iosNightShown = false;
  static bool s_iosWasAwake   = false;
  {
    bool curAwake = v4NightIsAwake();
    if (s_iosWasAwake && !curAwake) {
      brightnessAuto(true); // плавно возвращаем ночную яркость через 30 с после касания
    }
    s_iosWasAwake = curAwake;
  }
  const bool wantIosNight = v4IsIosNightActive() && !extraIsAway() && mode != MODE_LAMP;
  if (wantIosNight != s_iosNightShown) {
    s_iosNightShown = wantIosNight;
    if (wantIosNight) {
      closeCurrentSpriteMode();
      brightnessAuto(true);
      uiWxThemeInvalidate();
    } else {
      restoreScreen();
    }
  }

  // ---------- отрисовка активного экрана ----------
  // Пока палец скользит по экрану (до срабатывания жеста), не тормозим опрос GT911 тяжёлой анимацией
  const bool trackingGesture = (g_tg.active && !g_tg.consumed);
  if (!trackingGesture) {
    if (s_iosNightShown) {
      tm t;
      bool haveT = localTimeNow(&t);
      static WxThemeExtra nightEx;
      static uint32_t lastNightExMs = 0;
      if (lastNightExMs == 0 || (uint32_t)(now - lastNightExMs) >= 1000UL) {
        lastNightExMs = now;
        buildMainSensors(nightEx);
      }
      uiWxThemeRenderIosNight(haveT ? &t : nullptr, wx, nightEx);
    } else if (mode == MODE_HOME) {
      uiHomeTick(nullptr);
    } else if (mode == MODE_SMART) {
      uiSmartTick();
    } else if (mode == MODE_ROOMS) {
      uiRoomsTick();
    } else if (mode == MODE_HOURLY) {
      tm t;
      bool haveT = localTimeNow(&t);
      static WxThemeExtra hrMs;
      static uint32_t hrMsAt = 0;
      if (hrMsAt == 0 || (uint32_t)(now - hrMsAt) >= 1000UL) { hrMsAt = now; buildMainSensors(hrMs); }
      float effT = hrMs.outTFromSensor ? hrMs.outT : (wx.hasCur ? wx.cur.temp : NAN);
      int   effH = hrMs.outHFromSensor ? (int)lroundf(hrMs.outH) : (wx.hasCur ? wx.cur.humidity : 0);
      uiHourlyTick(haveT ? &t : nullptr, wx, effT, effH);
    } else if (mode == MODE_CALENDAR) {
      uiCalendarTick();
    } else if (mode == MODE_ALARMS) {
      uiAlarmsTick();
    } else if (mode == MODE_MEDIA) {
      uiMediaTick();
    } else if (mode == MODE_PHOTO) {
      tm t;
      bool haveT = localTimeNow(&t);
      static WxThemeExtra phMs;
      static uint32_t phMsAt = 0;
      if (phMsAt == 0 || (uint32_t)(now - phMsAt) >= 1000UL) { phMsAt = now; buildMainSensors(phMs); }
      bool hasT = phMs.outTFromSensor || wx.hasCur;
      float effT = phMs.outTFromSensor ? phMs.outT : wx.cur.temp;
      uiPhotoTick(haveT ? &t : nullptr, hasT, effT);
    } else if (mode == MODE_NOTES) {
      uiNotesTick();
    } else if (mode == MODE_AIR) {
      uiAirTick(wx);
    } else if (mode == MODE_CAM) {
      uiCamTick();
    } else if (mode == MODE_LAMP) {
      uiLampTick();
    } else if (mode == MODE_NET) {
      uiNetTick();
    } else if (mode == MODE_RADAR) {
      uiRadarTick(wx);
    } else if (mode == MODE_PLAN) {
      uiPlanTick();
    } else if (mode == MODE_HABITS) {
      uiHabitsTick();
    } else if (mode == MODE_FINANCE) {
      uiFinanceTick();
    } else if (mode == MODE_QR) {
      uiQrTick();
    } else if (mode == MODE_DOODLE) {
      uiDoodleTick();
    } else if (mode == MODE_FOCUS) {
      uiFocusTick();
    } else if (mode == MODE_SHOP) {
      uiShopTick();
    } else if (mode == MODE_FAMILY) {
      uiFamilyTick();
    } else if (mode == MODE_ENERGY) {
      uiEnergyTick();
    } else if (mode == MODE_SCHEDULE) {
      uiScheduleTick();
    } else if (mode == MODE_CLIMATE) {
      uiClimateTick();
    } else if (mode == MODE_WORLD) {
      uiWorldTick();
    } else if (mode == MODE_DIAG) {
      uiDiagTick();
    } else if (mode == MODE_CLOCK) {
      tm t;
      uiClockTick(localTimeNow(&t) ? &t : nullptr);
    } else if (mode == MODE_CLOCK_WX) {
      tm t;
      bool haveTime = localTimeNow(&t);
      static WxThemeExtra cwxMs;
      static uint32_t cwxMsAt = 0;
      if (cwxMsAt == 0 || (uint32_t)(now - cwxMsAt) >= 1000UL) {
        cwxMsAt = now;
        buildMainSensors(cwxMs);
      }

      ClockWxExtra extra;
      extra.hasHome    = cwxMs.homeHas;
      extra.homeTemp   = cwxMs.homeT;
      extra.homeHum    = (cwxMs.homeHas && isfinite(cwxMs.homeH)) ? (int)lroundf(cwxMs.homeH) : 0;
      extra.hasOut     = cwxMs.outTFromSensor;
      extra.outTemp    = cwxMs.outT;
      extra.hasOutHum  = cwxMs.outHFromSensor;
      extra.outHum     = cwxMs.outHFromSensor ? (int)lroundf(cwxMs.outH) : 0;
      extra.hasOutPres = cwxMs.outPFromSensor;
      extra.outPresMm  = cwxMs.outPFromSensor ? (int)lroundf(cwxMs.outPMmHg) : 0;
      uiClockWxTick(haveTime ? &t : nullptr, wx, extra);
    } else if (mode == MODE_CLOCK_PRO) {
      tm t;
      bool haveTime = localTimeNow(&t);
      static WxThemeExtra cproMs;
      static uint32_t cproMsAt = 0;
      if (cproMsAt == 0 || (uint32_t)(now - cproMsAt) >= 1000UL) {
        cproMsAt = now;
        buildMainSensors(cproMs);
      }

      ClockProExtra extra;
      extra.hasHome    = cproMs.homeHas;
      extra.homeTemp   = cproMs.homeT;
      extra.homeHum    = (cproMs.homeHas && isfinite(cproMs.homeH)) ? (int)lroundf(cproMs.homeH) : 0;
      extra.hasOut     = cproMs.outTFromSensor;
      extra.outTemp    = cproMs.outT;
      extra.hasOutHum  = cproMs.outHFromSensor;
      extra.outHum     = cproMs.outHFromSensor ? (int)lroundf(cproMs.outH) : 0;
      extra.hasOutPres = cproMs.outPFromSensor;
      extra.outPresMm  = cproMs.outPFromSensor ? (int)lroundf(cproMs.outPMmHg) : 0;
      if (cproMs.outPFromSensor) uiClockProPushPressure(extra.outPresMm);

      snprintf(extra.ipStr, sizeof(extra.ipStr), "%s", WiFi.localIP().toString().c_str());
      if (haveTime) {
        const time_t refNew = 947182440;
        const double synodic = 29.530588853;
        double days = (double)(time(nullptr) - refNew) / 86400.0;
        double phase = fmod(days / synodic, 1.0);
        if (phase < 0) phase += 1.0;
        int cnt = moonCount();
        extra.moonPhaseIdx = cnt > 0 ? (int)lround((phase + 0.5) * (double)cnt) % cnt : 0;
        double illum = (1.0 - cos(2.0 * M_PI * phase)) / 2.0;
        extra.moonPct = (int)(illum * 100.0 + 0.5);
      }
      uiClockProTick(haveTime ? &t : nullptr, wx, extra);
    } else if (mode == MODE_BUS) {
      transportTick(now, true);
    } else if (mode == MODE_INFO) {
      tm t;
      uiInfoTick(localTimeNow(&t) ? &t : nullptr);
      uiInfoAnimTick();
    } else {
      if (g_lastMainTheme != g_weatherTheme) {
        g_lastMainTheme = g_weatherTheme;
        restoreScreen();
      }
      if (g_weatherTheme > 0) {
        tm t;
        bool haveT = localTimeNow(&t);
        static WxThemeExtra cachedEx;
        static uint32_t lastExMs = 0;
        if (lastExMs == 0 || (uint32_t)(now - lastExMs) >= 1000UL) {
          lastExMs = now;
          buildMainSensors(cachedEx);
        }
        uint32_t rem = 0, tot = 0; int snSec = 0;
        static char noteBuf[96];
        if (timerIsRunning(rem, tot)) {
          snprintf(noteBuf, sizeof(noteBuf), "T %02lu:%02lu", (unsigned long)(rem / 60), (unsigned long)(rem % 60));
          cachedEx.footerNote = noteBuf; cachedEx.footerErr = false;
        } else if (alarmIsSnoozed(snSec)) {
          snprintf(noteBuf, sizeof(noteBuf), "Snooze %02d:%02d", snSec / 60, snSec % 60);
          cachedEx.footerNote = noteBuf; cachedEx.footerErr = false;
        } else {
          cachedEx.footerNote = footerMsg; cachedEx.footerErr = footerErr;
        }
        uiWxThemeTick(haveT ? &t : nullptr, wx, cachedEx);
      } else {
        static uint32_t lastClock = 0;
        if (mode == MODE_MAIN) { uiTickIconAnim(); uiTickForecastAnim(); }
        if (now - lastClock >= 200) {
          lastClock = now;
          tm t;
          uiTickClock(localTimeNow(&t) ? &t : nullptr);
        }
        static uint32_t lastTemp = 0;
        if (now - lastTemp >= 1000) {
          lastTemp = now;
          syncMainValues(true);
        }
      }
    }
    tickNavToastOverlay();
  }

  // ---------- автокарусель экранов (если включена и 60 с не было касаний) ----------
  if (g_autoCarouselSec >= 15 && !g_tg.active && !alarmIsActive() && !extraIsAway() &&
      mode != MODE_LAMP && mode != MODE_DOODLE && mode != MODE_CAM) {
    if (g_lastAutoStepMs == 0) g_lastAutoStepMs = now;
    if ((uint32_t)(now - g_lastUserTouchMs) >= 60000UL &&
        (uint32_t)(now - g_lastAutoStepMs) >= (uint32_t)g_autoCarouselSec * 1000UL) {
      g_lastAutoStepMs = now;
      stepCarousel(1, true);
    }
  }

  // ---------- удалённый тачскрин из браузера (POST /api/touch) ----------
  {
    int rx = 0, ry = 0;
    if (integrationsTakeTouch(rx, ry)) {
      g_lastUserTouchMs = now;
      if (extraIsAway()) {
        extraSetAway(false, true);
      } else if (s_iosNightShown) {
        v4NightWakeTrigger(30000UL);
        brightnessSetPercent(min((int)g_set.brDay, 65));
        s_iosNightShown = false;
        restoreScreen();
      } else {
        if (v4NightIsAwake()) v4NightWakeTrigger(30000UL);
        if (mode == MODE_DOODLE && ry >= 70) {
          uiDoodleDrag(rx, ry, true);
        } else {
          handleTap(rx, ry);
        }
      }
      lastTouch = now;
    }
  }

  // ---------- тачскрин: свайпы экранов/тем/яркости по левому краю, долгое нажатие -> Настройки ----------
  int32_t tx, ty;
  const uint32_t tNow = millis();
  if (gfx.getTouch(&tx, &ty)) {
    if (tx >= 0 && tx < 800 && ty >= 0 && ty < 480) {
      g_lastUserTouchMs = tNow;
      // Пробуждение из режима «Никого нет дома» или «Ночная шторка iOS» первым касанием без ложного нажатия
      if (extraIsAway()) {
        extraSetAway(false, true);
        g_tg.active = true;
        g_tg.consumed = true;
        g_tg.lastSeenMs = tNow;
        lastTouch = tNow;
      } else if (s_iosNightShown) {
        v4NightWakeTrigger(30000UL);
        brightnessSetPercent(min((int)g_set.brDay, 65));
        s_iosNightShown = false;
        restoreScreen();
        g_tg.active = true;
        g_tg.consumed = true;
        g_tg.lastSeenMs = tNow;
        lastTouch = tNow;
      } else if (v4IsChildLocked()) {
        // Защита от детей: либо PIN-клавиатура, либо удержание 3 секунды для разблокировки
        if (!g_tg.active) {
          g_tg.active = true; g_tg.consumed = false; g_tg.downMs = tNow;
          if (v4HasChildPin()) {
            g_tg.consumed = true;
            closeCurrentSpriteMode();
            uiChildPinOpen();
          } else {
            uiChildLockBanner(1);
          }
        } else if (!g_tg.consumed && !v4HasChildPin()) {
          uint32_t held = (uint32_t)(tNow - g_tg.downMs);
          int pct = (int)(held * 100UL / 2800UL);
          if (pct >= 100) {
            g_tg.consumed = true;
            v4SetChildLock(false);
            restoreScreen();
            lastTouch = tNow;
          } else {
            static uint32_t lastBanMs = 0;
            if ((uint32_t)(tNow - lastBanMs) >= 180UL) {
              lastBanMs = tNow;
              uiChildLockBanner(pct);
            }
          }
        }
        g_tg.lastSeenMs = tNow;
      } else if (mode == MODE_DOODLE && ty >= 70) {
        // Режим доски рисования: плавное рисование пальцем без перехвата свайпом
        bool first = !g_tg.active;
        g_tg.active = true;
        g_tg.consumed = true;
        g_tg.lastSeenMs = tNow;
        uiDoodleDrag(tx, ty, first);
      } else if (!g_tg.active) {
        if (v4NightIsAwake()) v4NightWakeTrigger(30000UL);
        g_tg.active      = true;
        g_tg.consumed    = false;
        g_tg.brightDrag  = false;
        g_tg.brightStart = brightnessCurrentPercent();
        g_tg.brightLast  = g_tg.brightStart;
        g_tg.sx = g_tg.lx = tx;
        g_tg.sy = g_tg.ly = ty;
        g_tg.maxMove     = 0;
        g_tg.downMs      = tNow;
      } else {
        g_tg.lx = tx;
        g_tg.ly = ty;
        int32_t dx = tx - g_tg.sx;
        int32_t dy = ty - g_tg.sy;
        int32_t mv = abs(dx) > abs(dy) ? abs(dx) : abs(dy);
        if (mv > g_tg.maxMove) g_tg.maxMove = mv;

        // Регулировка яркости свайпом вверх/вниз по левому краю экрана (x < 75)
        if (!g_tg.consumed && g_tg.sx < 75 && abs(dy) >= 24 && abs(dy) > abs(dx)) {
          g_tg.brightDrag = true;
          int newBr = constrain(g_tg.brightStart - (int)(dy / 3), 5, 100);
          if (abs(newBr - g_tg.brightLast) >= 3) {
            g_tg.brightLast = newBr;
            brightnessSetPercent(newBr);
            char bb[28]; snprintf(bb, sizeof(bb), "Яркость: %d%%", newBr);
            sfNavToastShow(bb, (newBr - 1) / 10, 10, 0xFDE4, 1400UL);
            g_navToastVisible = true;
            if (!isSpriteScreen()) g_navPendingDirect = true;
            else if (mode == MODE_MAIN && g_weatherTheme > 0) uiWxThemeInvalidate();
          }
        } else if (!g_tg.consumed && !g_tg.brightDrag && (uint32_t)(tNow - lastTouch) > 220UL) {
          if (g_tg.sy < 54 && dy >= 55 && abs(dy) > abs(dx)) {
            g_tg.consumed = true;
            lastTouch     = tNow;
            uiDrawerOpen();
          } else if (abs(dx) >= 60 && abs(dx) * 4 >= abs(dy) * 5) {
            g_tg.consumed = true;
            lastTouch     = tNow;
            stepCarousel(dx < 0 ? 1 : -1, true);
          } else if (mode == MODE_MAIN && abs(dy) >= 65 && abs(dy) * 4 >= abs(dx) * 5) {
            g_tg.consumed = true;
            lastTouch     = tNow;
            stepWeatherTheme(dy < 0 ? 1 : -1);
          } else if ((uint32_t)(tNow - g_tg.downMs) >= 850UL && g_tg.maxMove < 28 &&
                     mode != MODE_HOME && mode != MODE_SMART && mode != MODE_ALARMS && mode != MODE_MEDIA) {
            g_tg.consumed = true;
            g_tg.active   = false;
            lastTouch     = tNow;
            sfNavToastClear();
            g_navToastVisible = false;
            cancelDirectNavOverlay();
            closeCurrentSpriteMode();
            uiSettingsOpen();
            inSettings = true;
          }
        }
      }
      g_tg.lastSeenMs = tNow;
    }
  } else if (g_tg.active && (uint32_t)(tNow - g_tg.lastSeenMs) >= 95UL) {
    g_tg.active = false;
    if (v4IsChildLocked()) {
      if (!g_tg.consumed) restoreScreen();
      g_tg.consumed = false;
    } else if (g_tg.brightDrag) {
      g_tg.brightDrag = false;
      lastTouch = tNow;
      if (nightNow()) g_set.brNight = (uint8_t)g_tg.brightLast;
      else            g_set.brDay   = (uint8_t)g_tg.brightLast;
      settingsRequestSave();
    } else if (!g_tg.consumed && (uint32_t)(tNow - lastTouch) > 240UL) {
      int32_t dx = g_tg.lx - g_tg.sx;
      int32_t dy = g_tg.ly - g_tg.sy;
      if (abs(dx) >= 55 && abs(dx) * 4 >= abs(dy) * 5) {
        lastTouch = tNow;
        stepCarousel(dx < 0 ? 1 : -1, true);
      } else if (mode == MODE_MAIN && abs(dy) >= 60 && abs(dy) * 4 >= abs(dx) * 5) {
        lastTouch = tNow;
        stepWeatherTheme(dy < 0 ? 1 : -1);
      } else if (g_tg.maxMove < 42) {
        lastTouch = tNow;
        handleTap(g_tg.sx, g_tg.sy);
      }
    }
    g_tg.consumed = false;
  }

  delay(2);
}
