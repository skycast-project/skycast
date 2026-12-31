// (переименован из audio.h - на Windows совпадал по имени без
// учёта регистра с библиотечным Audio.h, что ломало #include <Audio.h>)
#pragma once
#include <Arduino.h>
#include <Audio.h> // schreibfaul1/ESP32-audioI2S

// Аудио-движок на базе schreibfaul1/ESP32-audioI2S для воспроизведения
// локальных файлов с SD-карты (будильник, озвучка времени, звуки уведомлений).

// Инициализация SD-карты (SPI) и I2S-выхода. Возвращает true, если SD-карта нашлась.
bool initAudio();

// Запускает воспроизведение файла с SD-карты (WAV/MP3/AAC/FLAC).
void playAudioFile(const String &path);

// Немедленно останавливает воспроизведение.
void stopAudio();

// Играет ли что-то прямо сейчас.
bool isAudioPlaying();

// Громкость 0..21.
void setAudioVolume(uint8_t volume);

// Вызывать каждую итерацию loop(), чтобы звук не заикался.
void audioLoop();

// Есть ли смонтированная SD-карта.
bool audioSdReady();

extern Audio audio;
