// ============================================================================
//  SKYCAST Universal Wi-Fi Sensor (ESP8266 & ESP32)
//  • Отправляет показания БЕЗ указания IP-адреса — чисто по ID датчика!
//  • Автопоиск станций SKYCAST и часов PixelHub75E:
//      1) слушает UDP-маячки на порту 42175 (SKYCAST-DISCOVER/1 и HUB75-DISCOVER/1)
//         и сам шлёт активный UDP-запрос при пробуждении
//      2) резервный поиск по mDNS (skycast.local и hub75-clock.local)
//      3) кэширует найденные IP (до 4 устройств сразу — кормит и SKYCAST, и PixelHub75E!)
//  • Встроенный Captive Portal (SkyCast-Sensor-XXXX -> 192.168.4.1), без secrets.h
//  • Автоопределение: BME280, BMP280, AHT20/AHT10, DS18B20, DHT22/DHT11
//  • Режимы питания: USB (всегда в сети + веб + OTA) и Deep Sleep (батарея)
// ============================================================================
#include <Arduino.h>
#include <WiFiUdp.h>
#include <DNSServer.h>
#include <EEPROM.h>

#if defined(ESP8266)
  #include <ESP8266WiFi.h>
  #include <ESP8266WebServer.h>
  #include <ESP8266HTTPClient.h>
  #include <ESP8266mDNS.h>
  #include <Updater.h>
  using WebSrv = ESP8266WebServer;
  static constexpr uint8_t PIN_CONFIG_BTN = 0;  // D3 / FLASH
#else
  #include <WiFi.h>
  #include <WebServer.h>
  #include <HTTPClient.h>
  #include <ESPmDNS.h>
  #include <Update.h>
  using WebSrv = WebServer;
  static constexpr uint8_t PIN_CONFIG_BTN = 0;  // BOOT
#endif

#include "sensors.h"

static constexpr uint16_t DISCOVER_PORT = 42175;
static constexpr int      MAX_TARGETS   = 4;
static constexpr uint32_t CFG_MAGIC     = 0x53435332UL; // "SCS2"
static constexpr uint32_t RTC_MAGIC     = 0x53435232UL; // "SCR2"

struct SensorCfg {
  uint32_t magic;
  char     ssid[33];
  char     pass[65];
  char     sensorId[17];
  char     secretKey[24];
  char     host1[33];     // по умолчанию skycast
  char     host2[33];     // по умолчанию hub75-clock (необязательно)
  uint8_t  sleepMode;     // 0 = USB (онлайн + веб + OTA), 1 = Deep Sleep
  uint16_t intervalSec;   // USB: интервал отправки, с (10..3600)
  uint16_t sleepMin;      // Deep Sleep: сон, мин (1..60)
  uint8_t  dhtMode;       // 0=выкл, 1=авто(DHT22), 2=DHT22, 3=DHT11
  uint8_t  preferDs18;    // 1 = брать T с DS18B20 при наличии I2C
  float    battMaxV;      // 0 = выкл; на ESP8266 напряжение при A0=1023 (напр. 4.50 В)
  float    offT, offH, offP;
  uint32_t crc;
};

struct TargetCache {
  uint32_t magic;
  uint8_t  count;
  uint8_t  pad[3];
  uint32_t ips[MAX_TARGETS];
  uint32_t crc;
};

#if defined(ESP32)
  RTC_DATA_ATTR static TargetCache g_esp32RtcCache;
#endif

static SensorCfg cfg;
static IPAddress targetIps[MAX_TARGETS];
static uint32_t  targetSeenMs[MAX_TARGETS];
static int       targetCount = 0;

static WiFiUDP   udp;
static WebSrv    server(80);
static DNSServer dns;
static bool      apMode = false;
static bool      forceWebMode = false;

static Sensors::Reading lastRead;
static float    lastBattV = NAN;
static uint32_t lastSendMs = 0;
static int      lastHttpCode = 0;
static String   lastSendInfo = "ещё не отправлялось";
static String   apSsid;

