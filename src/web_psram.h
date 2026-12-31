#pragma once
#include <Arduino.h>
#include <ESPAsyncWebServer.h>

// Статические ресурсы из Flash (HTML / CSS / PNG / JPG):
// 0 байт копии в DRAM + AsyncProgmemResponse (AsyncAbstractResponse), без бага дублирования чанков в AsyncBasicResponse.
void webSendStatic(AsyncWebServerRequest* r, const char* contentType,
                   const void* data, size_t len, bool cacheLong = true);

// Динамические HTML / JSON ответы через PSRAM-буфер + AsyncCallbackResponse (AsyncAbstractResponse):
// Освобождают DRAM мгновенно и гарантируют побайтовую целостность при параллельных запросах браузера.
void webSendPsram(AsyncWebServerRequest* r, int code, const char* contentType,
                  const char* data, size_t len,
                  const char* extraHeaderName = nullptr, const char* extraHeaderVal = nullptr);

inline void webSendPsram(AsyncWebServerRequest* r, int code, const char* contentType,
                         const String& body,
                         const char* extraHeaderName = nullptr, const char* extraHeaderVal = nullptr) {
  webSendPsram(r, code, contentType, body.c_str(), body.length(), extraHeaderName, extraHeaderVal);
}

// Сборщик больших HTML-страниц прямо в 8 МБ PSRAM (0 байт в DRAM) с zero-copy отдачей.
class PsramHtml {
public:
  PsramHtml() = default;
  ~PsramHtml();
  PsramHtml(const PsramHtml&) = delete;
  PsramHtml& operator=(const PsramHtml&) = delete;
  PsramHtml(PsramHtml&& o) noexcept;
  PsramHtml& operator=(PsramHtml&& o) noexcept;

  bool reserve(size_t n);
  void append(const char* s, size_t n);
  PsramHtml& operator+=(const char* s);
  PsramHtml& operator+=(const __FlashStringHelper* s);
  PsramHtml& operator+=(const String& s);
  PsramHtml& operator+=(char c);
  size_t length() const { return _len; }
  void send(AsyncWebServerRequest* r, const char* contentType = "text/html; charset=utf-8", int code = 200);

private:
  char*  _buf = nullptr;
  size_t _len = 0;
  size_t _cap = 0;
  bool ensure(size_t extra);
};
