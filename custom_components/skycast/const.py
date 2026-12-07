"""Константы интеграции SKYCAST."""
from __future__ import annotations

DOMAIN = "skycast"
DEFAULT_SCAN_INTERVAL = 60
PLATFORMS = ["sensor", "button", "number"]

# Станция по умолчанию закрыта digest-авторизацией (веб-пароль из настроек).
DEFAULT_USERNAME = "admin"
DEFAULT_PASSWORD = "0406"
