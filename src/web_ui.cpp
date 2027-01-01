#include "web_ui.h"
#include "web_psram.h"
#include "dashboard.h"
#include "web_brand.h"
#include "api_state.h"
#include <LittleFS.h>
#include "logo_png.h"
#include <math.h>
#include <WiFi.h>
#include <DNSServer.h>
#include <ESPAsyncWebServer.h>
#include "settings.h"
#include "icons.h"
#include "sensors.h"
#include "integrations.h"
#include "ota.h"
#include "telegram.h"
#include "wsensors.h"
#include "transport.h"
#include "smart_home.h"
#include "extra_data.h"
#include "v4_data.h"
#include "backup.h"
#include "ui_home.h"
#include "lgfx_crowpanel.h"
#include <esp_heap_caps.h>
#include <memory>

static AsyncWebServer server(80);
static DNSServer dnsServer;
static bool portalActive = false;
static bool serverStarted = false;
static const char* AP_SSID = "CrowPanel-Weather";

struct ScannedNet {
  char ssid[33];
  int  rssi;
  bool open;
};
static ScannedNet s_scanNets[15];
static int        s_scanCount = 0;

static void cacheWifiScanBeforeAp() {
  s_scanCount = 0;
  WiFi.mode(WIFI_STA);
  WiFi.disconnect(false);
  delay(80);
  int n = WiFi.scanNetworks(false, false);
  if (n <= 0) {
    WiFi.scanDelete();
    return;
  }
  for (int i = 0; i < n; i++) {
    String ss = WiFi.SSID(i);
    if (!ss.length()) continue;
    int rssi = WiFi.RSSI(i);
    bool isOpen = (WiFi.encryptionType(i) == WIFI_AUTH_OPEN);
    int dup = -1;
    for (int j = 0; j < s_scanCount; j++) {
      if (strcmp(s_scanNets[j].ssid, ss.c_str()) == 0) { dup = j; break; }
    }
    if (dup >= 0) {
      if (rssi > s_scanNets[dup].rssi) {
        s_scanNets[dup].rssi = rssi;
        s_scanNets[dup].open = isOpen;
      }
      continue;
    }
    if (s_scanCount < 15) {
      strlcpy(s_scanNets[s_scanCount].ssid, ss.c_str(), sizeof(s_scanNets[0].ssid));
      s_scanNets[s_scanCount].rssi = rssi;
      s_scanNets[s_scanCount].open = isOpen;
      s_scanCount++;
    }
  }
  WiFi.scanDelete();
  for (int i = 0; i < s_scanCount; i++) {
    for (int j = i + 1; j < s_scanCount; j++) {
      if (s_scanNets[j].rssi > s_scanNets[i].rssi) {
        ScannedNet tmp = s_scanNets[i];
        s_scanNets[i] = s_scanNets[j];
        s_scanNets[j] = tmp;
      }
    }
  }
  Serial.printf("WiFi scan (portal): найдено %d сетей\n", s_scanCount);
}

// ---------- вспомогательное ----------
static String esc(const String& s) {
  String o;
  o.reserve(s.length() + 8);
  for (size_t i = 0; i < s.length(); i++) {
    char c = s[i];
    if (c == '&') o += "&amp;";
    else if (c == '<') o += "&lt;";
    else if (c == '>') o += "&gt;";
    else if (c == '"') o += "&quot;";
    else if (c == '\'') o += "&#39;";
    else o += c;
  }
  return o;
}

static String chk(bool b) { return b ? " checked" : ""; }

static String numField(const char* name, int v, int lo, int hi) {
  return String("<input type='number' name='") + name + "' value='" + v + "' min='" + lo + "' max='" + hi + "'>";
}

static String floatField(const char* name, float v, float lo, float hi) {
  char b[16];
  snprintf(b, sizeof(b), "%.1f", v);
  return String("<input type='number' step='0.1' name='") + name + "' value='" + b + "' min='" + (int)lo + "' max='" + (int)hi + "'>";
}

static String timeField(const char* name, int hour, int minute) {
  char b[8];
  snprintf(b, sizeof(b), "%02d:%02d", hour, minute);
  return String("<input type='time' name='") + name + "' value='" + b + "'>";
}

static String row(const char* label, const String& input) {
  return String("<label><span>") + label + "</span>" + input + "</label>";
}

static bool parseHM(const String& v, int& h, int& m) {
  int c = v.indexOf(':');
  if (c < 1) return false;
  h = v.substring(0, c).toInt();
  m = v.substring(c + 1).toInt();
  return h >= 0 && h <= 23 && m >= 0 && m <= 59;
}

static void restartSoon(uint32_t ms) {
  xTaskCreate([](void* p) {
    vTaskDelay(pdMS_TO_TICKS((uint32_t)(uintptr_t)p));
    // Гарантируем завершение записи NVS на основном ядре до перезагрузки
    uint32_t t0 = millis();
    while (settingsHasPendingSave() && (uint32_t)(millis() - t0) < 3000UL) {
      vTaskDelay(pdMS_TO_TICKS(25));
    }
    vTaskDelay(pdMS_TO_TICKS(150));
    ESP.restart();
  }, "restart", 2048, (void*)(uintptr_t)ms, 1, nullptr);
}

