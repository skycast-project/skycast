#pragma once
#include <Arduino.h>
#include <Wire.h>
#include <math.h>

// ============================================================================
//  Встроенные драйверы датчиков (без внешних библиотек) для ESP8266 и ESP32:
//    • BME280 (I2C 0x76 / 0x77, chip ID 0x60) — T, H, P
//    • BMP280 (I2C 0x76 / 0x77, chip ID 0x58) — T, P
//    • AHT20 / AHT10 (I2C 0x38)               — T, H
//    • DS18B20 (1-Wire)                       — T (CRC-8)
//    • DHT22 / DHT11                          — T, H (checksum)
// ============================================================================

namespace Sensors {

#if defined(ESP8266)
  static constexpr uint8_t PIN_SDA  = 4;   // D2 (Wemos D1 Mini / NodeMCU)
  static constexpr uint8_t PIN_SCL  = 5;   // D1
  static constexpr uint8_t PIN_DS18 = 14;  // D5 (1-Wire, подтяжка 4.7 кОм к 3.3V)
  static constexpr uint8_t PIN_DHT  = 12;  // D6
#else
  static constexpr uint8_t PIN_SDA  = 21;  // ESP32 SDA
  static constexpr uint8_t PIN_SCL  = 22;  // ESP32 SCL
  static constexpr uint8_t PIN_DS18 = 4;   // ESP32 1-Wire
  static constexpr uint8_t PIN_DHT  = 5;   // ESP32 DHT
#endif

struct Reading {
  bool hasT = false, hasH = false, hasP = false;
  float t = NAN, h = NAN, pHpa = NAN;
  bool foundBme = false, foundBmp = false, foundAht = false, foundDs = false, foundDht = false;
  String detected;
};

static uint8_t i2cRead8(uint8_t addr, uint8_t reg) {
  Wire.beginTransmission(addr);
  Wire.write(reg);
  if (Wire.endTransmission(false) != 0) return 0;
  if (Wire.requestFrom(addr, (uint8_t)1) != 1) return 0;
  return Wire.read();
}
static bool i2cWrite8(uint8_t addr, uint8_t reg, uint8_t val) {
  Wire.beginTransmission(addr);
  Wire.write(reg);
  Wire.write(val);
  return Wire.endTransmission() == 0;
}
static bool i2cReadBuf(uint8_t addr, uint8_t reg, uint8_t *buf, size_t len) {
  Wire.beginTransmission(addr);
  Wire.write(reg);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom(addr, (uint8_t)len) != len) return false;
  for (size_t i = 0; i < len; ++i) buf[i] = Wire.read();
  return true;
}

// ---------- BME280 / BMP280 ----------
struct BmxCal {
  uint8_t addr = 0;
  uint8_t chipId = 0;
  uint16_t T1 = 0; int16_t T2 = 0, T3 = 0;
  uint16_t P1 = 0; int16_t P2 = 0, P3 = 0, P4 = 0, P5 = 0, P6 = 0, P7 = 0, P8 = 0, P9 = 0;
  uint8_t H1 = 0, H3 = 0; int16_t H2 = 0, H4 = 0, H5 = 0; int8_t H6 = 0;
};
static BmxCal bmx;

static bool probeBmx() {
  bmx = BmxCal();
  for (uint8_t addr : {(uint8_t)0x76, (uint8_t)0x77}) {
    Wire.beginTransmission(addr);
    if (Wire.endTransmission() != 0) continue;
    uint8_t id = i2cRead8(addr, 0xD0);
    if (id != 0x60 && id != 0x58 && id != 0x56 && id != 0x57) continue;
    uint8_t c1[26];
    if (!i2cReadBuf(addr, 0x88, c1, 26)) continue;
    bmx.addr = addr;
    bmx.chipId = id;
    bmx.T1 = (uint16_t)(c1[0] | (c1[1] << 8));
    bmx.T2 = (int16_t)(c1[2] | (c1[3] << 8));
    bmx.T3 = (int16_t)(c1[4] | (c1[5] << 8));
    bmx.P1 = (uint16_t)(c1[6] | (c1[7] << 8));
    bmx.P2 = (int16_t)(c1[8] | (c1[9] << 8));
    bmx.P3 = (int16_t)(c1[10] | (c1[11] << 8));
    bmx.P4 = (int16_t)(c1[12] | (c1[13] << 8));
    bmx.P5 = (int16_t)(c1[14] | (c1[15] << 8));
    bmx.P6 = (int16_t)(c1[16] | (c1[17] << 8));
    bmx.P7 = (int16_t)(c1[18] | (c1[19] << 8));
    bmx.P8 = (int16_t)(c1[20] | (c1[21] << 8));
    bmx.P9 = (int16_t)(c1[22] | (c1[23] << 8));
    if (id == 0x60) {
      bmx.H1 = c1[25];
      uint8_t c2[7];
      if (i2cReadBuf(addr, 0xE1, c2, 7)) {
        bmx.H2 = (int16_t)(c2[0] | (c2[1] << 8));
        bmx.H3 = c2[2];
        bmx.H4 = (int16_t)((c2[3] << 4) | (c2[4] & 0x0F));
        bmx.H5 = (int16_t)((c2[5] << 4) | (c2[4] >> 4));
        bmx.H6 = (int8_t)c2[6];
      }
    }
    return true;
  }
  return false;
}

