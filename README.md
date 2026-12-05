# SKYCAST — метеостанция на ESP32-S3 (Sunton 7")

[🇬🇧 English](README.en.md) · **🇷🇺 Русский**

[![Release](https://img.shields.io/github/v/release/skycast-project/skycast?style=flat-square&color=blue)](https://github.com/skycast-project/skycast/releases) [![License: MIT](https://img.shields.io/badge/license-MIT-green?style=flat-square)](LICENSE) [![Home Assistant](https://img.shields.io/badge/Home%20Assistant-HACS-41BDF5?style=flat-square)](https://hacs.xyz) [![ESP32-S3](https://img.shields.io/badge/ESP32--S3-Sunton%207%22-red?style=flat-square)](https://github.com/skycast-project/skycast) [![Stars](https://img.shields.io/github/stars/skycast-project/skycast?style=flat-square&color=yellow)](https://github.com/skycast-project/skycast/stargazers)


Прошивка домашней метеостанции с большим экраном 800×480: текущая погода, прогноз, датчики по Wi-Fi, история давления, часы, будильник, Telegram-бот и интеграция с Home Assistant.

![SKYCAST](docs/hero.jpg)

## Скриншоты

| Главный экран | Второй экран |
|---|---|
| ![Главный экран](docs/screenshots/01-main-screen.jpg) | ![Второй экран](docs/screenshots/02-second-screen.jpg) |

| Экран «Дома» | Большие часы |
|---|---|
| ![Экран Дома](docs/screenshots/03-home-screen.jpg) | ![Часы](docs/screenshots/04-clock-floor.jpg) |

Ещё стили часов: [классические](docs/screenshots/05-clock-classic.jpg) и [точечные](docs/screenshots/06-clock-dots.jpg).

Экраны версии 1.4:

| Главный экран | Часы и прогноз |
|---|---|
| ![Главный экран 1.4](docs/screenshots/07-v14-main-weather.jpg) | ![Часы и прогноз](docs/screenshots/08-v14-clock-wx.jpg) |

| Транспорт |
|---|
| ![Транспорт](docs/screenshots/09-v14-transport.jpg) |


## Что умеет

- **Главный экран**: температура с погодного сервиса, влажность/давление, описание,
  прогноз на 5 дней, восход/закат, бегущая строка.
- **Второй экран**: часы, блок «Дом» (показания Wi-Fi датчиков), «Улица» (погода),
  вероятность осадков, история давления с графиком, фаза луны, восход/закат.
- **Экран «Дома»**: три карточки (температура, влажность, давление), источник
  для каждой выбирается отдельно в веб-интерфейсе, график за 3/6/12 часов.
- **Экран часов**: крупные цифры, 7 стилей, погода рядом.
- **Анимированные иконки погоды**: набор кадров в LittleFS (15 иконок × 8 фаз).
- **Фазы луны**: 16 кадров в LittleFS, рисуется крупно на втором экране.
- **Датчики по Wi-Fi**: приём показаний по HTTP от внешних ESP-датчиков,
  выбор «основного» и «домашнего», порог устаревания.
- **Погодные источники**: OpenWeatherMap (по умолчанию), Pirate Weather (по ключу).
- **Веб-интерфейс**: настройки сети, ключей, яркости, часов; страницы интеграций,
  датчиков, Telegram, OTA-обновление прошивки.
- **Home Assistant**: MQTT Discovery — датчики, кнопки «Перезагрузка», «Сменить экран»,
  «Экран Дома», «Большие часы», число яркости.
- **Telegram**: отчёты, команды, инлайн-кнопки.
- **Будильник**: MP3 с SD-карты через I2S (MAX98357).

## Железо

- **Плата**: Sunton ESP32-8048S070 (ESP32-S3 N16R8: 16 МБ flash, 8 МБ PSRAM), экран 7" 800×480, GT911.
- **Дисплей**: RGB-панель, LovyanGFX.
- **Звук**: I2S → MAX98357 → разъём P6, опционально SD-карта для MP3.
- **Датчики**: внешние Wi-Fi датчики; собственный BME280/BMP280 из проекта удалён.

## Сборка

Проект использует **pioarduino** (Arduino core 3.3.7):

```bash
platformio run -e skycast -t upload      # прошивка
platformio run -e skycast -t uploadfs    # файловая система: иконки, луна, логотип
```

Окружения: `skycast` (основное) и `skycasttest` (минимальный тест экрана).

Разметка флеша — `partitions_16MB.csv`: два слота приложения по 6.5 МБ и раздел
данных LittleFS 3.6 МБ.

## Файлы в `data/`

| Файл | Назначение |
|---|---|
| `icons.bin` | анимированные иконки погоды (формат `ICN1`), 15 иконок × 8 кадров |
| `moon.bin` | фазы луны (формат `MOON`), 16 кадров 144×144 |
| `logo.png` | логотип (в прошивку вшит отдельно, файл — исходник) |

## Настройка

1. Прошить прошивку и файловую систему.
2. Подключиться к точке доступа станции при первом запуске (или к той же сети).
3. Открыть веб-интерфейс по адресу из лога: `http://<ip>/`.
4. Задать Wi-Fi, ключ OpenWeatherMap (или Pirate Weather), координаты, часовой пояс.
5. Для Home Assistant — включить MQTT на странице «Интеграции».

Логин веб-настроек — `admin`, пароль задаётся на странице «Интеграции»
(пустой пароль отключает OTA-обновление).

## SKYCAST Sensor (`skycast-sensor/`)

Внешний Wi‑Fi датчик для ESP8266 (Wemos D1 mini, NodeMCU) или ESP32 с BME280 / BMP280 / DS18B20.
Сам находит подключённый датчик и раз в N секунд отправляет показания на станцию (`POST /api/sensor`).

<img src="docs/sensor/wiring.png" width="720" alt="Схема подключения датчика">

Подробное описание, распиновка и формат данных — в [`docs/sensor.md`](docs/sensor.md).

Настройка — через точку доступа **Sensor-Setup** (`http://192.168.4.1`, без пароля): сеть Wi‑Fi,
IP и порт станции, `id` узла, имя датчика `n`, ключ `k`, интервал отправки.

<img src="docs/sensor/portal.png" width="520" alt="Портал настройки датчика">

Сборка и прошивка:

```bash
cd skycast-sensor
pio run -e esp8266 -t upload   # Wemos D1 mini / NodeMCU
pio run -e esp32   -t upload   # ESP32 DevKit
```

После первого включения датчик поднимает точку доступа `Sensor-Setup`; после сохранения настроек
он подключается к Wi‑Fi и появляется на станции в `/settings/sensors` под ключом `<id>/<n>`
(например `ulica/bme76`).

## Транспорт: откуда брать остановки

Станция показывает ближайшие рейсы для 2–3 остановок. Данные отдаёт сервис `bus-service`
в локальной сети (обычно на роутере, `http://192.168.1.1:8080`), который берёт их
с kudikina.ru и официального API Ярославля (`api.yarobl.dtpax.ru`).

Остановки задаются в веб-дашборде, карточка **«Транспорт»** → «Остановка 1/2/3» → «Сохранить»
(хранятся в NVS, применяются сразу). Название берётся с kudikina.ru или Яндекс.Карт, например:

| Название | Остановка |
|---|---|
| `Микрорайон Промышленный` | МКР «Промышленный», station_id 6416 |
| `Р-Фарм` | station_id 11590 |
| `ул. Промышленная` | ул.Промышленная (Ярославль) |

Сервис сам нормализует название (`мкр` → `микрорайон`, `ул` → `улица`, кавычки/знаки убираются)
и ищет совпадение по словам, поэтому небольшие расхождения допустимы. Можно указать и `station_id`.

![Экран транспорта](docs/screenshots/09-v14-transport.jpg)

Другие города — через kudikina.ru: в поле остановки можно вставить ссылку вида
`https://kudikina.ru/dmitr/1_ya_inzhenernaya/` (или `dmitr/1_ya_inzhenernaya`), сервис отдаст
ближайшие рейсы по расписанию (без GPS).

Подробно: [`docs/transport.md`](docs/transport.md) — формат запросов, `POST /api/bus`,
проверка сервиса и что делать, если рейсов нет.

## Home Assistant: два способа

### 1. MQTT Discovery (без установки чего-либо)

Включите MQTT на странице «Интеграции» станции — сущности появятся сами.
Топики: `skycast/<mac>/...`, discovery — `homeassistant/...`.

### 2. HACS-интеграция (локальный HTTP API)

Компонент `custom_components/skycast` опрашивает станцию напрямую по HTTP
(`GET /api/state`), MQTT не нужен.

**Установка через HACS:**

1. HACS → «Интеграции» → ⋮ → **Custom repositories**
2. URL: `https://github.com/skycast-project/skycast`, категория — **Integration**
3. Установить «SKYCAST Weather Station» → перезапустить Home Assistant
4. Настройки → Устройства и службы → **Добавить интеграцию** → «SKYCAST Weather Station»
5. Ввести IP станции (виден внизу её экрана)

**Без HACS:** скопировать папку `custom_components/skycast` в `/config/custom_components/`
и перезапустить HA.

**Управление из Home Assistant:** кнопки «Сменить экран», «Экран Дома», «Большие часы», «Перезагрузка» и регулятор «Яркость экрана» (5–100 %). Команды идут на станцию по `GET /api/cmd?c=<команда>&v=<значение>`.

**Что создаётся:** устройство SKYCAST с датчиками температуры, ощущаемой температуры,
влажности, давления, ветра, направления, облачности, вероятности осадков, состояния,
показаний «Дома», а также отдельные датчики для каждого Wi-Fi датчика (температура и влажность).

**API станции:** `GET http://<ip>/api/state` — JSON с блоками `weather` (текущая погода,
прогноз на 5 дней, вероятность осадков) и `sensors` (основной, домашний и список всех
Wi-Fi датчиков). Можно использовать в своих автоматизациях и скриптах.

## Структура

```
custom_components/skycast/  интеграция Home Assistant (HACS)
src/            исходники станции (экраны, погода, датчики, интеграции)
skycast-sensor/ прошивка беспроводного датчика (ESP8266/ESP32)
data/           файлы LittleFS
hwtest/         отдельный тест экрана
partitions_16MB.csv
platformio.ini
```

## Авторы

- **Andron65**
- **Raven85V**

## Лицензия

MIT — см. [LICENSE](LICENSE). История версий — [CHANGELOG.md](CHANGELOG.md). Можно свободно использовать, изменять и распространять
с указанием авторства. Проект собирается из открытых библиотек (LovyanGFX, ArduinoJson,
ESPAsyncWebServer, PubSubClient, ESP32-audioI2S) — у каждой своя лицензия.

## Документация

- [`docs/tunnel.md`](docs/tunnel.md) — как повторить проект через туннель.
