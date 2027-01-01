#pragma once
#include <Arduino.h>
#include <time.h>
#include "weather.h"

// ============================================================================
// SKYCAST v4.0.0 — 7 новых экранов + шторка быстрого управления + Защита от детей
// Все экраны переиспользуют общий PSRAM-спрайт g_v3Spr (uiV3CloseAll освобождает его).
// ============================================================================

// 26: Семейный список покупок (тач + Telegram /buy)
void uiShopOpen();
void uiShopTick();
bool uiShopTouch(int x, int y);

// 27: Кто дома (семья из Home Assistant person.*)
void uiFamilyOpen();
void uiFamilyTick();
bool uiFamilyTouch(int x, int y);

// 28: Электричество и счётчики ЖКХ (HA)
void uiEnergyOpen();
void uiEnergyTick();
bool uiEnergyTouch(int x, int y);

// 29: Планы, обратный отсчёт, платежи ЖКХ и неделя Пн–Вс (3 тач-вкладки)
void uiScheduleOpen();
void uiScheduleTick();
bool uiScheduleTouch(int x, int y);

// 30: Управление климатом / термостатом HA (до 2 зон)
void uiClimateOpen();
void uiClimateTick();
bool uiClimateTouch(int x, int y);

// 31: Мировое время (4 города) + «Сегодня vs Вчера» + рекорды
void uiWorldOpen();
void uiWorldTick();
bool uiWorldTouch(int x, int y);

// 32: Диагностика станции + кнопки действий (тач)
void uiDiagOpen();
void uiDiagTick();
bool uiDiagTouch(int x, int y);

// ---------- Шторка быстрого управления свайпом сверху вниз ----------
// Возвращаемые действия из uiDrawerTouch:
enum DrawerAction : uint8_t {
  DRW_NONE = 0,
  DRW_CLOSE,
  DRW_OPEN_LAMP,
  DRW_REFRESH_ALL,
  DRW_TOGGLE_RED,
  DRW_TOGGLE_AWAY,
  DRW_SPEAK_BRIEF,
  DRW_FIREWORKS
};
void         uiDrawerOpen();
void         uiDrawerClose();
bool         uiDrawerIsOpen();
void         uiDrawerTick();
DrawerAction uiDrawerTouch(int x, int y);

// ---------- Защита от детей: PIN-клавиатура и баннер удержания ----------
void uiChildPinOpen();
void uiChildPinClose();
bool uiChildPinIsOpen();
// Возвращает: 0 = остаться, 1 = отмена/закрыть, 2 = верный PIN (разблокировано!)
int  uiChildPinTouch(int x, int y);
void uiChildLockBanner(int holdPct);