// ---------- компактная страница первоначальной настройки Wi-Fi (Captive Portal) ----------
static PsramHtml buildPortalPage(const String& errMsg) {
  const Settings& s = g_set;
  String curSsid = (strcmp(s.wifiSsid, "your-wifi") == 0) ? String("") : String(s.wifiSsid);

  PsramHtml h;
  h.reserve(10240);
  h += F("<!DOCTYPE html><html lang='ru'><head><meta charset='utf-8'>"
         "<meta name='viewport' content='width=device-width,initial-scale=1'>"
         "<title>SKYCAST — Настройка Wi-Fi</title><style>"
         "body{font-family:system-ui,-apple-system,sans-serif;background:#090d18;color:#eef2ff;margin:0;padding:14px}"
         ".w{max-width:500px;margin:0 auto}h1{font-size:21px;margin:4px 0 6px;color:#38bdf8}"
         ".sub{color:#94a3b8;font-size:13.5px;margin:0 0 14px}"
         ".card{background:#121a2d;border:1px solid #263452;border-radius:14px;padding:14px;margin:12px 0}"
         ".t{color:#fcd05a;font-weight:700;font-size:14.5px;margin:0 0 10px}"
         "label.f{display:block;font-size:13px;color:#cbd5e1;margin:9px 0 4px}"
         "input[type=text],input[type=password],input[type=number],select{width:100%;box-sizing:border-box;background:#0a101f;color:#fff;border:1px solid #2d3e62;border-radius:9px;padding:10px;font-size:15px}"
         ".pw-row{display:flex;gap:8px}.pw-row input{flex:1}"
         ".pw-btn{width:auto;margin:0;padding:0 12px;border-radius:9px;border:1px solid #2d3e62;background:#1e293b;color:#e2e8f0;font-size:14px;cursor:pointer}"
         ".cb{display:flex;align-items:center;gap:10px;margin:10px 0 4px;font-size:14px;color:#cbd5e1}"
         ".cb input{width:20px;height:20px}"
         "button.primary{width:100%;padding:13px;border:0;border-radius:11px;background:#0ea5e9;color:#04111d;font-weight:700;font-size:16px;margin-top:14px;cursor:pointer}"
         ".nets{display:flex;flex-direction:column;gap:6px;max-height:220px;overflow-y:auto}"
         ".net{display:flex;justify-content:space-between;align-items:center;padding:9px 11px;border-radius:9px;background:#0a101f;border:1px solid #263452;color:#eef2ff;cursor:pointer;text-align:left;width:100%;font-size:14px}"
         ".net:hover{border-color:#38bdf8}.rssi{color:#94a3b8;font-size:12.5px;white-space:nowrap;margin-left:8px}"
         ".err{background:#5a1d1d;border:1px solid #f87171;border-radius:10px;padding:10px;margin:10px 0;font-size:14px}"
         "details summary{cursor:pointer;color:#7dd3fc;font-size:14px;font-weight:600;margin:4px 0}"
         ".hint{color:#94a3b8;font-size:12.5px;margin:8px 0 0;line-height:1.4}"
         "a{color:#38bdf8}"
         "</style></head><body><div class='w'>"
         "<h1>SKYCAST — Подключение Wi-Fi</h1>"
         "<p class='sub'>Выберите домашнюю сеть 2.4 ГГц и введите пароль. После сохранения станция перезагрузится и покажет свой IP на экране.</p>");
  if (errMsg.length()) h += "<div class='err'>" + esc(errMsg) + "</div>";

  if (s_scanCount > 0) {
    h += F("<div class='card'><div class='t'>Найденные сети Wi-Fi (2.4 ГГц)</div><div class='nets'>");
    for (int i = 0; i < s_scanCount; i++) {
      h += "<button type='button' class='net' onclick=\"pickNet(this)\" data-s='" + esc(s_scanNets[i].ssid) +
           "' data-o='" + String(s_scanNets[i].open ? "1" : "0") + "'><span>" +
           String(s_scanNets[i].open ? "🔓 " : "🔒 ") + esc(s_scanNets[i].ssid) +
           "</span><span class='rssi'>" + String(s_scanNets[i].rssi) + " дБм</span></button>";
    }
    h += F("</div></div>");
  }

  h += F("<form class='card' method='POST' action='/portal/save'>"
         "<div class='t'>Параметры подключения</div>"
         "<label class='f'>Имя сети Wi-Fi (SSID, 2.4 ГГц)</label>");
  h += "<input type='text' id='ssid' name='ssid' maxlength='32' required value='" + esc(curSsid) + "' placeholder='Название вашей сети Wi-Fi'>";
  h += F("<label class='f'>Пароль Wi-Fi</label>"
         "<div class='pw-row'><input type='password' id='pass' name='pass' maxlength='64' placeholder='Введите пароль сети'>"
         "<button type='button' class='pw-btn' onclick=\"var p=document.getElementById('pass');p.type=p.type==='password'?'text':'password'\">👁</button></div>"
         "<label class='cb'><input type='checkbox' id='passClear' name='passClear'><span>Открытая сеть (без пароля)</span></label>");

  h += F("<details style='margin-top:12px'><summary>Дополнительно: город, часовой пояс, статический IP</summary>"
         "<label class='f'>Город</label>");
  h += "<input type='text' name='city' maxlength='31' value='" + esc(s.city) + "'>";
  h += F("<label class='f'>Часовой пояс (часы от UTC, Москва = 3)</label>");
  h += "<input type='number' name='tz' min='-12' max='14' value='" + String(s.tzHours) + "'>";
  h += F("<label class='f'>Адрес в сети</label><select name='dhcp'>");
  h += String("<option value='1'") + (g_net.dhcp ? " selected" : "") + ">DHCP (автоматически)</option>";
  h += String("<option value='0'") + (g_net.dhcp ? "" : " selected") + ">Статический IP</option></select>";
  h += "<label class='f'>Статический IP</label><input type='text' name='ip' value='" + esc(g_net.ip) + "' placeholder='192.168.1.240'>";
  h += "<label class='f'>Шлюз (роутер)</label><input type='text' name='gw' value='" + esc(g_net.gw) + "' placeholder='192.168.1.1'>";
  h += "<label class='f'>Маска</label><input type='text' name='mask' value='" + esc(g_net.mask) + "' placeholder='255.255.255.0'>";
  h += "<label class='f'>DNS (если пусто — берётся шлюз / 8.8.8.8)</label><input type='text' name='dns' value='" + esc(g_net.dns) + "' placeholder='192.168.1.1'>";
  h += F("</details>"
         "<button type='submit' class='primary'>💾 Сохранить и подключиться</button>"
         "<p class='hint'>ESP32-S3 поддерживает сети <b>2.4 ГГц</b>. <a href='/settings'>Открыть все настройки</a></p>"
         "</form>"
         "<script>function pickNet(b){document.getElementById('ssid').value=b.getAttribute('data-s')||'';"
         "var o=b.getAttribute('data-o')==='1';document.getElementById('passClear').checked=o;"
         "if(!o)document.getElementById('pass').focus();}</script>"
         "</div></body></html>");
  return h;
}

