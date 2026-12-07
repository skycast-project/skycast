"""Кнопки управления станцией."""
from __future__ import annotations

from dataclasses import dataclass

from homeassistant.components.button import ButtonEntity, ButtonEntityDescription
from homeassistant.core import HomeAssistant
from homeassistant.helpers.device_registry import DeviceInfo
from homeassistant.helpers.entity_platform import AddEntitiesCallback
from homeassistant.helpers.update_coordinator import CoordinatorEntity

from .const import DOMAIN
from .coordinator import SkycastCoordinator
from . import SkycastConfigEntry
from .cleanup import remove_orphans


@dataclass(frozen=True, kw_only=True)
class SkycastButton(ButtonEntityDescription):
    command: str


BUTTONS: tuple[SkycastButton, ...] = (
    SkycastButton(key="screen", name="Сменить экран", icon="mdi:page-next-outline", command="screen"),
    SkycastButton(key="main_screen", name="Главный экран", icon="mdi:weather-partly-cloudy", command="main"),
    SkycastButton(key="clock_screen", name="Большие часы", icon="mdi:clock-outline", command="clock"),
    SkycastButton(key="clock_wx_screen", name="Часы и прогноз", icon="mdi:clock-time-four-outline", command="clock_wx"),
    SkycastButton(key="clock_pro_screen", name="Метеостанция PRO", icon="mdi:view-dashboard-outline", command="clock_pro"),
    SkycastButton(key="info_screen", name="Информация", icon="mdi:information-outline", command="info"),
    SkycastButton(key="bus_screen", name="Транспорт", icon="mdi:bus-clock", command="bus"),
    SkycastButton(key="home_screen", name="Экран Дома", icon="mdi:home-analytics", command="home"),
    SkycastButton(key="reboot", name="Перезагрузка", icon="mdi:restart", command="reboot"),
)


async def async_setup_entry(
    hass: HomeAssistant, entry: SkycastConfigEntry, async_add_entities: AddEntitiesCallback
) -> None:
    coordinator = entry.runtime_data
    device = DeviceInfo(identifiers={(DOMAIN, coordinator.host)})
    entities = [SkycastButtonEntity(coordinator, d, device) for d in BUTTONS]
    remove_orphans(hass, entry, "button", {e.unique_id for e in entities})
    async_add_entities(entities)


class SkycastButtonEntity(CoordinatorEntity[SkycastCoordinator], ButtonEntity):
    """Кнопка, отправляющая команду станции."""

    _attr_has_entity_name = False
    entity_description: SkycastButton

    def __init__(self, coordinator: SkycastCoordinator, description: SkycastButton, device: DeviceInfo) -> None:
        super().__init__(coordinator)
        self.entity_description = description
        self._attr_name = description.name
        self._attr_unique_id = f"{coordinator.host}_btn_{description.key}"
        self._attr_device_info = device

    async def async_press(self) -> None:
        await self.coordinator.async_send_command(self.entity_description.command)
        await self.coordinator.async_request_refresh()
