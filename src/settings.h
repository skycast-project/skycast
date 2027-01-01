#pragma once
#include <Arduino.h>
#include <time.h>
#include <stdlib.h>
#include "config.h"   // значения по умолчанию для первого запуска

// Бегущая строка на экране часов: у каждой строки свои включение, скорость и цвет.
// Индексы: 0 - дата, 1 - погода сейчас, 2 - завтра (место для строк датчиков - увеличить счётчик).
#define CLOCK_LINE_COUNT 3
struct LineCfg { bool en; uint8_t speed; uint32_t rgb; };   // speed 1..10, rgb 0xRRGGBB
static const char* const CLOCK_LINE_NAMES[CLOCK_LINE_COUNT] = {"Дата", "Погода сейчас", "Завтра"};

// Все настройки с дневным и ночным значением. Хранятся во флеш (NVS).
// Будильники по дням недели, индекс = tm_wday (0 = воскресенье ... 6 = суббота),
// как в PixelHub 75.
struct Settings {
  uint8_t  ver = 7;

  // сеть и погода (правятся через веб-интерфейс; из config.h берутся только значения по умолчанию)
  char     wifiSsid[33] = WIFI_SSID;
  char     wifiPass[65] = WIFI_PASS;
  char     owmKey[41]   = OWM_API_KEY;
  uint8_t  wxSrc = 0;            // 0 - OpenWeatherMap, 1 - Pirate Weather, 2 - Роутер, 3 - Open-Meteo (без ключа)
  char     pwKey[41]   = "";    // ключ Pirate Weather
  char     city[32]     = CITY_NAME;
  float    lat = (float)atof(OWM_LAT);
  float    lon = (float)atof(OWM_LON);
  int8_t   tzHours = 3;          // часовой пояс, часы от UTC (без перехода на летнее время)

  // поправки к показаниям комнатного датчика (как в PixelHub 75)
  float    tempOff = 0;       // °C
  float    humOff = 0;        // %
  float    presOffMm = 0;     // мм рт.ст.

  // экран, % (минимум 5, чтобы экран не погас совсем)
  uint8_t  brDay = 80;
  uint8_t  brNight = 15;
  bool     clockAtNight = true;  // ночью показывать экран часов
  LineCfg  line[CLOCK_LINE_COUNT] = {{true, 5, 0xF0F4FA}, {true, 5, 0xFACD5A}, {true, 5, 0x78BEEB}};

  // ночное окно, минуты от полуночи (может переходить через полночь)
  uint16_t nightStart = 23 * 60;
  uint16_t nightEnd   = 7 * 60;

  // громкость 0..21
  uint8_t  volAlarmDay = 15;
  uint8_t  volAlarmNight = 8;
  uint8_t  volChimeDay = 12;
  uint8_t  volChimeNight = 6;

  // озвучивание времени каждый час: днём / ночью
  bool     chimeDay = true;
  bool     chimeNight = false;
  uint8_t  chimeVoice = 0;      // 0 женский, 1 мужской, 2 куранты, 3 каминные часы

  // будильники по дням
  uint8_t  alarmAutoStopMin = 5;                       // через сколько минут сам замолчит
  bool     alarmEn[7]    = {false, false, false, false, false, false, false};
  uint8_t  alarmH[7]     = {7, 7, 7, 7, 7, 7, 7};
  uint8_t  alarmM[7]     = {0, 0, 0, 0, 0, 0, 0};
  uint16_t alarmTrack[7] = {1, 1, 1, 1, 1, 1, 1};      // /alarms/NNN.mp3
};

extern Settings g_set;

// Стиль цифр на экране часов. Хранится отдельным ключом NVS (структура Settings не менялась,
// чтобы заливка новой прошивки не стёрла сохранённые Wi-Fi и остальные настройки).
#define CLOCK_FONT_COUNT 7
// Показываем просто номера стилей: 1 - скруглённый, 2 - LED шестигранный, 3 - тонкий, 4 - блок,
// 5 - точечный, 6 - западный (каллиграфия, clock_western.h), 7 - перекидные карточки (clock_flip.h)
static const char* const CLOCK_FONT_NAMES[CLOCK_FONT_COUNT] = {"Стиль 1", "Стиль 2", "Стиль 3", "Стиль 4", "Стиль 5", "Стиль 6", "Стиль 7"};
extern uint8_t g_clockFont;   // 0..CLOCK_FONT_COUNT-1

// Шрифт декоративного текста (бегущая строка): 0 - встроенный, 1..3 - наборы из clock_marquee.h
#define TEXT_FONT_COUNT 3
static const char* const TEXT_FONT_NAMES[TEXT_FONT_COUNT] = {"Стандартный", "С засечками", "Контурный"};
extern uint8_t g_textFont;

// Цвета экрана часов (0xRRGGBB), у каждого свой ключ NVS.
extern uint32_t g_clockColor;     // цифры часов
extern uint32_t g_dateColor;      // дата (число)
extern uint32_t g_weekdayColor;   // день недели
extern uint32_t g_monthColor;     // месяц
extern uint32_t g_secColor;       // секунды
#define CLOCK_COLOR_DEFAULT 0xF0F4FA
#define DATE_COLOR_DEFAULT  0xF0F4FA
#define WD_COLOR_DEFAULT    0xA8B4C6
#define MONTH_COLOR_DEFAULT 0xFFC400
#define SEC_COLOR_DEFAULT   0xF0F4FA

