#include "backup.h"
#include "web_psram.h"
#include "config.h"
#include "settings.h"
#include "icons.h"
#include "integrations.h"
#include "wsensors.h"
#include "telegram.h"
#include "transport.h"
#include "smart_home.h"
#include "extra_data.h"
#include "v4_data.h"
#include <ArduinoJson.h>
#include <ESPAsyncWebServer.h>

static const size_t BACKUP_MAX_BYTES = 49152;
static volatile bool g_backupForceFlush = false;

bool backupTakeForceFlush() {
  if (!g_backupForceFlush) return false;
  g_backupForceFlush = false;
  return true;
}

bool backupHasForceFlush() {
  return g_backupForceFlush;
}

static void restartAfterRestore(uint32_t ms) {
  xTaskCreate([](void* p) {
    uint32_t waitMs = (uint32_t)(uintptr_t)p;
    vTaskDelay(pdMS_TO_TICKS(waitMs));
    // Ждём завершения записи всех флагов в NVS / LittleFS на основном ядре (до 4 с)
    uint32_t t0 = millis();
    while ((settingsHasPendingSave() || backupHasForceFlush()) && (uint32_t)(millis() - t0) < 4000UL) {
      vTaskDelay(pdMS_TO_TICKS(25));
    }
    vTaskDelay(pdMS_TO_TICKS(150));
    ESP.restart();
  }, "bk_restart", 2048, (void*)(uintptr_t)ms, 1, nullptr);
}

String backupBuildJson() {
  JsonDocument doc;
  doc["station"] = "SKYCAST";
  doc["version"] = FW_VERSION;
  doc["format"]  = 1;

  // 1) Основные настройки (wxstation)
  JsonObject st = doc["settings"].to<JsonObject>();
  st["wifiSsid"] = g_set.wifiSsid;
  st["wifiPass"] = g_set.wifiPass;
  st["owmKey"]   = g_set.owmKey;
  st["wxSrc"]    = g_set.wxSrc;
  st["pwKey"]    = g_set.pwKey;
  st["city"]     = g_set.city;
  st["lat"]      = g_set.lat;
  st["lon"]      = g_set.lon;
  st["tzHours"]  = g_set.tzHours;
  st["tempOff"]  = g_set.tempOff;
  st["humOff"]   = g_set.humOff;
  st["presOffMm"] = g_set.presOffMm;
  st["brDay"]    = g_set.brDay;
  st["brNight"]  = g_set.brNight;
  st["clockAtNight"] = g_set.clockAtNight;
  st["smoothNightBr"] = g_smoothNightBr;
  st["nightStart"] = g_set.nightStart;
  st["nightEnd"]   = g_set.nightEnd;
  st["volAlarmDay"] = g_set.volAlarmDay;
  st["volAlarmNight"] = g_set.volAlarmNight;
  st["volChimeDay"] = g_set.volChimeDay;
  st["volChimeNight"] = g_set.volChimeNight;
  st["chimeDay"] = g_set.chimeDay;
  st["chimeNight"] = g_set.chimeNight;
  st["chimeVoice"] = g_set.chimeVoice;
  st["alarmAutoStopMin"] = g_set.alarmAutoStopMin;

  JsonArray lines = st["lines"].to<JsonArray>();
  for (int i = 0; i < CLOCK_LINE_COUNT; i++) {
    JsonObject lo = lines.add<JsonObject>();
    lo["en"] = g_set.line[i].en;
    lo["sp"] = g_set.line[i].speed;
    lo["rgb"] = g_set.line[i].rgb;
  }
  JsonArray alarms = st["alarms"].to<JsonArray>();
  for (int d = 0; d < 7; d++) {
    JsonObject ao = alarms.add<JsonObject>();
    ao["en"] = g_set.alarmEn[d];
    ao["h"]  = g_set.alarmH[d];
    ao["m"]  = g_set.alarmM[d];
    ao["tr"] = g_set.alarmTrack[d];
  }

  st["clockFont"]    = g_clockFont;
  st["clockLayout"]  = g_clockLayout;
  st["iconStyle"]    = g_iconStyle;
  st["weatherTheme"]    = g_weatherTheme;
  st["uiTheme"]         = g_uiTheme;
  st["lcdPclkIdx"]      = g_lcdPclkIdx;
  st["wifiTxIdx"]       = g_wifiTxIdx;
  st["screenMask"]      = g_screenMask;
  st["autoCarouselSec"] = g_autoCarouselSec;
  JsonArray calEv = st["calEvents"].to<JsonArray>();
  for (int i = 0; i < CAL_EVENT_MAX; i++) {
    if (g_calEvents[i].day > 0 && g_calEvents[i].month > 0 && g_calEvents[i].title[0]) {
      JsonObject eo = calEv.add<JsonObject>();
      eo["d"] = g_calEvents[i].day;
      eo["m"] = g_calEvents[i].month;
      eo["t"] = g_calEvents[i].title;
    }
  }
  st["textFont"]     = g_textFont;
  st["clockColor"]   = g_clockColor;
  st["dateColor"]    = g_dateColor;
  st["weekdayColor"] = g_weekdayColor;
  st["monthColor"]   = g_monthColor;
  st["secColor"]     = g_secColor;

  JsonObject net = st["net"].to<JsonObject>();
  net["dhcp"] = g_net.dhcp;
  net["ip"]   = g_net.ip;
  net["gw"]   = g_net.gw;
  net["mask"] = g_net.mask;
  net["dns"]  = g_net.dns;

  // 2) Транспорт
  JsonObject bus = doc["bus"].to<JsonObject>();
  bus["host"]   = g_bus.host;
  bus["port"]   = g_bus.port;
  bus["city"]   = g_bus.city;
  bus["direct"] = transportIsDirect();
  JsonArray stops = bus["stops"].to<JsonArray>();
  for (int i = 0; i < transportStopCount(); i++) stops.add(transportStopName(i));

  // 3) Остальные модули
  wsensorsExportJson(doc["wsensors"].to<JsonObject>());
  integrationsExportJson(doc["integrations"].to<JsonObject>());
  telegramExportJson(doc["telegram"].to<JsonObject>());
  smartExportJson(doc["smart"].to<JsonObject>());
  extraExportJson(doc["v3"].to<JsonObject>());
  v4ExportJson(doc["v4"].to<JsonObject>());

  String out;
  serializeJsonPretty(doc, out);
  return out;
}

