#pragma once
#include <Arduino.h>
#include <time.h>

// Будильник по дням недели + отложить (Snooze) + встроенный кухонный таймер.
// Файлы будильника: /alarms/NNN.mp3 на SD-карте.

void alarmTick(const tm& now);            // вызывать раз в секунду
bool alarmIsActive();
void alarmStop();                         // выключить сработавший будильник (и сбросить отложенный)
void alarmSnooze(int minutes);            // отложить сработавший будильник на N минут (5 / 10)
bool alarmIsSnoozed(int& remSec);         // true, если будильник сейчас отложен (Snooze)
void alarmInfo(int& hour, int& minute);   // время сработавшего будильника (для экрана)

// Проверка звука из настроек: играет/останавливает мелодию выбранного дня
void alarmTestToggle(int wday);
bool alarmTestActive();
void alarmTestStop();

// ---------- встроенный кухонный таймер (без HA) ----------
void timerStart(uint32_t seconds, const char* label = nullptr);
void timerStop();
void timerTick();                         // вызывать раз в секунду
bool timerIsRunning(uint32_t& remSec, uint32_t& totalSec, char* labelBuf = nullptr, size_t labelLen = 0);
bool timerIsRinging();
void timerAck();                          // подтвердить (заглушить) сработавший таймер
const char* timerLabel();
