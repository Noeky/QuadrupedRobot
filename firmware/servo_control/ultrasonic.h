#pragma once
// HC-SR04 front-facing ultrasonic, Trig=GPIO33, Echo=GPIO27.
// Echo is 5 V: use a divider (e.g. 1k series + 2k to GND) before GPIO27.
// The sensor runs in a FreeRTOS task so pulseIn() never stalls the 50 Hz gait.
#include <Arduino.h>
#ifdef ESP32
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#endif

constexpr int US_TRIG_PIN = 33;
constexpr int US_ECHO_PIN = 27;

struct UsReading {
  int rawMm;
  int filteredMm;
  uint32_t stampMs;
  uint32_t sequence;
};
static UsReading usLatest = {-1, -1, 0, 0};
#ifdef ESP32
static portMUX_TYPE usMux = portMUX_INITIALIZER_UNLOCKED;
#endif

UsReading usRead() {
#ifdef ESP32
  portENTER_CRITICAL(&usMux);
#endif
  const UsReading reading = usLatest;
#ifdef ESP32
  portEXIT_CRITICAL(&usMux);
#endif
  return reading;
}

static void usPublish(int rawMm, int filteredMm) {
  const uint32_t stamp = millis();
#ifdef ESP32
  portENTER_CRITICAL(&usMux);
#endif
  usLatest = {rawMm, filteredMm, stamp, usLatest.sequence + 1};
#ifdef ESP32
  portEXIT_CRITICAL(&usMux);
#endif
}

bool usStream = false;                // periodic serial output is opt-in
uint32_t usLastPrintMs = 0;

#ifdef ESP32
static int usMedian3(int a, int b, int c) {
  if (a > b) { int t = a; a = b; b = t; }
  if (b > c) { int t = b; b = c; c = t; }
  if (a > b) { int t = a; a = b; b = t; }
  return b;
}

static void usTask(void *) {
  pinMode(US_TRIG_PIN, OUTPUT);
  pinMode(US_ECHO_PIN, INPUT);
  digitalWrite(US_TRIG_PIN, LOW);
  int samples[3] = {-1, -1, -1};
  unsigned index = 0;
  for (;;) {
    digitalWrite(US_TRIG_PIN, LOW);
    delayMicroseconds(3);
    digitalWrite(US_TRIG_PIN, HIGH);
    delayMicroseconds(10);
    digitalWrite(US_TRIG_PIN, LOW);
    const unsigned long echoUs = pulseIn(US_ECHO_PIN, HIGH, 30000UL);
    const int mm = echoUs ? int(echoUs * 0.1715f + 0.5f) : -1;
    samples[index] = mm;
    index = (index + 1) % 3;
    usPublish(mm, usMedian3(samples[0], samples[1], samples[2]));
    vTaskDelay(pdMS_TO_TICKS(100));  // 10 Hz sampling
  }
}

void usBegin() {
  pinMode(US_TRIG_PIN, OUTPUT);
  pinMode(US_ECHO_PIN, INPUT);
  digitalWrite(US_TRIG_PIN, LOW);
  xTaskCreatePinnedToCore(usTask, "us", 2048, nullptr, 1, nullptr, 0);
}
#else
inline void usSetMockMm(int mm) { usPublish(mm, mm); }
inline void usBegin() {}
#endif

void usPrint(const UsReading &reading) {
  Serial.printf("US,%lu,%d\n", (unsigned long)reading.stampMs, reading.filteredMm);
}

void usStreamTick() {
  if (!usStream) return;
  const uint32_t now = millis();
  if (now - usLastPrintMs >= 200) {  // 5 Hz serial stream
    usLastPrintMs = now;
    usPrint(usRead());
  }
}

bool usCommand(const String &cmd) {
  if (cmd == "us" || cmd == "dist") {
    const UsReading reading = usRead();
    usPrint(reading);
    reply(reading.filteredMm < 0 ? "US: no echo." : "US printed.");
    return true;
  }
  if (cmd == "us stream on") { usStream = true; reply("US stream on."); return true; }
  if (cmd == "us stream off") { usStream = false; reply("US stream off."); return true; }
  if (cmd == "us stream") { reply(usStream ? "US stream on." : "US stream off."); return true; }
  return false;
}
