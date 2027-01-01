#include "transport.h"
#include "settings.h"
#include "ui_fonts.h"
#include "ui_style.h"
#include "ui_v3.h"
#include <WiFi.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <time.h>
#include "bus_stops_yar.h"
#include <ArduinoJson.h>
#include <Preferences.h>
#include <esp_heap_caps.h>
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
  char sched[4][8];
  int  schedCount = 0;
};

struct BusStop {
  char name[64] = "";
  BusRoute routes[MAX_ROUTES];
  int routeCount = 0;
  bool hasData = false;
  uint32_t lastFetch = 0;
  uint32_t retryIntervalMs = 60000UL;
  char errMsg[72] = "";
};

static BusStop* s_stops = nullptr;
static int      s_stopCount = 0;
static volatile bool s_dirty = true;
static volatile bool s_direct = false;   // true - не использовать сервис роутера
static SemaphoreHandle_t s_mux = nullptr;

static void ensureBusMux() {
  if (!s_mux) s_mux = xSemaphoreCreateMutex();
  if (!s_stops) {
    s_stops = (BusStop*)heap_caps_calloc(MAX_STOPS, sizeof(BusStop), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_stops) s_stops = (BusStop*)calloc(MAX_STOPS, sizeof(BusStop));
  }
}

struct BusLock {
  BusLock()  { ensureBusMux(); xSemaphoreTake(s_mux, portMAX_DELAY); }
  ~BusLock() { xSemaphoreGive(s_mux); }
};

static void transportApplyStops(const char* const* stops, int count) {
  BusLock l;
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
  ensureBusMux();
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
  if (!sid) {
    Serial.printf("transport: остановка «%s» не найдена в таблице\n", st.name);
    strlcpy(st.errMsg, "Остановка не найдена в справочнике", sizeof(st.errMsg));
    st.retryIntervalMs = 15UL * 60000UL;
    return false;
  }

  char url[160];
  snprintf(url, sizeof(url), "https://api.yarobl.dtpax.ru/api/client/v1/stations/%u/routes", sid);

  WiFiClientSecure client;
  client.setInsecure();
  client.setTimeout(12);
  HTTPClient http;
  http.setConnectTimeout(8000);
  http.setTimeout(12000);
  http.useHTTP10(true);
  if (!http.begin(client, url)) {
    strlcpy(st.errMsg, "Не удалось открыть соединение", sizeof(st.errMsg));
    st.retryIntervalMs = 5UL * 60000UL;
    return false;
  }
  http.addHeader("User-Agent", "okhttp/4.12.0");
  http.addHeader("Accept", "application/json");
  int code = http.GET();
  if (code != HTTP_CODE_OK) {
    Serial.printf("transport direct %s HTTP %d\n", st.name, code);
    http.end();
    if (code == 403) {
      // dtpax.ru официально закрыл автоматический доступ к API (403 Forbidden) — не долбим TLS каждую минуту!
      strlcpy(st.errMsg, "API dtpax.ru закрыл доступ (HTTP 403)", sizeof(st.errMsg));
      st.retryIntervalMs = 15UL * 60000UL;
    } else if (code < 0) {
      snprintf(st.errMsg, sizeof(st.errMsg), "Нет связи с сервером транспорта (%d)", code);
      st.retryIntervalMs = 5UL * 60000UL;
    } else {
      snprintf(st.errMsg, sizeof(st.errMsg), "Сервер транспорта ответил HTTP %d", code);
      st.retryIntervalMs = 10UL * 60000UL;
    }
    return false;
  }
  JsonDocument doc;
  DeserializationError je = deserializeJson(doc, http.getStream());
  http.end();
  if (je) {
    Serial.printf("transport direct json: %s\n", je.c_str());
    strlcpy(st.errMsg, "Ошибка разбора ответа транспорта", sizeof(st.errMsg));
    st.retryIntervalMs = 5UL * 60000UL;
    return false;
  }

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
  st.errMsg[0] = 0;
  st.retryIntervalMs = 60000UL;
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
    b.schedCount = 0;
    JsonArray sch = r["sched_at"].as<JsonArray>();
    for (JsonVariant v : sch) {
      if (b.schedCount >= 4) break;
      const char* s = v | "";
      if (s[0]) {
        snprintf(b.sched[b.schedCount], sizeof(b.sched[0]), "%s", s);
        b.schedCount++;
      }
    }
    st.routeCount++;
  }
  st.hasData = true;
  st.errMsg[0] = 0;
  st.retryIntervalMs = 60000UL;
  s_dirty = true;
  Serial.printf("transport: %s — %d маршрутов\n", st.name, st.routeCount);
}