static uint32_t chipShortId() {
#if defined(ESP8266)
  return (uint32_t)(ESP.getChipId() & 0xFFFF);
#else
  return (uint32_t)(ESP.getEfuseMac() & 0xFFFF);
#endif
}

static uint32_t fnv1a(const uint8_t *p, size_t n) {
  uint32_t h = 2166136261UL;
  for (size_t i = 0; i < n; ++i) { h ^= p[i]; h *= 16777619UL; }
  return h;
}

static String cleanId(const String &in) {
  String o;
  for (unsigned i = 0; i < in.length() && o.length() < 16; ++i) {
    char c = in[i];
    if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
    if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_') o += c;
  }
  return o;
}

static String htmlEsc(const String &s) {
  String o; o.reserve(s.length() + 8);
  for (unsigned i = 0; i < s.length(); ++i) {
    char c = s[i];
    if (c == '&') o += F("&amp;");
    else if (c == '<') o += F("&lt;");
    else if (c == '>') o += F("&gt;");
    else if (c == '"') o += F("&quot;");
    else o += c;
  }
  return o;
}

static void defaultConfig() {
  memset(&cfg, 0, sizeof(cfg));
  cfg.magic = CFG_MAGIC;
  snprintf(cfg.sensorId, sizeof(cfg.sensorId), "sens-%04x", (unsigned)chipShortId());
  strlcpy(cfg.host1, "skycast", sizeof(cfg.host1));
  strlcpy(cfg.host2, "hub75-clock", sizeof(cfg.host2));
  cfg.sleepMode = 0;
  cfg.intervalSec = 60;
  cfg.sleepMin = 5;
  cfg.dhtMode = 1;
  cfg.preferDs18 = 0;
  cfg.battMaxV = 0.0f;
  cfg.offT = cfg.offH = cfg.offP = 0.0f;
}

static void loadConfig() {
  EEPROM.begin(512);
  EEPROM.get(0, cfg);
  uint32_t expected = fnv1a((const uint8_t *)&cfg, sizeof(cfg) - sizeof(cfg.crc));
  if (cfg.magic != CFG_MAGIC || cfg.crc != expected) {
    defaultConfig();
  } else {
    cfg.ssid[32] = 0; cfg.pass[64] = 0; cfg.sensorId[16] = 0;
    cfg.secretKey[23] = 0; cfg.host1[32] = 0; cfg.host2[32] = 0;
    if (!strlen(cfg.sensorId)) snprintf(cfg.sensorId, sizeof(cfg.sensorId), "sens-%04x", (unsigned)chipShortId());
    if (!strlen(cfg.host1)) strlcpy(cfg.host1, "skycast", sizeof(cfg.host1));
    cfg.intervalSec = constrain(cfg.intervalSec, (uint16_t)10, (uint16_t)3600);
    cfg.sleepMin = constrain(cfg.sleepMin, (uint16_t)1, (uint16_t)60);
    if (cfg.dhtMode > 3) cfg.dhtMode = 1;
  }
}

static void saveConfig() {
  cfg.magic = CFG_MAGIC;
  cfg.crc = fnv1a((const uint8_t *)&cfg, sizeof(cfg) - sizeof(cfg.crc));
  EEPROM.put(0, cfg);
  EEPROM.commit();
}

// ---------- RTC кэш найденных станций (переживает Deep Sleep) ----------
static void saveRtcTargets() {
  TargetCache rc{};
  rc.magic = RTC_MAGIC;
  rc.count = (uint8_t)min(targetCount, MAX_TARGETS);
  for (int i = 0; i < rc.count; ++i) rc.ips[i] = (uint32_t)targetIps[i];
  rc.crc = fnv1a((const uint8_t *)&rc, sizeof(rc) - sizeof(rc.crc));
#if defined(ESP8266)
  ESP.rtcUserMemoryWrite(64, (uint32_t *)&rc, sizeof(rc));
#else
  g_esp32RtcCache = rc;
#endif
}

