"""Регуляторы станции SKYCAST (яркость с живой синхронизацией)."""
from __future__ import annotations

from homeassistant.components.number import NumberEntity, NumberMode
from homeassistant.const import PERCENTAGE
from homeassistant.core import HomeAssistant
from homeassistant.helpers.device_registry import DeviceInfo
from homeassistant.helpers.entity_platform import AddEntitiesCallback
from homeassistant.helpers.update_coordinator import CoordinatorEntity

from . import SkycastConfigEntry
from .cleanup import remove_orphans
from .coordinator import SkycastCoordinator


async def async_setup_entry(
    hass: HomeAssistant, entry: SkycastConfigEntry, async_add_entities: AddEntitiesCallback
) -> None:
    coordinator = entry.runtime_data
    device = coordinator.device_info
    entities = [SkycastBrightness(coordinator, device)]
    remove_orphans(hass, entry, "number", {e.unique_id for e in entities})
    async_add_entities(entities)


class SkycastBrightness(CoordinatorEntity[SkycastCoordinator], NumberEntity):
    """Яркость подсветки экрана SKYCAST (5–100%)."""

    _attr_has_entity_name = False
    _attr_name = "Яркость экрана"
    _attr_icon = "mdi:brightness-6"
    _attr_native_min_value = 5
    _attr_native_max_value = 100
    _attr_native_step = 5
    _attr_native_unit_of_measurement = PERCENTAGE
    _attr_mode = NumberMode.SLIDER

    def __init__(self, coordinator: SkycastCoordinator, device: DeviceInfo) -> None:
        super().__init__(coordinator)
        self._attr_unique_id = f"{coordinator.host}_brightness"
        self._attr_device_info = device
        self._fallback = 80

    @property
    def native_value(self) -> float:
        disp = (self.coordinator.data or {}).get("display") or {}
        br = disp.get("brightness")
        if isinstance(br, (int, float)) and 5 <= br <= 100:
            self._fallback = int(br)
            return float(self._fallback)
        return float(self._fallback)

    async def async_set_native_value(self, value: float) -> None:
        v = max(5, min(100, int(round(value))))
        self._fallback = v
        await self.coordinator.async_send_command("brightness", v)
        await self.coordinator.async_request_refresh()
