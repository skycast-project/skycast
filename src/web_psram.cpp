#include "web_psram.h"
#include <esp_heap_caps.h>
#include <memory>
#include <string.h>

static void sendOwnedPsram(AsyncWebServerRequest* r, int code, const char* contentType,
                           uint8_t* rawBuf, size_t len,
                           const char* extraHeaderName = nullptr, const char* extraHeaderVal = nullptr) {
  if (!r) {
    if (rawBuf) heap_caps_free(rawBuf);
    return;
  }
  if (!rawBuf || len == 0) {
    if (rawBuf) heap_caps_free(rawBuf);
    AsyncWebServerResponse* res = r->beginResponse(code, contentType, "");
    res->addHeader("Cache-Control", "no-store");
    if (extraHeaderName && extraHeaderVal) res->addHeader(extraHeaderName, extraHeaderVal);
    r->send(res);
    return;
  }
  std::shared_ptr<uint8_t> sp(rawBuf, [](uint8_t* p) { heap_caps_free(p); });
  AsyncWebServerResponse* res = r->beginResponse(contentType, len,
    [sp, len](uint8_t* out, size_t maxLen, size_t index) -> size_t {
      if (index >= len) return 0;
      size_t n = len - index;
      if (n > maxLen) n = maxLen;
      memcpy(out, sp.get() + index, n);
      return n;
    });
  if (code != 200) res->setCode(code);
  res->addHeader("Cache-Control", "no-store");
  if (extraHeaderName && extraHeaderVal) res->addHeader(extraHeaderName, extraHeaderVal);
  r->send(res);
}

void webSendStatic(AsyncWebServerRequest* r, const char* contentType,
                   const void* data, size_t len, bool cacheLong) {
  if (!r) return;
  AsyncWebServerResponse* res = r->beginResponse(200, contentType, (const uint8_t*)data, len);
  res->addHeader("Cache-Control", cacheLong ? "public, max-age=86400" : "no-cache");
  r->send(res);
}

void webSendPsram(AsyncWebServerRequest* r, int code, const char* contentType,
                  const char* data, size_t len,
                  const char* extraHeaderName, const char* extraHeaderVal) {
  if (!r) return;
  if (!data || len == 0) {
    sendOwnedPsram(r, code, contentType, nullptr, 0, extraHeaderName, extraHeaderVal);
    return;
  }
  uint8_t* buf = (uint8_t*)heap_caps_malloc(len, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!buf) buf = (uint8_t*)malloc(len);
  if (!buf) {
    r->send(503, "text/plain; charset=utf-8", "OOM");
    return;
  }
  memcpy(buf, data, len);
  sendOwnedPsram(r, code, contentType, buf, len, extraHeaderName, extraHeaderVal);
}

// ---------- PsramHtml ----------
PsramHtml::~PsramHtml() {
  if (_buf) {
    heap_caps_free(_buf);
    _buf = nullptr;
  }
}

PsramHtml::PsramHtml(PsramHtml&& o) noexcept : _buf(o._buf), _len(o._len), _cap(o._cap) {
  o._buf = nullptr;
  o._len = 0;
  o._cap = 0;
}

PsramHtml& PsramHtml::operator=(PsramHtml&& o) noexcept {
  if (this != &o) {
    if (_buf) heap_caps_free(_buf);
    _buf = o._buf; _len = o._len; _cap = o._cap;
    o._buf = nullptr; o._len = 0; o._cap = 0;
  }
  return *this;
}

bool PsramHtml::ensure(size_t extra) {
  if (_len + extra <= _cap) return true;
  size_t need = _len + extra;
  size_t nextCap = _cap ? _cap : 16384;
  while (nextCap < need) nextCap += (nextCap < 32768) ? nextCap : 16384;
  char* nb = (char*)heap_caps_realloc(_buf, nextCap, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!nb) nb = (char*)realloc(_buf, nextCap);
  if (!nb) return false;
  _buf = nb;
  _cap = nextCap;
  return true;
}

bool PsramHtml::reserve(size_t n) {
  if (n <= _cap) return true;
  return ensure(n - _len);
}

void PsramHtml::append(const char* s, size_t n) {
  if (!s || n == 0) return;
  if (!ensure(n)) return;
  memcpy(_buf + _len, s, n);
  _len += n;
}

PsramHtml& PsramHtml::operator+=(const char* s) {
  if (s) append(s, strlen(s));
  return *this;
}

PsramHtml& PsramHtml::operator+=(const __FlashStringHelper* s) {
  if (s) {
    const char* p = reinterpret_cast<const char*>(s);
    append(p, strlen_P(p));
  }
  return *this;
}

PsramHtml& PsramHtml::operator+=(const String& s) {
  append(s.c_str(), s.length());
  return *this;
}

PsramHtml& PsramHtml::operator+=(char c) {
  append(&c, 1);
  return *this;
}

void PsramHtml::send(AsyncWebServerRequest* r, const char* contentType, int code) {
  uint8_t* raw = reinterpret_cast<uint8_t*>(_buf);
  size_t   len = _len;
  _buf = nullptr;
  _len = 0;
  _cap = 0;
  sendOwnedPsram(r, code, contentType, raw, len);
}
