#include "net_worker.h"
#include "config.h"
#include "transport.h"
#include "extra_data.h"
#include "v4_data.h"
#include <WiFi.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/semphr.h>
#include <freertos/idf_additions.h>
#include <esp_heap_caps.h>

static SemaphoreHandle_t g_mux = nullptr;
static SemaphoreHandle_t g_tlsMux = nullptr;

static void ensureTlsMux() {
  if (!g_tlsMux) g_tlsMux = xSemaphoreCreateMutex();
}

void netTlsLock() {
  ensureTlsMux();
  if (g_tlsMux) xSemaphoreTake(g_tlsMux, portMAX_DELAY);
}

void netTlsUnlock() {
  if (g_tlsMux) xSemaphoreGive(g_tlsMux);
}
static Weather           g_wxResult;
static bool              g_wxOk = false;
static String            g_wxErr;
static bool              g_wxReady = false;
static volatile bool     g_wxForce = true;
static volatile bool     g_wxBusy = false;
static float             g_pHist[16];
static int               g_pHistN = 0;
static bool              g_pHistReady = false;
static float             g_kpCur = 0.0f;
static float             g_kpHist[8];
static int               g_kpHistN = 0;
static bool              g_kpValid = false;
static bool              g_nwStackInDram = false;

static void netWorkerTask(void*) {
  uint32_t nextWxMs = 0;
  uint32_t nextBusMs = 0;

  for (;;) {
    vTaskDelay(pdMS_TO_TICKS(250));
    if (WiFi.status() != WL_CONNECTED) continue;

    const uint32_t now = millis();

    // 1) Обновление погоды
    if (g_wxForce || nextWxMs == 0 || (int32_t)(now - nextWxMs) >= 0) {
      g_wxForce = false;
      g_wxBusy = true;

      Weather tmp;
      {
        xSemaphoreTake(g_mux, portMAX_DELAY);
        tmp = g_wxResult;   // сохраняем прошлые данные, если частично не придёт
        xSemaphoreGive(g_mux);
      }
      String err;
      netTlsLock();
      bool ok = weatherUpdate(tmp, err);
      netTlsUnlock();

      {
        xSemaphoreTake(g_mux, portMAX_DELAY);
        if (ok) g_wxResult = tmp;
        g_wxOk    = ok;
        g_wxErr   = err;
        g_wxReady = true;
        xSemaphoreGive(g_mux);
      }
      g_wxBusy = false;
      nextWxMs = millis() + (ok ? WEATHER_REFRESH_MS : RETRY_MS);
    }

    // 1b) Один раз (или раз в 3 часа) подтягиваем 16-часовую историю давления в фоне
    static uint32_t nextPresMs = 0;
    if (nextPresMs == 0 || (int32_t)(millis() - nextPresMs) >= 0) {
      float tmpP[16];
      netTlsLock();
      int got = weatherFetchPressureHistory(tmpP, 16);
      netTlsUnlock();
      if (got >= 3) {
        xSemaphoreTake(g_mux, portMAX_DELAY);
        for (int i = 0; i < got && i < 16; i++) g_pHist[i] = tmpP[i];
        g_pHistN = got;
        g_pHistReady = true;
        xSemaphoreGive(g_mux);
        nextPresMs = millis() + 3UL * 3600UL * 1000UL;
      } else {
        nextPresMs = millis() + 10UL * 60UL * 1000UL;
      }
    }

    // 1c) Геомагнитный индекс Kp (NOAA SWPC, ~4.6 КБ, без ключа, раз в 3 часа)
    static uint32_t nextKpMs = 0;
    if (nextKpMs == 0 || (int32_t)(millis() - nextKpMs) >= 0) {
      float kp = 0.0f, kh[8];
      int kn = 0;
      netTlsLock();
      bool kpOk = weatherFetchKpIndex(kp, kh, kn);
      netTlsUnlock();
      if (kpOk) {
        xSemaphoreTake(g_mux, portMAX_DELAY);
        g_kpCur   = kp;
        g_kpHistN = kn > 8 ? 8 : kn;
        for (int i = 0; i < g_kpHistN; i++) g_kpHist[i] = kh[i];
        g_kpValid = true;
        xSemaphoreGive(g_mux);
        nextKpMs = millis() + 3UL * 3600UL * 1000UL;
      } else {
        nextKpMs = millis() + 15UL * 60UL * 1000UL;
      }
    }

    // 2) Фоновый опрос транспорта (раз в 15 с проверяем, какой остановке пора обновиться)
    if (nextBusMs == 0 || (int32_t)(millis() - nextBusMs) >= 0) {
      nextBusMs = millis() + 15000UL;
      netTlsLock();
      transportPollBackground();
      netTlsUnlock();
    }

    // 3) Фоновый опрос модулей v3 (воздух/УФ, курсы ЦБ/BTC, метео-радар, пинг сети, камеры, PixelHub75E)
    extraBackgroundPoll();

    // 4) Калибровка давления по высоте и координатам (Open-Meteo, по запросу или раз в 6 ч)
    static uint32_t nextPresCalMs = 0;
    if (v4PresTakeFetchReq() || nextPresCalMs == 0 || (int32_t)(millis() - nextPresCalMs) >= 0) {
      netTlsLock();
      v4PresBackgroundFetch();
      netTlsUnlock();
      nextPresCalMs = millis() + 6UL * 3600UL * 1000UL;
    }
  }
}

