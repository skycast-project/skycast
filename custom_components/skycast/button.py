"""Кнопки управления станцией SKYCAST v4.1.0."""
from __future__ import annotations

from dataclasses import dataclass

from homeassistant.components.button import ButtonEntity, ButtonEntityDescription
from homeassistant.core import HomeAssistant
from homeassistant.helpers.device_registry import DeviceInfo
from homeassistant.helpers.entity_platform import AddEntitiesCallback
from homeassistant.helpers.update_coordinator import CoordinatorEntity

from . import SkycastConfigEntry
from .cleanup import remove_orphans
from .coordinator import SkycastCoordinator


@dataclass(frozen=True, kw_only=True)
class SkycastButton(ButtonEntityDescription):
    command: str | None = None
    post_path: str | None = None
    post_params: tuple[tuple[str, str], ...] = ()


BUTTONS: tuple[SkycastButton, ...] = (
    SkycastButton(key="screen", name="Сменить экран", icon="mdi:page-next-outline", command="screen"),
    SkycastButton(key="main_screen", name="Главный экран", icon="mdi:weather-partly-cloudy", command="main"),
    SkycastButton(key="clock_screen", name="Большие часы", icon="mdi:clock-outline", command="clock"),
    SkycastButton(key="clock_wx_screen", name="Часы и прогноз", icon="mdi:clock-time-four-outline", command="clock_wx"),
    SkycastButton(key="clock_pro_screen", name="Метеостанция PRO", icon="mdi:view-dashboard-outline", command="clock_pro"),
    SkycastButton(key="info_screen", name="Сводка", icon="mdi:information-outline", command="info"),
    SkycastButton(key="bus_screen", name="Транспорт", icon="mdi:bus-clock", command="bus"),
    SkycastButton(key="home_screen", name="Экран Дома", icon="mdi:home-analytics", command="home"),
    SkycastButton(key="smart_screen", name="Умный дом", icon="mdi:home-automation", command="smart"),
    SkycastButton(key="weather_refresh", name="Обновить погоду", icon="mdi:weather-cloudy-arrow-right", command="weather"),
    SkycastButton(key="morning_brief", name="Утренний брифинг", icon="mdi:weather-sunny", command="morning"),
    SkycastButton(key="quick_drawer", name="Быстрая шторка", icon="mdi:menu-open", command="drawer"),
    SkycastButton(key="pres_cal", name="Калибровать давление", icon="mdi:gauge", post_path="/api/pres/cal"),
    SkycastButton(key="timer_5m", name="Таймер 5 мин", icon="mdi:timer-outline", post_path="/api/timer", post_params=(("m", "5"),)),
    SkycastButton(key="timer_10m", name="Таймер 10 мин", icon="mdi:timer-10", post_path="/api/timer", post_params=(("m", "10"),)),
    SkycastButton(key="timer_15m", name="Таймер 15 мин", icon="mdi:timer-outline", post_path="/api/timer", post_params=(("m", "15"),)),
    SkycastButton(key="timer_stop", name="Остановить таймер", icon="mdi:timer-off-outline", post_path="/api/timer", post_params=(("action", "stop"),)),
    SkycastButton(key="tg_backup", name="Бэкап в Telegram", icon="mdi:cloud-upload-outline", command="tgbackup"),
    SkycastButton(key="reboot", name="Перезагрузка", icon="mdi:restart", command="reboot"),
)


async def async_setup_entry(
    hass: HomeAssistant, entry: SkycastConfigEntry, async_add_entities: AddEntitiesCallback
) -> None:
    coordinator = entry.runtime_data
    device = coordinator.device_info
    entities = [SkycastButtonEntity(coordinator, d, device) for d in BUTTONS]
    remove_orphans(hass, entry, "button", {e.unique_id for e in entities})
    async_add_entities(entities)


class SkycastButtonEntity(CoordinatorEntity[SkycastCoordinator], ButtonEntity):
    """Кнопка, отправляющая команду станции SKYCAST."""

    _attr_has_entity_name = False
    entity_description: SkycastButton

    def __init__(
        self, coordinator: SkycastCoordinator, description: SkycastButton, device: DeviceInfo
    ) -> None:
        super().__init__(coordinator)
        self.entity_description = description
        self._attr_name = description.name
        self._attr_unique_id = f"{coordinator.host}_btn_{description.key}"
        self._attr_device_info = device

    async def async_press(self) -> None:
        d = self.entity_description
        if d.post_path:
            params = dict(d.post_params) if d.post_params else None
            await self.coordinator.async_post_api(d.post_path, params=params)
        elif d.command:
            await self.coordinator.async_send_command(d.command)
        await self.coordinator.async_request_refresh()