static void loadRtcTargets() {
  TargetCache rc{};
#if defined(ESP8266)
  if (!ESP.rtcUserMemoryRead(64, (uint32_t *)&rc, sizeof(rc))) return;
#else
  rc = g_esp32RtcCache;
#endif
  uint32_t expected = fnv1a((const uint8_t *)&rc, sizeof(rc) - sizeof(rc.crc));
  if (rc.magic != RTC_MAGIC || rc.crc != expected || rc.count > MAX_TARGETS) return;
  targetCount = 0;
  for (int i = 0; i < rc.count; ++i) {
    IPAddress ip(rc.ips[i]);
    if (ip != INADDR_NONE && ip != IPAddress(0, 0, 0, 0)) {
      targetIps[targetCount] = ip;
      targetSeenMs[targetCount] = millis();
      ++targetCount;
    }
  }
}

static bool addTargetIp(const IPAddress &ip) {
  if (ip == INADDR_NONE || ip == IPAddress(0, 0, 0, 0)) return false;
  for (int i = 0; i < targetCount; ++i) {
    if (targetIps[i] == ip) {
      targetSeenMs[i] = millis();
      return false;
    }
  }
  if (targetCount < MAX_TARGETS) {
    targetIps[targetCount] = ip;
    targetSeenMs[targetCount] = millis();
    ++targetCount;
  } else {
    int oldest = 0;
    for (int i = 1; i < MAX_TARGETS; ++i)
      if (targetSeenMs[i] < targetSeenMs[oldest]) oldest = i;
    targetIps[oldest] = ip;
    targetSeenMs[oldest] = millis();
  }
  saveRtcTargets();
  Serial.printf("sensor: найдена станция -> %s\n", ip.toString().c_str());
  return true;
}

static void sendUdpProbe() {
  IPAddress bcast(255, 255, 255, 255);
  const char *probe = "SKYCAST-PROBE/1";
  udp.beginPacket(bcast, DISCOVER_PORT);
  udp.write((const uint8_t *)probe, strlen(probe));
  udp.endPacket();
}

static bool pollUdpDiscover() {
  int sz = udp.parsePacket();
  if (sz <= 0) return false;
  char buf[36];
  int n = udp.read(buf, min(sz, (int)sizeof(buf) - 1));
  if (n <= 0) return false;
  buf[n] = 0;
  if (strncmp(buf, "SKYCAST-DISCOVER/1", 18) == 0 ||
      strncmp(buf, "HUB75-DISCOVER/1", 16) == 0) {
    return addTargetIp(udp.remoteIP());
  }
  return false;
}

static bool resolveOneHost(const char *h) {
  if (!h || !h[0]) return false;
  String host = String(h);
  host.trim();
  if (!host.length()) return false;
  if (!host.endsWith(".local")) host += ".local";
  IPAddress ip;
  if (WiFi.hostByName(host.c_str(), ip)) {
    addTargetIp(ip);
    return true;
  }
  return false;
}

static bool resolveMdnsTargets() {
  bool any = false;
  if (resolveOneHost(cfg.host1)) any = true;
  if (resolveOneHost(cfg.host2)) any = true;
  return any;
}

static float readBatteryV() {
  if (cfg.battMaxV <= 0.05f) return NAN;
#if defined(ESP8266)
  long sum = 0;
  for (int i = 0; i < 8; ++i) { sum += analogRead(A0); delay(2); }
  float v = ((float)sum / 8.0f) * cfg.battMaxV / 1023.0f;
  return (isfinite(v) && v >= 0.5f && v <= 6.0f) ? v : NAN;
#else
  return NAN;
#endif
}

static void refreshMeasurements() {
  lastRead = Sensors::readAll(cfg.dhtMode, cfg.preferDs18 != 0);
  if (lastRead.hasT) lastRead.t += cfg.offT;
  if (lastRead.hasH) lastRead.h = constrain(lastRead.h + cfg.offH, 0.f, 100.f);
  if (lastRead.hasP) lastRead.pHpa = constrain(lastRead.pHpa + cfg.offP, 300.f, 1100.f);
  lastBattV = readBatteryV();
}

