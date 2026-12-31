#pragma once
#include <stdint.h>
// Стартовая заставка + сетевые экраны Wi-Fi и NTP в стиле PixelHub75E (800×480 HD):
//  • Поиск Wi-Fi (анимированные дуги + SSID + полоса сканирования)
//  • Подключено + переливающийся радужный IP-адрес (5 сек) + полоски RSSI
//  • «Нет Wi-Fi» (AP-портал с перечёркнутым Wi-Fi, именем сети и 192.168.4.1)
//  • Синхронизация времени NTP / HTTP Date (анимированный циферблат + IP)
void uiBootAnim(const char* title, const char* subtitle);
void uiBootWifiConnecting(uint32_t elapsedMs, const char* ssid);
void uiBootWifiConnected(const char* ip, const char* ssid, int rssi, uint32_t holdMs = 5000UL);
void uiBootWifiPortal(const char* apSsid, const char* apIp, uint32_t elapsedMs);
void uiBootNtpSync(const char* ip, const char* statusText, uint32_t elapsedMs);
void uiBootRelease();
