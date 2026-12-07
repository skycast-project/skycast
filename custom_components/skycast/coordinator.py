"""Опрос станции и отправка команд по HTTP (с digest-авторизацией)."""
from __future__ import annotations

import asyncio
from datetime import timedelta
import logging

import aiohttp
from aiohttp import DigestAuthMiddleware

from homeassistant.config_entries import ConfigEntry
from homeassistant.core import HomeAssistant
from homeassistant.helpers.update_coordinator import DataUpdateCoordinator, UpdateFailed

from .const import DEFAULT_SCAN_INTERVAL, DOMAIN, DEFAULT_USERNAME, DEFAULT_PASSWORD

_LOGGER = logging.getLogger(__name__)


class SkycastCoordinator(DataUpdateCoordinator[dict]):
    """Держит последний ответ /api/state и умеет отправлять команды."""

    def __init__(self, hass: HomeAssistant, entry: ConfigEntry) -> None:
        self.host = entry.data["host"].strip()
        self.station_name = entry.data.get("name") or "SKYCAST"
        self.username = (entry.data.get("username") or DEFAULT_USERNAME).strip()
        self.password = entry.data.get("password") or DEFAULT_PASSWORD
        super().__init__(
            hass,
            _LOGGER,
            name=DOMAIN,
            update_interval=timedelta(seconds=DEFAULT_SCAN_INTERVAL),
        )

    @property
    def base_url(self) -> str:
        host = self.host
        if not host.startswith("http://") and not host.startswith("https://"):
            host = f"http://{host}"
        return host.rstrip("/")

    def _middlewares(self):
        """Digest-авторизация, если на станции включён пароль."""
        if self.username:
            return (DigestAuthMiddleware(self.username, self.password),)
        return ()

    async def _request_json(self, url: str, params: dict | None = None, timeout_s: int = 15) -> dict:
        timeout = aiohttp.ClientTimeout(total=timeout_s)
        async with aiohttp.ClientSession(timeout=timeout, middlewares=self._middlewares()) as session:
            async with session.get(url, params=params) as resp:
                if resp.status == 401:
                    raise UpdateFailed("станция требует авторизацию: проверьте логин и пароль")
                resp.raise_for_status()
                return await resp.json(content_type=None)

    async def _async_update_data(self) -> dict:
        url = f"{self.base_url}/api/state"
        try:
            data = await self._request_json(url)
        except (aiohttp.ClientError, asyncio.TimeoutError, UpdateFailed) as err:
            raise UpdateFailed(f"станция недоступна: {err}") from err
        if not isinstance(data, dict) or "weather" not in data:
            raise UpdateFailed("неожиданный ответ станции")
        return data

    async def async_send_command(self, command: str, value: int | None = None) -> bool:
        """Отправить команду станции: /api/cmd?c=...&v=..."""
        params = {"c": command}
        if value is not None:
            params["v"] = str(value)
        url = f"{self.base_url}/api/cmd"
        try:
            data = await self._request_json(url, params=params, timeout_s=10)
        except (aiohttp.ClientError, asyncio.TimeoutError, UpdateFailed) as err:
            _LOGGER.error("Команда %s не отправлена: %s", command, err)
            return False
        ok = bool(data.get("ok"))
        if not ok:
            _LOGGER.error("Станция отклонила команду %s: %s", command, data)
        return ok