static void blinkLed(int times = 1, int ms = 40) {
#ifdef LED_BUILTIN
  pinMode(LED_BUILTIN, OUTPUT);
  for (int i = 0; i < times; ++i) {
    digitalWrite(LED_BUILTIN, LOW);
    delay(ms);
    digitalWrite(LED_BUILTIN, HIGH);
    if (i + 1 < times) delay(ms);
  }
#else
  (void)times; (void)ms;
#endif
}

static bool sendToTargetIp(const IPAddress &ip, const String &query, int &outCode) {
  WiFiClient client;
  HTTPClient http;
  String url = "http://" + ip.toString() + "/api/sensor?" + query;
  http.setTimeout(3500);
  if (!http.begin(client, url)) { outCode = -1; return false; }
  outCode = http.GET();
  http.end();
  return outCode == 200;
}

static bool sendMeasurements() {
  refreshMeasurements();
  if (!lastRead.hasT && !lastRead.hasH && !lastRead.hasP && !isfinite(lastBattV)) {
    lastSendInfo = "нет показаний датчиков (проверьте подключение)";
    return false;
  }
  if (WiFi.status() != WL_CONNECTED) {
    lastSendInfo = "нет Wi-Fi";
    return false;
  }

  String q = "id=" + String(cfg.sensorId) + "&n=sens&rssi=" + String(WiFi.RSSI());
  if (strlen(cfg.secretKey)) q += "&k=" + String(cfg.secretKey);
  if (lastRead.hasT) q += "&t=" + String(lastRead.t, 2);
  if (lastRead.hasH) q += "&h=" + String(lastRead.h, 1);
  if (lastRead.hasP) q += "&p=" + String(lastRead.pHpa, 1);
  if (isfinite(lastBattV)) q += "&b=" + String(lastBattV, 2);

  if (targetCount == 0) {
    sendUdpProbe();
    uint32_t w0 = millis();
    while (millis() - w0 < 1500 && targetCount == 0) { pollUdpDiscover(); delay(20); }
    if (targetCount == 0) resolveMdnsTargets();
  }
  if (targetCount == 0) {
    lastSendInfo = "станции ещё не найдены (жду UDP 42175 / mDNS…)";
    return false;
  }

  int okCount = 0;
  int code = 0;
  String okList;
  for (int i = 0; i < targetCount; ++i) {
    if (sendToTargetIp(targetIps[i], q, code)) {
      ++okCount;
      if (okList.length()) okList += ", ";
      okList += targetIps[i].toString();
    }
  }
  lastHttpCode = code;
  lastSendMs = millis();
  if (okCount > 0) {
    lastSendInfo = "✓ отправлено на " + okList + " (HTTP 200)";
    blinkLed(1, 35);
    return true;
  }

  // Повторный поиск, если IP станции сменился
  targetCount = 0;
  sendUdpProbe();
  uint32_t w0 = millis();
  while (millis() - w0 < 1500) { pollUdpDiscover(); delay(20); }
  resolveMdnsTargets();
  for (int i = 0; i < targetCount; ++i) {
    if (sendToTargetIp(targetIps[i], q, code)) {
      lastHttpCode = code;
      lastSendMs = millis();
      lastSendInfo = "✓ отправлено на " + targetIps[i].toString() + " (HTTP 200)";
      blinkLed(1, 35);
      return true;
    }
  }
  lastSendInfo = "ошибка отправки (код " + String(code) + "), ищу станции заново…";
  return false;
}

