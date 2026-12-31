# SKYCAST Universal Wi-Fi Sensor (ESP8266 / ESP32)

Универсальная прошивка беспроводного датчика для метеостанции **SKYCAST** и часов **PixelHub75E**.
Работает **без указания IP-адреса** — станции и часы находятся автоматически по UDP-маячку (`42175`) и mDNS (`skycast.local`, `hub75-clock.local`).

## Поддерживаемые датчики (автоопределение, без внешних библиотек)

| Датчик | Шина | ESP8266 (Wemos D1 mini / NodeMCU) | ESP32 |
|---|---|---|---|
| **BME280 / BMP280** (0x76/0x77) | I2C | SDA = D2 (GPIO 4), SCL = D1 (GPIO 5) | SDA = GPIO 21, SCL = GPIO 22 |
| **AHT20 / AHT10** (0x38) | I2C | SDA = D2 (GPIO 4), SCL = D1 (GPIO 5) | SDA = GPIO 21, SCL = GPIO 22 |
| **DS18B20** | 1-Wire | D5 (GPIO 14) + резистор 4.7 кОм к 3.3V | GPIO 4 + резистор 4.7 кОм к 3.3V |
| **DHT22 / DHT11** | 1-Wire | D6 (GPIO 12) | GPIO 5 |
| **Напряжение АКБ** (опц.) | ADC | A0 через делитель | — |

> Для режима Deep Sleep на ESP8266 соедините **D0 (GPIO 16) ↔ RST** (для прошивки по USB перемычку снимать).

## Настройка (Captive Portal — править код не нужно!)

1. Прошейте плату:
   ```bash
   pio run -e esp8266 -t upload
   # или для ESP32:
   pio run -e esp32 -t upload
   ```
2. При первом запуске датчик создаст Wi-Fi сеть **`SkyCast-Sensor-XXXX`**.
3. Подключитесь к ней и откройте **`http://192.168.4.1/`**.
4. Укажите Wi-Fi, придумайте **ID датчика** (например `balkon`, `ulica`, `komnata`), выберите режим питания (**USB** или **Deep Sleep**) и сохраните.
5. Датчик сам найдёт станцию SKYCAST (и/или часы PixelHub75E) и появится на странице `/settings/sensors`.

Чтобы снова войти в портал настройки из режима Deep Sleep, зажмите кнопку **FLASH / BOOT (GPIO 0)** при подаче питания.
