#include "wsensors.h"
#include "web_psram.h"
#include "integrations.h"
#include "v4_data.h"
#include <Preferences.h>
#include <WiFi.h>
#include <WiFiUdp.h>
#include <ArduinoJson.h>
#include <ESPAsyncWebServer.h>
#include <math.h>

#define WS_MAX        12      // датчиков (позиций "id/n")
#define WS_KEYLEN     32
#define WS_LABLEN     64
#define WS_BODY_MAX   2048
#define DISCOVER_PORT 42175

static const char* DISCOVER_REPLY = "SKYCAST-DISCOVER/1";

struct WsEntry {                 // сохраняется в NVS
  char    key[WS_KEYLEN];        // "id/n"
  char    label[WS_LABLEN];      // название в строке (пусто - показывать ключ)
  uint8_t show;                  // показывать в бегущей строке
  uint8_t main;                  // основной (для экранов)
  float   offT, offH, offP;      // поправки
};

struct WsCfg {
  uint32_t magic;
  uint8_t  lineOn;
  uint8_t  speed;
  uint16_t staleMin;             // 0 - не скрывать
  uint32_t rgb;
  char     secret[24];           // ключ передатчика (пусто - без проверки)
  WsEntry  e[WS_MAX];
};
static const uint32_t WS_MAGIC = 0x57530002;

struct WsLive {
  float    t, h, p, battV;
  uint32_t ms;                   // 0 = данных нет
  int      rssi;
};

static WsCfg    g_c;
static uint32_t g_homeMask = 0;
static uint8_t  g_src[3] = {0, 0, 0};   // источники для «Дома»: темп, влажн, давл
static WsLive   g_l[WS_MAX];
static SemaphoreHandle_t g_mux = nullptr;
static volatile bool g_savePending = false;
static uint32_t g_okCount = 0, g_badCount = 0;
static String   g_lastErr;

static WiFiUDP  g_udp;
static bool     g_udpReady = false;
static uint32_t g_lastBeaconMs = 0;

struct Lock {
  Lock()  { if (g_mux) xSemaphoreTake(g_mux, portMAX_DELAY); }
  ~Lock() { if (g_mux) xSemaphoreGive(g_mux); }
};

static void saveCfgNow() {
  WsCfg snap;
  uint32_t hmask;
  uint8_t src[3];
  {
    Lock l;
    snap = g_c;
    hmask = g_homeMask;
    src[0] = g_src[0]; src[1] = g_src[1]; src[2] = g_src[2];
  }
  Preferences p;
  if (!p.begin("wsens", false)) return;
  p.putBytes("cfg", &snap, sizeof(snap));
  p.putUInt("homes", hmask);
  p.putUChar("src0", src[0]);
  p.putUChar("src1", src[1]);
  p.putUChar("src2", src[2]);
  p.end();
}

static void requestSave() {
  g_savePending = true;
}

static void defaults() {
  memset(&g_c, 0, sizeof(g_c));
  g_c.magic = WS_MAGIC;
  g_c.lineOn = 1;
  g_c.speed = 5;
  g_c.staleMin = 35;
  g_c.rgb = 0xFFB040;
}

void wsensorsInit() {
  if (!g_mux) g_mux = xSemaphoreCreateMutex();
  for (int i = 0; i < WS_MAX; i++) g_l[i] = WsLive{NAN, NAN, NAN, NAN, 0, 0};
  defaults();
  {
    Preferences ph;
    if (ph.begin("wsens", true)) {
      g_homeMask = ph.getUInt("homes", 0);
      g_src[0] = ph.getUChar("src0", 0);
      g_src[1] = ph.getUChar("src1", 0);
      g_src[2] = ph.getUChar("src2", 0);
      ph.end();
    }
  }
  Preferences p;
  if (p.begin("wsens", true)) {
    WsCfg tmp;
    if (p.getBytesLength("cfg") == sizeof(tmp) && p.getBytes("cfg", &tmp, sizeof(tmp)) == sizeof(tmp) && tmp.magic == WS_MAGIC) g_c = tmp;
    p.end();
  }
  bool bump = false;
  Preferences q;
  if (q.begin("wsens", false)) {
    if (!q.isKey("stale35")) {
      if (g_c.staleMin == 15) { g_c.staleMin = 35; bump = true; }
      q.putBool("stale35", true);
    }
    q.end();
  }
  if (bump) saveCfgNow();
}