// ---------- страница ----------
static PsramHtml buildPage(const String& notice) {
  const Settings& s = g_set;
  PsramHtml h;
  h.reserve(24576);
  h += F("<!DOCTYPE html><html lang='ru'><head><meta charset='utf-8'><link rel='icon' type='image/png' href='/logo.png'>"
         "<meta name='viewport' content='width=device-width,initial-scale=1'>"
         "<title>SKYCAST</title><style>"
         "body{font-family:sans-serif;background:#111;color:#eee;margin:0;padding:12px}"
         ".w{max-width:560px;margin:0 auto}h1{font-size:20px}"
         "fieldset{border:1px solid #333;border-radius:10px;margin:14px 0;padding:10px 14px;background:#1a1a1a}"
         "legend{color:#fcd05a;padding:0 6px}"
         "label{display:flex;justify-content:space-between;align-items:center;gap:10px;margin:8px 0}"
         "label span{flex:1}input,select{background:#222;color:#eee;border:1px solid #444;border-radius:6px;padding:8px;font-size:15px;max-width:55%;box-sizing:border-box}"
         "input[type=checkbox]{width:22px;height:22px}input[type=number]{width:90px}"
         "button{width:100%;padding:14px;border:0;border-radius:8px;background:#0ac;color:#fff;font-size:17px;margin:10px 0}"
         ".ok{background:#1d4d2b;border-radius:8px;padding:10px;margin:10px 0}.hint{color:#999;font-size:13px}"
         "table{width:100%;border-collapse:collapse}td{padding:4px 2px}"
         ".tiles{display:grid;grid-template-columns:repeat(auto-fit,minmax(160px,1fr));gap:8px;margin:12px 0}"
         ".tile{display:block;background:#1b2230;border:1px solid #333;border-radius:12px;padding:12px;text-decoration:none;color:#eee}"
         ".tile b{display:block;font-size:15px;color:#fff}.tile span{font-size:12px;color:#9aa7b8}"
         "</style><link rel='stylesheet' href='/style.css'></head><body><div class='wrap'><nav class='nav'><a href='/'>🏠 Дашборд</a></nav><h1><img src='/logo.png' alt='' style='height:44px;vertical-align:middle;margin-right:12px;border-radius:8px'>SKYCAST</h1>");
  h += F("<div class='tiles'>"
         "<a class='tile' href='/settings/integrations'><b>Интеграции</b><span>MQTT, Народмон, пароль</span></a>"
         "<a class='tile' href='/settings/smart'><b>Умный дом</b><span>6 кнопок + 4 плитки HA</span></a>"
         "<a class='tile' href='/settings/v3'><b>Модули v3</b><span>камеры, QR, сеть, привычки, дайджест</span></a>"
         "<a class='tile' href='/settings/v4'><b>Модули v4</b><span>покупки, семья, энергия, климат, DND, замок</span></a>"
         "<a class='tile' href='/sd'><b>SD-карта</b><span>файлы, фото, будильники, MP3</span></a>"
         "<a class='tile' href='/logs'><b>Журнал событий</b><span>живой лог станции в браузере</span></a>"
         "<a class='tile' href='/settings/receive'><b>Приём данных</b><span>в бегущую строку</span></a>"
         "<a class='tile' href='/settings/sensors'><b>Датчики по Wi-Fi</b><span>названия и поправки</span></a>"
         "<a class='tile' href='/settings/telegram'><b>Telegram</b><span>уведомления и команды</span></a>"
         "<a class='tile' href='/update'><b>Обновление и бэкап</b><span>OTA, диагностика, JSON</span></a>"
         "</div>");
  if (notice.length()) h += "<div class='ok'>" + notice + "</div>";
  h += F("<form method='POST' action='/save'>");

  // --- экран ---
  h += F("<fieldset><legend>Экран и ночной режим</legend>");
  h += row("Яркость днём, %", numField("brDay", s.brDay, 5, 100));
  h += row("Яркость ночью, %", numField("brNight", s.brNight, 5, 100));
  h += row("Ночь начинается", timeField("nightStart", s.nightStart / 60, s.nightStart % 60));
  h += row("Ночь заканчивается", timeField("nightEnd", s.nightEnd / 60, s.nightEnd % 60));
  h += row("Ночью показывать экран часов", "<input type='checkbox' name='clockNight'" + chk(s.clockAtNight) + ">");
  h += row("Плавная яркость день ↔ ночь", "<input type='checkbox' name='smoothBr'" + chk(g_smoothNightBr) + ">");
  {
    String fs = "<select name='clkFont'>";
    for (int i = 0; i < CLOCK_FONT_COUNT; i++) fs += String("<option value='") + i + "'" + (g_clockFont == i ? " selected" : "") + ">" + CLOCK_FONT_NAMES[i] + "</option>";
    fs += "</select>";
    h += row("Стиль цифр часов", fs);
    {
      String tf = "<select name='textFont'>";
      for (int i = 0; i < TEXT_FONT_COUNT; i++) tf += String("<option value='") + i + "'" + (g_textFont == i ? " selected" : "") + ">" + TEXT_FONT_NAMES[i] + "</option>";
      tf += "</select>";
      h += row("Шрифт текста (бегущая строка)", tf);
    }
    {
      const char* nm[5] = {"Цвет цифр часов", "Цвет даты", "Цвет дня недели", "Цвет месяца", "Цвет секунд"};
      const char* key[5] = {"clkCol", "dCol", "wdCol", "mCol", "sCol"};
      uint32_t* val[5] = {&g_clockColor, &g_dateColor, &g_weekdayColor, &g_monthColor, &g_secColor};
      for (int i = 0; i < 5; i++) {
        char hex[8];
        snprintf(hex, sizeof(hex), "#%06X", (unsigned)(*val[i] & 0xFFFFFF));
        h += row(nm[i], String("<input type='color' name='") + key[i] + "' value='" + hex + "'>");
      }
    }
    String ls = "<select name='clkLay'>";
    for (int i = 0; i < CLOCK_LAYOUT_COUNT; i++) ls += String("<option value='") + i + "'" + (g_clockLayout == i ? " selected" : "") + ">" + CLOCK_LAYOUT_NAMES[i] + "</option>";
    ls += "</select>";
    h += row("Раскладка экрана часов", ls);
    String is = "<select name='iconStyle'>";
    for (int i = 0; i < ICON_STYLE_COUNT; i++) is += String("<option value='") + i + "'" + (g_iconStyle == i ? " selected" : "") + ">" + ICON_STYLE_NAMES[i] + "</option>";
    is += "</select>";
    h += row("Иконки погоды", is);
    String wt = "<select name='wxTheme'>";
    for (int i = 0; i < WEATHER_THEME_COUNT; i++) wt += String("<option value='") + i + "'" + (g_weatherTheme == i ? " selected" : "") + ">" + WEATHER_THEME_NAMES[i] + "</option>";
    wt += "</select>";
    h += row("Стиль экрана погоды", wt);
    String ut = "<select name='uiTheme'>";
    for (int i = 0; i < UI_THEME_COUNT; i++) ut += String("<option value='") + i + "'" + (g_uiTheme == i ? " selected" : "") + ">" + UI_THEME_NAMES[i] + "</option>";
    ut += "</select>";
    h += row("Стиль остальных экранов", ut);
    String pk = "<select name='lcdPclk'>";
    for (int i = 0; i < LCD_PCLK_COUNT; i++) pk += String("<option value='") + i + "'" + (g_lcdPclkIdx == i ? " selected" : "") + ">" + LCD_PCLK_NAMES[i] + "</option>";
    pk += "</select>";
    h += row("Частота RGB-дисплея (антимерцание)", pk);
    String tx = "<select name='wifiTx'>";
    for (int i = 0; i < WIFI_TX_COUNT; i++) tx += String("<option value='") + i + "'" + (g_wifiTxIdx == i ? " selected" : "") + ">" + WIFI_TX_NAMES[i] + "</option>";
    tx += "</select>";
    h += row("Мощность Wi-Fi (меньше = стабильнее питание)", tx);
  }
  h += F("</fieldset>");

  // --- карусель экранов ---
  h += F("<fieldset><legend>Карусель экранов и автосмена</legend>"
         "<input type='hidden' name='hasMask' value='1'>"
         "<p class='hint'>Отметьте экраны, которые участвуют в свайпе и автосмене (главный экран «Погода» включён всегда).</p>");
  for (int i = 1; i < SCR_COUNT; i++) {
    bool en = (g_screenMask & (1ULL << i)) != 0;
    h += row(SCREEN_NAMES[i], String("<input type='checkbox' name='scr") + i + "'" + chk(en) + ">");
  }
  h += row("Автосмена экранов, сек (0 = выкл, 15..600)", numField("autocar", g_autoCarouselSec, 0, 600));
  h += F("<p class='hint'>При касании экрана автосмена ставится на паузу на 60 секунд.</p></fieldset>");

  // --- пользовательские даты календаря ---
  h += F("<fieldset><legend>События настенного календаря (до 8 дат)</legend>"
         "<input type='hidden' name='hasCal' value='1'>"
         "<table><tr><td>День</td><td>Мес</td><td>Название (до 27 симв.)</td></tr>");
  for (int i = 0; i < CAL_EVENT_MAX; i++) {
    h += String("<tr><td><input type='number' name='calD") + i + "' value='" + g_calEvents[i].day + "' min='0' max='31' style='width:62px'></td>"
         "<td><input type='number' name='calM" + i + "' value='" + g_calEvents[i].month + "' min='0' max='12' style='width:62px'></td>"
         "<td><input type='text' name='calT" + i + "' value='" + esc(g_calEvents[i].title) + "' maxlength='27' placeholder='День рождения...' style='max-width:100%;width:100%'></td></tr>";
  }
  h += F("</table><p class='hint'>День = 0 — слот пуст. Даты отмечаются на экране «Календарь» с обратным отсчётом.</p></fieldset>");

  // --- бегущая строка на экране часов ---
  h += F("<fieldset><legend>Бегущая строка (экран часов)</legend><table>"
         "<tr><td></td><td>вкл</td><td>скорость 1-10</td><td>цвет</td></tr>");
  for (int i = 0; i < CLOCK_LINE_COUNT; i++) {
    char hex[8];
    snprintf(hex, sizeof(hex), "#%06X", (unsigned)(s.line[i].rgb & 0xFFFFFF));
    h += String("<tr><td>") + CLOCK_LINE_NAMES[i] + "</td><td><input type='checkbox' name='lnE" + i + "'" + chk(s.line[i].en) + "></td><td>";
    h += numField((String("lnS") + i).c_str(), s.line[i].speed, 1, 10);
    h += String("</td><td><input type='color' name='lnC") + i + "' value='" + hex + "'></td></tr>";
  }
  h += F("</table></fieldset>");

  // --- автокорректировка давления по высоте и координатам ---
  {
    V4PresCal pc; v4PresGet(pc);
    h += F("<fieldset><legend>Корректировка давления (высота и координаты)</legend>");
    h += String("<p class='hint'>Координаты: <b>") + String(s.lat, 4) + ", " + String(s.lon, 4) + "</b>"
         + (isfinite(pc.elevM) ? (" • Высота по Open-Meteo: <b>" + String(pc.elevM, 0) + " м</b>") : " • Высота ещё не запрошена")
         + (isfinite(pc.inetMslHpa) ? (" • Эталон (море): <b>" + String(pc.inetMslHpa * 0.750062f, 1) + " мм</b>") : "")
         + "</p>";
    h += String("<p class='hint'>Статус: <b>") + esc(pc.status) + "</b></p>";
    String pm = "<select name='presMode'>";
    pm += String("<option value='0'") + (pc.mode == 0 ? " selected" : "") + ">Выкл (сырое с датчика)</option>";
    pm += String("<option value='1'") + (pc.mode == 1 ? " selected" : "") + ">По высоте к уровню моря (Open-Meteo)</option>";
    pm += String("<option value='2'") + (pc.mode == 2 ? " selected" : "") + ">Авто-калибровка по эталону интернета</option>";
    pm += "</select>";
    h += row("Режим корректировки давления", pm);
    h += row("Добавка высоты (этаж, м)", numField("presFloor", pc.floorM, -50, 300));
    h += row("Ручная тонкая поправка, мм рт.ст.", floatField("presMan", pc.manualMm, -30, 30));
    h += F("<button type='button' onclick=\"fetch('/api/pres/cal',{method:'POST'}).then(()=>location.reload())\" style='background:#1f6f54;padding:10px;font-size:14px'>🌐 Определить высоту и откалибровать сейчас</button></fieldset>");
  }

  // --- комнатный датчик ---
  h += F("<fieldset><legend>Датчик в комнате</legend>");
  {
    const char* st = detectedSensor == SensorType::BME280 ? "BME280 (температура, влажность, давление)"
                   : detectedSensor == SensorType::BMP280 ? "BMP280 (температура, давление, без влажности)"
                   : "не найден (проверьте пины в pins.h и подключение)";
    h += String("<p class='hint'>Датчик: ") + st + "</p>";
    if (sensorFresh()) {
      char b[128];
      snprintf(b, sizeof(b), "<p class='hint'>Сейчас: %.1f &deg;C, %d %%, %d мм рт.ст.</p>", homeTemp,
               (int)lroundf(homeHumidity), (int)lroundf(homePressure * 0.750062f));
      h += b;
    }
  }
  h += row("Поправка температуры, &deg;C", floatField("tOff", s.tempOff, -10, 10));
  h += row("Поправка влажности, %", floatField("hOff", s.humOff, -20, 20));
  h += row("Поправка давления, мм рт.ст.", floatField("pOff", s.presOffMm, -30, 30));
  h += F("</fieldset>");

  // --- звук ---
  h += F("<fieldset><legend>Звук</legend>");
  h += row("Громкость будильника, день (0-21)", numField("volAlarmDay", s.volAlarmDay, 0, 21));
  h += row("Громкость будильника, ночь (0-21)", numField("volAlarmNight", s.volAlarmNight, 0, 21));
  h += row("Автостоп будильника, мин", numField("autoStop", s.alarmAutoStopMin, 1, 60));
  h += F("</fieldset>");

  // --- озвучка времени ---
  h += F("<fieldset><legend>Озвучивание времени</legend>");
  h += row("Озвучивать днём", "<input type='checkbox' name='chimeDay'" + chk(s.chimeDay) + ">");
  h += row("Озвучивать ночью", "<input type='checkbox' name='chimeNight'" + chk(s.chimeNight) + ">");
  h += row("Громкость, день (0-21)", numField("volChimeDay", s.volChimeDay, 0, 21));
  h += row("Громкость, ночь (0-21)", numField("volChimeNight", s.volChimeNight, 0, 21));
  static const char* VOICES[4] = {"Женский", "Мужской", "Куранты", "Каминные часы"};
  String sel = "<select name='voice'>";
  for (int i = 0; i < 4; i++) sel += String("<option value='") + i + "'" + (s.chimeVoice == i ? " selected" : "") + ">" + VOICES[i] + "</option>";
  sel += "</select>";
  h += row("Голос", sel);
  h += F("</fieldset>");

  // --- будильники по дням ---
  h += F("<fieldset><legend>Будильники</legend><table>");
  static const char* DAYS[7] = {"Воскресенье", "Понедельник", "Вторник", "Среда", "Четверг", "Пятница", "Суббота"};
  static const int ORDER[7] = {1, 2, 3, 4, 5, 6, 0};   // Пн..Вс, индекс = tm_wday
  for (int k = 0; k < 7; k++) {
    int d = ORDER[k];
    h += "<tr><td>" + String(DAYS[d]) + "</td><td><input type='checkbox' name='en" + d + "'" + chk(s.alarmEn[d]) + "></td><td>";
    h += timeField((String("tm") + d).c_str(), s.alarmH[d], s.alarmM[d]);
    h += "</td><td>";
    h += numField((String("tr") + d).c_str(), s.alarmTrack[d], 1, 999);
    h += "</td></tr>";
  }
  h += F("</table><p class='hint'>Колонки: день, вкл, время, номер мелодии (/alarms/NNN.mp3 на SD-карте).</p></fieldset>");

  // --- сеть и погода ---
  h += F("<fieldset><legend>Wi-Fi и погода</legend>");
  String dispSsid = (strcmp(s.wifiSsid, "your-wifi") == 0) ? String("") : String(s.wifiSsid);
  h += row("Сеть Wi-Fi (SSID)", "<input type='text' name='ssid' value='" + esc(dispSsid) + "' placeholder='Имя сети 2.4 ГГц'>");
  h += row("Пароль Wi-Fi", "<input type='password' name='pass' placeholder='не менять'>");
  h += row("Открытая сеть Wi-Fi (без пароля)", "<input type='checkbox' name='passClear'>");
  h += row("Адрес в сети", "<select name='dhcp'>" +
           String("<option value='1'") + (g_net.dhcp ? " selected" : "") + ">DHCP (авто)</option>" +
           String("<option value='0'") + (g_net.dhcp ? "" : " selected") + ">Статический</option>" +
           "</select>");
  h += row("IP-адрес", "<input type='text' name='ip' value='" + esc(g_net.ip) + "' placeholder='192.168.1.240'>");
  h += row("Шлюз", "<input type='text' name='gw' value='" + esc(g_net.gw) + "' placeholder='192.168.1.1'>");
  h += row("Маска", "<input type='text' name='mask' value='" + esc(g_net.mask) + "' placeholder='255.255.255.0'>");
  h += row("DNS", "<input type='text' name='dns' value='" + esc(g_net.dns) + "' placeholder='192.168.1.1'>");
  h += row("Ключ OpenWeatherMap", "<input type='password' name='owm' placeholder='не менять'>");
h += row("Источник погоды", "<select name='wxsrc'>" +
    String("<option value='0'") + (s.wxSrc == 0 ? " selected" : "") + ">OpenWeatherMap (резерв Open-Meteo)</option>" +
    String("<option value='1'") + (s.wxSrc == 1 ? " selected" : "") + ">Pirate Weather (ключ)</option>" +
    String("<option value='2'") + (s.wxSrc == 2 ? " selected" : "") + ">Роутер (Open-Meteo)</option>" +
    String("<option value='3'") + (s.wxSrc == 3 ? " selected" : "") + ">Open-Meteo (бесплатно, без ключа)</option>" +
    "</select>");
  h += row("Ключ Pirate Weather", "<input type='password' name='pwkey' placeholder='не менять'>");
h += row("Город (подпись)", "<input type='text' name='city' value='" + esc(s.city) + "'>");
  h += row("Широта", "<input type='text' name='lat' value='" + String(s.lat, 4) + "'>");
  h += row("Долгота", "<input type='text' name='lon' value='" + String(s.lon, 4) + "'>");
  h += row("Часовой пояс (часы от UTC)", numField("tz", s.tzHours, -12, 14));
  h += F("<p class='hint'>Пустые поля пароля и ключа оставляют старые значения. "
         "После смены сети или часового пояса станция перезагрузится.</p></fieldset>");

  h += F("<button type='submit' class='primary'>💾 Сохранить все настройки</button></form>"
         "<form method='POST' action='/reboot' onsubmit=\"return confirm('Перезагрузить станцию?');\">"
         "<button type='submit' style='background:#7a2626'>Перезагрузить станцию</button></form>"

         "<p class='hint'>Пароль на настройки задаётся на странице «Интеграции».</p></div><script>(function(){var cs=document.querySelectorAll('.card,fieldset');for(var i=0;i<cs.length;i++){var c=cs[i];if(!c.querySelector('input,select,textarea'))continue;var b=document.createElement('button');b.type='submit';b.textContent='Сохранить';b.style.cssText='width:auto;margin-top:10px;padding:5px 12px;font-size:12px;border-radius:6px;border:0;background:#2b6cb0;color:#fff;cursor:pointer';b.onclick=function(ev){var fr=this.closest('form');if(fr&&!fr.id){ev.preventDefault();fr.submit();}};c.appendChild(b);}})();</script></body></html>");
  return h;
}

