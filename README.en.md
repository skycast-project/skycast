# SKYCAST — ESP32-S3 Weather Station & Smart Display (Sunton 7")

[🇷🇺 Русский](README.md) · **🇬🇧 English**

[![Release](https://img.shields.io/github/v/release/skycast-project/skycast?style=flat-square&color=blue)](https://github.com/skycast-project/skycast/releases) [![License: MIT](https://img.shields.io/badge/license-MIT-green?style=flat-square)](LICENSE) [![Home Assistant](https://img.shields.io/badge/Home%20Assistant-HACS-41BDF5?style=flat-square)](https://hacs.xyz) [![ESP32-S3](https://img.shields.io/badge/ESP32--S3-Sunton%207%22-red?style=flat-square)](https://github.com/skycast-project/skycast)

**SKYCAST v4.1.0** is an open-source smart weather station & home dashboard firmware for the **Sunton ESP32-8048S070** (7" 800×480 RGB touch display, ESP32-S3 N16R8): **33 screens**, **5 weather themes**, **3 unified global UI themes**, 6 clock layouts (including Analog, Tear-Off Calendar, IN-14 Nixie Tubes, and Word Clock), zero-IP Wi-Fi sensors, barograph, NOAA Kp geomagnetic index, elevation-based pressure calibration, Home Assistant integration (HACS + MQTT), Telegram bot, and PSRAM-streamed web UI.

![SKYCAST Live Sky](docs/screenshots/01-weather-live-sky.png)

## Screenshots (v4.1.0)

| Live Sky (Sun Arc, Wind Compass, 5-Day) | Classic OLED (Smooth SF68 + Animated Icons) |
|---|---|
| ![Live Sky](docs/screenshots/01-weather-live-sky.png) | ![Classic](docs/screenshots/02-weather-classic.png) |

| Weather PRO (24h Chart) | Weather Postcard | Smart Dashboard |
|---|---|---|
| ![PRO](docs/screenshots/03-weather-pro.png) | ![Postcard](docs/screenshots/04-weather-postcard.png) | ![Smart Dash](docs/screenshots/05-weather-smart-dash.png) |

| Summary (Atmospheric Glass) | Clock PRO | Analog Clock | Nixie IN-14 |
|---|---|---|---|
| ![Summary](docs/screenshots/06-info-glass.png) | ![Clock PRO](docs/screenshots/07-clock-pro.png) | ![Analog](docs/screenshots/08-clock-analog.png) | ![Nixie](docs/screenshots/09-clock-nixie.png) |

| Home Microclimate (24h) | Smart Home & Timer | Calendar | Settings Menu |
|---|---|---|---|
| ![Home](docs/screenshots/10-home-charts.png) | ![Smart Home](docs/screenshots/11-smart-home.png) | ![Calendar](docs/screenshots/12-calendar.png) | ![Settings](docs/screenshots/14-settings-menu.png) |

## Key Features

- **33 touch screens** with swipe navigation, Quick Settings drawer, and Morning/Day/Night auto-carousel schedules.
- **3 unified global UI themes**: *Atmospheric Glass*, *Dynamic Weather Backdrop*, and *Dark OLED Cockpit*.
- **Zero-flicker RGB rendering**: PSRAM sprites + differential flush (`gfxPushSpriteDiff`), configurable RGB PCLK & Wi-Fi TX power.
- **Weather & Astronomy**: direct Open-Meteo (free, no key + automatic fallback), OpenWeatherMap, Pirate Weather, local router proxy; solid solar trajectory arc with astronomical fallback, 16 moon phases, NOAA Kp index, clothing advice, and Open-Meteo elevation/sea-level pressure calibration.
- **Night & Family modes**: smooth day↔night brightness, DND quiet hours, Red Night Filter, Child Lock (PIN), Away mode, family sticky notes from Telegram, shopping list, tasks, bills, world clock, and climate control.
- **PSRAM-streamed Web UI**: live remote screen + touch (`/api/screenshot`, `/api/touch`), SD file manager, live event log, OTA updates with auto-rollback, and 1-click JSON backup/restore.

## Prebuilt Binaries & Flashing

Download from **[Releases](https://github.com/skycast-project/skycast/releases)**:
- **`skycast-4.1.0-ota.bin`** — upload via `/update` on an existing station (keeps settings & LittleFS).
- **`skycast-4.1.0-full.bin`** — **full 16 MB flash image for a blank board** (bootloader + partitions + `boot_app0` + app + LittleFS `icons.bin`/`moon.bin`), flash at `0x0`.
- **`skycast-sensor-esp8266-0x0.bin`** — zero-IP **ID-based Wi-Fi sensor** firmware for ESP8266 (flash at `0x0`).
- **`skycast-sensor-esp32-0x0.bin`** / **`skycast-sensor-esp32-ota.bin`** — full (`0x0`) and OTA **ID-based Wi-Fi sensor** firmware for ESP32.

```bash
esptool --chip esp32s3 --baud 921600 write-flash 0x0 skycast-4.1.0-full.bin
```

## Home Assistant Integration (HACS v4.1.0)

Install via **HACS → Integrations → Custom repositories** (`https://github.com/skycast-project/skycast`, category `Integration`), then add **SKYCAST Weather Station** in Home Assistant Settings.

- **Sensors**: outdoor & indoor climate, 5-day forecast, sunrise/sunset timestamps, Kp index, advice, Wi-Fi sensors (+ battery), public transit, AQI/CO₂/finance, active screen, Wi-Fi RSSI, and firmware diagnostics.
- **Selects**: all **33 screens**, **5 weather themes**, **3 UI themes**, and **6 clock layouts**.
- **Switches**: Away mode, DND, Red Night Filter, Child Lock.
- **Buttons & Number**: live brightness slider (`5–100%`), quick actions, pressure calibration, kitchen timers (`5/10/15m` & stop), Telegram backup, reboot.
- **Services**: `skycast.send_command`, `skycast.start_timer`, `skycast.add_shopping`, `skycast.add_todo`, `skycast.set_pinned_note`.

## License

MIT — see [LICENSE](LICENSE). Changelog: [CHANGELOG.md](CHANGELOG.md).