// ---------- Веб-интерфейс датчика ----------
static void sendMainPage() {
  String h;
  h.reserve(6800);
  h += F("<!doctype html><html lang='ru'><head><meta charset='utf-8'>"
         "<meta name='viewport' content='width=device-width,initial-scale=1'>"
         "<title>SKYCAST Sensor</title><style>"
         "body{margin:0;padding:14px;background:#090d18;color:#eaf2ff;font:15px/1.45 system-ui,sans-serif}"
         ".w{max-width:560px;margin:0 auto}.c{background:#121a2d;border:1px solid #263452;border-radius:14px;padding:14px;margin-bottom:12px}"
         "h1{font-size:20px;margin:0 0 8px}h2{font-size:15px;margin:0 0 10px;color:#7dd3fc}"
         ".m{font-size:13px;color:#9bb0d3}.v{font-size:22px;font-weight:700;color:#fff}"
         ".g{display:grid;grid-template-columns:repeat(auto-fit,minmax(120px,1fr));gap:8px;margin-top:8px}"
         ".b{background:#0c1324;border:1px solid #22304c;border-radius:10px;padding:10px;text-align:center}"
         "label{display:block;font-size:13px;color:#b7c7e2;margin:9px 0 4px}"
         "input,select{width:100%;box-sizing:border-box;padding:9px 10px;border-radius:9px;border:1px solid #2d3e62;background:#0a101f;color:#fff;font-size:15px}"
         ".r{display:grid;grid-template-columns:1fr 1fr;gap:8px}"
         "button,.btn{display:inline-block;width:100%;box-sizing:border-box;margin-top:10px;padding:11px;border:0;border-radius:10px;background:#0ea5e9;color:#04111d;font-weight:700;font-size:15px;cursor:pointer;text-align:center;text-decoration:none}"
         ".btn2{background:#1e293b;color:#e2e8f0;border:1px solid #334155}"
         ".ok{color:#34d399}.warn{color:#fbbf24}"
         "</style></head><body><div class='w'>");

  h += F("<div class='c'><h1>🌡 SKYCAST Sensor</h1><div class='m'>ID датчика: <b>");
  h += htmlEsc(cfg.sensorId);
  h += F("</b> · Режим: <b>");
  h += apMode ? F("Точка доступа (настройка)") : (cfg.sleepMode ? F("Батарея (Deep Sleep)") : F("USB (онлайн)"));
  h += F("</b></div><div class='m'>Датчики: <b>");
  h += lastRead.detected.length() ? htmlEsc(lastRead.detected) : String(F("не найдены (проверьте провода)"));
  h += F("</b></div><div class='g'>");
  if (lastRead.hasT) { h += F("<div class='b'><div class='m'>Температура</div><div class='v'>"); h += String(lastRead.t, 1); h += F("°C</div></div>"); }
  if (lastRead.hasH) { h += F("<div class='b'><div class='m'>Влажность</div><div class='v'>"); h += String(lastRead.h, 0); h += F("%</div></div>"); }
  if (lastRead.hasP) { h += F("<div class='b'><div class='m'>Давление</div><div class='v'>"); h += String(lroundf(lastRead.pHpa * 0.750062f)); h += F(" мм</div></div>"); }
  if (isfinite(lastBattV)) { h += F("<div class='b'><div class='m'>Батарея</div><div class='v'>"); h += String(lastBattV, 2); h += F(" В</div></div>"); }
  h += F("</div><div class='m' style='margin-top:10px'>Найденные станции (без IP): <b>");
  if (targetCount == 0) {
    h += F("<span class='warn'>поиск по UDP 42175 / mDNS…</span>");
  } else {
    h += F("<span class='ok'>");
    for (int i = 0; i < targetCount; ++i) {
      if (i) h += F(", ");
      h += targetIps[i].toString();
    }
    h += F("</span>");
  }
  h += F("</b></div><div class='m'>Последняя отправка: ");
  h += htmlEsc(lastSendInfo);
  h += F("</div>");
  if (!apMode) h += F("<a class='btn btn2' href='/send'>📡 Измерить и отправить сейчас</a>");
  h += F("</div>");

  h += F("<form class='c' method='POST' action='/save'><h2>⚙ Настройки</h2>");
  h += F("<label>Имя сети Wi-Fi (SSID)</label><input name='ssid' value='"); h += htmlEsc(cfg.ssid); h += F("' required>");
  h += F("<label>Пароль Wi-Fi</label><input name='pass' type='password' placeholder='оставьте пустым, чтобы не менять'>");
  h += F("<label style='display:flex;align-items:center;gap:8px;margin-top:8px'><input type='checkbox' name='passclr' style='width:18px;height:18px'><span>Открытая сеть (без пароля)</span></label>");
  h += F("<label>ID датчика (латиница, цифры, - _)</label><input name='id' maxlength='16' value='"); h += htmlEsc(cfg.sensorId); h += F("' required>");
  h += F("<div class='r'><div><label>Ключ станции (если задан)</label><input name='key' maxlength='23' value='"); h += htmlEsc(cfg.secretKey); h += F("'></div>");
  h += F("<div><label>mDNS 1 (без .local)</label><input name='h1' maxlength='32' value='"); h += htmlEsc(cfg.host1); h += F("'></div></div>");
  h += F("<label>mDNS 2 (резерв/вторая станция, напр. hub75-clock)</label><input name='h2' maxlength='32' value='"); h += htmlEsc(cfg.host2); h += F("'>");

  h += F("<label>Режим питания</label><select name='sm'>");
  h += F("<option value='0'"); if (!cfg.sleepMode) h += F(" selected"); h += F(">От USB (всегда онлайн + веб-интерфейс)</option>");
  h += F("<option value='1'"); if (cfg.sleepMode) h += F(" selected"); h += F(">От батарейки (Deep Sleep)</option></select>");

  h += F("<div class='r'><div><label>Интервал USB (сек)</label><input name='iv' type='number' min='10' max='3600' value='"); h += String(cfg.intervalSec); h += F("'></div>");
  h += F("<div><label>Сон на батарее (мин)</label><input name='sl' type='number' min='1' max='60' value='"); h += String(cfg.sleepMin); h += F("'></div></div>");

  h += F("<div class='r'><div><label>DHT</label><select name='dht'>");
  const char *dhtNames[] = {"Выкл", "Авто (DHT22)", "DHT22", "DHT11"};
  for (int i = 0; i < 4; ++i) {
    h += F("<option value='"); h += String(i); h += F("'");
    if (cfg.dhtMode == i) h += F(" selected");
    h += F(">"); h += dhtNames[i]; h += F("</option>");
  }
  h += F("</select></div><div><label>Приоритет DS18B20</label><select name='ds'>");
  h += F("<option value='0'"); if (!cfg.preferDs18) h += F(" selected"); h += F(">I2C главнее</option>");
  h += F("<option value='1'"); if (cfg.preferDs18) h += F(" selected"); h += F(">DS18B20 главнее</option></select></div></div>");

  h += F("<div class='r'><div><label>Поправка T (°C)</label><input name='ot' type='number' step='0.1' value='"); h += String(cfg.offT, 1); h += F("'></div>");
  h += F("<div><label>Поправка H (%)</label><input name='oh' type='number' step='0.1' value='"); h += String(cfg.offH, 1); h += F("'></div></div>");
  h += F("<div class='r'><div><label>Поправка P (гПа)</label><input name='op' type='number' step='0.1' value='"); h += String(cfg.offP, 1); h += F("'></div>");
  h += F("<div><label>АКБ max В (A0, 0=выкл)</label><input name='bv' type='number' step='0.01' value='"); h += String(cfg.battMaxV, 2); h += F("'></div></div>");
  h += F("<button type='submit'>💾 Сохранить и перезагрузить</button></form>");

  h += F("<div class='c'><h2>🔄 Обновление прошивки (OTA)</h2>"
         "<form method='POST' action='/ota' enctype='multipart/form-data'>"
         "<input type='file' name='fw' accept='.bin' required>"
         "<button class='btn2' type='submit'>Загрузить firmware.bin</button></form></div>");

  h += F("</div></body></html>");
  server.send(200, F("text/html; charset=utf-8"), h);
}

