#include "audio_engine.h"
#include <SPI.h>
#include <SD.h>
#include "pins.h"

// Аудио-движок на базе schreibfaul1/ESP32-audioI2S (воспроизведение с SD через I2S).
Audio audio;

static SPIClass sdSPI(FSPI);
static bool sdOk = false;

static void onAudioInfo(Audio::msg_t m) {
  Serial.printf("[audio:%s] %s\n", m.s, m.msg);
}

bool initAudio() {
  // Подтяжка MISO к 3.3V — без неё линия может плавать при старте SD-карты
  pinMode(SD_MISO_PIN, INPUT_PULLUP);
  sdSPI.begin(SD_SCK_PIN, SD_MISO_PIN, SD_MOSI_PIN, SD_CS_PIN);

  if (!SD.begin(SD_CS_PIN, sdSPI, 4000000)) {
    Serial.println("❌ SD-карта не найдена (звук будильника и озвучки времени недоступен)");
    sdOk = false;
  } else {
    Serial.println("✅ SD-карта найдена");
    sdOk = true;
  }

  Audio::audio_info_callback = onAudioInfo;
  audio.setPinout(I2S_BCLK_PIN, I2S_LRC_PIN, I2S_DOUT_PIN);
  audio.setVolume(15);
  return sdOk;
}

bool audioSdReady() {
  return sdOk;
}

void playAudioFile(const String &path) {
  if (!sdOk) {
    Serial.println("❌ Нет SD-карты — звук не воспроизвести: " + path);
    return;
  }
  if (!audio.connecttoFS(SD, path.c_str())) {
    Serial.println("❌ Не удалось открыть/распознать файл на SD: " + path);
  } else {
    Serial.println("🔊 Играю с SD: " + path);
  }
}

void setAudioVolume(uint8_t volume) {
  audio.setVolume(volume);
}

void stopAudio() {
  audio.stopSong();
}

bool isAudioPlaying() {
  return audio.isRunning();
}

void audioLoop() {
  audio.loop();
}
