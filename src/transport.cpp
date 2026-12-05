#include "transport.h"
#include <WiFi.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <Preferences.h>
#include "lgfx_crowpanel.h"

static const int MAX_STOPS  = 3;
static const int MAX_ROUTES = 4;   // маршрутов на остановку
static const int MAX_NEXT   = 3;   // ближайших времён прибытия на маршрут

struct BusRoute {
  char num[8] = "";
  char end[96] = "";
  int  etaMin = -1;
  char at[8] = "";
  char next[MAX_NEXT][8];
  int  nextCount = 0;
  bool live = false;
};

struct BusStop {
  char name[64] = "";
  BusRoute routes[MAX_ROUTES];
  int routeCount = 0;
  bool hasData = false;
  uint32_t lastFetch = 0;
};

static BusStop s_stops[MAX_STOPS];
static int     s_stopCount = 0;
static bool    s_dirty = true;

static void transportApplyStops(const char* const* stops, int count) {
  s_stopCount = 0;
  for (int i = 0; i < count && i < MAX_STOPS; i++) {
    if (!stops[i] || !*stops[i]) continue;
    snprintf(s_stops[s_stopCount].name, sizeof(s_stops[s_stopCount].name), "%s", stops[i]);
    s_stops[s_stopCount].lastFetch = 0;
    s_stops[s_stopCount].routeCount = 0;
    s_stops[s_stopCount].hasData = false;
    s_stopCount++;
  }
  s_dirty = true;
}

static bool transportLoadCfg(const char* out[MAX_STOPS]) {
  Preferences p;
  if (!p.begin("buscfg", true)) return false;
  static String vals[MAX_STOPS];
  bool any = false;
  for (int i = 0; i < MAX_STOPS; i++) {
    vals[i] = p.getString((String("s") + (i + 1)).c_str(), "");
    vals[i].trim();
    out[i] = vals[i].c_str();
    if (vals[i].length()) any = true;
  }
  p.end();
  return any;
}

void transportBegin(const char* const* stops, int count) {
  const char* saved[MAX_STOPS] = {nullptr, nullptr, nullptr};
  if (transportLoadCfg(saved)) {
    transportApplyStops(saved, MAX_STOPS);
    Serial.println("transport: stops from settings");
    return;
  }
  s_stopCount = 0;
  for (int i = 0; i < count && i < MAX_STOPS; i++) {
    if (!stops[i] || !*stops[i]) continue;
    snprintf(s_stops[s_stopCount].name, sizeof(s_stops[s_stopCount].name), "%s", stops[i]);
    s_stops[s_stopCount].lastFetch = 0;
    s_stops[s_stopCount].routeCount = 0;
    s_stops[s_stopCount].hasData = false;
    s_stopCount++;
  }
  s_dirty = true;
}

void transportSaveStops(const char* s1, const char* s2, const char* s3) {
  const char* list[MAX_STOPS] = {s1, s2, s3};
  int n = 0;
  for (int i = 0; i < MAX_STOPS; i++) if (list[i] && *list[i]) n++;
  if (n == 0) return;
  Preferences p;
  if (p.begin("buscfg", false)) {
    for (int i = 0; i < MAX_STOPS; i++) {
      String key = String("s") + (i + 1);
      String val = list[i] ? list[i] : "";
      val.trim();
      p.putString(key.c_str(), val);
    }
    p.end();
  }
  transportApplyStops(list, MAX_STOPS);
  for (int i = 0; i < s_stopCount; i++) s_stops[i].lastFetch = 0;
  Serial.printf("transport: saved %d stops\n", s_stopCount);
}

static void urlEncode(const char* src, char* dst, size_t dstSize) {
  static const char* hex = "0123456789ABCDEF";
  size_t j = 0;
  for (const unsigned char* p = (const unsigned char*)src; *p && j + 4 < dstSize; p++) {
    if ((*p >= 'A' && *p <= 'Z') || (*p >= 'a' && *p <= 'z') || (*p >= '0' && *p <= '9') ||
        *p == '-' || *p == '_' || *p == '.' || *p == '~') {
      dst[j++] = (char)*p;
    } else {
      dst[j++] = '%';
      dst[j++] = hex[(*p >> 4) & 0xF];
      dst[j++] = hex[*p & 0xF];
    }
  }
  dst[j] = 0;
}

static void fetchStop(BusStop& st) {
  st.lastFetch = millis();
  if (WiFi.status() != WL_CONNECTED) return;

  char enc[192];
  urlEncode(st.name, enc, sizeof(enc));
  char url[256];
  snprintf(url, sizeof(url), "http://192.168.1.1:8080/bus/rt?name=%s", enc);

  WiFiClient client;
  HTTPClient http;
  http.setConnectTimeout(5000);
  http.setTimeout(5000);
  if (!http.begin(client, url)) return;
  int code = http.GET();
  if (code != HTTP_CODE_OK) {
    http.end();
    Serial.printf("transport %s HTTP %d\n", st.name, code);
    return;
  }

  JsonDocument doc;
  DeserializationError je = deserializeJson(doc, http.getStream());
  http.end();
  if (je) return;

  st.routeCount = 0;
  JsonArray arr = doc["routes"].as<JsonArray>();
  for (JsonObject r : arr) {
    if (st.routeCount >= MAX_ROUTES) break;
    BusRoute& b = st.routes[st.routeCount];
    snprintf(b.num, sizeof(b.num), "%s", (const char*)(r["num"] | ""));
    snprintf(b.end, sizeof(b.end), "%s", (const char*)(r["end"] | ""));
    JsonArray eta = r["eta"].as<JsonArray>();
    b.etaMin = eta.size() ? (int)(eta[0] | -1) : -1;
    JsonArray at = r["at"].as<JsonArray>();
    snprintf(b.at, sizeof(b.at), "%s", at.size() ? (const char*)(at[0] | "") : "");
    b.nextCount = 0;
    for (JsonVariant v : at) {
      if (b.nextCount >= MAX_NEXT) break;
      const char* s = v | "";
      if (s[0]) {
        snprintf(b.next[b.nextCount], sizeof(b.next[0]), "%s", s);
        b.nextCount++;
      }
    }
    b.live = r["live"] | false;
    st.routeCount++;
  }
  st.hasData = true;
  s_dirty = true;
  Serial.printf("transport: %s — %d маршрутов\n", st.name, st.routeCount);
}