void transportPollBackground() {
  if (WiFi.status() != WL_CONNECTED) return;
  uint32_t nowMs = millis();

  int count = 0;
  { BusLock l; count = s_stopCount; }

  for (int i = 0; i < count; i++) {
    BusStop work;
    bool need = false;
    {
      BusLock l;
      if (i >= s_stopCount) break;
      uint32_t iv = s_stops[i].retryIntervalMs ? s_stops[i].retryIntervalMs : 60000UL;
      if (s_stops[i].lastFetch == 0 || (uint32_t)(nowMs - s_stops[i].lastFetch) > iv) {
        work = s_stops[i];
        need = true;
      }
    }
    if (!need) continue;

    // Сетевой запрос выполняется БЕЗ удержания мьютекса
    fetchStop(work);

    {
      BusLock l;
      if (i < s_stopCount && strcmp(s_stops[i].name, work.name) == 0) {
        s_stops[i] = work;
        s_dirty = true;
      }
    }
  }
}

void transportTick(uint32_t nowMs, bool activeScreen) {
  (void)nowMs;
  if (activeScreen && s_dirty) transportDraw();
}

void transportForceRefresh() {
  BusLock l;
  for (int i = 0; i < s_stopCount; i++) {
    s_stops[i].lastFetch = 0;
    s_stops[i].retryIntervalMs = 60000UL;
  }
  s_dirty = true;
}

bool transportHasData() {
  BusLock l;
  for (int i = 0; i < s_stopCount; i++) if (s_stops[i].hasData) return true;
  return false;
}

bool transportIsDirect() { return s_direct; }

const char* transportStopName(int idx) {
  BusLock l;
  if (idx < 0 || idx >= s_stopCount) return "";
  return s_stops[idx].name;
}

int transportStopCount() { BusLock l; return s_stopCount; }

String transportSummaryText() {
  BusStop snap[MAX_STOPS];
  int cnt = 0;
  {
    BusLock l;
    cnt = s_stopCount;
    for (int i = 0; i < cnt; i++) snap[i] = s_stops[i];
  }
  if (cnt == 0) return "Остановки не настроены.";
  String s;
  for (int i = 0; i < cnt; i++) {
    if (i > 0) s += "\n\n";
    s += "🚌 " + String(snap[i].name) + ":";
    if (!snap[i].hasData || snap[i].routeCount == 0) {
      s += snap[i].errMsg[0] ? ("\n  ⚠ " + String(snap[i].errMsg)) : String("\n  нет данных");
      continue;
    }
    for (int r = 0; r < snap[i].routeCount; r++) {
      const BusRoute& b = snap[i].routes[r];
      s += "\n  • №" + String(b.num) + " (" + String(b.end) + ") — ";
      if (b.etaMin >= 0) s += String(b.etaMin) + " мин";
      else if (b.at[0]) s += String(b.at);
      else s += "—";
      if (b.live) s += " 🟢";
    }
  }
  return s;
}

void transportFillState(JsonDocument& doc) {
  BusLock l;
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
      JsonArray sc = o["sched"].to<JsonArray>();
      for (int k = 0; k < b.schedCount; k++) sc.add(b.sched[k]);
    }
  }
  JsonArray stops = doc["bus_stops"].to<JsonArray>();
  const char* firstErr = nullptr;
  for (int s = 0; s < s_stopCount; s++) {
    stops.add(s_stops[s].name);
    if (!firstErr && s_stops[s].errMsg[0]) firstErr = s_stops[s].errMsg;
  }
  if (firstErr) doc["bus_error"] = firstErr;
}

