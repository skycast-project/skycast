#include "smart_home.h"
#include "web_psram.h"
#include "integrations.h"
#include "alarm.h"
#include <Preferences.h>
#include <ESPAsyncWebServer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <esp_heap_caps.h>

static SmartBtn*          g_btns  = nullptr;
static SmartInfo*         g_infos = nullptr;
static SmartMedia*        g_media = nullptr;
static SemaphoreHandle_t  g_mux = nullptr;
static volatile bool      g_savePending = false;
static volatile uint32_t  g_ver = 1;

static void bumpVer() { g_ver = g_ver + 1; }

static void ensureMux() {
  if (!g_mux) g_mux = xSemaphoreCreateMutex();
  if (!g_btns) {
    g_btns = (SmartBtn*)heap_caps_calloc(SMART_BTN_COUNT, sizeof(SmartBtn), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!g_btns) g_btns = (SmartBtn*)calloc(SMART_BTN_COUNT, sizeof(SmartBtn));
  }
  if (!g_infos) {
    g_infos = (SmartInfo*)heap_caps_calloc(SMART_INFO_COUNT, sizeof(SmartInfo), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!g_infos) g_infos = (SmartInfo*)calloc(SMART_INFO_COUNT, sizeof(SmartInfo));
  }
  if (!g_media) {
    g_media = (SmartMedia*)heap_caps_calloc(1, sizeof(SmartMedia), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!g_media) g_media = (SmartMedia*)calloc(1, sizeof(SmartMedia));
  }
}

struct SLock {
  SLock()  { ensureMux(); xSemaphoreTake(g_mux, portMAX_DELAY); }
  ~SLock() { xSemaphoreGive(g_mux); }
};

static void setDefaults() {
  const char* defLabels[SMART_BTN_COUNT]  = {"Свет зал", "Свет кухня", "Ночь дома", "Всё выкл", "Проветрить", "Сценарий"};
  const char* defTopics[SMART_BTN_COUNT]  = {
    "skycast/action/1", "skycast/action/2", "skycast/action/3",
    "skycast/action/4", "skycast/action/5", "skycast/action/6"
  };
  const uint32_t defCols[SMART_BTN_COUNT] = {0xFBBF24, 0x38BDF8, 0xA78BFA, 0xF87171, 0x34D399, 0xFB923C};

  for (int i = 0; i < SMART_BTN_COUNT; i++) {
    memset(&g_btns[i], 0, sizeof(SmartBtn));
    strlcpy(g_btns[i].label, defLabels[i], sizeof(g_btns[i].label));
    strlcpy(g_btns[i].topic, defTopics[i], sizeof(g_btns[i].topic));
    strlcpy(g_btns[i].payload, "TOGGLE", sizeof(g_btns[i].payload));
    g_btns[i].stateTopic[0] = 0;
    g_btns[i].color = defCols[i];
  }

  const char* defILab[SMART_INFO_COUNT] = {"Окна/двери", "Мощность", "CO2", "Статус дома"};
  const char* defITop[SMART_INFO_COUNT] = {"skycast/ha/windows", "skycast/ha/power", "skycast/ha/co2", "skycast/ha/status"};
  const char* defIUni[SMART_INFO_COUNT] = {"", "Вт", "ppm", ""};
  for (int i = 0; i < SMART_INFO_COUNT; i++) {
    memset(&g_infos[i], 0, sizeof(SmartInfo));
    strlcpy(g_infos[i].label, defILab[i], sizeof(g_infos[i].label));
    strlcpy(g_infos[i].topic, defITop[i], sizeof(g_infos[i].topic));
    strlcpy(g_infos[i].unit,  defIUni[i], sizeof(g_infos[i].unit));
  }

  if (g_media) {
    memset(g_media, 0, sizeof(SmartMedia));
    strlcpy(g_media->state, "idle", sizeof(g_media->state));
    g_media->volume = 50;
  }
}

