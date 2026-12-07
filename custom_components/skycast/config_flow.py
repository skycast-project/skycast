"""Мастер настройки: адрес станции, имя и учётные данные."""
from __future__ import annotations

import aiohttp
from aiohttp import DigestAuthMiddleware
import voluptuous as vol

from homeassistant import config_entries
from homeassistant.core import HomeAssistant

from .const import DOMAIN, DEFAULT_USERNAME, DEFAULT_PASSWORD

STEP_USER = vol.Schema({
    vol.Required("host", default="192.168.1.240"): str,
    vol.Optional("name", default="SKYCAST"): str,
    vol.Optional("username", default=DEFAULT_USERNAME): str,
    vol.Optional("password", default=DEFAULT_PASSWORD): str,
})


async def _check(hass: HomeAssistant, host: str, username: str, password: str) -> dict:
    if not host.startswith("http://") and not host.startswith("https://"):
        host = f"http://{host}"
    host = host.rstrip("/")
    middlewares = (DigestAuthMiddleware(username, password),) if username else ()
    timeout = aiohttp.ClientTimeout(total=10)
    async with aiohttp.ClientSession(timeout=timeout, middlewares=middlewares) as session:
        async with session.get(f"{host}/api/state") as resp:
            if resp.status == 401:
                raise ValueError("нужен логин и пароль станции")
            resp.raise_for_status()
            data = await resp.json(content_type=None)
    if "weather" not in data:
        raise ValueError("нет поля weather")
    return data


class SkycastConfigFlow(config_entries.ConfigFlow, domain=DOMAIN):
    VERSION = 1

    async def async_step_user(self, user_input=None):
        errors = {}
        if user_input is not None:
            host = user_input["host"].strip()
            username = (user_input.get("username") or "").strip()
            password = user_input.get("password") or ""
            try:
                await _check(self.hass, host, username, password)
            except Exception:  # noqa: BLE001
                errors["base"] = "cannot_connect"
            else:
                await self.async_set_unique_id(host)
                self._abort_if_unique_id_configured()
                return self.async_create_entry(
                    title=user_input.get("name") or "SKYCAST",
                    data={
                        "host": host,
                        "name": user_input.get("name"),
                        "username": username,
                        "password": password,
                    },
                )
        return self.async_show_form(step_id="user", data_schema=STEP_USER, errors=errors)
