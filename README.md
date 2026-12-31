# SKYCAST — метеостанция и умный экран на ESP32-S3 (Sunton 7")

[🇬🇧 English](README.en.md) · **🇷🇺 Русский**

[![Release](https://img.shields.io/github/v/release/skycast-project/skycast?style=flat-square&color=blue)](https://github.com/skycast-project/skycast/releases) [![License: MIT](https://img.shields.io/badge/license-MIT-green?style=flat-square)](LICENSE) [![Home Assistant](https://img.shields.io/badge/Home%20Assistant-HACS-41BDF5?style=flat-square)](https://hacs.xyz) [![ESP32-S3](https://img.shields.io/badge/ESP32--S3-Sunton%207%22-red?style=flat-square)](https://github.com/skycast-project/skycast) [![Stars](https://img.shields.io/github/stars/skycast-project/skycast?style=flat-square&color=yellow)](https://github.com/skycast-project/skycast/stargazers)

**SKYCAST v4.1.0** — прошивка домашней метеостанции и сенсорного информационного табло **800×480** на Sunton ESP32-8048S070: **33 экрана**, **5 тем главного экрана погоды**, **3 глобальных стиля оформления**, 6 раскладок часов (включая аналоговые, отрывной календарь, лампы «Никси ИН-14» и часы словами), Wi-Fi датчики без IP, барограф, геомагнитный индекс Kp, автокорректировка давления по высоте, транспорт онлайн, Умный дом (Home Assistant MQTT + HACS), Telegram-бот и защищённые OTA-обновления.

![SKYCAST Живое Небо](docs/screenshots/01-weather-live-sky.png)

## Скриншоты v4.1.0

### 5 тем главного экрана погоды

| Живое Небо (дуга Солнца, компас, 5 дней) | Классический OLED (сглаженный SF68 + анимация) |
|---|---|
| ![Живое Небо](docs/screenshots/01-weather-live-sky.png) | ![Классический](docs/screenshots/02-weather-classic.png) |

| Метеостанция PRO (график 24ч) | Погодная открытка | Умный дашборд (погода + HA + дела) |
|---|---|---|
| ![PRO](docs/screenshots/03-weather-pro.png) | ![Открытка](docs/screenshots/04-weather-postcard.png) | ![Умный дашборд](docs/screenshots/05-weather-smart-dash.png) |

### Часы, Сводка и единый стиль «Атмосферное стекло»

| Сводка (часы, Дом, Улица, барограф, Луна) | Часы PRO |
|---|---|
| ![Сводка](docs/screenshots/06-info-glass.png) | ![Часы PRO](docs/screenshots/07-clock-pro.png) |

| Аналоговые часы | Ламповые часы «Никси ИН-14» |
|---|---|
| ![Аналоговые](docs/screenshots/08-clock-analog.png) | ![Никси](docs/screenshots/09-clock-nixie.png) |

### Дом, Умный дом, Календарь, Транспорт и Настройки на станции

| Экран «Дома» (графики 3/6/12/24 ч) | Умный дом (MQTT-плитки + таймер) |
|---|---|
| ![Дома](docs/screenshots/10-home-charts.png) | ![Умный дом](docs/screenshots/11-smart-home.png) |

| Настенный календарь | Транспорт онлайн | Меню настроек на экране |
|---|---|---|
| ![Календарь](docs/screenshots/12-calendar.png) | ![Транспорт](docs/screenshots/13-transport.png) | ![Настройки](docs/screenshots/14-settings-menu.png) |

## Что умеет SKYCAST v4.1.0

- **33 интерактивных экрана** со свайпами влево/вправо, верхней шторкой быстрого доступа и настраиваемой каруселью по расписанию (Утро / День / Ночь):
  - *Основные*: **Погода** (5 тем), **Большие часы** (6 раскладок), **Часы + погода**, **Часы PRO**, **Дома** (графики 24 ч в LittleFS), **Сводка**, **Транспорт**, **Умный дом** (6 тач-плиток MQTT + кухонный таймер), **Комнаты**, **24ч + Астро**, **Календарь**, **Будильники**, **Медиа**, **Фоторамка**.
  - *Модули v3/v4*: **Дела и заметки**, **Воздух / CO₂ / УФ**, **IP-камера**, **Ночник**, **Сеть и батареи**, **Радар осадков**, **План комнат**, **Привычки**, **Валюты и крипто**, **QR Wi-Fi**, **Записка от руки**, **Помодоро**, **Список покупок**, **Кто дома**, **Энергия и счётчики ЖКХ**, **Планы и регулярные платежи**, **Климат HA**, **Мир и рекорды**, **Диагностика**.
- **3 глобальные темы для всех экранов** (*Настройки → Экран и вид* или веб-дашборд):
  - **«Атмосферное стекло»** — глубокий градиент, мягкое свечение, стеклянные карточки.
  - **«Живой фон по погоде»** — фон всех экранов подстраивается под текущее небо.
  - **«Тёмная кабина OLED»** — контрастный тёмный фон с приборной сеткой.
- **Антимерцание RGB LCD**: дифференциальная отрисовка из PSRAM (`gfxPushSpriteDiff`), выбор частоты `PCLK` (12 / 14 / 16 МГц), мощности Wi-Fi TX и максимальный приоритет GDMA.
- **Погода и астрономия**: Open-Meteo (бесплатно, без ключа + авторезерв), OpenWeatherMap, Pirate Weather, локальный роутер; сплошная дуга Солнца с резервным астрономическим расчётом, 16 фаз Луны, геомагнитный индекс Kp (NOAA), совет по одежде и **автокорректировка давления по высоте (Open-Meteo Elevation) и координатам**.
- **Ночной комфорт**: плавная яркость день ↔ ночь, режим **«Не беспокоить» (DND)**, **Красный ночной фильтр** («режим кабины»), **Защита от детей** (блокировка тача с PIN), режим **«Никого нет»** (гашение экрана).
- **Датчики по Wi-Fi без IP**: автопоиск по UDP (`42175`) и mDNS (`skycast.local`), универсальная прошивка `skycast-sensor/` (ESP8266/ESP32: BME280/BMP280/AHT20/DS18B20/DHT), заряд батареи, выбор уличного/домашнего датчика.
- **Быстрый веб-интерфейс в PSRAM**: адаптивный дашборд с удалённым просмотром экрана и тачскрином (`/api/screenshot`, `/api/touch`), менеджер SD-карты (`/sd`), живой журнал (`/logs`), OTA-обновление с автооткатом (`/update`) и полный 1-клик JSON-бэкап.
- **Telegram-бот**: сводки, графики, команды (`/status`, `/weather`, `/bus`, `/screen`, `/say`, `/timer`, `/buy`, `/todo`, `/note`, `/alerts`), семейный стикер с кнопкой «Прочитано» и еженедельный авто-бэкап.
- **Будильник и озвучка времени**: MP3 с microSD через I2S (`MAX98357`), кнопка Snooze («Отложить 5/10 мин»), утренний голосовой брифинг.

## Железо

- **Плата**: Sunton ESP32-8048S070 (ESP32-S3 N16R8: 16 МБ Flash, 8 МБ OPI PSRAM), дисплей 7" 800×480 RGB, тачскрин GT911.
- **Звук**: I2S → MAX98357 → разъём P6, microSD (FAT32) для мелодий, озвучки и фоторамки.
- **Датчики**: внешние беспроводные Wi-Fi датчики (`skycast-sensor/` или MQTT из Home Assistant).

## Готовые бинарники и прошивка

В разделе **[Releases](https://github.com/skycast-project/skycast/releases)** доступны готовые файлы:
- **`skycast-4.1.0-ota.bin`** — обновление уже работающей станции по Wi-Fi через `/update` (все настройки и LittleFS сохраняются).
- **`skycast-4.1.0-full.bin`** — **полный образ 16 МБ для чистой платы** (bootloader + таблица разделов + `boot_app0` + прошивка `v4.1.0` + LittleFS с иконками и Луной), прошивается с адреса **`0x0`**:
- **`skycast-sensor-esp8266-0x0.bin`** — прошивка универсального **Wi-Fi датчика по ID (без IP)** для ESP8266 (Wemos D1 mini / NodeMCU), писать на `0x0`.
- **`skycast-sensor-esp32-0x0.bin`** / **`skycast-sensor-esp32-ota.bin`** — полный образ (`0x0`) и OTA-прошивка **Wi-Fi датчика по ID (без IP)** для ESP32.

```bash
esptool --chip esp32s3 --baud 921600 write-flash 0x0 skycast-4.1.0-full.bin
```

### Сборка из исходников

Проект собирается на **pioarduino** (Arduino core 3.3.7, `C++20`):

```bash
pio run -e skycast -t upload      # прошивка
pio run -e skycast -t uploadfs    # файловая система: icons.bin, moon.bin, logo.png
```

Разметка флеша — [partitions_16MB.csv](partitions_16MB.csv): два OTA-слота приложения по `6.25 МБ` (`app0` / `app1`) и раздел LittleFS `3.44 МБ`.

## Интеграция Home Assistant (HACS + MQTT)

### Вариант 1 — HACS-интеграция (`custom_components/skycast`, v4.1.0)

Опрашивает станцию по локальному HTTP API (`/api/state`, `/api/cmd`) с поддержкой Basic/Digest-авторизации и без пароля.

**Установка через HACS:**
1. HACS → **Интеграции** → `⋮` → **Пользовательские репозитории (Custom repositories)**
2. URL: `https://github.com/skycast-project/skycast`, категория: **Интеграция (Integration)**
3. Установите **«SKYCAST Weather Station»** и перезапустите Home Assistant.
4. **Настройки → Устройства и службы → Добавить интеграцию → SKYCAST Weather Station**.
5. Укажите IP станции (или `skycast.local`) и логин/пароль (если заданы в веб-интерфейсе).

**Возможности интеграции v4.1.0:**
- **Датчики (`sensor`)**: температура, ощущается, влажность, давление (`mmHg`), ветер и порывы, направление, облачность, осадки, состояние, **восход/закат (`timestamp`)**, **геомагнитный индекс Kp**, совет по одежде, 5-дневный прогноз (макс/мин/осадки), показания «Дома», все Wi-Fi датчики (T / H / батарея), транспорт онлайн, AQI / CO₂ / USD / BTC, активный экран, источник погоды, Wi-Fi RSSI и диагностика прошивки.
- **Списки выбора (`select`)**: переключение любого из **33 экранов**, выбор **5 тем погоды**, **3 глобальных тем оформления** и **6 раскладок часов**.
- **Переключатели (`switch`)**: **Никого нет** (экран выкл.), **Не беспокоить (DND)**, **Красный ночной фильтр**, **Защита от детей**.
- **Кнопки (`button`)**: смена экрана, быстрые экраны, обновление погоды, утренний брифинг, быстрая шторка, калибровка давления по высоте, кухонный таймер (`5/10/15 мин` и стоп), бэкап в Telegram, перезагрузка.
- **Яркость (`number`)**: живой ползунок `5–100%`, синхронизированный со станцией.
- **Сервисы HA**: `skycast.send_command`, `skycast.start_timer`, `skycast.add_shopping`, `skycast.add_todo`, `skycast.set_pinned_note`.

### Вариант 2 — MQTT Discovery

Включите MQTT на странице `/settings/integrations` станции — все датчики и команды автоматически появятся в Home Assistant (`homeassistant/...`, топики `skycast/<mac>/...`, тревоги `<base>/cmd/alert`).

## SKYCAST Sensor (`skycast-sensor/`)

Универсальная прошивка беспроводного датчика для ESP8266 и ESP32 без внешних библиотек: автоопределение BME280 / BMP280 / AHT20 / DS18B20 / DHT22, Captive Portal `SkyCast-Sensor-XXXX` и автопоиск станции по UDP `42175` / mDNS. Подробнее: [docs/sensor.md](docs/sensor.md).

## Структура репозитория

```text
custom_components/skycast/  HACS-интеграция Home Assistant (v4.1.0)
src/                        исходники прошивки SKYCAST (ESP32-S3)
data/                       ресурсы LittleFS (icons.bin, moon.bin, logo.png)
skycast-sensor/             прошивка Wi-Fi датчика (ESP8266/ESP32)
docs/                       документация и свежие скриншоты v4.1.0
hwtest/                     тест дисплея
partitions_16MB.csv         разметка 16 МБ Flash (2×OTA + LittleFS)
platformio.ini              конфигурация сборки PlatformIO
```

## Авторы и лицензия

- **Andron65**, **Raven85V**
- Лицензия: **MIT** ([LICENSE](LICENSE)). История изменений: [CHANGELOG.md](CHANGELOG.md).