static void setupWeb() {
  server.on("/", HTTP_GET, []() {
    refreshMeasurements();
    sendMainPage();
  });
  server.on("/send", HTTP_GET, []() {
    sendMeasurements();
    server.sendHeader("Location", "/");
    server.send(302, "text/plain", "");
  });
  server.on("/save", HTTP_POST, []() {
    if (server.hasArg("ssid")) {
      String s = server.arg("ssid"); s.trim();
      if (s.length()) strlcpy(cfg.ssid, s.c_str(), sizeof(cfg.ssid));
    }
    if (server.hasArg("passclr")) {
      cfg.pass[0] = 0;
    } else if (server.hasArg("pass")) {
      String p = server.arg("pass");
      if (p.length()) strlcpy(cfg.pass, p.c_str(), sizeof(cfg.pass));
    }
    if (server.hasArg("id")) {
      String id = cleanId(server.arg("id"));
      if (id.length()) strlcpy(cfg.sensorId, id.c_str(), sizeof(cfg.sensorId));
    }
    if (server.hasArg("key")) {
      String k = server.arg("key"); k.trim();
      strlcpy(cfg.secretKey, k.c_str(), sizeof(cfg.secretKey));
    }
    if (server.hasArg("h1")) {
      String x = server.arg("h1"); x.trim();
      strlcpy(cfg.host1, x.c_str(), sizeof(cfg.host1));
    }
    if (server.hasArg("h2")) {
      String x = server.arg("h2"); x.trim();
      strlcpy(cfg.host2, x.c_str(), sizeof(cfg.host2));
    }
    if (server.hasArg("sm"))  cfg.sleepMode   = (uint8_t)(server.arg("sm").toInt() ? 1 : 0);
    if (server.hasArg("iv"))  cfg.intervalSec = (uint16_t)constrain(server.arg("iv").toInt(), 10, 3600);
    if (server.hasArg("sl"))  cfg.sleepMin    = (uint16_t)constrain(server.arg("sl").toInt(), 1, 60);
    if (server.hasArg("dht")) cfg.dhtMode     = (uint8_t)constrain(server.arg("dht").toInt(), 0, 3);
    if (server.hasArg("ds"))  cfg.preferDs18  = (uint8_t)(server.arg("ds").toInt() ? 1 : 0);
    if (server.hasArg("ot"))  cfg.offT        = server.arg("ot").toFloat();
    if (server.hasArg("oh"))  cfg.offH        = server.arg("oh").toFloat();
    if (server.hasArg("op"))  cfg.offP        = server.arg("op").toFloat();
    if (server.hasArg("bv"))  cfg.battMaxV    = max(0.0f, server.arg("bv").toFloat());

    saveConfig();
    server.send(200, F("text/html; charset=utf-8"),
                F("<!doctype html><meta charset='utf-8'><body style='background:#090d18;color:#fff;font-family:sans-serif;padding:24px'><h2>✓ Сохранено</h2><p>Датчик перезагружается…</p></body>"));
    delay(800);
    ESP.restart();
  });

  server.on("/ota", HTTP_POST,
    []() {
      bool ok = !Update.hasError();
      server.send(ok ? 200 : 500, F("text/plain; charset=utf-8"),
                  ok ? F("OK — перезагрузка...") : F("Ошибка OTA"));
      if (ok) { delay(700); ESP.restart(); }
    },
    []() {
      HTTPUpload &up = server.upload();
      if (up.status == UPLOAD_FILE_START) {
#if defined(ESP8266)
        uint32_t maxSketchSpace = (ESP.getFreeSketchSpace() - 0x1000) & 0xFFFFF000;
        Update.begin(maxSketchSpace);
#else
        Update.begin(UPDATE_SIZE_UNKNOWN);
#endif
      } else if (up.status == UPLOAD_FILE_WRITE) {
        if (Update.isRunning()) Update.write(up.buf, up.currentSize);
      } else if (up.status == UPLOAD_FILE_END) {
        Update.end(true);
      }
    });

  server.onNotFound([]() {
    if (apMode) {
      server.sendHeader("Location", "http://192.168.4.1/", true);
      server.send(302, "text/plain", "");
    } else {
      server.send(404, "text/plain", "Not found");
    }
  });
  server.begin();
}

