#pragma once
#include <Arduino.h>

// ============================================================================
// SKYCAST v4.2 — Праздничный экран-заставка «Фейерверк» (800×480, чёрный фон)
// Использует общий PSRAM-спрайт g_v3Spr (0 байт когда закрыт) + gfxPushSpriteDiff.
// ============================================================================

void uiFireworksOpen(uint32_t durMs = 45000UL, const char* customCaption = nullptr);
void uiFireworksClose();
bool uiFireworksActive();
void uiFireworksTick();