void wsensorsStartDiscovery() {
  if (g_udpReady) return;
  if (g_udp.begin(DISCOVER_PORT)) {
    g_udpReady = true;
    g_lastBeaconMs = 0;
    Serial.printf("UDP-автопоиск датчиков запущен на порту %u (%s)\n", DISCOVER_PORT, DISCOVER_REPLY);
  }
}

void wsensorsTick() {
  // 1) Безопасное отложенное сохранение в NVS на основном ядре
  if (g_savePending) {
    g_savePending = false;
    saveCfgNow();
  }

  // 2) UDP-маячок автопоиска (42175) для датчиков без привязки к IP
  if (!g_udpReady || WiFi.status() != WL_CONNECTED) return;

  // Отвечаем на входящие запросы датчиков (SKYCAST-PROBE / HUB75-PROBE / DISCOVER)
  int sz = g_udp.parsePacket();
  if (sz > 0) {
    char buf[32];
    int n = g_udp.read(buf, min(sz, (int)sizeof(buf) - 1));
    if (n > 0) {
      buf[n] = 0;
      if (strstr(buf, "DISCOVER") || strstr(buf, "PROBE") || strstr(buf, "SKYCAST") || strstr(buf, "HUB75")) {
        // Не отвечаем самим себе
        if (g_udp.remoteIP() != WiFi.localIP()) {
          g_udp.beginPacket(g_udp.remoteIP(), g_udp.remotePort());
          g_udp.write((const uint8_t*)DISCOVER_REPLY, strlen(DISCOVER_REPLY));
          g_udp.endPacket();
        }
      }
    }
  }

  // Широковещательный маячок раз в 60 секунд (прямые PROBE-запросы от датчиков отвечаются мгновенно выше!)
  uint32_t now = millis();
  if (g_lastBeaconMs == 0 || (uint32_t)(now - g_lastBeaconMs) >= 60000UL) {
    g_lastBeaconMs = now ? now : 1;
    IPAddress bcast(255, 255, 255, 255);
    g_udp.beginPacket(bcast, DISCOVER_PORT);
    g_udp.write((const uint8_t*)DISCOVER_REPLY, strlen(DISCOVER_REPLY));
    g_udp.endPacket();
  }
}

static int findIdx(const char* key) {
  for (int i = 0; i < WS_MAX; i++) if (g_c.e[i].key[0] && strcmp(g_c.e[i].key, key) == 0) return i;
  return -1;
}

static int addIdx(const char* key) {
  for (int i = 0; i < WS_MAX; i++) if (!g_c.e[i].key[0]) {
    memset(&g_c.e[i], 0, sizeof(WsEntry));
    strlcpy(g_c.e[i].key, key, WS_KEYLEN);
    g_c.e[i].show = 1;
    g_l[i] = WsLive{NAN, NAN, NAN, NAN, 0, 0};
    return i;
  }
  return -1;
}

static bool ingest(const String& id, const String& nameIn, float t, float h, float p, float battV, int rssi) {
  String name = nameIn.length() ? nameIn : String("sens");
  String key = id + "/" + name;
  if (id.length() == 0 || key.length() >= WS_KEYLEN) { g_lastErr = "плохой id/n"; return false; }
  if (!isnan(t) && (t < -80 || t > 100)) t = NAN;
  if (!isnan(h) && (h < 0 || h > 100)) h = NAN;
  if (!isnan(p) && (p < 300 || p > 1100)) p = NAN;
  if (!isnan(battV) && (battV < 0.5f || battV > 6.5f)) battV = NAN;
  if (isnan(t) && isnan(h) && isnan(p) && isnan(battV)) { g_lastErr = "нет значений в " + key; return false; }
  Lock l;
  int i = findIdx(key.c_str());
  bool created = false;
  if (i < 0) {
    i = addIdx(key.c_str());
    if (i < 0) { g_lastErr = "слишком много датчиков (максимум " + String(WS_MAX) + ")"; return false; }
    created = true;
  }
  g_l[i].t = isnan(t) ? NAN : t + g_c.e[i].offT;
  g_l[i].h = isnan(h) ? NAN : constrain(h + g_c.e[i].offH, 0.0f, 100.0f);
  g_l[i].p = isnan(p) ? NAN : p + g_c.e[i].offP;
  g_l[i].battV = battV;
  g_l[i].ms = millis() ? millis() : 1;
  g_l[i].rssi = rssi;
  if (created) requestSave();
  return true;
}