static void saveNow() {
  SmartBtn  snap[SMART_BTN_COUNT];
  SmartInfo snapI[SMART_INFO_COUNT];
  {
    SLock l;
    if (!g_btns || !g_infos) return;
    memcpy(snap, g_btns, sizeof(snap));
    memcpy(snapI, g_infos, sizeof(snapI));
  }
  Preferences p;
  if (!p.begin("smart", false)) return;
  for (int i = 0; i < SMART_BTN_COUNT; i++) {
    String idx = String(i);
    p.putString(("l" + idx).c_str(), snap[i].label);
    p.putString(("t" + idx).c_str(), snap[i].topic);
    p.putString(("p" + idx).c_str(), snap[i].payload);
    p.putString(("s" + idx).c_str(), snap[i].stateTopic);
    p.putUInt(("c" + idx).c_str(), snap[i].color);
  }
  for (int i = 0; i < SMART_INFO_COUNT; i++) {
    String idx = String(i);
    p.putString(("il" + idx).c_str(), snapI[i].label);
    p.putString(("it" + idx).c_str(), snapI[i].topic);
    p.putString(("iu" + idx).c_str(), snapI[i].unit);
  }
  p.end();
}

void smartInit() {
  ensureMux();
  setDefaults();
  Preferences p;
  if (!p.begin("smart", true)) return;
  for (int i = 0; i < SMART_BTN_COUNT; i++) {
    String idx = String(i);
    if (p.isKey(("l" + idx).c_str())) {
      strlcpy(g_btns[i].label,      p.getString(("l" + idx).c_str(), g_btns[i].label).c_str(), sizeof(g_btns[i].label));
      strlcpy(g_btns[i].topic,      p.getString(("t" + idx).c_str(), g_btns[i].topic).c_str(), sizeof(g_btns[i].topic));
      strlcpy(g_btns[i].payload,    p.getString(("p" + idx).c_str(), g_btns[i].payload).c_str(), sizeof(g_btns[i].payload));
      strlcpy(g_btns[i].stateTopic, p.getString(("s" + idx).c_str(), "").c_str(), sizeof(g_btns[i].stateTopic));
      g_btns[i].color = p.getUInt(("c" + idx).c_str(), g_btns[i].color) & 0xFFFFFF;
    }
  }
  for (int i = 0; i < SMART_INFO_COUNT; i++) {
    String idx = String(i);
    if (p.isKey(("il" + idx).c_str())) {
      strlcpy(g_infos[i].label, p.getString(("il" + idx).c_str(), g_infos[i].label).c_str(), sizeof(g_infos[i].label));
      strlcpy(g_infos[i].topic, p.getString(("it" + idx).c_str(), g_infos[i].topic).c_str(), sizeof(g_infos[i].topic));
      strlcpy(g_infos[i].unit,  p.getString(("iu" + idx).c_str(), g_infos[i].unit).c_str(),  sizeof(g_infos[i].unit));
    }
  }
  p.end();
}

void smartTick() {
  if (g_savePending) {
    g_savePending = false;
    saveNow();
  }
}

int smartBtnCount() { return SMART_BTN_COUNT; }

bool smartGetBtn(int idx, SmartBtn& out) {
  if (idx < 0 || idx >= SMART_BTN_COUNT) return false;
  SLock l;
  out = g_btns[idx];
  return true;
}

String smartBtnStateTopic(int idx) {
  if (idx < 0 || idx >= SMART_BTN_COUNT) return "";
  SLock l;
  return String(g_btns[idx].stateTopic);
}

bool smartGetInfo(int idx, SmartInfo& out) {
  if (idx < 0 || idx >= SMART_INFO_COUNT) return false;
  SLock l;
  out = g_infos[idx];
  return true;
}

String smartInfoTopic(int idx) {
  if (idx < 0 || idx >= SMART_INFO_COUNT) return "";
  SLock l;
  return String(g_infos[idx].topic);
}

void smartGetMedia(SmartMedia& out) {
  SLock l;
  if (g_media) out = *g_media;
  else         memset(&out, 0, sizeof(out));
}

