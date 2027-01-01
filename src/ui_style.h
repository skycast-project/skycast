#pragma once
#include <Arduino.h>
#include <LovyanGFX.hpp>
#include <time.h>

// ============================================================================
// SKYCAST v4.1 — Единый движок визуального оформления всех 33 экранов
// Поддерживает 3 глобальных стиля (g_uiTheme):
//   0 — «Атмосферное стекло» (глубокий градиент + мягкое свечение + стеклянные карточки)
//   1 — «Живой фон по погоде» (динамический градиент неба по текущей погоде/времени + стекло)
//   2 — «Тёмная кабина OLED»  (строгий тёмный фон с приборной сеткой + контрастные карточки)
// ============================================================================

#define ST_RGB16(r, g, b) ((uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3)))

// Базовая палитра акцентов (единая для всех экранов)
static const uint16_t ST_TEXT  = ST_RGB16(248, 250, 252);
static const uint16_t ST_SUB   = ST_RGB16(214, 224, 238);
static const uint16_t ST_DIM   = ST_RGB16(148, 163, 184);
static const uint16_t ST_MUTE  = ST_RGB16(96, 112, 136);
static const uint16_t ST_LINE  = ST_RGB16(36, 48, 68);
static const uint16_t ST_CYAN  = ST_RGB16(56, 189, 248);
static const uint16_t ST_COLD  = ST_RGB16(125, 211, 252);
static const uint16_t ST_GOLD  = ST_RGB16(251, 191, 36);
static const uint16_t ST_OK    = ST_RGB16(52, 211, 153);
static const uint16_t ST_ERR   = ST_RGB16(248, 113, 113);
static const uint16_t ST_ORG   = ST_RGB16(249, 115, 22);
static const uint16_t ST_PURP  = ST_RGB16(168, 85, 247);

// Сообщить движку текущую иконку погоды ("01d", "01n", "10d", "13d"...) для темы «Живой фон по погоде»
void uiStyleSetWeatherIcon(const char* code);

// Компактная сигнатура состояния темы (g_uiTheme + погода + Красный ночной фильтр)
// Включается в сигнатуру перерисовки экранов, чтобы они мгновенно обновлялись при смене темы
uint32_t uiStyleSig();

// Основной фоновый цвет для экранов с градиентом/стеклом или OLED
uint16_t uiStyleBgBaseCol();

// Заливка фона 800×480 в соответствии с g_uiTheme (0 = Стекло, 1 = Погода, 2 = OLED)
void uiStyleBg(LGFX_Sprite& spr, uint16_t glowAcc = 0);

// Единая современная карточка (стекло с верхним бликом в темах 0/1 или чёткая OLED-карточка в теме 2)
// borderAcc = 0 -> нейтральная рамка; tintFill = 0 -> стандартная тёмно-стеклянная заливка
void uiStyleCard(LGFX_Sprite& spr, int x, int y, int w, int h, int r = 16,
                 uint16_t borderAcc = 0, uint16_t tintFill = 0);

// Кнопка / пилюля в едином стиле
void uiStyleBtn(LGFX_Sprite& spr, int x, int y, int w, int h, int r = 12,
                bool active = false, uint16_t acc = ST_CYAN);

// Единая шапка служебного экрана (заголовок + цветная акцентная метка + время + кнопка «< назад»)
void uiStyleHeader(LGFX_Sprite& spr, const char* title, const char* rightBtn = "< назад",
                   uint16_t acc = ST_CYAN);

// Богатая многослойная векторная иконка погоды (прозрачный фон, без чёрных квадратов)
void uiStyleDrawWxIcon(LGFX_Sprite& spr, const char* code, int cx, int cy, int size);

// Сплошная плавная 72-сегментная дуга Солнца с сияющим диском и временем восхода/заката
void uiStyleDrawSunArc(LGFX_Sprite& spr, int x, int y, int w, int h, time_t sr, time_t ss);

// Бейдж источника улицы: «● ДАТЧИК» (изумрудное стекло) vs «☁ ИНТЕРНЕТ» (нейтральное стекло)
int uiStyleDrawSourceBadge(LGFX_Sprite& spr, int x, int y, bool fromSensor, const char* label);

// Прозрачная отрисовка диска Луны из moon.bin поверх градиента/карточки с мягким ореолом
void uiStyleDrawMoon(LGFX_Sprite& spr, const uint16_t* src, int srcW, int srcH,
                     int dx, int dy, int sz, bool withHalo = true);

// Крупная стильная перекидная карточка для 2 цифр ("23", "54") с линией сгиба и петлями
void uiStyleDrawFlipCard(LGFX_Sprite& spr, int x, int y, int w, int h, const char* twoDigits);

// Живая капсула событий Dynamic Island (таймер, автобус <=5 мин, голосовой брифинг, стикер TG)
// Возвращает true, если прямо сейчас есть активное событие и капсула отрисована.
bool uiStyleDrawDynamicIsland(LGFX_Sprite& spr, bool compactHeader = false);