static bool readBmx(float &t, float &h, float &pHpa, bool &hasH) {
  hasH = false;
  if (!bmx.addr && !probeBmx()) return false;
  if (bmx.chipId == 0x60) i2cWrite8(bmx.addr, 0xF2, 0x01);
  i2cWrite8(bmx.addr, 0xF5, 0x00);
  i2cWrite8(bmx.addr, 0xF4, 0x25);
  delay(25);
  uint8_t raw[8];
  size_t need = (bmx.chipId == 0x60) ? 8 : 6;
  if (!i2cReadBuf(bmx.addr, 0xF7, raw, need)) { bmx.addr = 0; return false; }

  int32_t adcP = ((int32_t)raw[0] << 12) | ((int32_t)raw[1] << 4) | (raw[2] >> 4);
  int32_t adcT = ((int32_t)raw[3] << 12) | ((int32_t)raw[4] << 4) | (raw[5] >> 4);
  if (adcT == 0x80000 || adcP == 0x80000) return false;

  int32_t v1 = ((((adcT >> 3) - ((int32_t)bmx.T1 << 1))) * ((int32_t)bmx.T2)) >> 11;
  int32_t v2 = (((((adcT >> 4) - ((int32_t)bmx.T1)) * ((adcT >> 4) - ((int32_t)bmx.T1))) >> 12) * ((int32_t)bmx.T3)) >> 14;
  int32_t tFine = v1 + v2;
  t = ((tFine * 5 + 128) >> 8) / 100.0f;

  int64_t p1 = (int64_t)tFine - 128000;
  int64_t p2 = p1 * p1 * (int64_t)bmx.P6;
  p2 = p2 + ((p1 * (int64_t)bmx.P5) << 17);
  p2 = p2 + (((int64_t)bmx.P4) << 35);
  p1 = ((p1 * p1 * (int64_t)bmx.P3) >> 8) + ((p1 * (int64_t)bmx.P2) << 12);
  p1 = (((((int64_t)1) << 47) + p1) * (int64_t)bmx.P1) >> 33;
  if (p1 == 0) return false;
  int64_t p = 1048576 - adcP;
  p = (((p << 31) - p2) * 3125) / p1;
  p1 = (((int64_t)bmx.P9) * (p >> 13) * (p >> 13)) >> 25;
  p2 = (((int64_t)bmx.P8) * p) >> 19;
  p = ((p + p1 + p2) >> 8) + (((int64_t)bmx.P7) << 4);
  pHpa = (float)p / 25600.0f;

  if (bmx.chipId == 0x60) {
    int32_t adcH = ((int32_t)raw[6] << 8) | raw[7];
    if (adcH != 0x8000) {
      int32_t vx = tFine - 76800;
      vx = (((((adcH << 14) - (((int32_t)bmx.H4) << 20) - (((int32_t)bmx.H5) * vx)) + 16384) >> 15) *
            (((((((vx * ((int32_t)bmx.H6)) >> 10) * (((vx * ((int32_t)bmx.H3)) >> 11) + 32768)) >> 10) + 2097152) *
                  ((int32_t)bmx.H2) + 8192) >> 14));
      vx = vx - (((((vx >> 15) * (vx >> 15)) >> 7) * ((int32_t)bmx.H1)) >> 4);
      vx = vx < 0 ? 0 : (vx > 419430400 ? 419430400 : vx);
      h = (float)(vx >> 12) / 1024.0f;
      hasH = isfinite(h) && h >= 0.f && h <= 100.f;
    }
  }
  return isfinite(t) && t >= -60.f && t <= 85.f && isfinite(pHpa) && pHpa >= 300.f && pHpa <= 1100.f;
}

