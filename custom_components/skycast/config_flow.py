"""Мастер настройки и опций интеграции SKYCAST."""
from __future__ import annotations

from typing import Any

import voluptuous as vol

from homeassistant import config_entries
from homeassistant.core import callback

from .const import (
    DEFAULT_HOST,
    DEFAULT_PASSWORD,
    DEFAULT_SCAN_INTERVAL,
    DEFAULT_USERNAME,
    DOMAIN,
)
from .coordinator import build_base_url, fetch_station_json


async def _validate_connection(host: str, username: str, password: str) -> dict[str, Any]:
    url = f"{build_base_url(host)}/api/state"
    data = await fetch_station_json(url, username, password, timeout_s=10)
    if not isinstance(data, dict) or "weather" not in data:
        raise ValueError("invalid_response")
    return data


class SkycastConfigFlow(config_entries.ConfigFlow, domain=DOMAIN):
    """Первичная настройка станции SKYCAST в UI Home Assistant."""

    VERSION = 1

    async def async_step_user(self, user_input: dict[str, Any] | None = None):
        errors: dict[str, str] = {}
        if user_input is not None:
            host = user_input["host"].strip()
            name = (user_input.get("name") or "SKYCAST").strip()
            username = (user_input.get("username") or "").strip()
            password = user_input.get("password") or ""
            scan_interval = int(user_input.get("scan_interval", DEFAULT_SCAN_INTERVAL))

            try:
                await _validate_connection(host, username, password)
            except PermissionError:
                errors["base"] = "invalid_auth"
            except Exception:  # noqa: BLE001
                errors["base"] = "cannot_connect"
            else:
                await self.async_set_unique_id(host)
                self._abort_if_unique_id_configured()
                return self.async_create_entry(
                    title=name,
                    data={
                        "host": host,
                        "name": name,
                        "username": username,
                        "password": password,
                        "scan_interval": scan_interval,
                    },
                )

        schema = vol.Schema(
            {
                vol.Required("host", default=DEFAULT_HOST): str,
                vol.Optional("name", default="SKYCAST"): str,
                vol.Optional("username", default=DEFAULT_USERNAME): str,
                vol.Optional("password", default=DEFAULT_PASSWORD): str,
                vol.Optional("scan_interval", default=DEFAULT_SCAN_INTERVAL): vol.All(
                    vol.Coerce(int), vol.Range(min=10, max=600)
                ),
            }
        )
        return self.async_show_form(step_id="user", data_schema=schema, errors=errors)

    @staticmethod
    @callback
    def async_get_options_flow(
        config_entry: config_entries.ConfigEntry,
    ) -> SkycastOptionsFlow:
        return SkycastOptionsFlow()


class SkycastOptionsFlow(config_entries.OptionsFlow):
    """Изменение пароля и интервала опроса без переустановки интеграции."""

    async def async_step_init(self, user_input: dict[str, Any] | None = None):
        errors: dict[str, str] = {}
        entry = self.config_entry
        cur_user = entry.options.get("username", entry.data.get("username", DEFAULT_USERNAME))
        cur_pass = entry.options.get("password", entry.data.get("password", ""))
        cur_scan = int(
            entry.options.get(
                "scan_interval",
                entry.data.get("scan_interval", DEFAULT_SCAN_INTERVAL),
            )
        )

        if user_input is not None:
            username = (user_input.get("username") or "").strip()
            password = user_input.get("password") or ""
            scan_interval = int(user_input.get("scan_interval", cur_scan))
            try:
                await _validate_connection(entry.data["host"], username, password)
            except PermissionError:
                errors["base"] = "invalid_auth"
            except Exception:  # noqa: BLE001
                errors["base"] = "cannot_connect"
            else:
                return self.async_create_entry(
                    title="",
                    data={
                        "username": username,
                        "password": password,
                        "scan_interval": scan_interval,
                    },
                )

        schema = vol.Schema(
            {
                vol.Optional("username", default=cur_user): str,
                vol.Optional("password", default=cur_pass): str,
                vol.Optional("scan_interval", default=cur_scan): vol.All(
                    vol.Coerce(int), vol.Range(min=10, max=600)
                ),
            }
        )
        return self.async_show_form(step_id="init", data_schema=schema, errors=errors)
