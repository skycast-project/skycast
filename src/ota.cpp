#include "ota.h"
#include "web_psram.h"
#include "config.h"
#include "settings.h"
#include "integrations.h"
#include "telegram.h"
#include "net_worker.h"
#include <Update.h>
#include <LittleFS.h>
#include <ESPAsyncWebServer.h>
#include <esp_system.h>
#include <esp_ota_ops.h>
#include <esp_heap_caps.h>

static volatile bool otaFailed = false;
static volatile bool otaInProgress = false;
static bool          otaConfirmed = true;
static char          otaPartLabel[16] = "app0";
static char          otaReasonBuf[96] = "неизвестно";
static bool          bootLogWritten = false;

static const char* BOOT_LOG_PATH = "/boot_log.txt";

static const char* resetReasonToRu(esp_reset_reason_t r) {
  switch (r) {
    case ESP_RST_POWERON:   return "включение питания";
    case ESP_RST_EXT:       return "внешний сброс (RESET)";
    case ESP_RST_SW:        return "перезагрузка по команде (SW)";
    case ESP_RST_PANIC:     return "сбой прошивки (PANIC)";
    case ESP_RST_INT_WDT:   return "сторожевой таймер прерываний (INT_WDT)";
    case ESP_RST_TASK_WDT:  return "зависание задачи (TASK_WDT)";
    case ESP_RST_WDT:       return "сторожевой таймер (WDT)";
    case ESP_RST_DEEPSLEEP: return "выход из сна";
    case ESP_RST_BROWNOUT:  return "просадка питания (BROWNOUT)";
    case ESP_RST_SDIO:      return "сброс SDIO";
    default:                return "другая причина";
  }
}

void otaInitHealth() {
  esp_reset_reason_t rr = esp_reset_reason();
  strlcpy(otaReasonBuf, resetReasonToRu(rr), sizeof(otaReasonBuf));

  const esp_partition_t* running = esp_ota_get_running_partition();
  if (running && running->label[0]) strlcpy(otaPartLabel, running->label, sizeof(otaPartLabel));

  esp_ota_img_states_t st = ESP_OTA_IMG_VALID;
  if (running && esp_ota_get_state_partition(running, &st) == ESP_OK) {
    otaConfirmed = (st != ESP_OTA_IMG_PENDING_VERIFY);
  } else {
    otaConfirmed = true;
  }

  Serial.printf("SYS: v%s, раздел %s (%s), причина старта: %s\n",
                FW_VERSION, otaPartLabel,
                otaConfirmed ? "подтверждён" : "ожидает подтверждения OTA",
                otaReasonBuf);
}

static void appendBootLogOnce() {
  if (bootLogWritten) return;
  bootLogWritten = true;
  if (!LittleFS.begin(false)) return;

  String existing;
  if (LittleFS.exists(BOOT_LOG_PATH)) {
    File rf = LittleFS.open(BOOT_LOG_PATH, "r");
    if (rf) {
      existing = rf.readString();
      rf.close();
    }
  }

  // Оставляем не более 12 последних строк
  int lines = 0;
  for (int i = (int)existing.length() - 1; i >= 0; i--) {
    if (existing[i] == '\n') {
      lines++;
      if (lines >= 12) {
        existing = existing.substring(i + 1);
        break;
      }
    }
  }

  char stamp[32] = "без NTP";
  tm t;
  if (localTimeNow(&t)) {
    strftime(stamp, sizeof(stamp), "%d.%m %H:%M", &t);
  }

  char line[128];
  snprintf(line, sizeof(line), "%s | v%s | %s | %s\n", stamp, FW_VERSION, otaPartLabel, otaReasonBuf);
  existing += line;

  File wf = LittleFS.open(BOOT_LOG_PATH, "w");
  if (wf) {
    wf.print(existing);
    wf.close();
  }
}

