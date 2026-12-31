"""Интеграция метеостанции SKYCAST v4.1.0 (локальный HTTP API + сервисы HA)."""
from __future__ import annotations

import logging
import voluptuous as vol

from homeassistant.config_entries import ConfigEntry
from homeassistant.core import HomeAssistant, ServiceCall

from .const import DOMAIN, PLATFORMS
from .coordinator import SkycastCoordinator

_LOGGER = logging.getLogger(__name__)

SkycastConfigEntry = ConfigEntry[SkycastCoordinator]

SERVICE_SEND_COMMAND = "send_command"
SERVICE_START_TIMER = "start_timer"
SERVICE_ADD_SHOPPING = "add_shopping"
SERVICE_ADD_TODO = "add_todo"
SERVICE_SET_PINNED_NOTE = "set_pinned_note"


def _iter_coordinators(hass: HomeAssistant, host: str | None = None) -> list[SkycastCoordinator]:
    coords: list[SkycastCoordinator] = []
    for entry in hass.config_entries.async_entries(DOMAIN):
        coord = getattr(entry, "runtime_data", None)
        if isinstance(coord, SkycastCoordinator):
            if not host or coord.host == host.strip():
                coords.append(coord)
    return coords


def _register_services(hass: HomeAssistant) -> None:
    if hass.services.has_service(DOMAIN, SERVICE_SEND_COMMAND):
        return

    async def handle_send_command(call: ServiceCall) -> None:
        cmd = str(call.data["command"]).strip()
        val = call.data.get("value")
        host = call.data.get("host")
        for coord in _iter_coordinators(hass, host):
            await coord.async_send_command(cmd, int(val) if val is not None else None)
            await coord.async_request_refresh()

    async def handle_start_timer(call: ServiceCall) -> None:
        minutes = int(call.data["minutes"])
        host = call.data.get("host")
        for coord in _iter_coordinators(hass, host):
            if minutes <= 0:
                await coord.async_post_api("/api/timer", params={"action": "stop"})
            else:
                await coord.async_post_api("/api/timer", params={"m": str(minutes)})
            await coord.async_request_refresh()

    async def handle_add_shopping(call: ServiceCall) -> None:
        items = str(call.data["items"]).strip()
        host = call.data.get("host")
        if not items:
            return
        for coord in _iter_coordinators(hass, host):
            await coord.async_post_api("/api/v4/shop", data={"act": "add", "i": "0", "t": items})

    async def handle_add_todo(call: ServiceCall) -> None:
        text = str(call.data["text"]).strip()
        host = call.data.get("host")
        if not text:
            return
        for coord in _iter_coordinators(hass, host):
            await coord.async_post_api("/api/todo", data={"act": "add", "i": "0", "t": text})

    async def handle_set_pinned_note(call: ServiceCall) -> None:
        text = str(call.data.get("text") or "").strip()
        host = call.data.get("host")
        for coord in _iter_coordinators(hass, host):
            await coord.async_post_api("/api/todo", data={"act": "pin", "i": "0", "t": text})

    hass.services.async_register(
        DOMAIN,
        SERVICE_SEND_COMMAND,
        handle_send_command,
        schema=vol.Schema(
            {
                vol.Required("command"): str,
                vol.Optional("value"): vol.Coerce(int),
                vol.Optional("host"): str,
            }
        ),
    )
    hass.services.async_register(
        DOMAIN,
        SERVICE_START_TIMER,
        handle_start_timer,
        schema=vol.Schema(
            {
                vol.Required("minutes"): vol.All(vol.Coerce(int), vol.Range(min=0, max=180)),
                vol.Optional("host"): str,
            }
        ),
    )
    hass.services.async_register(
        DOMAIN,
        SERVICE_ADD_SHOPPING,
        handle_add_shopping,
        schema=vol.Schema({vol.Required("items"): str, vol.Optional("host"): str}),
    )
    hass.services.async_register(
        DOMAIN,
        SERVICE_ADD_TODO,
        handle_add_todo,
        schema=vol.Schema({vol.Required("text"): str, vol.Optional("host"): str}),
    )
    hass.services.async_register(
        DOMAIN,
        SERVICE_SET_PINNED_NOTE,
        handle_set_pinned_note,
        schema=vol.Schema({vol.Optional("text", default=""): str, vol.Optional("host"): str}),
    )


async def _async_options_updated(hass: HomeAssistant, entry: ConfigEntry) -> None:
    await hass.config_entries.async_reload(entry.entry_id)


async def async_setup_entry(hass: HomeAssistant, entry: SkycastConfigEntry) -> bool:
    coordinator = SkycastCoordinator(hass, entry)
    await coordinator.async_config_entry_first_refresh()
    entry.runtime_data = coordinator
    entry.async_on_unload(entry.add_update_listener(_async_options_updated))
    _register_services(hass)
    await hass.config_entries.async_forward_entry_setups(entry, PLATFORMS)
    return True


async def async_unload_entry(hass: HomeAssistant, entry: SkycastConfigEntry) -> bool:
    ok = await hass.config_entries.async_unload_platforms(entry, PLATFORMS)
    if ok and not hass.config_entries.async_entries(DOMAIN):
        for svc in (
            SERVICE_SEND_COMMAND,
            SERVICE_START_TIMER,
            SERVICE_ADD_SHOPPING,
            SERVICE_ADD_TODO,
            SERVICE_SET_PINNED_NOTE,
        ):
            if hass.services.has_service(DOMAIN, svc):
                hass.services.async_remove(DOMAIN, svc)
    return ok