static bool secretOk(const String& k) {
  Lock l;
  return g_c.secret[0] == 0 || k == g_c.secret;
}

static void copyUtf8(char* dst, const char* src, size_t n) {
  strlcpy(dst, src, n);
  size_t l = strlen(dst);
  if (l + 1 >= n && l > 0) {
    size_t i = l;
    while (i > 0 && (((uint8_t)dst[i - 1]) & 0xC0) == 0x80) i--;
    if (i > 0 && (((uint8_t)dst[i - 1]) & 0x80)) {
      uint8_t lead = (uint8_t)dst[i - 1];
      size_t need = (lead >= 0xF0) ? 4 : (lead >= 0xE0) ? 3 : 2;
      if (l - (i - 1) < need) dst[i - 1] = 0;
    }
  }
}

static float jf(JsonVariantConst v) { return v.isNull() ? NAN : v.as<float>(); }

// ---------------- строка для бегущей строки ----------------
String wsensorsLineText() {
  Lock l;
  if (!g_c.lineOn) return "";
  uint32_t now = millis();
  uint32_t stale = (uint32_t)g_c.staleMin * 60000UL;
  String out;
  for (int i = 0; i < WS_MAX; i++) {
    if (!g_c.e[i].key[0] || !g_c.e[i].show || g_l[i].ms == 0) continue;
    if (stale && now - g_l[i].ms > stale) continue;
    char b[96];
    String part = g_c.e[i].label[0] ? String(g_c.e[i].label) : String(g_c.e[i].key);
    if (!isnan(g_l[i].t)) { snprintf(b, sizeof(b), " %+.1f°C", (double)g_l[i].t); part += b; }
    if (!isnan(g_l[i].h)) { snprintf(b, sizeof(b), " %d%%", (int)lroundf(g_l[i].h)); part += b; }
    if (!isnan(g_l[i].p)) { snprintf(b, sizeof(b), " %d мм рт.ст.", (int)lroundf(v4PresAdjustHpa(g_l[i].p) * 0.750062f)); part += b; }
    if (out.length()) out += ",  ";
    out += part;
  }
  if (out.length()) out += "   ";
  return out;
}

uint32_t wsensorsLineColor() { Lock l; return g_c.rgb; }
int wsensorsLineSpeed() { Lock l; return g_c.speed < 1 ? 5 : (g_c.speed > 10 ? 10 : g_c.speed); }

int wsensorsSrc(int metric) {
  Lock l;
  return (metric >= 0 && metric < 3) ? g_src[metric] : 0;
}

bool wsensorsPick(int sel, float& t, float& h, float& p) {
  Lock l;
  const uint32_t now = millis(), stale = (uint32_t)g_c.staleMin * 60000UL;
  int seen = 0;
  for (int i = 0; i < WS_MAX; i++) {
    if (!g_c.e[i].key[0]) continue;
    if (g_l[i].ms == 0) continue;
    if (stale && now - g_l[i].ms > stale) continue;
    seen++;
    if (sel > 0 && seen != sel) continue;
    t = g_l[i].t; h = g_l[i].h; p = isnan(g_l[i].p) ? NAN : v4PresAdjustHpa(g_l[i].p);
    return true;
  }
  return false;
}

bool wsensorsHome(float& t, float& h, float& p) {
  Lock l;
  uint32_t now = millis(), stale = (uint32_t)g_c.staleMin * 60000UL;
  for (int i = 0; i < WS_MAX; i++) {
    if (!g_c.e[i].key[0] || !(g_homeMask & (1u << i)) || g_l[i].ms == 0) continue;
    if (stale && now - g_l[i].ms > stale) continue;
    t = g_l[i].t; h = g_l[i].h; p = isnan(g_l[i].p) ? NAN : v4PresAdjustHpa(g_l[i].p);
    return true;
  }
  return false;
}

bool wsensorsMain(float& t, float& h, float& p) {
  Lock l;
  uint32_t now = millis(), stale = (uint32_t)g_c.staleMin * 60000UL;
  for (int i = 0; i < WS_MAX; i++) {
    if (!g_c.e[i].key[0] || !g_c.e[i].main || g_l[i].ms == 0) continue;
    if (stale && now - g_l[i].ms > stale) continue;
    t = g_l[i].t; h = g_l[i].h; p = isnan(g_l[i].p) ? NAN : v4PresAdjustHpa(g_l[i].p);
    return true;
  }
  return false;
}