void transportTick(uint32_t nowMs, bool activeScreen) {
  for (int i = 0; i < s_stopCount; i++) {
    BusStop& st = s_stops[i];
    if (st.lastFetch == 0 || nowMs - st.lastFetch > 60000) fetchStop(st);
  }
  if (activeScreen && s_dirty) transportDraw();
}

void transportForceRefresh() {
  for (int i = 0; i < s_stopCount; i++) s_stops[i].lastFetch = 0;
  s_dirty = true;
}

bool transportHasData() {
  for (int i = 0; i < s_stopCount; i++) if (s_stops[i].hasData) return true;
  return false;
}

const char* transportStopName(int idx) {
  if (idx < 0 || idx >= s_stopCount) return "";
  return s_stops[idx].name;
}

int transportStopCount() { return s_stopCount; }

void transportFillState(JsonDocument& doc) {
  JsonArray bus = doc["bus"].to<JsonArray>();
  for (int s = 0; s < s_stopCount; s++) {
    const BusStop& st = s_stops[s];
    for (int i = 0; i < st.routeCount; i++) {
      const BusRoute& b = st.routes[i];
      JsonObject o = bus.add<JsonObject>();
      o["stop"] = st.name;
      o["num"]  = b.num;
      o["dest"] = b.end;
      o["end"]  = b.end;
      o["min"]  = b.etaMin;
      o["eta"]  = b.etaMin;
      o["at"]   = b.at;
      o["live"] = b.live;
      JsonArray nxt = o["next"].to<JsonArray>();
      for (int k = 0; k < b.nextCount; k++) nxt.add(b.next[k]);
    }
  }
  JsonArray stops = doc["bus_stops"].to<JsonArray>();
  for (int s = 0; s < s_stopCount; s++) {
    stops.add(s_stops[s].name);
  }
}

void transportJson(String& out) {
  JsonDocument doc;
  transportFillState(doc);
  out = "";
  serializeJson(doc["bus"], out);
}

static void drawStopBlock(const BusStop& st, int x, int y, int w, int h) {
  gfx.setTextDatum(lgfx::textdatum_t::top_left);
  gfx.setTextSize(1.0f);
  gfx.setFont(&fonts::lgfxJapanGothic_20);
  gfx.setTextColor(0xFFC400, TFT_BLACK);
  gfx.drawString(st.name, x, y);

  int ry = y + 32;
  if (st.routeCount == 0) {
    gfx.setFont(&fonts::lgfxJapanGothic_20);
    gfx.setTextColor(0x8BA8C7, TFT_BLACK);
    gfx.drawString("нет данных", x, ry);
    return;
  }
  for (int i = 0; i < st.routeCount; i++) {
    const BusRoute& b = st.routes[i];
    gfx.setTextDatum(lgfx::textdatum_t::top_left);
    gfx.setFont(&fonts::lgfxJapanGothic_32);
    gfx.setTextColor(b.live ? TFT_GREEN : 0xFFC400, TFT_BLACK);
    gfx.drawString(b.num, x, ry);

    gfx.setFont(&fonts::lgfxJapanGothic_20);
    gfx.setTextColor(TFT_WHITE, TFT_BLACK);
    gfx.setClipRect(x + 78, ry, w - 190, 44);
    gfx.drawString(b.end, x + 78, ry + 8);
    gfx.clearClipRect();

    char buf[16];
    if (b.etaMin >= 0) snprintf(buf, sizeof(buf), "%d мин", b.etaMin);
    else if (b.at[0]) snprintf(buf, sizeof(buf), "%s", b.at);
    else snprintf(buf, sizeof(buf), "—");
    gfx.setFont(&fonts::lgfxJapanGothic_24);
    gfx.setTextColor(0x26D0FF, TFT_BLACK);
    gfx.drawRightString(buf, x + w, ry + 6);

    ry += 52;
    if (ry > y + h - 30) break;
  }
}

void transportDraw() {
  gfx.fillScreen(TFT_BLACK);
  gfx.setTextDatum(lgfx::textdatum_t::top_left);
  gfx.setTextSize(1.0f);
  gfx.setFont(&fonts::lgfxJapanGothic_32);
  gfx.setTextColor(TFT_WHITE, TFT_BLACK);
  gfx.drawString("ТРАНСПОРТ", 24, 14);
  gfx.drawFastHLine(20, 60, 760, 0x244B7A);

  int blocks = s_stopCount > 0 ? s_stopCount : 1;
  int blockH = (380 / (blocks > 2 ? 2 : blocks));
  int y = 72;
  for (int i = 0; i < s_stopCount; i++) {
    drawStopBlock(s_stops[i], 24, y, 752, blockH);
    y += blockH + 8;
    if (i == 1 && s_stopCount > 2) { y = 72; }
  }

  gfx.setTextDatum(lgfx::textdatum_t::top_left);
  gfx.setFont(&fonts::lgfxJapanGothic_16);
  gfx.setTextColor(0x8BA8C7, TFT_BLACK);
  gfx.drawString("касание — назад", 24, 452);
  s_dirty = false;
}