// ---------- обработчики ----------
static void handlePortalRoot(AsyncWebServerRequest* r) {
  buildPortalPage("").send(r);
}

static void handlePortalSave(AsyncWebServerRequest* r) {
  if (!portalActive && !integrationsAuth(r)) return;
  auto has = [&](const char* n) { return r->hasParam(n, true); };
  auto P   = [&](const char* n) -> String { return has(n) ? r->getParam(n, true)->value() : String(); };

  String ssid = P("ssid");
  ssid.trim();
  if (!ssid.length()) {
    buildPortalPage("Укажите имя сети Wi-Fi (SSID)").send(r);
    return;
  }

  Settings s = g_set;
  bool ssidChanged = (ssid != s.wifiSsid);
  strlcpy(s.wifiSsid, ssid.c_str(), sizeof(s.wifiSsid));

  String pass = P("pass");
  if (has("passClear")) {
    s.wifiPass[0] = 0;
  } else if (pass.length()) {
    strlcpy(s.wifiPass, pass.c_str(), sizeof(s.wifiPass));
  } else if (ssidChanged && strcmp(s.wifiPass, "your-password") == 0) {
    s.wifiPass[0] = 0;
  }

  if (has("dhcp")) {
    g_net.dhcp = (P("dhcp").toInt() != 0);
  }
  auto cpNet = [&](const char* name, char* dst, size_t len, bool allowEmpty) {
    if (!has(name)) return;
    String v = P(name); v.trim();
    if (v.length() || allowEmpty) strlcpy(dst, v.c_str(), len);
  };
  cpNet("ip",   g_net.ip,   sizeof(g_net.ip),   g_net.dhcp);
  cpNet("gw",   g_net.gw,   sizeof(g_net.gw),   true);
  cpNet("mask", g_net.mask, sizeof(g_net.mask), false);
  cpNet("dns",  g_net.dns,  sizeof(g_net.dns),  true);

  String city = P("city"); city.trim();
  if (city.length()) strlcpy(s.city, city.c_str(), sizeof(s.city));
  if (has("tz") && P("tz").length()) {
    int tz = P("tz").toInt();
    if (tz >= -12 && tz <= 14) s.tzHours = (int8_t)tz;
  }

  settingsSanitize(s);
  g_set = s;
  settingsRequestSave();

  String resp = "<!DOCTYPE html><html lang='ru'><head><meta charset='utf-8'>"
                "<meta name='viewport' content='width=device-width,initial-scale=1'></head>"
                "<body style='font-family:system-ui,sans-serif;background:#090d18;color:#eef2ff;padding:24px'>"
                "<h2 style='color:#34d399'>✓ Сохранено</h2>"
                "<p>Станция сохраняет сеть <b>" + esc(s.wifiSsid) + "</b> и перезагружается.</p>"
                "<p style='color:#94a3b8'>Через 15–20 секунд на экране станции появится её новый IP-адрес (также доступен адрес <b>http://skycast.local</b>).</p>"
                "</body></html>";
  r->send(200, "text/html; charset=utf-8", resp);
  restartSoon(1500);
}