bool wsensorsRawPressureHpa(float& outRawHpa) {
  Lock l;
  uint32_t now = millis(), stale = (uint32_t)g_c.staleMin * 60000UL;
  for (int pass = 0; pass < 3; pass++) {
    for (int i = 0; i < WS_MAX; i++) {
      if (!g_c.e[i].key[0] || g_l[i].ms == 0 || isnan(g_l[i].p)) continue;
      if (stale && now - g_l[i].ms > stale) continue;
      if (pass == 0 && !g_c.e[i].main) continue;
      if (pass == 1 && !(g_homeMask & (1u << i))) continue;
      outRawHpa = g_l[i].p;
      return true;
    }
  }
  return false;
}

int wsensorsCount() {
  Lock l;
  int n = 0;
  for (int i = 0; i < WS_MAX; i++) if (g_c.e[i].key[0]) n++;
  return n;
}

bool wsensorsInfo(int idx, String& key, String& label) {
  Lock l;
  int n = 0;
  for (int i = 0; i < WS_MAX; i++) {
    if (!g_c.e[i].key[0]) continue;
    if (n++ == idx) { key = g_c.e[i].key; label = g_c.e[i].label; return true; }
  }
  return false;
}

bool wsensorsValues(int idx, float& t, float& h, float& p, uint32_t& ageMs) {
  Lock l;
  int n = 0;
  for (int i = 0; i < WS_MAX; i++) {
    if (!g_c.e[i].key[0]) continue;
    if (n++ == idx) {
      t = g_l[i].t; h = g_l[i].h; p = isnan(g_l[i].p) ? NAN : v4PresAdjustHpa(g_l[i].p);
      ageMs = g_l[i].ms == 0 ? 0 : (uint32_t)(millis() - g_l[i].ms);
      return true;
    }
  }
  return false;
}

bool wsensorsExtra(int idx, float& battV, int& rssi) {
  Lock l;
  int n = 0;
  for (int i = 0; i < WS_MAX; i++) {
    if (!g_c.e[i].key[0]) continue;
    if (n++ == idx) {
      battV = g_l[i].battV;
      rssi = g_l[i].rssi;
      return true;
    }
  }
  return false;
}

int wsensorsStaleMin() {
  Lock l;
  return g_c.staleMin;
}

void wsensorsExportJson(JsonObject out) {
  Lock l;
  out["lineOn"] = (g_c.lineOn != 0);
  out["speed"] = g_c.speed;
  out["staleMin"] = g_c.staleMin;
  out["rgb"] = g_c.rgb;
  out["secret"] = g_c.secret;
  out["homeMask"] = g_homeMask;
  JsonArray src = out["src"].to<JsonArray>();
  src.add(g_src[0]); src.add(g_src[1]); src.add(g_src[2]);
  JsonArray arr = out["entries"].to<JsonArray>();
  for (int i = 0; i < WS_MAX; i++) {
    if (!g_c.e[i].key[0]) continue;
    JsonObject o = arr.add<JsonObject>();
    o["key"] = g_c.e[i].key;
    o["label"] = g_c.e[i].label;
    o["show"] = (g_c.e[i].show != 0);
    o["main"] = (g_c.e[i].main != 0);
    o["offT"] = g_c.e[i].offT;
    o["offH"] = g_c.e[i].offH;
    o["offP"] = g_c.e[i].offP;
  }
}