static void startApPortal() {
  apMode = true;
  char buf[32];
  snprintf(buf, sizeof(buf), "SkyCast-Sensor-%04X", (unsigned)chipShortId());
  apSsid = buf;
  WiFi.mode(WIFI_AP);
  WiFi.softAP(apSsid.c_str());
  delay(150);
  dns.start(53, "*", WiFi.softAPIP());
  setupWeb();
  Serial.printf("AP портал: %s -> http://%s\n", apSsid.c_str(), WiFi.softAPIP().toString().c_str());
  blinkLed(3, 80);
}

static bool connectSta(uint32_t timeoutMs) {
  if (!strlen(cfg.ssid)) return false;
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  const char *wp = cfg.pass[0] ? cfg.pass : nullptr;
  WiFi.begin(cfg.ssid, wp);
  uint32_t t0 = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - t0 < timeoutMs) {
    delay(150);
  }
  return WiFi.status() == WL_CONNECTED;
}

static void goDeepSleep(uint32_t minutes) {
  uint64_t us = (uint64_t)minutes * 60ULL * 1000000ULL;
  Serial.printf("Deep Sleep на %lu мин...\n", (unsigned long)minutes);
  Serial.flush();
#if defined(ESP8266)
  ESP.deepSleep(us);
#else
  esp_sleep_enable_timer_wakeup(us);
  esp_deep_sleep_start();
#endif
}