bool smartMediaCmd(const char* cmd) {
  if (!cmd || !cmd[0]) return false;
  IntegrationsConfig c = getIntegrationsConfig();
  String base = c.mqttBase.length() ? c.mqttBase : String("skycast");
  while (base.endsWith("/")) base.remove(base.length() - 1);
  String topic = base + "/media/cmd";
  bool ok = integrationsPublishMqtt(topic.c_str(), cmd, false);
  // Также оптимистично обновляем локальное отображение state/volume
  {
    SLock l;
    if (g_media) {
      if (strcmp(cmd, "play_pause") == 0) {
        if (strcmp(g_media->state, "playing") == 0) strlcpy(g_media->state, "paused", sizeof(g_media->state));
        else                                       strlcpy(g_media->state, "playing", sizeof(g_media->state));
        bumpVer();
      } else if (strcmp(cmd, "vol_up") == 0) {
        g_media->volume = min(100, g_media->volume + 5);
        bumpVer();
      } else if (strcmp(cmd, "vol_down") == 0) {
        g_media->volume = max(0, g_media->volume - 5);
        bumpVer();
      }
    }
  }
  return ok;
}

bool smartPressBtn(int idx) {
  if (idx < 0 || idx >= SMART_BTN_COUNT) return false;
  String topic, payload;
  {
    SLock l;
    topic = g_btns[idx].topic;
    payload = g_btns[idx].payload;
    g_btns[idx].lastPressMs = millis() ? millis() : 1;
    if (!g_btns[idx].stateTopic[0] && payload.equalsIgnoreCase("TOGGLE")) {
      g_btns[idx].stateOn = !g_btns[idx].stateOn;
    }
    bumpVer();
  }
  topic.trim();
  if (!topic.length()) return false;
  return integrationsPublishMqtt(topic.c_str(), payload.c_str());
}

void smartOnMqttMessage(const char* topic, const char* payload) {
  if (!topic || !topic[0]) return;
  String p = payload ? String(payload) : String("");
  p.trim();
  String pl = p;
  pl.toLowerCase();

  SLock l;
  bool changed = false;

  // 1) Инфо-плитки HA
  for (int i = 0; i < SMART_INFO_COUNT; i++) {
    if (g_infos[i].topic[0] && strcmp(g_infos[i].topic, topic) == 0) {
      strlcpy(g_infos[i].value, p.c_str(), sizeof(g_infos[i].value));
      g_infos[i].hasVal = p.length() > 0;
      g_infos[i].updatedMs = millis();
      changed = true;
    }
  }

  // 2) Медиаплеер HA: <base>/media[/title|artist|source|state|progress|volume]
  const char* mp = strstr(topic, "/media");
  if (g_media && mp) {
    const char* sub = mp + 6;
    if (sub[0] == 0 && p.startsWith("{")) {
      JsonDocument d;
      if (!deserializeJson(d, p)) {
        if (!d["title"].isNull())    strlcpy(g_media->title,  d["title"] | "",  sizeof(g_media->title));
        if (!d["artist"].isNull())   strlcpy(g_media->artist, d["artist"] | "", sizeof(g_media->artist));
        if (!d["source"].isNull())   strlcpy(g_media->source, d["source"] | "", sizeof(g_media->source));
        if (!d["state"].isNull())    strlcpy(g_media->state,  d["state"] | "idle", sizeof(g_media->state));
        if (!d["progress"].isNull()) g_media->progress = constrain(d["progress"].as<int>(), 0, 100);
        if (!d["volume"].isNull())   g_media->volume   = constrain(d["volume"].as<int>(), 0, 100);
        g_media->hasData = true;
        g_media->updatedMs = millis();
        changed = true;
      }
    } else if (strcmp(sub, "/title") == 0) {
      strlcpy(g_media->title, p.c_str(), sizeof(g_media->title));
      g_media->hasData = true; g_media->updatedMs = millis(); changed = true;
    } else if (strcmp(sub, "/artist") == 0) {
      strlcpy(g_media->artist, p.c_str(), sizeof(g_media->artist));
      g_media->hasData = true; g_media->updatedMs = millis(); changed = true;
    } else if (strcmp(sub, "/source") == 0) {
      strlcpy(g_media->source, p.c_str(), sizeof(g_media->source));
      g_media->hasData = true; g_media->updatedMs = millis(); changed = true;
    } else if (strcmp(sub, "/state") == 0) {
      strlcpy(g_media->state, pl.c_str(), sizeof(g_media->state));
      g_media->hasData = true; g_media->updatedMs = millis(); changed = true;
    } else if (strcmp(sub, "/progress") == 0) {
      g_media->progress = constrain(p.toInt(), 0, 100);
      g_media->hasData = true; g_media->updatedMs = millis(); changed = true;
    } else if (strcmp(sub, "/volume") == 0) {
      int v = p.toInt();
      if (p.indexOf('.') >= 0 && p.toFloat() <= 1.01f) v = (int)lroundf(p.toFloat() * 100.0f);
      g_media->volume = constrain(v, 0, 100);
      g_media->hasData = true; g_media->updatedMs = millis(); changed = true;
    }
  }

  // 3) Состояния 6 кнопок Умного дома
  bool isOn = (pl == "on" || pl == "1" || pl == "true" || pl == "вкл" || pl == "open" ||
               pl.indexOf("\"state\":\"on\"") >= 0);
  bool isOff = (pl == "off" || pl == "0" || pl == "false" || pl == "выкл" || pl == "closed" ||
                pl.indexOf("\"state\":\"off\"") >= 0);
  if (isOn || isOff) {
    for (int i = 0; i < SMART_BTN_COUNT; i++) {
      if (g_btns[i].stateTopic[0] && strcmp(g_btns[i].stateTopic, topic) == 0) {
        if (g_btns[i].stateOn != isOn) {
          g_btns[i].stateOn = isOn;
          changed = true;
        }
      }
    }
  }

  if (changed) bumpVer();
}