static void handleRoot(AsyncWebServerRequest* r) {
  if (!portalActive && !integrationsAuth(r)) return;
  String notice = r->hasParam("ok") ? "Сохранено" : "";
  buildPage(notice).send(r);
}

static void handleSave(AsyncWebServerRequest* r) {
  if (!portalActive && !integrationsAuth(r)) return;
  auto has = [&](const char* n) { return r->hasParam(n, true); };
  auto P = [&](const char* n) -> String { return has(n) ? r->getParam(n, true)->value() : String(); };
  auto I = [&](const char* n, int cur, int lo, int hi) -> int {
    if (!has(n) || P(n).length() == 0) return cur;
    int v = P(n).toInt();
    return v < lo ? lo : (v > hi ? hi : v);
  };

  Settings s = g_set;
  bool needRestart = false;

  s.brDay = I("brDay", s.brDay, 5, 100);
  s.brNight = I("brNight", s.brNight, 5, 100);
  s.clockAtNight = has("clockNight");
  g_smoothNightBr = has("smoothBr");
  g_clockFont = (uint8_t)I("clkFont", g_clockFont, 0, CLOCK_FONT_COUNT - 1);
  g_clockLayout = (uint8_t)I("clkLay", g_clockLayout, 0, CLOCK_LAYOUT_COUNT - 1);
  iconsSetStyle((uint8_t)I("iconStyle", g_iconStyle, 0, ICON_STYLE_COUNT - 1));
  g_weatherTheme = (uint8_t)I("wxTheme", g_weatherTheme, 0, WEATHER_THEME_COUNT - 1);
  if (has("uiTheme")) g_uiTheme = (uint8_t)I("uiTheme", g_uiTheme, 0, UI_THEME_COUNT - 1);
  if (has("lcdPclk")) {
    uint8_t np = (uint8_t)I("lcdPclk", g_lcdPclkIdx, 0, LCD_PCLK_COUNT - 1);
    if (np != g_lcdPclkIdx) { g_lcdPclkIdx = np; needRestart = true; }
  }
  if (has("wifiTx")) {
    uint8_t nt = (uint8_t)I("wifiTx", g_wifiTxIdx, 0, WIFI_TX_COUNT - 1);
    if (nt != g_wifiTxIdx) {
      g_wifiTxIdx = nt;
      static const wifi_power_t kPwr[WIFI_TX_COUNT] = {
        WIFI_POWER_8_5dBm, WIFI_POWER_11dBm, WIFI_POWER_15dBm, WIFI_POWER_19_5dBm
      };
      WiFi.setTxPower(kPwr[g_wifiTxIdx]);
    }
  }
  g_textFont = (uint8_t)I("textFont", g_textFont, 0, TEXT_FONT_COUNT - 1);
  if (has("hasMask")) {
    uint64_t mask = 1ULL;  // SCR_MAIN всегда включён
    for (int i = 1; i < SCR_COUNT; i++) {
      String kn = String("scr") + i;
      if (has(kn.c_str())) mask |= (1ULL << i);
    }
    g_screenMask = mask;
  }
  if (has("autocar")) {
    int ac = I("autocar", g_autoCarouselSec, 0, 600);
    if (ac > 0 && ac < 15) ac = 15;
    g_autoCarouselSec = (uint16_t)ac;
  }
  if (has("hasCal")) {
    for (int i = 0; i < CAL_EVENT_MAX; i++) {
      int d = I((String("calD") + i).c_str(), 0, 0, 31);
      int m = I((String("calM") + i).c_str(), 0, 0, 12);
      String t = P((String("calT") + i).c_str());
      t.trim();
      if (d < 1 || m < 1) {
        g_calEvents[i].day = 0;
        g_calEvents[i].month = 0;
        g_calEvents[i].title[0] = '\0';
      } else {
        g_calEvents[i].day = (uint8_t)d;
        g_calEvents[i].month = (uint8_t)m;
        strlcpy(g_calEvents[i].title, t.c_str(), sizeof(g_calEvents[i].title));
      }
    }
  }
  {
    const char* key[5] = {"clkCol", "dCol", "wdCol", "mCol", "sCol"};
    uint32_t* val[5] = {&g_clockColor, &g_dateColor, &g_weekdayColor, &g_monthColor, &g_secColor};
    for (int i = 0; i < 5; i++) {
      String cc = P(key[i]);
      if (cc.length() == 7 && cc[0] == '#') *val[i] = (uint32_t)strtoul(cc.c_str() + 1, nullptr, 16) & 0xFFFFFF;
    }
  }
  int hh, mm;
  if (parseHM(P("nightStart"), hh, mm)) s.nightStart = hh * 60 + mm;
  if (parseHM(P("nightEnd"), hh, mm)) s.nightEnd = hh * 60 + mm;

  // число из формы: на русской клавиатуре вводят запятую ("59,437"), а toFloat() читает только до неё
  auto NUM = [&](const char* n) -> float { String v = P(n); v.trim(); v.replace(",", "."); return v.toFloat(); };
  if (has("presMode")) {
    V4PresCal pc; v4PresGet(pc);
    uint8_t pm = (uint8_t)I("presMode", pc.mode, 0, 2);
    int16_t pf = (int16_t)I("presFloor", pc.floorM, -50, 300);
    float   pmm = P("presMan").length() ? NUM("presMan") : pc.manualMm;
    v4PresSetCfg(pm, pf, pmm);
  }
  if (P("tOff").length()) s.tempOff = NUM("tOff");
  if (P("hOff").length()) s.humOff = NUM("hOff");
  if (P("pOff").length()) s.presOffMm = NUM("pOff");

  s.volAlarmDay = I("volAlarmDay", s.volAlarmDay, 0, 21);
  s.volAlarmNight = I("volAlarmNight", s.volAlarmNight, 0, 21);
  s.alarmAutoStopMin = I("autoStop", s.alarmAutoStopMin, 1, 60);

  s.chimeDay = has("chimeDay");
  s.chimeNight = has("chimeNight");
  s.volChimeDay = I("volChimeDay", s.volChimeDay, 0, 21);
  s.volChimeNight = I("volChimeNight", s.volChimeNight, 0, 21);
  s.chimeVoice = I("voice", s.chimeVoice, 0, 3);

  for (int d = 0; d < 7; d++) {
    String e = String("en") + d, t = String("tm") + d, k = String("tr") + d;
    s.alarmEn[d] = has(e.c_str());
    if (parseHM(P(t.c_str()), hh, mm)) { s.alarmH[d] = hh; s.alarmM[d] = mm; }
    s.alarmTrack[d] = I(k.c_str(), s.alarmTrack[d], 1, 999);
  }

  for (int i = 0; i < CLOCK_LINE_COUNT; i++) {
    String e = String("lnE") + i, sp = String("lnS") + i, co = String("lnC") + i;
    s.line[i].en = has(e.c_str());
    s.line[i].speed = I(sp.c_str(), s.line[i].speed, 1, 10);
    String c = P(co.c_str());
    if (c.length() == 7 && c[0] == '#') s.line[i].rgb = (uint32_t)strtoul(c.c_str() + 1, nullptr, 16);
  }

  String ssid = P("ssid");
  ssid.trim();
  bool ssidChanged = false;
  if (ssid.length() && ssid != s.wifiSsid) {
    strlcpy(s.wifiSsid, ssid.c_str(), sizeof(s.wifiSsid));
    ssidChanged = true;
    needRestart = true;
  }
  String pass = P("pass");
  if (has("passClear")) {
    if (s.wifiPass[0] != 0) { s.wifiPass[0] = 0; needRestart = true; }
  } else if (pass.length()) {
    strlcpy(s.wifiPass, pass.c_str(), sizeof(s.wifiPass));
    needRestart = true;
  } else if (ssidChanged && strcmp(s.wifiPass, "your-password") == 0) {
    s.wifiPass[0] = 0;
  }

  if (has("dhcp")) {
    bool d = I("dhcp", g_net.dhcp ? 1 : 0, 0, 1) != 0;
    if (d != g_net.dhcp) needRestart = true;
    g_net.dhcp = d;
  }
  {
    auto setIp = [&](const char* name, char* dst, size_t len, bool allowEmpty) {
      if (!has(name)) return;
      String v = P(name);
      v.trim();
      if ((v.length() || allowEmpty) && v != dst) { strlcpy(dst, v.c_str(), len); needRestart = true; }
    };
    setIp("ip",   g_net.ip,   sizeof(g_net.ip),   g_net.dhcp);
    setIp("gw",   g_net.gw,   sizeof(g_net.gw),   true);
    setIp("mask", g_net.mask, sizeof(g_net.mask), false);
    setIp("dns",  g_net.dns,  sizeof(g_net.dns),  true);
  }
  String owm = P("owm");
  owm.trim();
  if (owm.length()) strlcpy(s.owmKey, owm.c_str(), sizeof(s.owmKey));
  if (P("wxsrc").length()) s.wxSrc = (uint8_t)I("wxsrc", s.wxSrc, 0, 3);
  if (P("pwkey").length()) strlcpy(s.pwKey, P("pwkey").c_str(), sizeof(s.pwKey));
  String city = P("city");
  city.trim();
  if (city.length()) strlcpy(s.city, city.c_str(), sizeof(s.city));
  if (P("lat").length()) s.lat = NUM("lat");
  if (P("lon").length()) s.lon = NUM("lon");
  int tz = I("tz", s.tzHours, -12, 14);
  if (tz != s.tzHours) { s.tzHours = tz; needRestart = true; }

  settingsSanitize(s);
  g_set = s;
  settingsRequestSave();

  if (needRestart || portalActive) {
    r->send(200, "text/html; charset=utf-8",
            "<!DOCTYPE html><html lang='ru'><head><meta charset='utf-8'>"
            "<meta name='viewport' content='width=device-width,initial-scale=1'></head>"
            "<body style='font-family:sans-serif;background:#111;color:#eee;padding:24px'>"
            "<h2>Сохранено</h2><p>Станция перезагружается и подключается к сети. "
            "Через полминуты откройте её адрес снова.</p></body></html>");
    restartSoon(1500);
  } else {
    r->redirect("/settings?ok=1");
  }
}

