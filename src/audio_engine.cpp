#include "audio_engine.h"
#include <SPI.h>
#include <SD.h>
#include <WiFi.h>
#include <esp_heap_caps.h>
#include "pins.h"

// Аудио-движок на базе schreibfaul1/ESP32-audioI2S (SD-карта + TTS-озвучка через I2S).
Audio audio;

static SPIClass sdSPI(FSPI);
static bool sdOk = false;

// Очередь фраз TTS в PSRAM (до 6 предложений по 192 байта)
static constexpr int TTS_MAX_Q   = 6;
static constexpr int TTS_MAX_LEN = 192;
struct TtsQueue {
  char     items[TTS_MAX_Q][TTS_MAX_LEN];
  int      head = 0;
  int      count = 0;
  bool     active = false;
  uint8_t  vol = 15;
  uint32_t nextAtMs = 0;
};
static TtsQueue* s_tts = nullptr;

static TtsQueue* ensureTts() {
  if (!s_tts) {
    s_tts = (TtsQueue*)heap_caps_calloc(1, sizeof(TtsQueue), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_tts) s_tts = (TtsQueue*)calloc(1, sizeof(TtsQueue));
  }
  return s_tts;
}

static void onAudioInfo(Audio::msg_t m) {
  Serial.printf("[audio:%s] %s\n", m.s, m.msg);
}

bool initAudio() {
  // Подтяжка MISO к 3.3V — без неё линия может плавать при старте SD-карты
  pinMode(SD_MISO_PIN, INPUT_PULLUP);
  sdSPI.begin(SD_SCK_PIN, SD_MISO_PIN, SD_MOSI_PIN, SD_CS_PIN);

  if (!SD.begin(SD_CS_PIN, sdSPI, 4000000)) {
    Serial.println("❌ SD-карта не найдена (будильники с SD недоступны; голосовой брифинг по Wi-Fi работает)");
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
  if (s_tts) { s_tts->active = false; s_tts->count = 0; }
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
  if (s_tts) { s_tts->active = false; s_tts->count = 0; }
  audio.stopSong();
}

bool isAudioPlaying() {
  return audio.isRunning() || (s_tts && s_tts->active);
}

void audioSpeakClear() {
  TtsQueue* q = ensureTts();
  if (!q) return;
  q->head = 0;
  q->count = 0;
  q->active = false;
  q->nextAtMs = 0;
}

bool audioSpeakQueue(const char* textRu) {
  if (!textRu || !textRu[0]) return false;
  TtsQueue* q = ensureTts();
  if (!q || q->count >= TTS_MAX_Q) return false;
  int slot = (q->head + q->count) % TTS_MAX_Q;
  strlcpy(q->items[slot], textRu, TTS_MAX_LEN);
  q->count++;
  return true;
}

void audioSpeakStart(uint8_t volume) {
  TtsQueue* q = ensureTts();
  if (!q || q->count <= 0) return;
  if (WiFi.status() != WL_CONNECTED) {
    q->count = 0;
    q->active = false;
    return;
  }
  q->vol = volume > 21 ? 21 : volume;
  q->active = true;
  q->nextAtMs = millis();
}

void audioSpeakText(const char* textRu, uint8_t volume) {
  audioSpeakClear();
  if (audioSpeakQueue(textRu)) audioSpeakStart(volume);
}

bool audioIsSpeaking() {
  return s_tts && (s_tts->active || (s_tts->count > 0));
}

void audioLoop() {
  audio.loop();
  if (s_tts && s_tts->active) {
    if (!audio.isRunning()) {
      uint32_t now = millis();
      if (s_tts->count <= 0) {
        s_tts->active = false;
      } else if ((int32_t)(now - s_tts->nextAtMs) >= 0) {
        if (WiFi.status() != WL_CONNECTED) {
          s_tts->active = false;
          s_tts->count = 0;
          return;
        }
        char phrase[TTS_MAX_LEN];
        strlcpy(phrase, s_tts->items[s_tts->head], sizeof(phrase));
        s_tts->head = (s_tts->head + 1) % TTS_MAX_Q;
        s_tts->count--;
        audio.setVolume(s_tts->vol);
        bool ok = audio.connecttospeech(phrase, "ru");
        Serial.printf("🗣 TTS [%s]: %s\n", ok ? "OK" : "ERR", phrase);
        s_tts->nextAtMs = millis() + (ok ? 320UL : 100UL);
        if (!ok && s_tts->count <= 0) s_tts->active = false;
      }
    } else {
      // Пока текущая фраза играет — держим паузу 320 мс после её окончания
      s_tts->nextAtMs = millis() + 320UL;
    }
  }
}