uint32_t smartVersion() { return g_ver; }

void smartExportJson(JsonObject out) {
  SLock l;
  JsonArray arr = out["buttons"].to<JsonArray>();
  for (int i = 0; i < SMART_BTN_COUNT; i++) {
    JsonObject o = arr.add<JsonObject>();
    o["label"] = g_btns[i].label;
    o["topic"] = g_btns[i].topic;
    o["payload"] = g_btns[i].payload;
    o["stateTopic"] = g_btns[i].stateTopic;
    o["color"] = g_btns[i].color;
  }
  JsonArray ia = out["info"].to<JsonArray>();
  for (int i = 0; i < SMART_INFO_COUNT; i++) {
    JsonObject o = ia.add<JsonObject>();
    o["label"] = g_infos[i].label;
    o["topic"] = g_infos[i].topic;
    o["unit"]  = g_infos[i].unit;
  }
}

void smartImportJson(JsonObjectConst in) {
  if (in.isNull()) return;
  {
    SLock l;
    JsonArrayConst arr = in["buttons"].as<JsonArrayConst>();
    if (!arr.isNull()) {
      int i = 0;
      for (JsonObjectConst o : arr) {
        if (i >= SMART_BTN_COUNT) break;
        strlcpy(g_btns[i].label, o["label"] | g_btns[i].label, sizeof(g_btns[i].label));
        strlcpy(g_btns[i].topic, o["topic"] | g_btns[i].topic, sizeof(g_btns[i].topic));
        strlcpy(g_btns[i].payload, o["payload"] | g_btns[i].payload, sizeof(g_btns[i].payload));
        strlcpy(g_btns[i].stateTopic, o["stateTopic"] | "", sizeof(g_btns[i].stateTopic));
        if (!o["color"].isNull()) g_btns[i].color = o["color"].as<uint32_t>() & 0xFFFFFF;
        i++;
      }
    }
    JsonArrayConst ia = in["info"].as<JsonArrayConst>();
    if (!ia.isNull()) {
      int i = 0;
      for (JsonObjectConst o : ia) {
        if (i >= SMART_INFO_COUNT) break;
        strlcpy(g_infos[i].label, o["label"] | g_infos[i].label, sizeof(g_infos[i].label));
        strlcpy(g_infos[i].topic, o["topic"] | g_infos[i].topic, sizeof(g_infos[i].topic));
        strlcpy(g_infos[i].unit,  o["unit"]  | g_infos[i].unit,  sizeof(g_infos[i].unit));
        i++;
      }
    }
    bumpVer();
  }
  g_savePending = true;
}