// ---------- AHT20 / AHT10 (I2C 0x38) ----------
static bool ahtReady = false;
static bool probeAht() {
  Wire.beginTransmission(0x38);
  if (Wire.endTransmission() != 0) { ahtReady = false; return false; }
  if (!ahtReady) {
    Wire.beginTransmission(0x38);
    Wire.write(0xBE); Wire.write(0x08); Wire.write(0x00);
    Wire.endTransmission();
    delay(15);
    ahtReady = true;
  }
  return true;
}

static bool readAht(float &t, float &h) {
  if (!probeAht()) return false;
  Wire.beginTransmission(0x38);
  Wire.write(0xAC); Wire.write(0x33); Wire.write(0x00);
  if (Wire.endTransmission() != 0) { ahtReady = false; return false; }
  delay(85);
  uint8_t b[7];
  uint8_t got = Wire.requestFrom((uint8_t)0x38, (uint8_t)7);
  if (got < 6) { ahtReady = false; return false; }
  for (uint8_t i = 0; i < got; ++i) b[i] = Wire.read();
  if (b[0] & 0x80) return false;
  uint32_t rawH = ((uint32_t)b[1] << 12) | ((uint32_t)b[2] << 4) | (b[3] >> 4);
  uint32_t rawT = ((uint32_t)(b[3] & 0x0F) << 16) | ((uint32_t)b[4] << 8) | b[5];
  h = (float)rawH * 100.0f / 1048576.0f;
  t = (float)rawT * 200.0f / 1048576.0f - 50.0f;
  h = constrain(h, 0.f, 100.f);
  return isfinite(t) && t >= -60.f && t <= 85.f && isfinite(h);
}

// ---------- DS18B20 (1-Wire) ----------
static bool owReset(uint8_t pin) {
  pinMode(pin, OUTPUT);
  digitalWrite(pin, LOW);
  delayMicroseconds(480);
  noInterrupts();
  pinMode(pin, INPUT_PULLUP);
  delayMicroseconds(70);
  bool present = (digitalRead(pin) == LOW);
  interrupts();
  delayMicroseconds(410);
  return present;
}
static void owWriteBit(uint8_t pin, uint8_t bit) {
  noInterrupts();
  pinMode(pin, OUTPUT);
  digitalWrite(pin, LOW);
  if (bit) {
    delayMicroseconds(6);
    pinMode(pin, INPUT_PULLUP);
    interrupts();
    delayMicroseconds(64);
  } else {
    delayMicroseconds(60);
    pinMode(pin, INPUT_PULLUP);
    interrupts();
    delayMicroseconds(10);
  }
}
static uint8_t owReadBit(uint8_t pin) {
  noInterrupts();
  pinMode(pin, OUTPUT);
  digitalWrite(pin, LOW);
  delayMicroseconds(3);
  pinMode(pin, INPUT_PULLUP);
  delayMicroseconds(10);
  uint8_t r = digitalRead(pin);
  interrupts();
  delayMicroseconds(53);
  return r;
}
static void owWriteByte(uint8_t pin, uint8_t v) {
  for (uint8_t i = 0; i < 8; ++i) owWriteBit(pin, (v >> i) & 1);
}
static uint8_t owReadByte(uint8_t pin) {
  uint8_t v = 0;
  for (uint8_t i = 0; i < 8; ++i) if (owReadBit(pin)) v |= (1 << i);
  return v;
}
static uint8_t owCrc8(const uint8_t *data, size_t len) {
  uint8_t crc = 0;
  for (size_t i = 0; i < len; ++i) {
    uint8_t in = data[i];
    for (uint8_t j = 0; j < 8; ++j) {
      uint8_t mix = (crc ^ in) & 0x01;
      crc >>= 1;
      if (mix) crc ^= 0x8C;
      in >>= 1;
    }
  }
  return crc;
}
static bool readDs18b20(float &t) {
  if (!owReset(PIN_DS18)) return false;
  owWriteByte(PIN_DS18, 0xCC);
  owWriteByte(PIN_DS18, 0x44);
  delay(760);
  if (!owReset(PIN_DS18)) return false;
  owWriteByte(PIN_DS18, 0xCC);
  owWriteByte(PIN_DS18, 0xBE);
  uint8_t sc[9];
  for (int i = 0; i < 9; ++i) sc[i] = owReadByte(PIN_DS18);
  if (owCrc8(sc, 8) != sc[8]) return false;
  int16_t raw = (int16_t)(sc[0] | (sc[1] << 8));
  if (raw == 0x0550) return false;
  t = (float)raw / 16.0f;
  return isfinite(t) && t >= -55.f && t <= 85.f;
}

