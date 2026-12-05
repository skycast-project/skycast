#include "transport.h"
#include "settings.h"
#include <WiFi.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <time.h>
#include "bus_stops_yar.h"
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
static bool    s_direct = false;   // true - не использовать сервис роутера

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
  {
    Preferences p;
    if (p.begin("buscfg", true)) { s_direct = p.getUChar("direct", 0) != 0; p.end(); }
  }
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


// ================= прямое получение рейсов (без роутера) =================
// Станция сама спрашивает официальный API Ярославля (api.yarobl.dtpax.ru).
// Список остановок города вшит в прошивку (bus_stops_yar.h).

// приведение к нижнему регистру для UTF-8 (ASCII + кириллица)
static void lowerUtf8(const char* src, char* dst, size_t n) {
  size_t j = 0;
  for (size_t i = 0; src[i] && j + 3 < n; ) {
    unsigned char c = (unsigned char)src[i];
    if (c < 0x80) {
      dst[j++] = (char)tolower(c);
      i++;
    } else if (c == 0xD0 && src[i + 1]) {
      unsigned char c2 = (unsigned char)src[i + 1];
      if (c2 >= 0x90 && c2 <= 0xAF) {          // А-Я
        dst[j++] = (char)0xD0; dst[j++] = (char)(c2 + 0x20); i += 2;
      } else if (c2 == 0x81) {                  // Ё
        dst[j++] = (char)0xD1; dst[j++] = (char)0x91; i += 2;
      } else {
        dst[j++] = (char)c; if (j + 1 < n) dst[j++] = (char)c2; i += 2;
      }
    } else {
      dst[j++] = (char)c; i++;
    }
  }
  dst[j] = 0;
}

static void stripNoise(char* s, char* out, size_t n) {
  size_t j = 0;
  bool space = true;
  for (size_t i = 0; s[i] && j + 1 < n; i++) {
    unsigned char c = (unsigned char)s[i];
    if (c < 0x80) {
      if (isalnum(c)) { out[j++] = (char)c; space = false; }
      else if (c == ' ' || c == '-' || c == '.' || c == ',' || c == '(' || c == ')' || c == '"') {
        if (!space) { out[j++] = ' '; space = true; }
      }
    } else {
      out[j++] = (char)c;
      if ((c & 0xC0) != 0x80) { /* начало символа */ }
      space = false;
      if (j + 2 < n && s[i + 1]) { out[j++] = s[i + 1]; i++; }
    }
  }
  out[j] = 0;
}

static void normalizeStop(const char* src, char* dst, size_t n) {
  char lower[128];
  lowerUtf8(src, lower, sizeof(lower));
  stripNoise(lower, dst, n);
}

static uint32_t findStationId(const char* name) {
  char q[160];
  normalizeStop(name, q, sizeof(q));
  if (!q[0]) return 0;

  uint32_t bestId = 0;
  int bestScore = 0;
  for (uint16_t i = 0; i < kBusStopsYarCount; i++) {
    const BusStopRef& r = kBusStopsYar[i];
    char cand[160];
    normalizeStop(r.name, cand, sizeof(cand));
    if (!strcmp(q, cand)) return r.id;

    // совпадение по словам
    char qbuf[160], cbuf[160];
    snprintf(qbuf, sizeof(qbuf), " %s ", q);
    snprintf(cbuf, sizeof(cbuf), " %s ", cand);
    int total = 0, hit = 0;
    char* save = nullptr;
    for (char* w = strtok_r(qbuf, " ", &save); w; w = strtok_r(nullptr, " ", &save)) {
      total++;
      char pat[80];
      snprintf(pat, sizeof(pat), " %s ", w);
      if (strstr(cbuf, pat)) hit++;
    }
    char* save2 = nullptr;
    char ctmp[160];
    snprintf(ctmp, sizeof(ctmp), "%s", cand);
    for (char* w = strtok_r(ctmp, " ", &save2); w; w = strtok_r(nullptr, " ", &save2)) total++;
    int score = total ? (hit * 100 / total) : 0;
    if (score > bestScore) { bestScore = score; bestId = r.id; }
  }
  Serial.printf("transport: «%s» -> station_id %u (score %d)\n", name, bestId, bestScore);
  return bestScore >= 60 ? bestId : 0;
}

static time_t daysFromCivil(int y, int m, int d) {
  y -= m <= 2;
  const int era = (y >= 0 ? y : y - 399) / 400;
  const unsigned yoe = (unsigned)(y - era * 400);
  const unsigned doy = (153u * (unsigned)(m + (m > 2 ? -3 : 9)) + 2u) / 5u + (unsigned)d - 1u;
  const unsigned doe = yoe * 365u + yoe / 4u - yoe / 100u + doy;
  return (time_t)(era * 146097 + (int)doe - 719468) * 86400;
}

// ISO "2026-12-05T18:39:00+03:00" -> epoch seconds (UTC)
static time_t parseIso(const char* iso, int& tzOffsetMin) {
  int y, mo, d, h, mi, s = 0, tzh = 0, tzm = 0;
  tzOffsetMin = 0;
  if (!iso || !*iso) return 0;
  if (sscanf(iso, "%d-%d-%dT%d:%d:%d", &y, &mo, &d, &h, &mi, &s) < 5) return 0;
  const char* sign = strrchr(iso, '+');
  if (!sign) sign = strrchr(iso, '-');
  if (sign && strlen(sign) >= 3) {
    sscanf(sign + 1, "%d:%d", &tzh, &tzm);
    tzOffsetMin = tzh * 60 + tzm;
    if (*sign == '-') tzOffsetMin = -tzOffsetMin;
  }
  time_t utc = daysFromCivil(y, mo, d) + h * 3600 + mi * 60 + s;
  return utc - tzOffsetMin * 60;
}

