#include "ui_anim.h"
#include "lgfx_crowpanel.h"
#include <LittleFS.h>

#define ANIM_MAX 32
struct AnimEntry { char name[16]; uint16_t frames; uint32_t off; };

static uint16_t* g_buf = nullptr;      // весь файл в PSRAM
static uint32_t  g_len = 0;
static AnimEntry g_e[ANIM_MAX];
static int       g_n = 0;
static uint16_t  g_w = 0, g_h = 0;

bool uiAnimReady() { return g_n > 0 && g_buf != nullptr; }

int uiAnimW() { return g_w; }
int uiAnimH() { return g_h; }

bool uiAnimInit() {
  if (!LittleFS.begin(true)) { Serial.println("LittleFS: не смонтировалась"); return false; }
  File f = LittleFS.open("/icons.bin", "r");
  if (!f) { Serial.println("icons.bin нет - работаем на встроенных иконках"); return false; }
  g_len = f.size();
  g_buf = (uint16_t*)heap_caps_malloc(g_len, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!g_buf) { Serial.println("icons.bin: нет памяти в PSRAM"); f.close(); return false; }
  const size_t rd = f.read((uint8_t*)g_buf, g_len);
  f.close();
  if (rd != g_len) { free(g_buf); g_buf = nullptr; return false; }

  const uint8_t* p = (const uint8_t*)g_buf;
  if (memcmp(p, "ICN1", 4) != 0) { Serial.println("icons.bin: плохой заголовок"); return false; }
  const uint16_t cnt = *(const uint16_t*)(p + 4);
  g_w = *(const uint16_t*)(p + 6);
  g_h = *(const uint16_t*)(p + 8);
  uint32_t off = 10;
  g_n = 0;
  for (int i = 0; i < cnt && g_n < ANIM_MAX; i++) {
    AnimEntry& e = g_e[g_n];
    memcpy(e.name, p + off, 16); e.name[15] = 0;
    e.frames = *(const uint16_t*)(p + off + 16);
    e.off = off + 18;
    off = e.off + (uint32_t)e.frames * g_w * g_h * 2;
    if (off > g_len) break;
    g_n++;
  }
  // Предварительно меняем порядок байт RGB565 ОДИН раз при загрузке под формат RGB565_2Byte
  // видеобуфера Panel_RGB — в рантайме анимация работает без setSwapBytes и без буфера в PSRAM!
  for (int i = 0; i < g_n; i++) {
    uint16_t* px = (uint16_t*)((uint8_t*)g_buf + g_e[i].off);
    const uint32_t totalPx = (uint32_t)g_e[i].frames * g_w * g_h;
    for (uint32_t k = 0; k < totalPx; k++) {
      uint16_t v = px[k];
      px[k] = (uint16_t)((v >> 8) | (v << 8));
    }
  }
  Serial.printf("icons.bin: %d icons, %dx%d, %u KB (pre-swapped)\n", g_n, g_w, g_h, (unsigned)(g_len / 1024));
  return g_n > 0;
}

int uiAnimFrames(const char* name) {
  if (!g_buf || !name) return 0;
  for (int i = 0; i < g_n; i++) if (strcmp(g_e[i].name, name) == 0) return g_e[i].frames;
  return 0;
}

const uint16_t* uiAnimFrame(const char* name, int idx) {
  if (!g_buf || !name) return nullptr;
  for (int i = 0; i < g_n; i++) {
    if (strcmp(g_e[i].name, name) != 0) continue;
    if (idx < 0 || idx >= g_e[i].frames) return nullptr;
    const uint32_t o = g_e[i].off + (uint32_t)idx * g_w * g_h * 2;
    return (const uint16_t*)((const uint8_t*)g_buf + o);
  }
  return nullptr;
}