void transportJson(String& out) {
  JsonDocument doc;
  transportFillState(doc);
  out = "";
  serializeJson(doc["bus"], out);
}

#define T_RGB16(r, g, b) ((uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3)))

static void drawStopCard(LGFX_Sprite& spr, const BusStop& st, int x, int y, int w, int h) {
  const uint16_t cCard = T_RGB16(15, 22, 36);
  const uint16_t cBrd  = T_RGB16(36, 48, 68);
  const uint16_t cDim  = T_RGB16(148, 163, 184);
  const uint16_t cMute = T_RGB16(96, 112, 136);
  const uint16_t cLive = T_RGB16(52, 211, 153);
  const uint16_t cWarn = T_RGB16(251, 191, 36);
  const uint16_t cCyan = T_RGB16(56, 189, 248);

  uiStyleCard(spr, x, y, w, h, 16);

  // Шапка остановки
  spr.fillRoundRect(x + 14, y + 12, 6, 20, 3, cWarn);
  sfDrawFit(spr, st.name, x + 28, y + 12, w - 130, TFT_WHITE, SF_TL, SF20, SF15, SF12);

  if (st.routeCount == 0) {
    if (st.errMsg[0]) {
      sfDrawFit(spr, st.errMsg, x + 28, y + 48, w - 56, T_RGB16(248, 113, 113), SF_TL, SF15, SF12, SF12);
      sfDraw(spr, SF12, "Роутер (500) и прямой API заблокированы сервером dtpax.ru",
             x + 28, y + 76, cMute, SF_TL);
    } else {
      sfDraw(spr, SF15, st.hasData ? "Ближайших рейсов сейчас нет" : "Ожидание данных...",
             x + 28, y + 48, cDim, SF_TL);
    }
    return;
  }

  const bool compact = (h < 130);
  const int rowStep = compact ? 38 : 50;
  int ry = y + (compact ? 42 : 46);

  for (int i = 0; i < st.routeCount; i++) {
    if (ry + (compact ? 30 : 42) > y + h - 4) break;
    const BusRoute& b = st.routes[i];

    if (i > 0) spr.drawFastHLine(x + 14, ry - 5, w - 28, T_RGB16(26, 36, 54));

    // Бейдж номера маршрута (изумрудный = GPS онлайн, янтарный = расписание)
    const uint16_t badgeCol = b.live ? cLive : cWarn;
    spr.fillRoundRect(x + 14, ry, 72, compact ? 28 : 34, 8,
                      b.live ? T_RGB16(14, 52, 42) : T_RGB16(54, 42, 14));
    spr.drawRoundRect(x + 14, ry, 72, compact ? 28 : 34, 8, badgeCol);
    sfDrawFit(spr, b.num, x + 50, ry + (compact ? 14 : 17), 64, badgeCol, SF_MC, SF20, SF15, SF12);

    // Конечная остановка + расписание
    spr.setClipRect(x + 96, ry - 2, w - 224, compact ? 32 : 44);
    sfDrawFit(spr, b.end[0] ? b.end : "Маршрут", x + 98, ry + (compact ? 6 : 2),
              w - 228, TFT_WHITE, SF_TL, SF15, SF12, SF12);
    if (!compact && b.schedCount > 0) {
      char sb[96];
      int n = snprintf(sb, sizeof(sb), "расписание: ");
      for (int k = 0; k < b.schedCount && k < 3; k++) {
        n += snprintf(sb + n, sizeof(sb) - n, "%s%s", k ? ", " : "", b.sched[k]);
      }
      sfDraw(spr, SF12, sb, x + 98, ry + 24, cMute, SF_TL);
    } else if (!compact && b.nextCount > 1) {
      char nb[64];
      int n = snprintf(nb, sizeof(nb), "далее: ");
      for (int k = 1; k < b.nextCount && k < MAX_NEXT; k++) {
        n += snprintf(nb + n, sizeof(nb) - n, "%s%s", k > 1 ? ", " : "", b.next[k]);
      }
      sfDraw(spr, SF12, nb, x + 98, ry + 24, cMute, SF_TL);
    }
    spr.clearClipRect();

    // Время прибытия (справа) + точка GPS
    char buf[16];
    if (b.etaMin == 0)     strlcpy(buf, "сейчас", sizeof(buf));
    else if (b.etaMin > 0) snprintf(buf, sizeof(buf), "%d мин", b.etaMin);
    else if (b.at[0])      strlcpy(buf, b.at, sizeof(buf));
    else                   strlcpy(buf, "—", sizeof(buf));

    sfDraw(spr, SF20, buf, x + w - 16, ry + (compact ? 14 : 17), b.live ? cCyan : cWarn, SF_MR);
    if (b.live) {
      int bw = sfTextWidth(SF20, buf);
      spr.fillCircle(x + w - 16 - bw - 10, ry + (compact ? 14 : 17), 4, cLive);
    }

    ry += rowStep;
  }
}