static String esc(const String& s) {
  String o; o.reserve(s.length() + 8);
  for (size_t i = 0; i < s.length(); i++) {
    char c = s[i];
    if (c == '&') o += "&amp;";
    else if (c == '<') o += "&lt;";
    else if (c == '>') o += "&gt;";
    else if (c == '"') o += "&quot;";
    else o += c;
  }
  return o;
}

static String buildSmartPage(const String& notice) {
  SmartBtn  snap[SMART_BTN_COUNT];
  SmartInfo snapI[SMART_INFO_COUNT];
  {
    SLock l;
    memcpy(snap, g_btns, sizeof(snap));
    memcpy(snapI, g_infos, sizeof(snapI));
  }
  String h;
  h.reserve(10500);
  h += "<!DOCTYPE html><html lang=\"ru\"><head><meta charset=\"utf-8\">"
       "<link rel=\"icon\" type=\"image/png\" href=\"/logo.png\">"
       "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">"
       "<title>Умный дом — SKYCAST</title><link rel=\"stylesheet\" href=\"/style.css\">"
       "<style>.ok{background:#1d4d2b;border-radius:10px;padding:10px;margin:10px 0}</style></head><body><div class=\"wrap\">"
       "<nav class=\"nav\"><a href=\"/\">🏠 Дашборд</a><a href=\"/settings\">⚙ Настройки</a>"
       "<a href=\"/settings/integrations\">📡 Интеграции</a><a href=\"/settings/sensors\">🌡 Датчики</a>"
       "<a href=\"/settings/telegram\">✉ Telegram</a><a href=\"/update\">🔄 Прошивка</a></nav>"
       "<h1><img src=\"/logo.png\" alt=\"\" style=\"height:34px;vertical-align:middle;margin-right:10px;border-radius:6px\">Умный дом 2.0 (HA MQTT)</h1>";
  if (notice.length()) h += "<div class=\"ok\">" + notice + "</div>";

  h += "<div class=\"card\"><div class=\"card-h\"><span class=\"card-t\">MQTT</span><span class=\"badge\">" +
       esc(integrationsMqttStatus()) + "</span></div>"
       "<p class=\"hint\"><b>6 кнопок</b> — управление светом и сценариями. <b>4 инфо-плитки</b> — живые значения из HA (окна/двери, мощность Вт, CO₂, статус стирки).</p>"
       "<p class=\"hint\"><b>Экран «Сейчас играет»:</b> публикуйте из HA JSON <code>{\"title\":\"...\",\"artist\":\"...\",\"source\":\"Яндекс\",\"state\":\"playing\",\"progress\":40,\"volume\":60}</code> в <code>&lt;base&gt;/media</code> (или отдельные топики <code>/media/title</code>, <code>/artist</code>, <code>/state</code>). Кнопки плеера шлют <code>prev</code>/<code>play_pause</code>/<code>next</code>/<code>vol_down</code>/<code>vol_up</code> в <code>&lt;base&gt;/media/cmd</code>.</p></div>";

  h += "<form method=\"POST\" action=\"/settings/smart\">";
  h += "<div class=\"card\"><div class=\"card-h\"><span class=\"card-t\">📊 4 инфо-плитки Home Assistant</span></div>";
  for (int i = 0; i < SMART_INFO_COUNT; i++) {
    String n = String(i);
    h += "<div class=\"field\"><label class=\"lbl\">Плитка " + String(i + 1) + " — подпись / MQTT-топик / ед. изм.</label>"
         "<div style=\"display:grid;grid-template-columns:1fr 1.6fr 72px;gap:8px\">"
         "<input type=\"text\" name=\"il" + n + "\" maxlength=\"23\" value=\"" + esc(snapI[i].label) + "\" placeholder=\"Мощность\">"
         "<input type=\"text\" name=\"it" + n + "\" maxlength=\"95\" value=\"" + esc(snapI[i].topic) + "\" placeholder=\"skycast/ha/power\">"
         "<input type=\"text\" name=\"iu" + n + "\" maxlength=\"11\" value=\"" + esc(snapI[i].unit) + "\" placeholder=\"Вт\">"
         "</div></div>";
  }
  h += "</div>";

  for (int i = 0; i < SMART_BTN_COUNT; i++) {
    char hex[8];
    snprintf(hex, sizeof(hex), "#%06X", (unsigned)(snap[i].color & 0xFFFFFF));
    String n = String(i);
    h += "<div class=\"card\"><div class=\"card-h\"><span class=\"card-t\">Кнопка " + String(i + 1) +
         "</span><button type=\"button\" class=\"chip-btn\" onclick=\"testBtn(" + n + ")\">▶ Тест</button></div>";
    h += "<div class=\"field\"><label class=\"lbl\">Подпись на плитке</label>"
         "<input type=\"text\" name=\"l" + n + "\" maxlength=\"31\" value=\"" + esc(snap[i].label) + "\"></div>";
    h += "<div class=\"field\"><label class=\"lbl\">MQTT-топик команды</label>"
         "<input type=\"text\" name=\"t" + n + "\" maxlength=\"95\" value=\"" + esc(snap[i].topic) + "\" placeholder=\"home/light/set\"></div>";
    h += "<div class=\"field\"><label class=\"lbl\">Payload (сообщение)</label>"
         "<input type=\"text\" name=\"p" + n + "\" maxlength=\"47\" value=\"" + esc(snap[i].payload) + "\" placeholder=\"TOGGLE\"></div>";
    h += "<div class=\"field\"><label class=\"lbl\">Топик состояния (необязательно)</label>"
         "<input type=\"text\" name=\"s" + n + "\" maxlength=\"95\" value=\"" + esc(snap[i].stateTopic) + "\" placeholder=\"home/light/state\"></div>";
    h += "<div class=\"color-row\"><span>Цвет акцента</span><input type=\"color\" name=\"c" + n + "\" value=\"" + hex + "\"></div>";
    h += "</div>";
  }
  h += "<button type=\"submit\" class=\"primary\">💾 Сохранить настройки Умного дома</button></form>";
  h += "<script>async function testBtn(i){const r=await fetch('/api/smart/press?i='+i,{method:'POST'});"
       "alert(r.ok?'MQTT-команда отправлена!':'Ошибка: проверьте подключение MQTT');}</script></div></body></html>";
  return h;
}