void uiAnimDrawFrame(const char* name, int frameIdx, int x, int y, int w, int h) {
  const int n = uiAnimFrames(name);
  if (n <= 0 || w <= 0 || h <= 0) return;
  int f = frameIdx % n;
  if (f < 0) f += n;
  const uint16_t* fr = uiAnimFrame(name, f);
  if (!fr) return;
  const int fw = g_w, fh = g_h;
  if (fw <= 0 || fh <= 0) return;

  // Быстрый и полностью безмерцательный вывод:
  // 1) Никакого PSRAM->PSRAM копирования и никакого промежуточного буфера масштабирования в PSRAM
  //    — каждая строка идёт через маленький буфер в быстрой внутренней SRAM на стеке.
  // 2) Пропускаем все неизменившиеся строки и пиксели (между кадрами меняется только 2–17% иконки!).
  // 3) Делаем cache writeback ТОЛЬКО на узкий изменившийся отрезок [x0..x1] текущей строки (128–256 Б
  //    вместо 147 КБ за один блокирующий вызов esp_cache_msync), никогда не затрагивая часы на тех же строках!
  uint16_t* fb = (uint16_t*)gfx._bus.getDMABuffer(0);
  if (fb && gfx.getRotation() == 0 && w <= 256 && fw <= 256 &&
      x >= 0 && y >= 0 && x + w <= 800 && y + h <= 480) {
    uint16_t rowBuf[256];
    uint16_t srcLine[256];
    uint16_t srcX[256];
    const bool scaled = (w != fw || h != fh);
    if (scaled) {
      for (int dx = 0; dx < w; dx++) srcX[dx] = (uint16_t)(dx * fw / w);
    }
    int lastSy = -1;
    int changedRows = 0;

    for (int dy = 0; dy < h; dy++) {
      const int sy = scaled ? (dy * fh / h) : dy;
      const uint16_t* dstSrc = rowBuf;
      if (!scaled) {
        memcpy(rowBuf, fr + sy * fw, (size_t)w * 2U);
      } else {
        if (sy != lastSy) {
          lastSy = sy;
          memcpy(srcLine, fr + sy * fw, (size_t)fw * 2U);
        }
        for (int dx = 0; dx < w; dx++) rowBuf[dx] = srcLine[srcX[dx]];
      }

      uint16_t* fbRow = fb + (size_t)(y + dy) * 800U + (size_t)x;
      int x0 = 0;
      while (x0 < w && fbRow[x0] == dstSrc[x0]) x0++;
      if (x0 >= w) continue;  // вся строка идентична — ноль записей и ноль cache writeback!
      int x1 = w - 1;
      while (x1 > x0 && fbRow[x1] == dstSrc[x1]) x1--;

      const uint32_t spanBytes = (uint32_t)(x1 - x0 + 1) * 2U;
      memcpy(fbRow + x0, dstSrc + x0, spanBytes);
      gfxFlushFbSpan(fbRow + x0, spanBytes);
      if ((++changedRows & 3) == 0) {
        esp_rom_delay_us(50);  // короткое окно для RGB LCD GDMA, чтобы FIFO никогда не опустошался
      }
    }
    return;
  }

  // Резервный путь (если экран повёрнут или нестандартный размер) — кадры уже в формате swap565
  bool oldSwap = gfx.getSwapBytes();
  gfx.setSwapBytes(false);
  if (w == fw && h == fh) {
    gfx.pushImage(x, y, w, h, fr);
  } else if (w <= 256 && fw <= 256) {
    uint16_t rowBuf[256];
    uint16_t srcLine[256];
    int lastSy = -1;
    gfx.startWrite();
    for (int dy = 0; dy < h; dy++) {
      const int sy = dy * fh / h;
      if (sy != lastSy) { lastSy = sy; memcpy(srcLine, fr + sy * fw, (size_t)fw * 2U); }
      for (int dx = 0; dx < w; dx++) rowBuf[dx] = srcLine[dx * fw / w];
      gfx.pushImage(x, y + dy, w, 1, rowBuf);
    }
    gfx.endWrite();
  }
  gfx.setSwapBytes(oldSwap);
}

void uiAnimDraw(const char* name, int x, int y, int w, int h) {
  const int n = uiAnimFrames(name);
  if (n <= 0) return;
  const int f = (int)((millis() / 200UL) % (uint32_t)n);
  uiAnimDrawFrame(name, f, x, y, w, h);
}
