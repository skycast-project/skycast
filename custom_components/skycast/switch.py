"""Переключатели режимов станции SKYCAST v4.1.0 (Away, DND, Красный фильтр, Замок)."""
from __future__ import annotations

from dataclasses import dataclass

from homeassistant.components.switch import SwitchEntity, SwitchEntityDescription
from homeassistant.core import HomeAssistant
from homeassistant.helpers.device_registry import DeviceInfo
from homeassistant.helpers.entity_platform import AddEntitiesCallback
from homeassistant.helpers.update_coordinator import CoordinatorEntity

from . import SkycastConfigEntry
from .cleanup import remove_orphans
from .coordinator import SkycastCoordinator


@dataclass(frozen=True, kw_only=True)
class SkycastSwitchDesc(SwitchEntityDescription):
    command: str
    section: str
    field: str


SWITCHES: tuple[SkycastSwitchDesc, ...] = (
    SkycastSwitchDesc(
        key="away", name="Никого нет (экран выкл.)", icon="mdi:home-export-outline",
        command="away", section="display", field="away",
    ),
    SkycastSwitchDesc(
        key="dnd", name="Не беспокоить (DND)", icon="mdi:bell-off-outline",
        command="dnd", section="v4", field="dnd",
    ),
    SkycastSwitchDesc(
        key="red_night", name="Красный ночной фильтр", icon="mdi:weather-night",
        command="red", section="v4", field="red_night",
    ),
    SkycastSwitchDesc(
        key="child_lock", name="Защита от детей", icon="mdi:lock-outline",
        command="lock", section="v4", field="child_lock",
    ),
)


async def async_setup_entry(
    hass: HomeAssistant, entry: SkycastConfigEntry, async_add_entities: AddEntitiesCallback
) -> None:
    coordinator = entry.runtime_data
    device = coordinator.device_info
    entities = [SkycastSwitchEntity(coordinator, d, device) for d in SWITCHES]
    remove_orphans(hass, entry, "switch", {e.unique_id for e in entities})
    async_add_entities(entities)


class SkycastSwitchEntity(CoordinatorEntity[SkycastCoordinator], SwitchEntity):
    """Переключатель состояния на станции SKYCAST."""

    _attr_has_entity_name = False
    entity_description: SkycastSwitchDesc

    def __init__(
        self, coordinator: SkycastCoordinator, description: SkycastSwitchDesc, device: DeviceInfo
    ) -> None:
        super().__init__(coordinator)
        self.entity_description = description
        self._attr_name = description.name
        self._attr_unique_id = f"{coordinator.host}_sw_{description.key}"
        self._attr_device_info = device

    @property
    def is_on(self) -> bool | None:
        sec = (self.coordinator.data or {}).get(self.entity_description.section) or {}
        val = sec.get(self.entity_description.field)
        return bool(val) if val is not None else None

    async def async_turn_on(self, **kwargs) -> None:
        await self.coordinator.async_send_command(self.entity_description.command, 1)
        await self.coordinator.async_request_refresh()

    async def async_turn_off(self, **kwargs) -> None:
        await self.coordinator.async_send_command(self.entity_description.command, 0)
        await self.coordinator.async_request_refresh()