static bool applyBackupJson(const char* body, String& err) {
  JsonDocument doc;
  DeserializationError je = deserializeJson(doc, body);
  if (je) { err = String("Ошибка JSON: ") + je.c_str(); return false; }
  if (String(doc["station"] | "") != "SKYCAST") {
    err = "Файл не является бэкапом SKYCAST";
    return false;
  }

  JsonObjectConst st = doc["settings"].as<JsonObjectConst>();
  if (!st.isNull()) {
    Settings s = g_set;
    if (!st["wifiSsid"].isNull()) strlcpy(s.wifiSsid, st["wifiSsid"] | "", sizeof(s.wifiSsid));
    if (!st["wifiPass"].isNull()) strlcpy(s.wifiPass, st["wifiPass"] | "", sizeof(s.wifiPass));
    if (!st["owmKey"].isNull())   strlcpy(s.owmKey, st["owmKey"] | "", sizeof(s.owmKey));
    if (!st["wxSrc"].isNull())    s.wxSrc = st["wxSrc"].as<uint8_t>();
    if (!st["pwKey"].isNull())    strlcpy(s.pwKey, st["pwKey"] | "", sizeof(s.pwKey));
    if (!st["city"].isNull())     strlcpy(s.city, st["city"] | "", sizeof(s.city));
    if (!st["lat"].isNull())      s.lat = st["lat"].as<float>();
    if (!st["lon"].isNull())      s.lon = st["lon"].as<float>();
    if (!st["tzHours"].isNull())  s.tzHours = (int8_t)st["tzHours"].as<int>();
    if (!st["tempOff"].isNull())  s.tempOff = st["tempOff"].as<float>();
    if (!st["humOff"].isNull())   s.humOff = st["humOff"].as<float>();
    if (!st["presOffMm"].isNull()) s.presOffMm = st["presOffMm"].as<float>();
    if (!st["brDay"].isNull())    s.brDay = st["brDay"].as<uint8_t>();
    if (!st["brNight"].isNull())  s.brNight = st["brNight"].as<uint8_t>();
    if (!st["clockAtNight"].isNull()) s.clockAtNight = st["clockAtNight"].as<bool>();
    if (!st["smoothNightBr"].isNull()) g_smoothNightBr = st["smoothNightBr"].as<bool>();
    if (!st["nightStart"].isNull()) s.nightStart = st["nightStart"].as<uint16_t>();
    if (!st["nightEnd"].isNull())   s.nightEnd = st["nightEnd"].as<uint16_t>();
    if (!st["volAlarmDay"].isNull()) s.volAlarmDay = st["volAlarmDay"].as<uint8_t>();
    if (!st["volAlarmNight"].isNull()) s.volAlarmNight = st["volAlarmNight"].as<uint8_t>();
    if (!st["volChimeDay"].isNull()) s.volChimeDay = st["volChimeDay"].as<uint8_t>();
    if (!st["volChimeNight"].isNull()) s.volChimeNight = st["volChimeNight"].as<uint8_t>();
    if (!st["chimeDay"].isNull())   s.chimeDay = st["chimeDay"].as<bool>();
    if (!st["chimeNight"].isNull()) s.chimeNight = st["chimeNight"].as<bool>();
    if (!st["chimeVoice"].isNull()) s.chimeVoice = st["chimeVoice"].as<uint8_t>();
    if (!st["alarmAutoStopMin"].isNull()) s.alarmAutoStopMin = st["alarmAutoStopMin"].as<uint8_t>();

    JsonArrayConst lines = st["lines"].as<JsonArrayConst>();
    if (!lines.isNull()) {
      int i = 0;
      for (JsonObjectConst lo : lines) {
        if (i >= CLOCK_LINE_COUNT) break;
        s.line[i].en = lo["en"] | s.line[i].en;
        s.line[i].speed = lo["sp"] | s.line[i].speed;
        s.line[i].rgb = lo["rgb"] | s.line[i].rgb;
        i++;
      }
    }
    JsonArrayConst alarms = st["alarms"].as<JsonArrayConst>();
    if (!alarms.isNull()) {
      int d = 0;
      for (JsonObjectConst ao : alarms) {
        if (d >= 7) break;
        s.alarmEn[d] = ao["en"] | false;
        s.alarmH[d]  = ao["h"] | 7;
        s.alarmM[d]  = ao["m"] | 0;
        s.alarmTrack[d] = ao["tr"] | 1;
        d++;
      }
    }

    if (!st["clockFont"].isNull())    g_clockFont = min((int)st["clockFont"].as<int>(), CLOCK_FONT_COUNT - 1);
    if (!st["clockLayout"].isNull())  g_clockLayout = min((int)st["clockLayout"].as<int>(), CLOCK_LAYOUT_COUNT - 1);
    if (!st["iconStyle"].isNull())    iconsSetStyle((uint8_t)st["iconStyle"].as<int>());
    if (!st["weatherTheme"].isNull())    g_weatherTheme = min((int)st["weatherTheme"].as<int>(), WEATHER_THEME_COUNT - 1);
    if (!st["uiTheme"].isNull())         g_uiTheme      = min((int)st["uiTheme"].as<int>(), UI_THEME_COUNT - 1);
    if (!st["lcdPclkIdx"].isNull())      g_lcdPclkIdx   = (uint8_t)constrain(st["lcdPclkIdx"].as<int>(), 0, LCD_PCLK_COUNT - 1);
    if (!st["wifiTxIdx"].isNull())       g_wifiTxIdx    = (uint8_t)constrain(st["wifiTxIdx"].as<int>(), 0, WIFI_TX_COUNT - 1);
    if (!st["screenMask"].isNull())      g_screenMask = (uint64_t)(st["screenMask"].as<uint64_t>() | 1ULL);
    if (!st["autoCarouselSec"].isNull()) g_autoCarouselSec = min((int)st["autoCarouselSec"].as<int>(), 600);
    JsonArrayConst calEv = st["calEvents"].as<JsonArrayConst>();
    if (!calEv.isNull()) {
      memset(g_calEvents, 0, sizeof(g_calEvents));
      int i = 0;
      for (JsonObjectConst eo : calEv) {
        if (i >= CAL_EVENT_MAX) break;
        g_calEvents[i].day   = (uint8_t)constrain(eo["d"] | 0, 0, 31);
        g_calEvents[i].month = (uint8_t)constrain(eo["m"] | 0, 0, 12);
        strlcpy(g_calEvents[i].title, eo["t"] | "", sizeof(g_calEvents[i].title));
        i++;
      }
    }
    if (!st["textFont"].isNull())     g_textFont = min((int)st["textFont"].as<int>(), TEXT_FONT_COUNT - 1);
    if (!st["clockColor"].isNull())   g_clockColor = st["clockColor"].as<uint32_t>() & 0xFFFFFF;
    if (!st["dateColor"].isNull())    g_dateColor = st["dateColor"].as<uint32_t>() & 0xFFFFFF;
    if (!st["weekdayColor"].isNull()) g_weekdayColor = st["weekdayColor"].as<uint32_t>() & 0xFFFFFF;
    if (!st["monthColor"].isNull())   g_monthColor = st["monthColor"].as<uint32_t>() & 0xFFFFFF;
    if (!st["secColor"].isNull())     g_secColor = st["secColor"].as<uint32_t>() & 0xFFFFFF;

    JsonObjectConst net = st["net"].as<JsonObjectConst>();
    if (!net.isNull()) {
      g_net.dhcp = net["dhcp"] | true;
      strlcpy(g_net.ip,   net["ip"]   | "", sizeof(g_net.ip));
      strlcpy(g_net.gw,   net["gw"]   | "", sizeof(g_net.gw));
      strlcpy(g_net.mask, net["mask"] | "255.255.255.0", sizeof(g_net.mask));
      strlcpy(g_net.dns,  net["dns"]  | "", sizeof(g_net.dns));
    }

    settingsSanitize(s);
    g_set = s;
    settingsRequestSave();
  }

  JsonObjectConst bus = doc["bus"].as<JsonObjectConst>();
  if (!bus.isNull()) {
    if (!bus["host"].isNull()) strlcpy(g_bus.host, bus["host"] | "192.168.1.1", sizeof(g_bus.host));
    if (!bus["port"].isNull()) g_bus.port = bus["port"].as<uint16_t>() ? bus["port"].as<uint16_t>() : 8080;
    if (!bus["city"].isNull()) strlcpy(g_bus.city, bus["city"] | "yar", sizeof(g_bus.city));
    if (!bus["direct"].isNull()) transportSetDirect(bus["direct"].as<bool>());
    JsonArrayConst stops = bus["stops"].as<JsonArrayConst>();
    if (!stops.isNull() && stops.size() > 0) {
      String s1 = stops.size() > 0 ? String(stops[0] | "") : "";
      String s2 = stops.size() > 1 ? String(stops[1] | "") : "";
      String s3 = stops.size() > 2 ? String(stops[2] | "") : "";
      transportSaveStops(s1.length() ? s1.c_str() : nullptr,
                         s2.length() ? s2.c_str() : nullptr,
                         s3.length() ? s3.c_str() : nullptr);
    }
    settingsRequestSave();
  }

  wsensorsImportJson(doc["wsensors"].as<JsonObjectConst>());
  integrationsImportJson(doc["integrations"].as<JsonObjectConst>());
  telegramImportJson(doc["telegram"].as<JsonObjectConst>());
  smartImportJson(doc["smart"].as<JsonObjectConst>());
  extraImportJson(doc["v3"].as<JsonObjectConst>());
  v4ImportJson(doc["v4"].as<JsonObjectConst>());
  g_backupForceFlush = true;
  return true;
}