void netWorkerStart() {
  if (!g_mux) g_mux = xSemaphoreCreateMutex();
  ensureTlsMux();
  g_wxForce = true;
  // Стек 9 КБ во внутренней DRAM (без PSRAM-конфликта с RGB LCD GDMA!)
  BaseType_t ok = xTaskCreatePinnedToCore(netWorkerTask, "net_worker", 9216, nullptr, 1, nullptr, 0);
  g_nwStackInDram = (ok == pdPASS);
  if (ok != pdPASS) {
    ok = xTaskCreatePinnedToCoreWithCaps(
        netWorkerTask, "net_worker", 14336, nullptr, 1, nullptr, 0,
        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  }
  Serial.printf("Фоновая задача погоды/транспорта: %s (%s)\n",
                ok == pdPASS ? "запущена" : "ОШИБКА",
                g_nwStackInDram ? "DRAM стек" : "PSRAM стек");
}

bool netWorkerStackInDram() { return g_nwStackInDram; }

void netWorkerTriggerWeather() {
  g_wxForce = true;
}

bool netWorkerWeatherBusy() {
  return g_wxBusy;
}

bool netWorkerTakeWeather(Weather& outWx, bool& outOk, String& outErr) {
  if (!g_mux) return false;
  if (xSemaphoreTake(g_mux, 0) != pdTRUE) return false;
  if (!g_wxReady) {
    xSemaphoreGive(g_mux);
    return false;
  }
  g_wxReady = false;
  outOk  = g_wxOk;
  outErr = g_wxErr;
  if (outOk) outWx = g_wxResult;
  xSemaphoreGive(g_mux);
  return true;
}

bool netWorkerTakePressureHist(float* out, int maxN, int& outCount) {
  if (!g_mux || !out || maxN <= 0) return false;
  if (xSemaphoreTake(g_mux, 0) != pdTRUE) return false;
  if (!g_pHistReady || g_pHistN <= 0) {
    xSemaphoreGive(g_mux);
    return false;
  }
  int n = g_pHistN < maxN ? g_pHistN : maxN;
  for (int i = 0; i < n; i++) out[i] = g_pHist[i];
  outCount = n;
  g_pHistReady = false;
  xSemaphoreGive(g_mux);
  return true;
}

bool netWorkerGetKp(float& curKp, float* hist8, int& histN) {
  if (!g_mux || !g_kpValid) return false;
  if (xSemaphoreTake(g_mux, pdMS_TO_TICKS(50)) != pdTRUE) return false;
  bool ok = g_kpValid;
  if (ok) {
    curKp = g_kpCur;
    histN = g_kpHistN;
    if (hist8) {
      for (int i = 0; i < histN && i < 8; i++) hist8[i] = g_kpHist[i];
    }
  }
  xSemaphoreGive(g_mux);
  return ok;
}