// Раскладка экрана часов: 0 - дата снизу, 1 - дата сверху, 2 - аналоговые, 3 - отрывной, 4 - Никси ИН-14, 5 - часами словами
#define CLOCK_LAYOUT_COUNT 6
static const char* const CLOCK_LAYOUT_NAMES[CLOCK_LAYOUT_COUNT] = {
  "1 · Дата снизу", "2 · Дата сверху", "3 · Аналоговые", "4 · Отрывной",
  "5 · Никси ИН-14", "6 · Словами"
};
extern uint8_t g_clockLayout;

// Идентификаторы всех экранов (совпадают с enum Mode в main.cpp и битами g_screenMask)
enum ScreenId : uint8_t {
  SCR_MAIN      = 0,  // Погода (5 тем)
  SCR_CLOCK     = 1,  // Большие часы (вкл. Аналоговые, Отрывной, Никси ИН-14, Словами)
  SCR_CLOCK_WX  = 2,  // Часы + прогноз
  SCR_CLOCK_PRO = 3,  // Метеостанция PRO
  SCR_HOME      = 4,  // Микроклимат дома (графики 24 ч)
  SCR_INFO      = 5,  // Сводка (3 колонки)
  SCR_BUS       = 6,  // Транспорт
  SCR_SMART     = 7,  // Умный дом 2.0
  SCR_ROOMS     = 8,  // Все комнаты / Датчики
  SCR_HOURLY    = 9,  // Прогноз 24 ч + Астрономия + Kp
  SCR_CALENDAR  = 10, // Настенный календарь + события
  SCR_ALARMS    = 11, // Будильники и таймер (тач)
  SCR_MEDIA     = 12, // Сейчас играет (Home Assistant)
  SCR_PHOTO     = 13, // Фоторамка с SD-карты
  SCR_NOTES     = 14, // Список дел и заметки (тач)
  SCR_AIR       = 15, // Качество воздуха, УФ и барометр
  SCR_CAM       = 16, // Камера / Домофон (JPEG)
  SCR_LAMP      = 17, // Прикроватный ночник / Лампа
  SCR_NET       = 18, // Монитор дома, сети и батареек
  SCR_RADAR     = 19, // Живой метео-радар осадков
  SCR_PLAN      = 20, // Интерактивный план комнат
  SCR_HABITS    = 21, // Трекер привычек и бытовых дел
  SCR_FINANCE   = 22, // Курсы валют ЦБ РФ и крипто
  SCR_QR        = 23, // Гостевой Wi-Fi (QR-код)
  SCR_DOODLE    = 24, // Записка пальцем на тачскрине
  SCR_FOCUS     = 25, // Фокус / Помодоро + звуки SD
  SCR_SHOP      = 26, // Семейный список покупок (тач + TG)
  SCR_FAMILY    = 27, // Кто дома (семья HA)
  SCR_ENERGY    = 28, // Электричество и счётчики ЖКХ (HA)
  SCR_SCHEDULE  = 29, // Обратный отсчёт, платежи и неделя Пн–Вс
  SCR_CLIMATE   = 30, // Управление климатом / термостатом HA
  SCR_WORLD     = 31, // Мировое время, «Сегодня vs Вчера» и рекорды
  SCR_DIAG      = 32, // Диагностика станции (тач)
  SCR_COUNT     = 33
};
static const char* const SCREEN_NAMES[SCR_COUNT] = {
  "Погода", "Часы", "Часы + погода", "Часы PRO",
  "Дома (графики)", "Сводка", "Транспорт", "Умный дом",
  "Все комнаты", "24 ч и Астро", "Календарь", "Будильники",
  "Сейчас играет", "Фоторамка SD",
  "Дела и заметки", "Воздух и УФ", "Камера / Домофон", "Ночник / Лампа",
  "Монитор дома", "Метео-радар", "План комнат", "Привычки дома",
  "Курсы валют", "Гостевой Wi-Fi", "Записка пальцем", "Помодоро и звуки",
  "Список покупок", "Кто дома", "Энергия и ЖКХ", "Планы и платежи",
  "Климат HA", "Мир и рекорды", "Диагностика"
};
// По умолчанию в карусели включены основные повседневные экраны (нишевые доступны с дашборда/Telegram или галочкой в /settings)
static const uint64_t DEFAULT_SCREEN_MASK =
  0x00003FFFULL | (1ULL << SCR_NOTES) | (1ULL << SCR_AIR) | (1ULL << SCR_RADAR) |
  (1ULL << SCR_PLAN) | (1ULL << SCR_HABITS) | (1ULL << SCR_FINANCE) |
  (1ULL << SCR_SHOP) | (1ULL << SCR_SCHEDULE) | (1ULL << SCR_WORLD) | (1ULL << SCR_DIAG);