void smartRegisterWeb(AsyncWebServer& srv) {
  srv.on("/settings/smart", HTTP_GET, [](AsyncWebServerRequest* r) {
    if (!integrationsAuth(r)) return;
    webSendPsram(r, 200, "text/html; charset=utf-8", buildSmartPage(r->hasParam("ok") ? "Сохранено" : ""));
  });

  srv.on("/settings/smart", HTTP_POST, [](AsyncWebServerRequest* r) {
    if (!integrationsAuth(r)) return;
    auto P = [&](const String& k) -> String {
      return r->hasParam(k, true) ? r->getParam(k, true)->value() : String("");
    };
    {
      SLock l;
      for (int i = 0; i < SMART_BTN_COUNT; i++) {
        String n = String(i);
        String lb = P("l" + n); lb.trim();
        String tp = P("t" + n); tp.trim();
        String pl = P("p" + n); pl.trim();
        String st = P("s" + n); st.trim();
        String cl = P("c" + n);
        strlcpy(g_btns[i].label, lb.c_str(), sizeof(g_btns[i].label));
        strlcpy(g_btns[i].topic, tp.c_str(), sizeof(g_btns[i].topic));
        strlcpy(g_btns[i].payload, pl.c_str(), sizeof(g_btns[i].payload));
        strlcpy(g_btns[i].stateTopic, st.c_str(), sizeof(g_btns[i].stateTopic));
        if (cl.length() == 7 && cl[0] == '#') {
          g_btns[i].color = (uint32_t)strtoul(cl.c_str() + 1, nullptr, 16) & 0xFFFFFF;
        }
      }
      for (int i = 0; i < SMART_INFO_COUNT; i++) {
        String n = String(i);
        String lb = P("il" + n); lb.trim();
        String tp = P("it" + n); tp.trim();
        String un = P("iu" + n); un.trim();
        strlcpy(g_infos[i].label, lb.c_str(), sizeof(g_infos[i].label));
        strlcpy(g_infos[i].topic, tp.c_str(), sizeof(g_infos[i].topic));
        strlcpy(g_infos[i].unit,  un.c_str(), sizeof(g_infos[i].unit));
      }
      bumpVer();
    }
    g_savePending = true;
    integrationsResubscribeSmart();
    r->redirect("/settings/smart?ok=1");
  });

  srv.on("/api/smart", HTTP_GET, [](AsyncWebServerRequest* r) {
    if (!integrationsAuth(r)) return;
    JsonDocument doc;
    JsonArray arr = doc["buttons"].to<JsonArray>();
    JsonArray ia  = doc["info"].to<JsonArray>();
    {
      SLock l;
      for (int i = 0; i < SMART_BTN_COUNT; i++) {
        JsonObject o = arr.add<JsonObject>();
        o["i"] = i;
        o["label"] = g_btns[i].label;
        o["topic"] = g_btns[i].topic;
        o["on"] = g_btns[i].stateOn;
        char hex[8];
        snprintf(hex, sizeof(hex), "#%06X", (unsigned)(g_btns[i].color & 0xFFFFFF));
        o["color"] = hex;
      }
      for (int i = 0; i < SMART_INFO_COUNT; i++) {
        JsonObject o = ia.add<JsonObject>();
        o["label"] = g_infos[i].label;
        o["value"] = g_infos[i].hasVal ? g_infos[i].value : "";
        o["unit"]  = g_infos[i].unit;
      }
    }
    uint32_t rem = 0, tot = 0;
    char lbl[48] = "";
    bool run = timerIsRunning(rem, tot, lbl, sizeof(lbl));
    JsonObject tm = doc["timer"].to<JsonObject>();
    tm["running"] = run;
    tm["ringing"] = timerIsRinging();
    tm["rem_s"] = rem;
    tm["total_s"] = tot;
    tm["label"] = run ? lbl : timerLabel();

    String out;
    serializeJson(doc, out);
    webSendPsram(r, 200, "application/json", out);
  });

  srv.on("/api/smart/press", HTTP_POST, [](AsyncWebServerRequest* r) {
    if (!integrationsAuth(r)) return;
    int idx = r->hasParam("i") ? r->getParam("i")->value().toInt()
            : (r->hasParam("i", true) ? r->getParam("i", true)->value().toInt() : -1);
    bool ok = smartPressBtn(idx);
    r->send(ok ? 200 : 400, "application/json", ok ? "{\"ok\":true}" : "{\"ok\":false}");
  });

  srv.on("/api/timer", HTTP_POST, [](AsyncWebServerRequest* r) {
    if (!integrationsAuth(r)) return;
    auto P = [&](const char* k) -> String {
      if (r->hasParam(k)) return r->getParam(k)->value();
      if (r->hasParam(k, true)) return r->getParam(k, true)->value();
      return "";
    };
    String act = P("action");
    if (act == "stop") {
      timerStop();
    } else if (act == "ack") {
      timerAck();
    } else {
      int m = P("m").toInt();
      int s = P("s").toInt();
      int total = m * 60 + s;
      String lbl = P("label");
      if (total <= 0) timerStop();
      else timerStart((uint32_t)total, lbl.length() ? lbl.c_str() : "Кухонный таймер");
    }
    r->send(200, "application/json", "{\"ok\":true}");
  });
}