// ---------- DHT22 / DHT11 ----------
static bool readDht(uint8_t mode, float &t, float &h) {
  if (mode == 0) return false;
  bool isDht11 = (mode == 3);
  uint8_t d[5] = {0, 0, 0, 0, 0};

  pinMode(PIN_DHT, INPUT_PULLUP);
  delay(2);
  pinMode(PIN_DHT, OUTPUT);
  digitalWrite(PIN_DHT, LOW);
  delay(isDht11 ? 20 : 2);
  digitalWrite(PIN_DHT, HIGH);
  delayMicroseconds(30);
  pinMode(PIN_DHT, INPUT_PULLUP);

  auto waitLevel = [&](uint8_t lvl, uint32_t maxUs) -> uint32_t {
    uint32_t st = micros();
    while (digitalRead(PIN_DHT) == lvl) {
      if (micros() - st > maxUs) return 0;
    }
    return micros() - st;
  };

  noInterrupts();
  bool ok = waitLevel(HIGH, 100) && waitLevel(LOW, 120) && waitLevel(HIGH, 120);
  if (ok) {
    for (int i = 0; i < 40; ++i) {
      uint32_t lowUs = waitLevel(LOW, 100);
      uint32_t hiUs = waitLevel(HIGH, 120);
      if (!lowUs || !hiUs) { ok = false; break; }
      d[i / 8] <<= 1;
      if (hiUs > 45) d[i / 8] |= 1;
    }
  }
  interrupts();
  if (!ok) return false;
  if (((uint8_t)(d[0] + d[1] + d[2] + d[3])) != d[4]) return false;

  if (isDht11) {
    h = (float)d[0] + d[1] * 0.1f;
    t = (float)d[2] + (d[3] & 0x7F) * 0.1f;
    if (d[3] & 0x80) t = -t;
  } else {
    h = (float)(((uint16_t)d[0] << 8) | d[1]) * 0.1f;
    uint16_t rawT = ((uint16_t)(d[2] & 0x7F) << 8) | d[3];
    t = (float)rawT * 0.1f;
    if (d[2] & 0x80) t = -t;
  }
  return isfinite(t) && t >= -45.f && t <= 85.f && isfinite(h) && h >= 0.f && h <= 100.f;
}

static void begin() {
  Wire.begin(PIN_SDA, PIN_SCL);
  Wire.setClock(100000);
  pinMode(PIN_DS18, INPUT_PULLUP);
  pinMode(PIN_DHT, INPUT_PULLUP);
}

static Reading readAll(uint8_t dhtMode, bool preferDs18) {
  Reading r;
  auto addTag = [&](const char *s) {
    if (r.detected.length()) r.detected += ", ";
    r.detected += s;
  };

  float tBmx = NAN, hBmx = NAN, pBmx = NAN;
  bool bmxHasH = false;
  if (readBmx(tBmx, hBmx, pBmx, bmxHasH)) {
    if (bmx.chipId == 0x60) { r.foundBme = true; addTag("BME280"); }
    else { r.foundBmp = true; addTag("BMP280"); }
    r.hasT = true; r.t = tBmx;
    r.hasP = true; r.pHpa = pBmx;
    if (bmxHasH) { r.hasH = true; r.h = hBmx; }
  }

  float tAht = NAN, hAht = NAN;
  if (readAht(tAht, hAht)) {
    r.foundAht = true;
    addTag("AHT20");
    if (!r.foundBme) { r.hasT = true; r.t = tAht; }
    if (!r.hasH) { r.hasH = true; r.h = hAht; }
  }

  float tDs = NAN;
  if (readDs18b20(tDs)) {
    r.foundDs = true;
    addTag("DS18B20");
    if (!r.hasT || preferDs18) { r.hasT = true; r.t = tDs; }
  }

  if (dhtMode == 2 || dhtMode == 3 || (dhtMode == 1 && !r.hasH)) {
    float tDht = NAN, hDht = NAN;
    uint8_t effMode = (dhtMode == 1) ? 2 : dhtMode;
    if (readDht(effMode, tDht, hDht)) {
      r.foundDht = true;
      addTag(effMode == 3 ? "DHT11" : "DHT22");
      if (!r.hasT) { r.hasT = true; r.t = tDht; }
      if (!r.hasH) { r.hasH = true; r.h = hDht; }
    }
  }
  return r;
}

}  // namespace Sensors