static bool fetchDirect(BusStop& st) {
  uint32_t sid = findStationId(st.name);
  if (!sid) { Serial.printf("transport: остановка «%s» не найдена в таблице\n", st.name); return false; }

  char url[160];
  snprintf(url, sizeof(url), "https://api.yarobl.dtpax.ru/api/client/v1/stations/%u/routes", sid);

  WiFiClientSecure client;
  client.setInsecure();
  client.setTimeout(12);
  HTTPClient http;
  http.setConnectTimeout(8000);
  http.setTimeout(12000);
  http.useHTTP10(true);
  if (!http.begin(client, url)) return false;
  http.addHeader("User-Agent", "okhttp/4.12.0");
  http.addHeader("Accept", "application/json");
  int code = http.GET();
  if (code != HTTP_CODE_OK) {
    Serial.printf("transport direct %s HTTP %d\n", st.name, code);
    http.end();
    return false;
  }
  JsonDocument doc;
  DeserializationError je = deserializeJson(doc, http.getStream());
  http.end();
  if (je) { Serial.printf("transport direct json: %s\n", je.c_str()); return false; }

  st.routeCount = 0;
  time_t nowUtc = time(nullptr);   // epoch, как и parseIso()

  for (JsonObject r : doc.as<JsonArray>()) {
    if (st.routeCount >= MAX_ROUTES) break;
    if (r["is_circular"].isNull() && r["name"].isNull()) continue;
    int mins[3]; int cnt = 0; char ats[3][8]; int atCount = 0;
    for (JsonVariant v : r["estimated_arrival"].as<JsonArray>()) {
      const char* iso = v | "";
      int tz = 0;
      time_t ts = parseIso(iso, tz);
      if (!ts) continue;
      long delta = (long)(ts - nowUtc) / 60;
      if (delta < -1 || delta > 240) continue;
      if (cnt < 3) mins[cnt++] = (int)delta;
      if (atCount < 3) {
        const char* tp = strchr(iso, 'T');
        if (tp && strlen(tp + 1) >= 5) {
          snprintf(ats[atCount], sizeof(ats[0]), "%.5s", tp + 1);
          atCount++;
        }
      }
      if (cnt >= 3) break;
    }
    if (!cnt) continue;

    BusRoute& b = st.routes[st.routeCount];
    snprintf(b.num, sizeof(b.num), "%s", (const char*)(r["name"] | ""));
    snprintf(b.end, sizeof(b.end), "%s", (const char*)(r["end_station"] | ""));
    b.etaMin = mins[0];
    snprintf(b.at, sizeof(b.at), "%s", atCount ? ats[0] : "");
    b.nextCount = 0;
    for (int i = 0; i < atCount && i < MAX_NEXT; i++) {
      snprintf(b.next[b.nextCount], sizeof(b.next[0]), "%s", ats[i]);
      b.nextCount++;
    }
    b.live = (b.etaMin >= 0);
    st.routeCount++;
  }
  st.hasData = true;
  s_dirty = true;
  Serial.printf("transport direct: %s — %d маршрутов\n", st.name, st.routeCount);
  return true;
}

void transportSetDirect(bool on) {
  s_direct = on;
  Preferences p;
  if (p.begin("buscfg", false)) { p.putUChar("direct", on ? 1 : 0); p.end(); }
}

static void fetchStop(BusStop& st) {
  st.lastFetch = millis();
  if (WiFi.status() != WL_CONNECTED) return;

  if (s_direct) { fetchDirect(st); return; }

  char enc[192];
  urlEncode(st.name, enc, sizeof(enc));
  char url[320];
  const char* host = g_bus.host[0] ? g_bus.host : "192.168.1.1";
  bool secure = strncmp(host, "https://", 8) == 0;
  if (secure) {
    // адрес туннеля: https://host[/path] - порт берём из URL или 443
    char base[96];
    snprintf(base, sizeof(base), "%s", host + 8);
    size_t bl = strlen(base);
    while (bl && base[bl - 1] == '/') base[--bl] = 0;
    snprintf(url, sizeof(url), "https://%s/bus/rt?city=%s&name=%s",
             base, g_bus.city[0] ? g_bus.city : "yar", enc);
  } else {
    const char* h2 = strncmp(host, "http://", 7) == 0 ? host + 7 : host;
    snprintf(url, sizeof(url), "http://%s:%u/bus/rt?city=%s&name=%s",
             h2, (unsigned)g_bus.port, g_bus.city[0] ? g_bus.city : "yar", enc);
  }

  WiFiClient plain;
  WiFiClientSecure tls;
  if (secure) tls.setInsecure();
  HTTPClient http;
  http.setConnectTimeout(secure ? 8000 : 5000);
  http.setTimeout(secure ? 10000 : 5000);
  if (!http.begin(secure ? (WiFiClient&)tls : (WiFiClient&)plain, url)) return;
  int code = http.GET();
  if (code != HTTP_CODE_OK) {
    http.end();
    Serial.printf("transport %s HTTP %d -> напрямую\n", st.name, code);
    fetchDirect(st);          // сервис роутера недоступен - спрашиваем API сами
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