void backupRegisterWeb(AsyncWebServer& srv) {
  srv.on("/api/backup", HTTP_GET, [](AsyncWebServerRequest* r) {
    if (!integrationsAuth(r)) return;
    webSendPsram(r, 200, "application/json; charset=utf-8", backupBuildJson(),
                 "Content-Disposition", "attachment; filename=\"skycast-backup.json\"");
  });

  srv.on("/api/backup", HTTP_POST,
    [](AsyncWebServerRequest* r) {
      if (!integrationsAuth(r)) return;
      char* body = (char*)r->_tempObject;
      if (!body) { r->send(400, "text/plain; charset=utf-8", "Пустой файл"); return; }
      String err;
      if (!applyBackupJson(body, err)) {
        r->send(400, "text/plain; charset=utf-8", err);
        return;
      }
      r->send(200, "text/plain; charset=utf-8", "OK");
      restartAfterRestore(1800);  // даём loop() 1.8 с, чтобы сбросить все флаги в NVS!
    },
    nullptr,
    [](AsyncWebServerRequest* r, uint8_t* data, size_t len, size_t index, size_t total) {
      if (total == 0 || total > BACKUP_MAX_BYTES) return;
      if (index == 0) r->_tempObject = calloc(total + 1, 1);
      if (r->_tempObject && index + len <= total) memcpy((uint8_t*)r->_tempObject + index, data, len);
    });
}