void wsensorsImportJson(JsonObjectConst in) {
  if (in.isNull()) return;
  Lock l;
  defaults();
  if (!in["lineOn"].isNull()) g_c.lineOn = in["lineOn"].as<bool>() ? 1 : 0;
  if (!in["speed"].isNull()) g_c.speed = constrain(in["speed"].as<int>(), 1, 10);
  if (!in["staleMin"].isNull()) g_c.staleMin = constrain(in["staleMin"].as<int>(), 0, 1440);
  if (!in["rgb"].isNull()) g_c.rgb = in["rgb"].as<uint32_t>() & 0xFFFFFF;
  if (!in["secret"].isNull()) strlcpy(g_c.secret, in["secret"] | "", sizeof(g_c.secret));
  if (!in["homeMask"].isNull()) g_homeMask = in["homeMask"].as<uint32_t>();
  JsonArrayConst src = in["src"].as<JsonArrayConst>();
  if (!src.isNull() && src.size() >= 3) {
    g_src[0] = src[0].as<uint8_t>();
    g_src[1] = src[1].as<uint8_t>();
    g_src[2] = src[2].as<uint8_t>();
  }
  JsonArrayConst arr = in["entries"].as<JsonArrayConst>();
  if (!arr.isNull()) {
    int idx = 0;
    for (JsonObjectConst o : arr) {
      if (idx >= WS_MAX) break;
      const char* k = o["key"] | "";
      if (!k[0]) continue;
      strlcpy(g_c.e[idx].key, k, WS_KEYLEN);
      copyUtf8(g_c.e[idx].label, o["label"] | "", WS_LABLEN);
      g_c.e[idx].show = (o["show"] | true) ? 1 : 0;
      g_c.e[idx].main = (o["main"] | false) ? 1 : 0;
      g_c.e[idx].offT = o["offT"] | 0.0f;
      g_c.e[idx].offH = o["offH"] | 0.0f;
      g_c.e[idx].offP = o["offP"] | 0.0f;
      idx++;
    }
  }
  requestSave();
}

// ---------------- веб ----------------
static String esc(const String& s) {
  String o;
  for (unsigned i = 0; i < s.length(); i++) {
    char c = s[i];
    if (c == '&') o += "&amp;"; else if (c == '<') o += "&lt;"; else if (c == '>') o += "&gt;"; else if (c == '"') o += "&quot;"; else o += c;
  }
  return o;
}

static String hex6(uint32_t rgb) { char b[8]; snprintf(b, sizeof(b), "#%06X", (unsigned)(rgb & 0xFFFFFF)); return b; }

