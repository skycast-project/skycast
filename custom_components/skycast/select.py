"""Выпадающие списки выбора экрана, тем и раскладки часов SKYCAST v4.1.0."""
from __future__ import annotations

from homeassistant.components.select import SelectEntity
from homeassistant.core import HomeAssistant
from homeassistant.helpers.device_registry import DeviceInfo
from homeassistant.helpers.entity_platform import AddEntitiesCallback
from homeassistant.helpers.update_coordinator import CoordinatorEntity

from . import SkycastConfigEntry
from .cleanup import remove_orphans
from .const import CLOCK_LAYOUTS, SCREEN_MODES, UI_THEMES, WEATHER_THEMES
from .coordinator import SkycastCoordinator


async def async_setup_entry(
    hass: HomeAssistant, entry: SkycastConfigEntry, async_add_entities: AddEntitiesCallback
) -> None:
    coordinator = entry.runtime_data
    device = coordinator.device_info
    entities: list[SelectEntity] = [
        SkycastScreenSelect(coordinator, device),
        SkycastIndexedSelect(
            coordinator, device,
            key="wx_theme", name="Стиль экрана погоды", icon="mdi:palette-outline",
            state_field="wx_theme", command="wxtheme", options=WEATHER_THEMES,
        ),
        SkycastIndexedSelect(
            coordinator, device,
            key="ui_theme", name="Стиль остальных экранов", icon="mdi:theme-light-dark",
            state_field="ui_theme", command="uitheme", options=UI_THEMES,
        ),
        SkycastIndexedSelect(
            coordinator, device,
            key="clock_layout", name="Раскладка часов", icon="mdi:clock-edit-outline",
            state_field="clock_layout", command="clklay", options=CLOCK_LAYOUTS,
        ),
    ]
    remove_orphans(hass, entry, "select", {e.unique_id for e in entities})
    async_add_entities(entities)


class SkycastScreenSelect(CoordinatorEntity[SkycastCoordinator], SelectEntity):
    """Выбор любого из 33 экранов SKYCAST."""

    _attr_has_entity_name = False
    _attr_name = "Экран станции"
    _attr_icon = "mdi:monitor-screenshot"

    def __init__(self, coordinator: SkycastCoordinator, device: DeviceInfo) -> None:
        super().__init__(coordinator)
        self._attr_unique_id = f"{coordinator.host}_sel_screen"
        self._attr_device_info = device
        self._attr_options = [label for _, label in SCREEN_MODES]
        self._label_to_cmd = {label: cmd for cmd, label in SCREEN_MODES}

    @property
    def current_option(self) -> str | None:
        disp = (self.coordinator.data or {}).get("display") or {}
        mode = disp.get("mode")
        if isinstance(mode, int) and 0 <= mode < len(SCREEN_MODES):
            return SCREEN_MODES[mode][1]
        return None

    async def async_select_option(self, option: str) -> None:
        cmd = self._label_to_cmd.get(option)
        if not cmd:
            return
        await self.coordinator.async_send_command(cmd)
        await self.coordinator.async_request_refresh()


class SkycastIndexedSelect(CoordinatorEntity[SkycastCoordinator], SelectEntity):
    """Выбор темы или раскладки по индексу."""

    _attr_has_entity_name = False

    def __init__(
        self,
        coordinator: SkycastCoordinator,
        device: DeviceInfo,
        *,
        key: str,
        name: str,
        icon: str,
        state_field: str,
        command: str,
        options: tuple[str, ...],
    ) -> None:
        super().__init__(coordinator)
        self._attr_unique_id = f"{coordinator.host}_sel_{key}"
        self._attr_name = name
        self._attr_icon = icon
        self._attr_device_info = device
        self._attr_options = list(options)
        self._state_field = state_field
        self._command = command

    @property
    def current_option(self) -> str | None:
        disp = (self.coordinator.data or {}).get("display") or {}
        idx = disp.get(self._state_field)
        if isinstance(idx, int) and 0 <= idx < len(self._attr_options):
            return self._attr_options[idx]
        return None

    async def async_select_option(self, option: str) -> None:
        if option not in self._attr_options:
            return
        idx = self._attr_options.index(option)
        await self.coordinator.async_send_command(self._command, idx)
        await self.coordinator.async_request_refresh()
