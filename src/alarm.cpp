#include "alarm.h"
#include "audio_engine.h"
#include "extra_data.h"
#include "settings.h"
#include <SD.h>

static const char* ALARM_FOLDER = "/alarms";
static const uint32_t RAMP_SECONDS = 15;     // за сколько секунд звук доходит до заданной громкости

static bool     active = false;
static int      curDay = 0;
static uint32_t startedAt = 0;
static bool     testing = false;

// Snooze (отложить будильник)
static bool     snoozed = false;
static uint32_t snoozeUntilMs = 0;
static int      snoozeDay = 0;
static int      snoozeH = 7, snoozeM = 0;

// Кухонный таймер
static bool     tRun = false;
static bool     tRing = false;
static uint32_t tEndMs = 0;
static uint32_t tTotalSec = 0;
static uint32_t tRingStartMs = 0;
static char     tLabel[48] = "Таймер";

static uint8_t targetVolume() {
  return nightNow() ? g_set.volAlarmNight : g_set.volAlarmDay;
}

static String pathFor(int track) {
  char b[32];
  snprintf(b, sizeof(b), "%s/%03d.mp3", ALARM_FOLDER, track);
  return String(b);
}

static bool startSound(int track, uint8_t startVol) {
  String p = pathFor(track);
  if (!SD.exists(p)) {
    Serial.println("Будильник: файл не найден на SD: " + p);
    return false;
  }
  setAudioVolume(startVol);
  playAudioFile(p);
  return true;
}

static uint8_t rampedVolume(uint32_t elapsedSec) {
  uint8_t tgt = targetVolume();
  if (elapsedSec >= RAMP_SECONDS || tgt <= 1) return tgt;
  uint32_t v = (uint32_t)tgt * (elapsedSec + 1) / (RAMP_SECONDS + 1);
  return v < 1 ? 1 : (uint8_t)v;
}

void alarmTick(const tm& t) {
  static int lastTriggerKey = -1;      // защита от повторного запуска в ту же минуту
  const uint32_t now = millis();

  if (!active) {
    // 1) проверка отложенного будильника (Snooze)
    if (snoozed && (int32_t)(now - snoozeUntilMs) >= 0) {
      snoozed = false;
      curDay = snoozeDay;
      snoozeH = t.tm_hour;
      snoozeM = t.tm_min;
      Serial.printf("Будильник: повтор после Snooze (день %d)\n", curDay);
      if (testing) { stopAudio(); testing = false; }
      startSound(g_set.alarmTrack[curDay], rampedVolume(0));
      active = true;   // даже без SD-карты покажем экран будильника
      startedAt = now;
      return;
    }

    // 2) обычное расписание по дням недели
    int wd = t.tm_wday;
    int key = t.tm_yday * 1440 + t.tm_hour * 60 + t.tm_min;
    if (g_set.alarmEn[wd] && t.tm_hour == g_set.alarmH[wd] && t.tm_min == g_set.alarmM[wd] &&
        key != lastTriggerKey) {
      lastTriggerKey = key;
      snoozed = false;
      Serial.printf("Будильник сработал (день %d, мелодия %d)\n", wd, g_set.alarmTrack[wd]);
      if (testing) { stopAudio(); testing = false; }
      if (startSound(g_set.alarmTrack[wd], rampedVolume(0))) {
        curDay = wd;
        snoozeH = g_set.alarmH[wd];
        snoozeM = g_set.alarmM[wd];
        active = true;
        startedAt = now;
      }
    }
    return;
  }

  uint32_t elapsedMs = now - startedAt;
  if (elapsedMs >= (uint32_t)g_set.alarmAutoStopMin * 60000UL) {
    alarmStop();
    Serial.println("Будильник: автостоп по таймауту");
    return;
  }
  setAudioVolume(rampedVolume(elapsedMs / 1000));
  if (audioSdReady() && !isAudioPlaying()) {
    startSound(g_set.alarmTrack[curDay], rampedVolume(elapsedMs / 1000));
  }
}

bool alarmIsActive() { return active; }

void alarmStop() {
  snoozed = false;
  if (!active) return;
  stopAudio();
  active = false;
}

void alarmSnooze(int minutes) {
  if (minutes < 1) minutes = 5;
  if (minutes > 60) minutes = 60;
  if (active) {
    stopAudio();
    active = false;
  }
  snoozed = true;
  snoozeDay = curDay;
  snoozeUntilMs = millis() + (uint32_t)minutes * 60000UL;
  Serial.printf("Будильник отложен на %d мин\n", minutes);
}

bool alarmIsSnoozed(int& remSec) {
  if (!snoozed) { remSec = 0; return false; }
  int32_t diff = (int32_t)(snoozeUntilMs - millis());
  remSec = diff > 0 ? (diff / 1000) : 0;
  return true;
}

void alarmInfo(int& hour, int& minute) {
  hour = snoozeH;
  minute = snoozeM;
}

// ---------- проверка звука из настроек ----------
void alarmTestToggle(int wday) {
  if (active) return;
  if (testing) {
    stopAudio();
    testing = false;
    return;
  }
  if (startSound(g_set.alarmTrack[wday], targetVolume())) testing = true;
}

bool alarmTestActive() {
  if (testing && !isAudioPlaying()) testing = false;
  return testing;
}

void alarmTestStop() {
  if (!testing) return;
  stopAudio();
  testing = false;
}

// ---------- встроенный кухонный таймер ----------
void timerStart(uint32_t seconds, const char* label) {
  if (seconds == 0) { timerStop(); return; }
  if (seconds > 86400UL) seconds = 86400UL;
  tRun = true;
  tRing = false;
  tTotalSec = seconds;
  tEndMs = millis() + seconds * 1000UL;
  if (label && label[0]) strlcpy(tLabel, label, sizeof(tLabel));
  else strlcpy(tLabel, "Таймер", sizeof(tLabel));
  Serial.printf("Таймер запущен: %lu с (%s)\n", (unsigned long)seconds, tLabel);
  extraPeerSyncTimer(seconds, false);
}

void timerStop() {
  bool was = (tRun || tRing);
  if (tRing) stopAudio();
  tRun = false;
  tRing = false;
  tTotalSec = 0;
  if (was) extraPeerSyncTimer(0, true);
}

void timerTick() {
  const uint32_t now = millis();
  if (tRun && (int32_t)(now - tEndMs) >= 0) {
    tRun = false;
    tRing = true;
    tRingStartMs = now;
    Serial.printf("Таймер сработал: %s\n", tLabel);
    if (!active && audioSdReady()) {
      startSound(1, targetVolume());
    }
  }
  if (tRing) {
    // автовыключение звука таймера через 2 минуты
    if (now - tRingStartMs >= 120000UL) {
      timerAck();
    } else if (!active && audioSdReady() && !isAudioPlaying()) {
      startSound(1, targetVolume());
    }
  }
}

bool timerIsRunning(uint32_t& remSec, uint32_t& totalSec, char* labelBuf, size_t labelLen) {
  if (!tRun) { remSec = 0; totalSec = 0; return false; }
  int32_t diff = (int32_t)(tEndMs - millis());
  remSec = diff > 0 ? (uint32_t)((diff + 999) / 1000) : 0;
  totalSec = tTotalSec;
  if (labelBuf && labelLen > 0) strlcpy(labelBuf, tLabel, labelLen);
  return true;
}

bool timerIsRinging() { return tRing; }

void timerAck() {
  if (tRing) stopAudio();
  tRing = false;
}

const char* timerLabel() { return tLabel; }