void transportDraw() {
  BusStop snap[MAX_STOPS];
  int cnt = 0;
  {
    BusLock l;
    cnt = s_stopCount;
    for (int i = 0; i < cnt; i++) snap[i] = s_stops[i];
    s_dirty = false;
  }

  if (!uiV3EnsureSprite()) return;
  LGFX_Sprite& spr = g_v3Spr;

  const uint16_t cDim  = T_RGB16(148, 163, 184);
  const uint16_t cMute = T_RGB16(96, 112, 136);

  uiStyleHeader(spr, "Транспорт", "< назад", ST_GOLD);

  // Легенда GPS / расписание в шапке
  const int lx1 = 228;
  spr.fillCircle(lx1, 31, 4, T_RGB16(52, 211, 153));
  int lw1 = sfDraw(spr, SF12, "GPS онлайн", lx1 + 10, 31, cDim, SF_ML);
  const int lx2 = lx1 + 10 + lw1 + 18;
  spr.fillCircle(lx2, 31, 4, T_RGB16(251, 191, 36));
  sfDraw(spr, SF12, "расписание", lx2 + 10, 31, cDim, SF_ML);

  if (cnt <= 0) {
    uiStyleCard(spr, 76, 160, 648, 160, 18);
    sfDraw(spr, SF20, "Остановки не настроены (см. /settings)", 400, 240, cDim, SF_MC);
  } else {
    // Без наложений для 1, 2 или 3 остановок!
    const int topY = 74;
    const int availH = 368;
    const int gap = 12;
    const int cardH = (availH - gap * (cnt - 1)) / cnt;
    for (int i = 0; i < cnt; i++) {
      drawStopCard(spr, snap[i], 24, topY + i * (cardH + gap), 752, cardH);
    }
  }

  sfDraw(spr, SF12, "Касание — назад  •  Свайп влево/вправо — экраны", 400, 456, cMute, SF_TC);
  sfNavToastDrawSprite(spr);
  gfxPushSpriteDiff(spr);
}

bool transportNextBus(char* outNum, size_t numSz, char* outStop, size_t stopSz, int& outMin) {
  if (!s_stops || !s_mux) return false;
  if (xSemaphoreTake(s_mux, pdMS_TO_TICKS(15)) != pdTRUE) return false;
  int bestMin = 9999;
  int bi = -1, br = -1;
  for (int i = 0; i < s_stopCount; i++) {
    if (!s_stops[i].hasData) continue;
    for (int r = 0; r < s_stops[i].routeCount; r++) {
      int m = s_stops[i].routes[r].etaMin;
      if (m >= 0 && m < bestMin) {
        bestMin = m;
        bi = i;
        br = r;
      }
    }
  }
  bool ok = (bi >= 0 && br >= 0);
  if (ok) {
    if (outNum && numSz) strlcpy(outNum, s_stops[bi].routes[br].num, numSz);
    if (outStop && stopSz) strlcpy(outStop, s_stops[bi].name, stopSz);
    outMin = bestMin;
  }
  xSemaphoreGive(s_mux);
  return ok;
}