// Перезагрузка станции по кнопке в веб-интерфейсе
static void handleReboot(AsyncWebServerRequest* r) {
  if (!portalActive && !integrationsAuth(r)) return;
  r->send(200, "text/html; charset=utf-8",
          "<!DOCTYPE html><html lang='ru'><head><meta charset='utf-8'>"
          "<meta name='viewport' content='width=device-width,initial-scale=1'></head>"
          "<body style='font-family:sans-serif;background:#111;color:#eee;padding:24px'>"
          "<h2>Перезагрузка</h2><p>Станция перезагружается. Через полминуты откройте её адрес снова.</p>"
          "</body></html>");
  restartSoon(1200);
}

// ---------- публичное ----------
void webUiBegin() {
  if (serverStarted) return;
  auto serveLogo = [](AsyncWebServerRequest* r) {
    // логотип отдаём из прошивки без копии в DRAM
    webSendStatic(r, "image/png", LOGO_PNG, LOGO_PNG_LEN, true);
  };
  server.on("/api/cmd", HTTP_GET, [](AsyncWebServerRequest* r) {
    if (!portalActive && !integrationsAuth(r)) return;
    String c = r->hasParam("c") ? r->getParam("c")->value() : String();
    int v = r->hasParam("v") ? r->getParam("v")->value().toInt() : 0;
    int cmd = IG_CMD_NONE;
    if (c == "reboot") cmd = IG_CMD_REBOOT;
    else if (c == "screen") cmd = IG_CMD_SCREEN;
    else if (c == "weather") cmd = IG_CMD_WEATHER;
    else if (c == "main") cmd = IG_CMD_MAIN;
    else if (c == "info") cmd = IG_CMD_INFO;
    else if (c == "home") cmd = IG_CMD_HOME;
    else if (c == "clock") cmd = IG_CMD_CLOCK;
    else if (c == "clock_wx") cmd = IG_CMD_CLOCK_WX;
    else if (c == "clock_pro") cmd = IG_CMD_CLOCK_PRO;
    else if (c == "bus") cmd = IG_CMD_BUS;
    else if (c == "smart") cmd = IG_CMD_SMART;
    else if (c == "rooms") cmd = IG_CMD_ROOMS;
    else if (c == "hourly") cmd = IG_CMD_HOURLY;
    else if (c == "calendar") cmd = IG_CMD_CALENDAR;
    else if (c == "alarms") cmd = IG_CMD_ALARMS;
    else if (c == "media") cmd = IG_CMD_MEDIA;
    else if (c == "photo") cmd = IG_CMD_PHOTO;
    else if (c == "notes") cmd = IG_CMD_NOTES;
    else if (c == "air") cmd = IG_CMD_AIR;
    else if (c == "cam") cmd = IG_CMD_CAM;
    else if (c == "cam_pop") cmd = IG_CMD_CAM_POP;
    else if (c == "lamp") cmd = IG_CMD_LAMP;
    else if (c == "net") cmd = IG_CMD_NET;
    else if (c == "radar") cmd = IG_CMD_RADAR;
    else if (c == "plan") cmd = IG_CMD_PLAN;
    else if (c == "habits") cmd = IG_CMD_HABITS;
    else if (c == "finance") cmd = IG_CMD_FINANCE;
    else if (c == "qr") cmd = IG_CMD_QR;
    else if (c == "doodle") cmd = IG_CMD_DOODLE;
    else if (c == "focus") cmd = IG_CMD_FOCUS;
    else if (c == "shop") cmd = IG_CMD_SHOP;
    else if (c == "family") cmd = IG_CMD_FAMILY;
    else if (c == "energy") cmd = IG_CMD_ENERGY;
    else if (c == "schedule") cmd = IG_CMD_SCHEDULE;
    else if (c == "climate") cmd = IG_CMD_CLIMATE;
    else if (c == "world") cmd = IG_CMD_WORLD;
    else if (c == "diag") cmd = IG_CMD_DIAG;
    else if (c == "drawer") cmd = IG_CMD_DRAWER;
    else if (c == "settings") cmd = IG_CMD_SETTINGS;
    else if (c == "tgbackup") cmd = IG_CMD_TGBACKUP;
    else if (c == "dnd") { cmd = IG_CMD_DND; if (!r->hasParam("v")) v = -1; }
    else if (c == "lock") { cmd = IG_CMD_LOCK; if (!r->hasParam("v")) v = -1; }
    else if (c == "red") { cmd = IG_CMD_RED; if (!r->hasParam("v")) v = -1; }
    else if (c == "away") {
      cmd = IG_CMD_AWAY;
      if (!r->hasParam("v")) v = -1;
    }
    else if (c == "morning") cmd = IG_CMD_MORNING;
    else if (c == "timer") cmd = IG_CMD_TIMER;
    else if (c == "wxtheme") cmd = IG_CMD_WXTHEME;
    else if (c == "uitheme") { cmd = IG_CMD_UITHEME; if (!r->hasParam("v")) v = -1; }
    else if (c == "clklay") cmd = IG_CMD_CLKLAY;
    else if (c == "brightness") cmd = IG_CMD_BRIGHT;
    else if (c == "fireworks") cmd = IG_CMD_FIREWORKS;
    else if (c == "speak") cmd = IG_CMD_SPEAK;
    else if (c == "ios_style") { cmd = IG_CMD_IOS_STYLE; if (!r->hasParam("v")) v = -1; }
    else if (c == "ios_night") { cmd = IG_CMD_IOS_NIGHT; if (!r->hasParam("v")) v = -1; }
    if (cmd == IG_CMD_NONE) { r->send(400, "application/json", "{\"ok\":false,\"error\":\"unknown command\"}"); return; }
    integrationsQueueCommand(cmd, v);
    r->send(200, "application/json", "{\"ok\":true}");
  });
  server.on("/api/history", HTTP_GET, [](AsyncWebServerRequest* r) {
    if (!portalActive && !integrationsAuth(r)) return;
    int m = r->hasParam("m") ? r->getParam("m")->value().toInt() : 0;
    int h = r->hasParam("h") ? r->getParam("h")->value().toInt() : 24;
    webSendPsram(r, 200, "application/json", uiHomeHistoryJson(m, h));
  });
  server.on("/api/screenshot", HTTP_GET, [](AsyncWebServerRequest* r) {
    if (!portalActive && !integrationsAuth(r)) return;
    struct ShotState {
      uint8_t        hdr[54];
      int            cachedY;
      lgfx::rgb565_t line565[800];
      uint8_t        rowBuf[2400];
    };
    static constexpr uint32_t kW = 800, kH = 480, kRowBytes = kW * 3, kImgBytes = kRowBytes * kH, kTotal = 54 + kImgBytes;
    ShotState* raw = (ShotState*)heap_caps_malloc(sizeof(ShotState), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!raw) raw = (ShotState*)malloc(sizeof(ShotState));
    if (!raw) { r->send(503, "text/plain", "OOM"); return; }
    memset(raw->hdr, 0, sizeof(raw->hdr));
    raw->cachedY = -1;
    auto put16 = [](uint8_t* p, uint16_t v) { p[0] = v & 0xFF; p[1] = (v >> 8) & 0xFF; };
    auto put32 = [](uint8_t* p, uint32_t v) {
      p[0] = v & 0xFF; p[1] = (v >> 8) & 0xFF; p[2] = (v >> 16) & 0xFF; p[3] = (v >> 24) & 0xFF;
    };
    raw->hdr[0] = 'B'; raw->hdr[1] = 'M';
    put32(raw->hdr + 2,  kTotal);
    put32(raw->hdr + 10, 54);
    put32(raw->hdr + 14, 40);
    put32(raw->hdr + 18, kW);
    put32(raw->hdr + 22, kH);
    put16(raw->hdr + 26, 1);
    put16(raw->hdr + 28, 24);
    put32(raw->hdr + 34, kImgBytes);
    put32(raw->hdr + 38, 2835);
    put32(raw->hdr + 42, 2835);

    std::shared_ptr<ShotState> st(raw, [](ShotState* p) { heap_caps_free(p); });
    AsyncWebServerResponse* res = r->beginResponse("image/bmp", kTotal,
      [st](uint8_t* buffer, size_t maxLen, size_t index) -> size_t {
        if (index >= kTotal) return 0;
        size_t written = 0;
        while (written < maxLen && (index + written) < kTotal) {
          size_t pos = index + written;
          if (pos < 54) {
            size_t n = 54 - pos;
            if (n > maxLen - written) n = maxLen - written;
            memcpy(buffer + written, st->hdr + pos, n);
            written += n;
          } else {
            size_t pxOff  = pos - 54;
            int    bmpRow = (int)(pxOff / kRowBytes);
            size_t rowOff = pxOff % kRowBytes;
            int    y      = (int)(kH - 1) - bmpRow;
            if (st->cachedY != y) {
              gfx.readRect(0, y, kW, 1, st->line565);
              for (uint32_t x = 0; x < kW; x++) {
                st->rowBuf[x * 3 + 0] = st->line565[x].B8();
                st->rowBuf[x * 3 + 1] = st->line565[x].G8();
                st->rowBuf[x * 3 + 2] = st->line565[x].R8();
              }
              st->cachedY = y;
            }
            size_t n = kRowBytes - rowOff;
            if (n > maxLen - written) n = maxLen - written;
            memcpy(buffer + written, st->rowBuf + rowOff, n);
            written += n;
          }
        }
        return written;
      });
    res->addHeader("Cache-Control", "no-store");
    res->addHeader("Content-Disposition", "inline; filename=\"skycast_screen.bmp\"");
    r->send(res);
  });
  server.on("/api/bus", HTTP_POST, [](AsyncWebServerRequest* r) {
    if (!portalActive && !integrationsAuth(r)) return;
    auto q = [&](const char* n) -> String {
      return r->hasParam(n, true) ? r->getParam(n, true)->value() : String();
    };
    String s1 = q("s1"), s2 = q("s2"), s3 = q("s3");
    s1.trim(); s2.trim(); s3.trim();
    String bh = q("bushost");
    bh.trim();
    if (bh.length() && bh != g_bus.host) { strlcpy(g_bus.host, bh.c_str(), sizeof(g_bus.host)); settingsRequestSave(); }
    String bc = q("buscity");
    bc.trim();
    if (bc.length() && bc != g_bus.city) { strlcpy(g_bus.city, bc.c_str(), sizeof(g_bus.city)); settingsRequestSave(); }
    if (q("busport").length()) {
      uint16_t bp = (uint16_t)q("busport").toInt();
      if (bp && bp != g_bus.port) { g_bus.port = bp; settingsRequestSave(); }
    }
    String mode = q("mode");
    if (mode.length()) transportSetDirect(mode == "direct");
    if (!s1.length() && !s2.length() && !s3.length()) {
      if (!mode.length() && !bh.length() && !bc.length() && !q("busport").length()) {
        r->send(400, "application/json", "{\"ok\":false,\"error\":\"empty\"}");
        return;
      }
      transportForceRefresh();
      r->send(200, "application/json", "{\"ok\":true}");
      return;
    }
    if (s1.length() || s2.length() || s3.length())
      transportSaveStops(s1.length() ? s1.c_str() : nullptr,
                         s2.length() ? s2.c_str() : nullptr,
                         s3.length() ? s3.c_str() : nullptr);
    transportForceRefresh();
    r->send(200, "application/json", "{\"ok\":true}");
  });
  server.on("/api/pres/cal", HTTP_POST, [](AsyncWebServerRequest* r) {
    if (!portalActive && !integrationsAuth(r)) return;
    v4PresRequestFetch();
    r->send(200, "application/json", "{\"ok\":true}");
  });
  server.on("/api/state", HTTP_GET, [](AsyncWebServerRequest* r) {
    if (!portalActive && !integrationsAuth(r)) return;
    webSendPsram(r, 200, "application/json", apiStateJson());
  });
  server.on("/logo.png", HTTP_GET, serveLogo);
  server.on("/favicon.ico", HTTP_GET, serveLogo);   // часть браузеров просит его напрямую
  server.on("/favicon.png", HTTP_GET, serveLogo);
  server.on(AsyncURIMatcher::exact("/settings"), HTTP_GET, handleRoot);
  server.on("/", HTTP_GET, [](AsyncWebServerRequest* r) {
    if (portalActive) { handlePortalRoot(r); return; }
    if (integrationsAuth(r)) webSendStatic(r, "text/html; charset=utf-8", DASHBOARD, sizeof(DASHBOARD) - 1, false);
  });
  server.on("/portal/save", HTTP_POST, handlePortalSave);
  server.on("/style.css", HTTP_GET, [](AsyncWebServerRequest* r) {
    webSendStatic(r, "text/css; charset=utf-8", STYLE_CSS, sizeof(STYLE_CSS) - 1, true);
  });
  server.on("/pixelhub.jpg", HTTP_GET, [](AsyncWebServerRequest* r) {
    webSendStatic(r, "image/jpeg", pixelhubJpeg, sizeof(pixelhubJpeg), true);
  });
  server.on("/skycast.jpg", HTTP_GET, [](AsyncWebServerRequest* r) {
    webSendStatic(r, "image/jpeg", skycastJpeg, sizeof(skycastJpeg), true);
  });
  server.on("/save", HTTP_POST, handleSave);
  server.on("/reboot", HTTP_POST, handleReboot);
  integrationsRegisterWeb(server);   // /settings/integrations и /settings/receive
  smartRegisterWeb(server);          // /settings/smart, /api/smart, /api/timer
  extraRegisterWeb(server);          // /settings/v3, /api/v3, /api/todo, /api/habit, /api/away, /api/touch, /api/pomodoro
  v4RegisterWeb(server);             // /settings/v4, /sd, /logs, /api/v4/*, /api/sd/*, /api/logs
  wsensorsRegisterWeb(server);       // /api/sensor и /settings/sensors (датчики по Wi-Fi)
  telegramRegisterWeb(server);       // /settings/telegram (бот: уведомления и команды)
  backupRegisterWeb(server);         // /api/backup (полный JSON экспорт/импорт)
  otaRegisterWeb(server);            // /update (обновление прошивки по Wi-Fi, только с паролем)
  server.begin();
  serverStarted = true;
  Serial.println("Веб-интерфейс запущен");
}

void webUiStartPortal() {
  cacheWifiScanBeforeAp();
  WiFi.disconnect(false);
  WiFi.mode(WIFI_AP);
  WiFi.softAP(AP_SSID);
  delay(120);
  WiFi.setTxPower(WIFI_POWER_15dBm);     // уверенный сигнал точки доступа настройки
  IPAddress ip = WiFi.softAPIP();
  Serial.print("Точка доступа настройки, IP: ");
  Serial.println(ip);
  dnsServer.setErrorReplyCode(DNSReplyCode::NoError);
  dnsServer.start(53, "*", ip);          // все адреса ведут сюда - телефон сам предложит "Войти в сеть"
  portalActive = true;
  server.onNotFound(handlePortalRoot);   // проверки captive-портала iOS/Android получают компактную страницу Wi-Fi
  webUiBegin();
}

void webUiLoop() {
  if (portalActive) dnsServer.processNextRequest();
}

bool webUiPortalActive() { return portalActive; }