static String buildPage(const String& notice) {
  String h;
  h.reserve(8500);
  h += "<!DOCTYPE html><html lang=\"ru\"><head><meta charset=\"utf-8\"><link rel=\"icon\" type=\"image/png\" href=\"/logo.png\"><meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">"
       "<title>Датчики по Wi-Fi — SKYCAST</title><style>"
       "body{font-family:sans-serif;background:#111;color:#eee;margin:0;padding:12px}.wrap{max-width:640px;margin:0 auto}h1{font-size:20px}"
       "a{color:#5ac8fa}.card{border:1px solid #333;border-radius:10px;margin:14px 0;padding:10px 14px;background:#1a1a1a}"
       ".t{color:#fcd05a;font-weight:bold;margin:6px 0}label{display:block;margin:8px 0 3px}"
       "input[type=text],input[type=password],input[type=number]{width:100%;background:#222;color:#eee;border:1px solid #444;border-radius:6px;padding:8px;font-size:15px;box-sizing:border-box}"
       "input[type=color]{height:36px;width:80px}.row{display:flex;gap:8px}.row>div{flex:1}"
       ".cb{display:flex;align-items:center;gap:10px;margin:8px 0}input[type=checkbox]{width:22px;height:22px}"
       ".hint{color:#999;font-size:13px}.ok{background:#1d4d2b;border-radius:8px;padding:10px;margin:10px 0}.old{color:#f88}"
       "code{background:#222;padding:2px 5px;border-radius:4px}</style><link rel='stylesheet' href='/style.css'></head><body><div class=\"wrap\">"
       "<nav class=\"nav\"><a href=\"/\">🏠 Дашборд</a><a href=\"/settings\">⚙ Настройки</a><a href=\"/settings/integrations\">📡 Интеграции</a><a href=\"/settings/smart\">🏡 Умный дом</a><a href=\"/settings/telegram\">✉ Telegram</a></nav>"
       "<h1><img src='/logo.png' alt='' style='height:34px;vertical-align:middle;margin-right:10px;border-radius:6px'>Датчики по Wi-Fi</h1>";
  if (notice.length()) h += "<div class=\"ok\">" + notice + "</div>";
  Lock l;
  h += "<form method=\"POST\" action=\"/settings/sensors\">";
  h += "<div class=\"card\"><div class=\"t\">Экран «Дома»: откуда брать показания</div>";
  {
    const char* nm3[3] = {"Температура", "Влажность", "Давление"};
    const char* fld[3] = {"htsrc", "hhsrc", "hpsrc"};
    for (int m = 0; m < 3; m++) {
      h += String("<label>") + nm3[m] + "</label><select name=\"" + fld[m] + "\">";
      h += String("<option value=\"0\"") + (g_src[m] == 0 ? " selected" : "") + ">авто (любой со свежими данными)</option>";
      int n = 0;
      for (int i = 0; i < WS_MAX; i++) {
        if (!g_c.e[i].key[0]) continue;
        n++;
        const String nm = g_c.e[i].label[0] ? String(g_c.e[i].label) : String(g_c.e[i].key);
        h += String("<option value=\"") + String(n) + "\"" + (g_src[m] == n ? " selected" : "") + ">" + esc(nm) + "</option>";
      }
      h += "</select>";
    }
  }
  h += "</div>";

  h += "<div class=\"cb\"><input type=\"radio\" name=\"homesel\" value=\"0\"" +
       String(g_homeMask == 0 ? " checked" : "") +
       "><label style=\"margin:0\">Дома: датчик станции</label></div>";
  h += "<div class=\"card\"><div class=\"t\">Бегущая строка и безопасность</div>"
       "<div class=\"cb\"><input type=\"checkbox\" id=\"lineOn\" name=\"lineOn\"";
  h += g_c.lineOn ? " checked" : "";
  h += "><label for=\"lineOn\" style=\"margin:0\">Показывать показания датчиков</label></div>"
       "<label>Цвет текста</label><input type=\"color\" name=\"rgb\" value=\"" + hex6(g_c.rgb) + "\">"
       "<label>Скорость (1..10)</label><input type=\"number\" name=\"speed\" min=\"1\" max=\"10\" value=\"" + String(g_c.speed) + "\">"
       "<label>Убирать значение, если датчик молчит (минут, 0 - не убирать)</label><input type=\"number\" name=\"stale\" min=\"0\" max=\"1440\" value=\"" + String(g_c.staleMin) + "\">"
       "<label>Ключ передатчика (пусто - без проверки)</label><input type=\"text\" name=\"secret\" maxlength=\"23\" value=\"" + esc(g_c.secret) + "\">"
       "<p class=\"hint\">Автопоиск работает автоматически по UDP <code>42175</code> (<code>SKYCAST-DISCOVER/1</code>) и mDNS <code>skycast.local</code> — IP датчикам указывать не нужно.</p></div>";

  int n = 0;
  uint32_t now = millis();
  for (int i = 0; i < WS_MAX; i++) {
    if (!g_c.e[i].key[0]) continue;
    n++;
    String pfx = "e" + String(i) + "_";
    String st;
    if (g_l[i].ms == 0) st = "<span class=\"old\">данных нет</span>";
    else {
      uint32_t age = (now - g_l[i].ms) / 1000;
      char b[96]; String v;
      if (!isnan(g_l[i].t)) { snprintf(b, sizeof(b), "%+.1f&deg;C ", (double)g_l[i].t); v += b; }
      if (!isnan(g_l[i].h)) { snprintf(b, sizeof(b), "%d%% ", (int)lroundf(g_l[i].h)); v += b; }
      if (!isnan(g_l[i].p)) { snprintf(b, sizeof(b), "%d мм (%.1f гПа) ", (int)lroundf(g_l[i].p * 0.750062f), (double)g_l[i].p); v += b; }
      if (!isnan(g_l[i].battV)) { snprintf(b, sizeof(b), "🔋 %.2f В ", (double)g_l[i].battV); v += b; }
      String ageS = age < 90 ? String(age) + " с назад" : String(age / 60) + " мин назад";
      st = v + "<span class=\"hint\">" + ageS + (g_l[i].rssi ? ", Wi-Fi " + String(g_l[i].rssi) + " дБм" : String("")) + "</span>";
    }
    const String title = g_c.e[i].label[0] ? String(g_c.e[i].label) : String(g_c.e[i].key);
    h += "<div class=\"card\"><div class=\"t\">" + esc(title) + "</div>";
    if (g_c.e[i].label[0]) h += "<div class=\"hint\">ключ: <code>" + esc(g_c.e[i].key) + "</code></div>";
    h += "<div>" + st + "</div>";
    h += "<label>Название датчика</label><input type=\"text\" name=\"" + pfx + "label\" maxlength=\"63\" value=\"" +
         esc(g_c.e[i].label) + "\" placeholder=\"например Улица или Балкон\">";
    h += "<div class=\"cb\"><input type=\"checkbox\" id=\"" + pfx + "show\" name=\"" + pfx + "show\"" + String(g_c.e[i].show ? " checked" : "") +
         "><label for=\"" + pfx + "show\" style=\"margin:0\">Показывать в бегущей строке</label></div>";
    h += "<div class=\"cb\"><input type=\"checkbox\" id=\"" + pfx + "main\" name=\"" + pfx + "main\"" + String(g_c.e[i].main ? " checked" : "") +
         "><label for=\"" + pfx + "main\" style=\"margin:0\">Основной датчик (для экранов)</label></div>";
    h += "<div class=\"cb\"><input type=\"radio\" name=\"homesel\" value=\"" +
         String(i + 1) + "\"" + String((g_homeMask == (1u << i)) ? " checked" : "") +
         "><label style=\"margin:0\">Показывать на экране «Дома»</label></div>";
    h += "<div class=\"row\"><div><label>Поправка &deg;C</label><input type=\"number\" step=\"0.1\" name=\"" + pfx + "ot\" value=\"" + String(g_c.e[i].offT, 1) + "\"></div>"
         "<div><label>Поправка %</label><input type=\"number\" step=\"0.1\" name=\"" + pfx + "oh\" value=\"" + String(g_c.e[i].offH, 1) + "\"></div>"
         "<div><label>Поправка гПа</label><input type=\"number\" step=\"0.1\" name=\"" + pfx + "op\" value=\"" + String(g_c.e[i].offP, 1) + "\"></div></div>";
    h += "<div class=\"cb\"><input type=\"checkbox\" id=\"" + pfx + "del\" name=\"" + pfx + "del\"><label for=\"" + pfx + "del\" style=\"margin:0\">Удалить из списка</label></div></div>";
  }
  if (n == 0) h += "<div class=\"card\"><p>Датчиков пока нет. Включите датчик с прошивкой <code>skycast-sensor</code> или <code>PixelSensor</code> — он сам найдёт станцию по сети.</p></div>";
  h += "<button type=\"submit\" class=\"primary\">💾 Сохранить настройки датчиков</button>";
  h += "</form>";
  h += "<div class=\"card\"><div class=\"t\">Статистика приёма</div>"
       "<p class=\"hint\">Принято: " + String(g_okCount) + ", отклонено: " + String(g_badCount) +
       (g_lastErr.length() ? ", последняя ошибка: " + esc(g_lastErr) : String("")) + ".<br>"
       "Тест из браузера: <code>/api/sensor?id=balkon&amp;t=21.5&amp;h=45&amp;p=1013</code></p></div>";
  h += "</div></body></html>";
  return h;
}

