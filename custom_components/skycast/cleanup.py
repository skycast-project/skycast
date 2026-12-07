"""Удаление сущностей интеграции, которых больше нет в данных станции."""
from __future__ import annotations

from homeassistant.core import HomeAssistant
from homeassistant.config_entries import ConfigEntry
from homeassistant.helpers import entity_registry as er


def remove_orphans(hass: HomeAssistant, entry: ConfigEntry, domain: str, wanted: set[str]) -> int:
    """Удаляет записи реестра для этой интеграции, если сущности больше не создаются."""
    reg = er.async_get(hass)
    host = (entry.data.get("host") or "").strip()
    prefix = f"{host}_"
    removed = 0
    for item in er.async_entries_for_config_entry(reg, entry.entry_id):
        if item.domain != domain:
            continue
        uid = item.unique_id or ""
        if uid.startswith(prefix) and uid not in wanted:
            reg.async_remove(item.entity_id)
            removed += 1
    return removed