void setup() {
  Serial.begin(115200);
  delay(80);
  Serial.println(F("\n=== SKYCAST Universal Sensor ==="));

  pinMode(PIN_CONFIG_BTN, INPUT_PULLUP);
  forceWebMode = (digitalRead(PIN_CONFIG_BTN) == LOW);

  loadConfig();
  loadRtcTargets();
  Sensors::begin();
  refreshMeasurements();

  if (forceWebMode || !strlen(cfg.ssid)) {
    startApPortal();
    return;
  }

  if (!connectSta(15000)) {
    if (cfg.sleepMode) {
      goDeepSleep(cfg.sleepMin);
      return;
    }
    startApPortal();
    return;
  }

  Serial.printf("Wi-Fi OK: %s (id=%s)\n", WiFi.localIP().toString().c_str(), cfg.sensorId);
  udp.begin(DISCOVER_PORT);
  MDNS.begin(cfg.sensorId);

  if (cfg.sleepMode) {
    if (targetCount == 0) {
      sendUdpProbe();
      uint32_t t0 = millis();
      while (millis() - t0 < 3500) {
        pollUdpDiscover();
        delay(20);
      }
      if (targetCount == 0) resolveMdnsTargets();
    }
    sendMeasurements();
    goDeepSleep(cfg.sleepMin);
    return;
  }

  // Режим USB: всегда онлайн + веб + OTA
  setupWeb();
  sendUdpProbe();
  uint32_t t0 = millis();
  while (millis() - t0 < 2000) {
    pollUdpDiscover();
    delay(20);
  }
  sendMeasurements();
}

void loop() {
  if (apMode) {
    dns.processNextRequest();
    server.handleClient();
    return;
  }

  server.handleClient();
#if defined(ESP8266)
  MDNS.update();
#endif
  pollUdpDiscover();

  if (WiFi.status() == WL_CONNECTED) {
    uint32_t iv = (uint32_t)cfg.intervalSec * 1000UL;
    if (lastSendMs == 0 || (uint32_t)(millis() - lastSendMs) >= iv) {
      sendMeasurements();
    }
  } else {
    static uint32_t lastReconnMs = 0;
    if (lastReconnMs == 0 || (uint32_t)(millis() - lastReconnMs) >= 60000UL) {
      lastReconnMs = millis();
      WiFi.reconnect();
    }
  }
  delay(10);
}