static float fparam(AsyncWebServerRequest* r, const String& n, float def) {
  return r->hasParam(n, true) ? r->getParam(n, true)->value().toFloat() : def;
}

void wsensorsRegisterWeb(AsyncWebServer& srv) {
  // ---- приём: GET (совместимо и со SKYCAST Sensor, и с PixelSensor_ESP8266) ----
  srv.on("/api/sensor", HTTP_GET, [](AsyncWebServerRequest* r) {
    auto q = [&](const char* n) -> String { return r->hasParam(n) ? r->getParam(n)->value() : String(""); };
    if (!secretOk(q("k"))) { g_badCount++; g_lastErr = "неверный ключ"; r->send(403, "text/plain", "bad key"); return; }
    auto num = [&](const char* n) -> float { return r->hasParam(n) ? r->getParam(n)->value().toFloat() : NAN; };
    float bv = r->hasParam("b") ? num("b") : num("v");
    bool ok = ingest(q("id"), q("n"), num("t"), num("h"), num("p"), bv, q("rssi").toInt());
    if (ok) g_okCount++; else g_badCount++;
    r->send(ok ? 200 : 400, "text/plain", ok ? "ok" : "bad request");
  });

  // ---- приём: POST с JSON ----
  srv.on("/api/sensor", HTTP_POST,
    [](AsyncWebServerRequest* r) {
      char* body = (char*)r->_tempObject;
      if (!body) { g_badCount++; g_lastErr = "пустой запрос"; r->send(400, "text/plain", "empty"); return; }
      JsonDocument d;
      if (deserializeJson(d, body)) { g_badCount++; g_lastErr = "не JSON"; r->send(400, "text/plain", "bad json"); return; }
      if (!secretOk(d["k"] | "")) { g_badCount++; g_lastErr = "неверный ключ"; r->send(403, "text/plain", "bad key"); return; }
      String id = d["id"] | "";
      int rssi = d["rssi"] | 0;
      float battV = jf(d["b"]);
      if (isnan(battV)) battV = jf(d["v"]);
      int good = 0, bad = 0;
      JsonArrayConst arr = d["s"].as<JsonArrayConst>();
      if (!arr.isNull()) {
        for (JsonVariantConst s : arr) {
          float sb = jf(s["b"]);
          if (isnan(sb)) sb = battV;
          if (ingest(id, String(s["n"] | "sens"), jf(s["t"]), jf(s["h"]), jf(s["p"]), sb, rssi)) good++; else bad++;
        }
      } else {
        if (ingest(id, String(d["n"] | "sens"), jf(d["t"]), jf(d["h"]), jf(d["p"]), battV, rssi)) good++; else bad++;
      }
      g_okCount += good; g_badCount += bad;
      r->send(good ? 200 : 400, "text/plain", good ? "ok" : "bad request");
    },
    nullptr,
    [](AsyncWebServerRequest* r, uint8_t* data, size_t len, size_t index, size_t total) {
      if (total == 0 || total > WS_BODY_MAX) return;
      if (index == 0) r->_tempObject = calloc(total + 1, 1);
      if (r->_tempObject && index + len <= total) memcpy((uint8_t*)r->_tempObject + index, data, len);
    });

  // ---- страница настроек ----
  srv.on("/settings/sensors", HTTP_GET, [](AsyncWebServerRequest* r) {
    if (!integrationsAuth(r)) return;
    webSendPsram(r, 200, "text/html; charset=utf-8", buildPage(r->hasParam("ok") ? "Сохранено" : ""));
  });
  srv.on("/settings/sensors", HTTP_POST, [](AsyncWebServerRequest* r) {
    if (!integrationsAuth(r)) return;
    {
      Lock l;
      g_c.lineOn = r->hasParam("lineOn", true);
      if (r->hasParam("rgb", true)) {
        String c = r->getParam("rgb", true)->value();
        if (c.length() == 7 && c[0] == '#') g_c.rgb = strtoul(c.c_str() + 1, nullptr, 16);
      }
      g_c.speed = constrain((int)fparam(r, "speed", g_c.speed), 1, 10);
      g_c.staleMin = constrain((int)fparam(r, "stale", g_c.staleMin), 0, 1440);
      if (r->hasParam("secret", true)) strlcpy(g_c.secret, r->getParam("secret", true)->value().c_str(), sizeof(g_c.secret));
      for (int i = 0; i < WS_MAX; i++) {
        if (!g_c.e[i].key[0]) continue;
        String p = "e" + String(i) + "_";
        if (r->hasParam(p + "del", true)) { memset(&g_c.e[i], 0, sizeof(WsEntry)); g_l[i] = WsLive{NAN, NAN, NAN, NAN, 0, 0}; continue; }
        if (r->hasParam(p + "label", true)) copyUtf8(g_c.e[i].label, r->getParam(p + "label", true)->value().c_str(), WS_LABLEN);
        g_c.e[i].show = r->hasParam(p + "show", true);
        g_c.e[i].main = r->hasParam(p + "main", true);
        g_c.e[i].offT = fparam(r, p + "ot", g_c.e[i].offT);
        g_c.e[i].offH = fparam(r, p + "oh", g_c.e[i].offH);
        g_c.e[i].offP = fparam(r, p + "op", g_c.e[i].offP);
      }
      if (r->hasParam("homesel", true)) {
        const int v = r->getParam("homesel", true)->value().toInt();
        g_homeMask = (v > 0 && v <= WS_MAX) ? (1u << (v - 1)) : 0;
      }
      if (r->hasParam("htsrc", true)) g_src[0] = (uint8_t)r->getParam("htsrc", true)->value().toInt();
      if (r->hasParam("hhsrc", true)) g_src[1] = (uint8_t)r->getParam("hhsrc", true)->value().toInt();
      if (r->hasParam("hpsrc", true)) g_src[2] = (uint8_t)r->getParam("hpsrc", true)->value().toInt();
      requestSave();
    }
    r->redirect("/settings/sensors?ok=1");
  });
}
