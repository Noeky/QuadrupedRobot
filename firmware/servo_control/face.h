#pragma once

#ifdef ESP32
#include <atomic>
#include <U8g2lib.h>
#include <Wire.h>

enum class Mouth : uint32_t { Smile, Walking, Turning, Wave, Obstacle, Hold };

constexpr uint8_t OLED_I2C_ADDRESS = 0x3C;
constexpr uint32_t FACE_FRAME_MS = 160;
constexpr uint32_t OBSTACLE_BEEP_MS = 120;
std::atomic<Mouth> faceMouth{Mouth::Smile};
U8G2_SSD1306_128X64_NONAME_F_HW_I2C faceDisplay(U8G2_R0, U8X8_PIN_NONE, OLED_SCL_PIN, OLED_SDA_PIN);
bool faceBeeping = false;
uint32_t faceBeepStart = 0;
AvoidPhase faceLastAvoidPhase = AVOID_IDLE;

Mouth currentMouth() {
  if (avoidPhase==AVOID_HOLD) return Mouth::Hold;
  if (avoidPhase!=AVOID_IDLE) return Mouth::Obstacle;
  if (waving) return Mouth::Wave;
  if (turning || (walking && fabsf(walkTurnTarget)>.05f)) return Mouth::Turning;
  return walking ? Mouth::Walking : Mouth::Smile;
}

void drawMouth(Mouth mouth, bool open) {
  faceDisplay.clearBuffer();
  switch (mouth) {
    case Mouth::Smile:
      faceDisplay.drawEllipse(64,26,34,16,U8G2_DRAW_LOWER_LEFT | U8G2_DRAW_LOWER_RIGHT);
      faceDisplay.drawEllipse(64,27,34,16,U8G2_DRAW_LOWER_LEFT | U8G2_DRAW_LOWER_RIGHT);
      faceDisplay.drawEllipse(64,28,34,16,U8G2_DRAW_LOWER_LEFT | U8G2_DRAW_LOWER_RIGHT);
      break;
    case Mouth::Walking:
      faceDisplay.drawEllipse(64,32,29,open ? 10 : 3,U8G2_DRAW_ALL);
      faceDisplay.drawEllipse(64,32,28,open ? 9 : 2,U8G2_DRAW_ALL);
      break;
    case Mouth::Turning:
      faceDisplay.drawRFrame(40,28,48,9,4);
      faceDisplay.drawRFrame(41,29,46,7,3);
      break;
    case Mouth::Wave:
      faceDisplay.drawFilledEllipse(64,32,31,open ? 16 : 11,U8G2_DRAW_ALL);
      faceDisplay.setDrawColor(0);
      faceDisplay.drawHLine(43,29,43);
      faceDisplay.setDrawColor(1);
      break;
    case Mouth::Obstacle:
      faceDisplay.drawEllipse(64,32,open ? 17 : 14,open ? 21 : 18,U8G2_DRAW_ALL);
      faceDisplay.drawEllipse(64,32,open ? 16 : 13,open ? 20 : 17,U8G2_DRAW_ALL);
      break;
    case Mouth::Hold:
      faceDisplay.drawEllipse(64,41,32,14,U8G2_DRAW_UPPER_LEFT | U8G2_DRAW_UPPER_RIGHT);
      faceDisplay.drawEllipse(64,40,32,14,U8G2_DRAW_UPPER_LEFT | U8G2_DRAW_UPPER_RIGHT);
      faceDisplay.drawEllipse(64,39,32,14,U8G2_DRAW_UPPER_LEFT | U8G2_DRAW_UPPER_RIGHT);
      break;
  }
  faceDisplay.sendBuffer();
}

// Wire writes can take longer than one walking frame. Keep them off the gait loop.
void faceDisplayTask(void *) {
  Wire.begin(OLED_SDA_PIN,OLED_SCL_PIN);
  Wire.beginTransmission(OLED_I2C_ADDRESS);
  if (Wire.endTransmission()!=0) {
    vTaskDelete(nullptr);
    return;
  }
  faceDisplay.setI2CAddress(OLED_I2C_ADDRESS << 1);
  faceDisplay.setBusClock(400000);
  faceDisplay.begin();

  Mouth previous = faceMouth.load();
  bool open = false;
  drawMouth(previous,open);
  for (;;) {
    vTaskDelay(pdMS_TO_TICKS(FACE_FRAME_MS));
    const Mouth current = faceMouth.load();
    if (current!=previous) {
      open = false;
    } else if (current==Mouth::Walking || current==Mouth::Wave || current==Mouth::Obstacle) {
      open = !open;
    } else {
      continue;
    }
    drawMouth(current,open);
    previous = current;
  }
}

void setupFace() {
  pinMode(BUZZER_SIGNAL_PIN,OUTPUT);
  digitalWrite(BUZZER_SIGNAL_PIN,BUZZER_ACTIVE_HIGH ? LOW : HIGH);
  xTaskCreatePinnedToCore(faceDisplayTask,"mouth",4096,nullptr,1,nullptr,0);
}

void updateFace() {
  faceMouth.store(currentMouth());
  const uint32_t now = millis();
  if (avoidPhase==AVOID_STAND && faceLastAvoidPhase!=AVOID_STAND) {
    digitalWrite(BUZZER_SIGNAL_PIN,BUZZER_ACTIVE_HIGH ? HIGH : LOW);
    faceBeepStart = now;
    faceBeeping = true;
  }
  faceLastAvoidPhase = avoidPhase;
  if (faceBeeping && now-faceBeepStart>=OBSTACLE_BEEP_MS) {
    digitalWrite(BUZZER_SIGNAL_PIN,BUZZER_ACTIVE_HIGH ? LOW : HIGH);
    faceBeeping = false;
  }
}
#else
inline void setupFace() {}
inline void updateFace() {}
#endif
