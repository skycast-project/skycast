"""Константы интеграции SKYCAST v4.1.0."""
from __future__ import annotations

DOMAIN = "skycast"
DEFAULT_SCAN_INTERVAL = 30
DEFAULT_HOST = "skycast.local"
DEFAULT_USERNAME = "admin"
DEFAULT_PASSWORD = ""

PLATFORMS: list[str] = ["sensor", "button", "number", "select", "switch"]

# Все 33 экрана SKYCAST v4.1 (индекс mode -> (команда /api/cmd, название))
SCREEN_MODES: tuple[tuple[str, str], ...] = (
    ("main", "Погода"),
    ("clock", "Большие часы"),
    ("clock_wx", "Часы + погода"),
    ("clock_pro", "Часы PRO"),
    ("home", "Дома"),
    ("info", "Сводка"),
    ("bus", "Транспорт"),
    ("smart", "Умный дом"),
    ("rooms", "Комнаты"),
    ("hourly", "24ч + Астро"),
    ("calendar", "Календарь"),
    ("alarms", "Будильники"),
    ("media", "Медиа"),
    ("photo", "Фоторамка"),
    ("notes", "Дела и заметки"),
    ("air", "Воздух и УФ"),
    ("cam", "Камера"),
    ("lamp", "Ночник"),
    ("net", "Сеть и батареи"),
    ("radar", "Радар осадков"),
    ("plan", "План комнат"),
    ("habits", "Привычки"),
    ("finance", "Валюты и крипто"),
    ("qr", "QR Wi-Fi"),
    ("doodle", "Записка"),
    ("focus", "Помодоро"),
    ("shop", "Список покупок"),
    ("family", "Кто дома"),
    ("energy", "Энергия и ЖКХ"),
    ("schedule", "Планы и платежи"),
    ("climate", "Климат HA"),
    ("world", "Мир и рекорды"),
    ("diag", "Диагностика"),
)

WEATHER_THEMES: tuple[str, ...] = (
    "Классический",
    "Живое Небо",
    "Метеостанция PRO",
    "Погодная открытка",
    "Умный дашборд",
)

UI_THEMES: tuple[str, ...] = (
    "Атмосферное стекло",
    "Живой фон по погоде",
    "Тёмная кабина OLED",
)

CLOCK_LAYOUTS: tuple[str, ...] = (
    "Дата справа",
    "Дата сверху",
    "Аналоговые стрелки",
    "Отрывной календарь",
    "Никси ИН-14",
    "Часы словами",
)