void otaTickHealth() {
  // Пишем запись о загрузке после синхронизации NTP (или через 25 с после старта)
  if (!bootLogWritten) {
    time_t nowT = time(nullptr);
    if (nowT > 1600000000L || millis() > 25000UL) {
      appendBootLogOnce();
    }
  }

  // Подтверждаем новую OTA-прошивку после 60 секунд стабильной работы
  if (!otaConfirmed && millis() >= 60000UL) {
    esp_err_t err = esp_ota_mark_app_valid_cancel_rollback();
    if (err == ESP_OK) {
      otaConfirmed = true;
      Serial.println("✅ OTA: прошивка стабильна (60 с), откат отменён");
    }
  }
}

const char* otaResetReasonRu()  { return otaReasonBuf; }
const char* otaPartitionLabel() { return otaPartLabel; }
bool        otaIsConfirmed()    { return otaConfirmed; }

String otaBootLogText() {
  if (!LittleFS.begin(false) || !LittleFS.exists(BOOT_LOG_PATH)) return "";
  File f = LittleFS.open(BOOT_LOG_PATH, "r");
  if (!f) return "";
  String s = f.readString();
  f.close();
  return s;
}

static String escHtml(const String& s) {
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

static const char* PAGE_HEAD =
  "<!DOCTYPE html><html lang=\"ru\"><head><meta charset=\"utf-8\">"
  "<link rel=\"icon\" type=\"image/png\" href=\"/logo.png\">"
  "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">"
  "<title>Обновление и бэкап — SKYCAST</title>"
  "<link rel=\"stylesheet\" href=\"/style.css\">"
  "<style>.ok{background:#1d4d2b;border-radius:10px;padding:12px;margin:10px 0}"
  ".err{background:#5a1d1d;border-radius:10px;padding:12px;margin:10px 0}"
  "pre{background:#090d18;border:1px solid rgba(130,165,225,.18);border-radius:10px;padding:10px;"
  "font-size:12px;color:#cbd5e1;overflow-x:auto;white-space:pre-wrap;margin:8px 0 0}"
  ".kv{display:flex;justify-content:space-between;padding:5px 0;border-bottom:1px solid rgba(130,165,225,.1);font-size:13.5px}"
  ".kv:last-child{border-bottom:0}.kv b{color:#bae6fd}</style>"
  "</head><body><div class=\"wrap\">"
  "<nav class=\"nav\"><a href=\"/\">🏠 Дашборд</a><a href=\"/settings\">⚙ Настройки</a>"
  "<a href=\"/settings/v4\">✨ v4</a><a href=\"/sd\">💾 SD</a><a href=\"/logs\">📜 Лог</a>"
  "<a href=\"/settings/integrations\">📡 Интеграции</a><a href=\"/settings/telegram\">✉ Telegram</a></nav>"
  "<h1><img src=\"/logo.png\" alt=\"\" style=\"height:36px;vertical-align:middle;margin-right:10px;border-radius:6px\">Обновление и обслуживание</h1>";

static void restartSoon(uint32_t ms) {
  xTaskCreate([](void* p) {
    vTaskDelay(pdMS_TO_TICKS((uint32_t)(uintptr_t)p));
    ESP.restart();
  }, "ota_restart", 2048, (void*)(uintptr_t)ms, 1, nullptr);
}

static void onUpload(AsyncWebServerRequest* req, const String& filename, size_t index, uint8_t* data, size_t len, bool final) {
  if (!integrationsPasswordSet() || !integrationsCheckAuth(req)) return;
  if (index == 0) {
    if (otaInProgress && Update.isRunning()) {
      Update.abort();
    }
    otaFailed = false;
    otaInProgress = true;
    Serial.printf("OTA: приём файла %s\n", filename.c_str());
    if (!Update.begin(UPDATE_SIZE_UNKNOWN)) {
      Serial.println("OTA: Update.begin не удался");
      otaFailed = true;
      otaInProgress = false;
      return;
    }
  }
  if (!otaFailed && Update.isRunning() && len > 0) {
    if (Update.write(data, len) != len) {
      Serial.println("OTA: ошибка записи");
      Update.abort();
      otaFailed = true;
      otaInProgress = false;
      return;
    }
  }
  if (final) {
    if (!otaFailed && Update.isRunning()) {
      if (!Update.end(true)) {
        Serial.println("OTA: Update.end не удался");
        Update.abort();
        otaFailed = true;
      } else {
        Serial.println("OTA: прошивка принята успешно");
      }
    }
    otaInProgress = false;
  }
}

void otaRegisterWeb(AsyncWebServer& srv) {
  srv.on("/update", HTTP_GET, [](AsyncWebServerRequest* req) {
    if (!integrationsAuth(req)) return;
    if (otaInProgress && Update.isRunning()) {
      Update.abort();
      otaInProgress = false;
    }
    String h;
    h.reserve(6000);
    h += PAGE_HEAD;

    // 1. Карточка OTA
    h += "<div class=\"card\"><div class=\"card-h\"><span class=\"card-t\">🚀 Прошивка по Wi-Fi (OTA)</span>"
         "<span class=\"badge ok\">v" FW_VERSION "</span></div>";
    if (!integrationsPasswordSet()) {
      h += "<div class=\"err\">Сначала задайте пароль на странице <a href=\"/settings/integrations\" style=\"color:#fff;text-decoration:underline\">«Интеграции»</a>: "
           "без пароля загрузка прошивки по Wi-Fi отключена для безопасности.</div>";
    } else {
      h += "<form method=\"POST\" action=\"/update\" enctype=\"multipart/form-data\">"
           "<p class=\"hint\">Выберите файл <b>firmware.bin</b> (из <code>.pio/build/skycast/</code>). "
           "При сбое запуска сработает автоматический откат на предыдущий слот.</p>"
           "<input type=\"file\" name=\"firmware\" accept=\".bin\" required>"
           "<button type=\"submit\" class=\"primary\">Загрузить и обновить</button></form>"
           "<p class=\"hint\">Не выключайте питание во время загрузки. Все настройки сохраняются.</p>";
    }
    h += "</div>";

    // 2. Карточка полного бэкапа JSON
    h += "<div class=\"card\"><div class=\"card-h\"><span class=\"card-t\">💾 Полный бэкап настроек (1 клик)</span></div>"
         "<p class=\"hint\">Сохраняет и восстанавливает все разделы сразу: Wi-Fi, погоду, часы, будильники, "
         "транспорт, датчики Wi-Fi, MQTT/Народмон, кнопки Умного дома и Telegram.</p>"
         "<a class=\"btn\" href=\"/api/backup\" download=\"skycast-backup.json\">⬇ Скачать бэкап (JSON)</a>"
         "<button type=\"button\" class=\"btn\" onclick=\"fetch('/api/cmd?c=tgbackup').then(()=>document.getElementById('bkmsg').textContent='Бэкап отправлен в Telegram!')\">✉ Отправить бэкап в Telegram</button>"
         "<div style=\"margin-top:12px\"><input type=\"file\" id=\"bkfile\" accept=\".json\">"
         "<button type=\"button\" class=\"primary\" onclick=\"restoreBackup()\">⬆ Восстановить из файла</button>"
         "<div id=\"bkmsg\" class=\"hint\" style=\"margin-top:8px\"></div></div></div>";

    // 3. Карточка диагностики и лога перезагрузок
    uint32_t up = millis() / 1000UL;
    char upBuf[48];
    snprintf(upBuf, sizeof(upBuf), "%u д %02u:%02u:%02u",
             (unsigned)(up / 86400UL), (unsigned)((up % 86400UL) / 3600UL),
             (unsigned)((up % 3600UL) / 60UL), (unsigned)(up % 60UL));

    h += "<div class=\"card\"><div class=\"card-h\"><span class=\"card-t\">🩺 Диагностика и стабильность</span>"
         "<span class=\"badge " + String(otaConfirmed ? "ok" : "warn") + "\">" +
         String(otaConfirmed ? "OTA подтверждена" : "Проверка OTA (60 с)") + "</span></div>";
    h += "<div class=\"kv\"><span>Версия прошивки</span><b>v" FW_VERSION "</b></div>";
    h += "<div class=\"kv\"><span>Активный раздел</span><b>" + escHtml(otaPartLabel) + "</b></div>";
    h += "<div class=\"kv\"><span>Причина последнего старта</span><b>" + escHtml(otaReasonBuf) + "</b></div>";
    h += "<div class=\"kv\"><span>Время работы (uptime)</span><b>" + String(upBuf) + "</b></div>";
    size_t dramFree = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) / 1024;
    size_t dramMax  = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) / 1024;
    h += "<div class=\"kv\"><span>Свободно RAM (внутр. / макс. блок)</span><b>" +
         String((unsigned)dramFree) + " КБ / " + String((unsigned)dramMax) + " КБ</b></div>";
    h += "<div class=\"kv\"><span>Свободно PSRAM</span><b>" +
         String(ESP.getFreePsram() / 1024) + " КБ</b></div>";
    h += "<div class=\"kv\"><span>Дисплей RGB PCLK / Wi-Fi TX</span><b>" +
         String(LCD_PCLK_NAMES[g_lcdPclkIdx < LCD_PCLK_COUNT ? g_lcdPclkIdx : 0]) + " / " +
         String(WIFI_TX_NAMES[g_wifiTxIdx < WIFI_TX_COUNT ? g_wifiTxIdx : 0]) + "</b></div>";
    h += "<div class=\"kv\"><span>Стеки задач (Telegram / Net)</span><b>" +
         String(telegramStackInDram() ? "DRAM ✓" : "PSRAM ⚠") + " / " +
         String(netWorkerStackInDram() ? "DRAM ✓" : "PSRAM ⚠") + "</b></div>";
    String log = otaBootLogText();
    if (log.length()) {
      h += "<p class=\"hint\" style=\"margin-top:10px;margin-bottom:2px\">Журнал последних запусков:</p><pre>" + escHtml(log) + "</pre>";
    }
    h += "</div>";

    h += "<script>async function restoreBackup(){"
         "const f=document.getElementById('bkfile').files[0],m=document.getElementById('bkmsg');"
         "if(!f){m.textContent='Выберите JSON-файл бэкапа';return;}"
         "if(!confirm('Восстановить настройки из бэкапа и перезагрузить станцию?'))return;"
         "m.textContent='Загрузка...';"
         "try{const txt=await f.text();"
         "const r=await fetch('/api/backup',{method:'POST',headers:{'Content-Type':'application/json'},body:txt});"
         "const t=await r.text();"
         "m.textContent=r.ok?'Готово! Станция перезагружается...':'Ошибка: '+t;"
         "}catch(e){m.textContent='Ошибка связи: '+e;}}</script></div></body></html>";

    webSendPsram(req, 200, "text/html; charset=utf-8", h);
  });

  srv.on("/update", HTTP_POST,
    [](AsyncWebServerRequest* req) {
      if (!integrationsPasswordSet()) { req->send(403, "text/plain; charset=utf-8", "Обновление выключено: задайте пароль"); return; }
      if (!integrationsCheckAuth(req)) { req->requestAuthentication(); return; }
      if (Update.isRunning()) { Update.abort(); otaFailed = true; }
      otaInProgress = false;

      String h = PAGE_HEAD;
      if (otaFailed || Update.hasError()) {
        h += "<div class=\"err\">Не удалось обновить прошивку. Проверьте файл firmware.bin и попробуйте снова.</div>"
             "<p><a class=\"btn\" href=\"/update\">Назад</a></p></div></body></html>";
        req->send(200, "text/html; charset=utf-8", h);
      } else {
        h += "<div class=\"ok\">Прошивка загружена! Станция перезагружается — через 25–30 секунд откройте страницу снова.</div>"
             "</div></body></html>";
        req->send(200, "text/html; charset=utf-8", h);
        restartSoon(1500);
      }
    },
    onUpload);
}