extern uint64_t g_screenMask;       // 64-битная маска включённых экранов карусели (SCR_MAIN всегда вкл)
extern uint16_t g_autoCarouselSec;  // автосмена экранов (0 = выкл, 15..600 с)

// Пользовательские события / дни рождения для настенного календаря
#define CAL_EVENT_MAX 8
struct CalEvent {
  uint8_t day   = 0;   // 1..31 (0 = слот пуст)
  uint8_t month = 0;   // 1..12
  char    title[28] = "";
};
extern CalEvent g_calEvents[CAL_EVENT_MAX];

// Плавное изменение яркости при переходе день <-> ночь (хранится отдельным ключом NVS)
extern bool g_smoothNightBr;

// Тема главного экрана погоды: 0 - Классический, 1 - Живое Небо, 2 - Метео-кабина PRO, 3 - Открытка, 4 - Умный дашборд, 5 - iOS StandBy
#define WEATHER_THEME_COUNT 6
static const char* const WEATHER_THEME_NAMES[WEATHER_THEME_COUNT] = {
  "Классический", "Живое Небо", "Метео-кабина PRO", "Открытка", "Умный дашборд", "iOS StandBy"
};
extern uint8_t g_weatherTheme;

// Глобальный стиль оформления остальных экранов:
// 0 - Атмосферное стекло, 1 - Живой фон по погоде, 2 - Тёмная кабина OLED
#define UI_THEME_COUNT 3
static const char* const UI_THEME_NAMES[UI_THEME_COUNT] = {
  "Атмосферное стекло", "Живой фон по погоде", "Тёмная кабина OLED"
};
extern uint8_t g_uiTheme;

// Аппаратная частота RGB PCLK (точные целочисленные делители 240 МГц — без джиттера и мерцания VCOM)
#define LCD_PCLK_COUNT 5
static const uint32_t LCD_PCLK_HZ_TABLE[LCD_PCLK_COUNT] = {
  12000000UL,  // 0: 12.0 МГц (240/20, ~26 Гц — баланс плавности и PSRAM)
  13333333UL,  // 1: 13.3 МГц (240/18, ~29 Гц — плавный)
  15000000UL,  // 2: 15.0 МГц (240/16, ~32.6 Гц — макс. плавность)
  10000000UL,  // 3: 10.0 МГц (240/24, ~21.7 Гц — мягкий)
  8600000UL    // 4: 8.6 МГц (~18.7 Гц — исходная)
};
static const char* const LCD_PCLK_NAMES[LCD_PCLK_COUNT] = {
  "12.0 МГц (~26 Гц, рекомендуемый)",
  "13.3 МГц (~29 Гц, плавный)",
  "15.0 МГц (~32.6 Гц, макс. плавность)",
  "10.0 МГц (~21.7 Гц, мягкий)",
  "8.6 МГц (~18.7 Гц, базовый)"
};
extern uint8_t g_lcdPclkIdx;

// Мощность передатчика Wi-Fi (ниже мощность = меньше просадка 3.3В/5В на Sunton 7")
#define WIFI_TX_COUNT 4
static const char* const WIFI_TX_NAMES[WIFI_TX_COUNT] = {
  "8.5 дБм (мин. пульсации питания)",
  "11 дБм (баланс)",
  "15 дБм (рекомендуемый)",
  "19.5 дБм (максимум)"
};
extern uint8_t g_wifiTxIdx;

// Сетевые настройки: DHCP или статический адрес (задаётся в веб-интерфейсе)
struct NetCfg {
  bool dhcp = true;
  char ip[16]   = "";
  char gw[16]   = "";
  char mask[16] = "255.255.255.0";
  char dns[16]  = "";
};
extern NetCfg g_net;

// Адрес сервиса транспорта (обычно сервис на роутере, но можно любой другой)
struct BusCfg {
  char host[64] = "192.168.1.1";
  uint16_t port = 8080;
  char city[24] = "yar";        // слог города на kudikina.ru (yar - Ярославль)
};
extern BusCfg g_bus;

bool netApplyConfig();   // вызвать до WiFi.begin(): применить статический IP
bool netParseIp(const char* s, uint32_t& out);

void settingsSanitize(Settings& s);   // привести значения к допустимым
void settingsLoad();
void settingsSave();
// Безопасное отложенное сохранение в NVS из веб-обработчиков и фоновых задач (фактическая запись идёт в loop())
void settingsRequestSave();
void settingsFlushIfNeeded();
bool settingsHasPendingSave();

// Ночь ли в данную минуту суток (0..1439) по настройкам
bool isNightMinutes(int minuteOfDay);
// Ночь ли сейчас (если время не синхронизировано - считается днём)
bool nightNow();

// Подсветка
void brightnessInit();
void brightnessSetPercent(int percent);           // немедленно, независимо от времени суток
void brightnessAuto(bool smooth = false);         // по текущему времени: день или ночь (smooth = плавно)
void brightnessTick();                            // вызывать в loop() для плавного перехода яркости
int  brightnessCurrentPercent();                  // текущая фактическая яркость, %
void brightnessSetOff(bool off);                  // полное гашение подсветки (режим «Никого нет дома»)
bool brightnessIsOff();
