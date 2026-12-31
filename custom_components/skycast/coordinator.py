"""Опрос станции SKYCAST и отправка команд по локальному HTTP API."""
from __future__ import annotations

import asyncio
from datetime import timedelta
import logging
from typing import Any

import aiohttp

try:
    from aiohttp import DigestAuthMiddleware  # aiohttp >= 3.11
except ImportError:  # pragma: no cover
    DigestAuthMiddleware = None  # type: ignore[assignment]

from homeassistant.config_entries import ConfigEntry
from homeassistant.core import HomeAssistant
from homeassistant.helpers.device_registry import DeviceInfo
from homeassistant.helpers.update_coordinator import DataUpdateCoordinator, UpdateFailed

from .const import DEFAULT_SCAN_INTERVAL, DEFAULT_USERNAME, DOMAIN

_LOGGER = logging.getLogger(__name__)


def build_base_url(host: str) -> str:
    h = host.strip()
    if not h.startswith("http://") and not h.startswith("https://"):
        h = f"http://{h}"
    return h.rstrip("/")


async def fetch_station_json(
    url: str,
    username: str,
    password: str,
    method: str = "GET",
    params: dict[str, Any] | None = None,
    data: dict[str, Any] | None = None,
    timeout_s: int = 15,
) -> dict[str, Any]:
    """Запрос JSON с поддержкой Basic Auth, Digest Auth и без пароля."""
    timeout = aiohttp.ClientTimeout(total=timeout_s)
    has_creds = bool(username and password)
    basic_auth = aiohttp.BasicAuth(username, password) if has_creds else None

    async with aiohttp.ClientSession(timeout=timeout) as session:
        async with session.request(
            method, url, params=params, data=data, auth=basic_auth
        ) as resp:
            if resp.status == 401:
                www_auth = resp.headers.get("WWW-Authenticate", "")
                if (
                    has_creds
                    and DigestAuthMiddleware is not None
                    and "digest" in www_auth.lower()
                ):
                    async with aiohttp.ClientSession(
                        timeout=timeout,
                        middlewares=(DigestAuthMiddleware(username, password),),
                    ) as d_sess:
                        async with d_sess.request(
                            method, url, params=params, data=data
                        ) as d_resp:
                            if d_resp.status == 401:
                                raise PermissionError("invalid_auth")
                            d_resp.raise_for_status()
                            return await d_resp.json(content_type=None)
                raise PermissionError("invalid_auth")
            resp.raise_for_status()
            if resp.content_length == 0:
                return {"ok": True}
            try:
                return await resp.json(content_type=None)
            except Exception:  # noqa: BLE001
                return {"ok": True}


class SkycastCoordinator(DataUpdateCoordinator[dict[str, Any]]):
    """Держит актуальное состояние /api/state и отправляет команды на станцию."""

    def __init__(self, hass: HomeAssistant, entry: ConfigEntry) -> None:
        self.entry = entry
        self.host: str = entry.data["host"].strip()
        self.station_name: str = (entry.data.get("name") or "SKYCAST").strip()
        self.username: str = (
            entry.options.get("username", entry.data.get("username", DEFAULT_USERNAME))
            or ""
        ).strip()
        self.password: str = (
            entry.options.get("password", entry.data.get("password", "")) or ""
        )
        scan_s = int(
            entry.options.get(
                "scan_interval",
                entry.data.get("scan_interval", DEFAULT_SCAN_INTERVAL),
            )
        )
        scan_s = max(10, min(600, scan_s))
        super().__init__(
            hass,
            _LOGGER,
            name=f"{DOMAIN}_{self.host}",
            update_interval=timedelta(seconds=scan_s),
        )

    @property
    def base_url(self) -> str:
        return build_base_url(self.host)

    @property
    def device_info(self) -> DeviceInfo:
        ver = (self.data or {}).get("version")
        return DeviceInfo(
            identifiers={(DOMAIN, self.host)},
            name=self.station_name,
            manufacturer="SKYCAST Project",
            model='Sunton ESP32-8048S070 (7" 800×480)',
            sw_version=str(ver) if ver else None,
            configuration_url=self.base_url,
        )

    async def _async_update_data(self) -> dict[str, Any]:
        url = f"{self.base_url}/api/state"
        try:
            data = await fetch_station_json(url, self.username, self.password, timeout_s=15)
        except PermissionError as err:
            raise UpdateFailed("Станция требует авторизацию: проверьте логин и пароль") from err
        except (aiohttp.ClientError, asyncio.TimeoutError) as err:
            raise UpdateFailed(f"Станция недоступна: {err}") from err
        if not isinstance(data, dict) or "weather" not in data:
            raise UpdateFailed("Неожиданный ответ /api/state")
        return data

    async def async_send_command(self, command: str, value: int | None = None) -> bool:
        """Отправить команду: GET /api/cmd?c=...&v=..."""
        params: dict[str, Any] = {"c": command}
        if value is not None:
            params["v"] = str(value)
        url = f"{self.base_url}/api/cmd"
        try:
            data = await fetch_station_json(
                url, self.username, self.password, method="GET", params=params, timeout_s=10
            )
        except (PermissionError, aiohttp.ClientError, asyncio.TimeoutError) as err:
            _LOGGER.error("Команда %s не отправлена: %s", command, err)
            return False
        ok = bool(data.get("ok", True))
        if not ok:
            _LOGGER.error("Станция отклонила команду %s: %s", command, data)
        return ok

    async def async_post_api(
        self,
        path: str,
        params: dict[str, Any] | None = None,
        data: dict[str, Any] | None = None,
    ) -> bool:
        """Отправить POST-запрос на API станции (/api/timer, /api/pres/cal, /api/v4/shop, /api/todo)."""
        url = f"{self.base_url}{path}"
        try:
            res = await fetch_station_json(
                url,
                self.username,
                self.password,
                method="POST",
                params=params,
                data=data,
                timeout_s=10,
            )
        except (PermissionError, aiohttp.ClientError, asyncio.TimeoutError) as err:
            _LOGGER.error("POST %s не выполнен: %s", path, err)
            return False
        return bool(res.get("ok", True))
