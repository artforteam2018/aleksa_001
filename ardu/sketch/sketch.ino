#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <WiFi.h>
#include <WebServer.h>
#include <ESPmDNS.h>
#include <ESP32Servo.h>

// Два сервопривода: ШИМ-сигнал на GPIO 
#define SERVO1_PIN 25
#define SERVO2_PIN 26
#define SERVO_MIN_US 500
#define SERVO_MAX_US 2500
// Механический центр покачивания (0–180°).
#define SERVO1_CENTER 180 //ROUTE 
#define SERVO2_CENTER 90 //DOWN
// Плавное покачивание влево-вправо вокруг центра (servoAngle1/2 из /servo и S:, по умолчанию = *_CENTER).
#define SERVO_SWING_AMPLITUDE_2 1
#define SERVO_SWING_AMPLITUDE 1
#define SERVO_SWING_RAD_PER_MS_2 0.0010f
#define SERVO_SWING_RAD_PER_MS 0.0020f

Servo servo1;
Servo servo2;
int servoAngle1 = SERVO1_CENTER;
int servoAngle2 = SERVO2_CENTER;

#if __has_include("wifi_config.h")
  #include "wifi_config.h"
#else
  #define WIFI_SSID ""
  #define WIFI_PASSWORD ""
#endif

#define OLED_WIDTH  128
#define OLED_HEIGHT 64

TwoWire I2C_1 = TwoWire(0);
TwoWire I2C_2 = TwoWire(1);

Adafruit_SSD1306 eye1(OLED_WIDTH, OLED_HEIGHT, &I2C_1, -1);
Adafruit_SSD1306 eye2(OLED_WIDTH, OLED_HEIGHT, &I2C_2, -1);

WebServer server(80);

int pupilX1 = 64, pupilY1 = 32;
int pupilX2 = 64, pupilY2 = 32;
int targetX = 64, targetY = 32;
bool externalLook = false;
unsigned long lastExternalLook = 0;

enum Emotion {
  EMO_NEUTRAL = 0,
  EMO_HAPPY,
  EMO_SAD,
  EMO_ANGRY,
  EMO_SURPRISED,
  EMO_SLY,
  EMO_THINKING,
  EMO_SLEEPING,
  EMO_LAUGH,
  EMO_LISTENING
};

Emotion currentEmotion = EMO_NEUTRAL;
unsigned long sleepAnimStart = 0;
unsigned long thinkAnimStart = 0;
bool mdnsStarted = false;
bool httpServerStarted = false;
// Покачивание серво; выключается face_tracker при поиске лица (POST /servo_wobble off).
bool servoWobbleEnabled = true;

void setEmotion(Emotion emo);
void startMdnsIfNeeded();
void setupHttpServer();
void applyServoAngles(int a1, int a2);
void refreshServosWithWobble();

void drawEye(Adafruit_SSD1306 &display, int px, int py, Emotion emo, bool isLeft, uint8_t blinkPhase) {
  display.clearDisplay();
  const int cx = 64;
  const int cy = 32;
  unsigned long t = millis();

  switch (emo) {
    case EMO_NEUTRAL: {
      int breath = (int)(sin(t * 0.0018) * 1.2);
      int browShift = (int)(sin(t * 0.0012 + (isLeft ? 0 : 1.0)) * 1.0);

      display.drawLine(38, 10 + browShift, 54, 6 + browShift, SSD1306_WHITE);
      display.drawPixel(55, 6 + browShift, SSD1306_WHITE);
      display.drawLine(74, 6 + browShift, 90, 10 + browShift, SSD1306_WHITE);
      display.drawPixel(73, 6 + browShift, SSD1306_WHITE);

      if (blinkPhase == 4) {
        display.fillRect(22, cy-2, 84, 4, SSD1306_WHITE);
        display.drawFastHLine(26, cy+3, 76, SSD1306_WHITE);
      } else if (blinkPhase == 3 || blinkPhase == 5) {
        display.fillRoundRect(34, cy-6, 60, 14, 7, SSD1306_WHITE);
        display.fillCircle(px, cy, 4, SSD1306_BLACK);
        display.fillCircle(px-2, cy-2, 1, SSD1306_WHITE);
      } else {
        display.fillRoundRect(24, cy-14 + breath, 80, 28 - breath, 14, SSD1306_WHITE);
        display.fillCircle(px, py + breath, 10, SSD1306_BLACK);
        display.fillCircle(px-3, py-3 + breath, 2, SSD1306_WHITE);
        display.drawCircle(px, py + breath, 10, SSD1306_WHITE);
        int glintPhase = (t / 80) % 60;
        if (glintPhase < 6) {
          display.drawPixel(px+4, py-1 + breath, SSD1306_WHITE);
        }
      }
      break;
    }
case EMO_HAPPY: {
      float ph = sin(t * 0.005);
      int bounce = (int)(ph * 2);
      int browWiggle = (int)(sin(t * 0.007) * 1);

      unsigned long excitedCycle = t % 4500;
      int excited = 0;
      if (excitedCycle < 280) {
        excited = (int)(sin(excitedCycle * 3.14159f / 280.0f) * 4);
      }

      display.drawLine(36 + browWiggle, 10 - excited, 54, 4 - excited, SSD1306_WHITE);
      display.drawLine(36 + browWiggle, 11 - excited, 54, 5 - excited, SSD1306_WHITE);
      display.drawPixel(55, 4 - excited, SSD1306_WHITE);
      display.drawLine(74, 4 - excited, 92 - browWiggle, 10 - excited, SSD1306_WHITE);
      display.drawLine(74, 5 - excited, 92 - browWiggle, 11 - excited, SSD1306_WHITE);
      display.drawPixel(73, 4 - excited, SSD1306_WHITE);

      int dilate = (int)((ph + 1.0f) * 0.5f) + excited / 2;
      display.fillRoundRect(22, cy - 14 - dilate + bounce, 84, 28 + dilate * 2, 14, SSD1306_WHITE);

      int bx = (int)(sin(t * 0.014) * 2);
      int by = (int)(sin(t * 0.019) * 2);
      int pupilCX = px + bx;
      int pupilCY = py + by + bounce;
      int pupilR = 10 + excited / 2;
      display.fillCircle(pupilCX, pupilCY, pupilR, SSD1306_BLACK);

      int hilightR = 4 + (int)((sin(t * 0.012) + 1.0f) * 0.5f) + excited / 3;
      display.fillCircle(pupilCX - 3, pupilCY - 3, hilightR, SSD1306_WHITE);
      display.fillCircle(pupilCX - 4, pupilCY - 4, 1, SSD1306_BLACK);

      int twinkPhase = (t / 100) % 28;
      if (twinkPhase < 14) {
        display.fillCircle(pupilCX + 4, pupilCY + 3, 1, SSD1306_WHITE);
      }

      int sparkPhase = (t / 100) % 40;
      if (sparkPhase < 12) {
        int ssx = isLeft ? 12 : 114;
        int ssy = 14 + sparkPhase / 2;
        display.drawFastHLine(ssx-2, ssy, 5, SSD1306_WHITE);
        display.drawFastVLine(ssx, ssy-2, 5, SSD1306_WHITE);
        display.drawPixel(ssx-1, ssy-1, SSD1306_WHITE);
        display.drawPixel(ssx+1, ssy+1, SSD1306_WHITE);
      }
      if (sparkPhase > 18 && sparkPhase < 28) {
        int ssx2 = isLeft ? 22 : 104;
        int ssy2 = 50 - (sparkPhase - 18);
        display.drawFastHLine(ssx2-1, ssy2, 3, SSD1306_WHITE);
        display.drawFastVLine(ssx2, ssy2-1, 3, SSD1306_WHITE);
      }
      if (sparkPhase > 30) {
        int ssx3 = isLeft ? 6 : 120;
        display.drawPixel(ssx3,     30, SSD1306_WHITE);
        display.drawPixel(ssx3 + 1, 31, SSD1306_WHITE);
        display.drawPixel(ssx3 - 1, 31, SSD1306_WHITE);
        display.drawPixel(ssx3,     32, SSD1306_WHITE);
      }
      break;
    }
    case EMO_SAD: {
      int droop = 2 + (int)((sin(t * 0.0014) + 1.0f) * 1.5f);
      int sway = (int)(sin(t * 0.001) * 1);
      int tremble = (int)(sin(t * 0.018) * 1);

      if (isLeft) {
        for (int k = 0; k < 4; k++) {
          display.drawLine(30 + sway, 18 + droop + k, 60 + sway, 4 + droop + k, SSD1306_WHITE);
        }
        display.fillCircle(60 + sway, 5 + droop, 1, SSD1306_WHITE);
      } else {
        for (int k = 0; k < 4; k++) {
          display.drawLine(68 + sway, 4 + droop + k, 98 + sway, 18 + droop + k, SSD1306_WHITE);
        }
        display.fillCircle(68 + sway, 5 + droop, 1, SSD1306_WHITE);
      }

      int eyeT = cy - 4 + droop;
      int eyeH = 18;
      display.fillRoundRect(26 + tremble, eyeT, 76, eyeH, 8, SSD1306_WHITE);

      if (isLeft) {
        display.fillTriangle(24, eyeT - 1, 60, eyeT - 1, 24, eyeT + 6, SSD1306_BLACK);
        display.drawLine(28, eyeT + 6, 50, eyeT + 2, SSD1306_WHITE);
        display.drawLine(28, eyeT + 7, 50, eyeT + 3, SSD1306_WHITE);
        display.drawLine(50, eyeT + 2, 102, eyeT + 5, SSD1306_WHITE);
        display.drawLine(50, eyeT + 3, 102, eyeT + 6, SSD1306_WHITE);
      } else {
        display.fillTriangle(68, eyeT - 1, 104, eyeT - 1, 104, eyeT + 6, SSD1306_BLACK);
        display.drawLine(26, eyeT + 5, 78, eyeT + 2, SSD1306_WHITE);
        display.drawLine(26, eyeT + 6, 78, eyeT + 3, SSD1306_WHITE);
        display.drawLine(78, eyeT + 2, 100, eyeT + 6, SSD1306_WHITE);
        display.drawLine(78, eyeT + 3, 100, eyeT + 7, SSD1306_WHITE);
      }

      int pupilCX = px + sway + tremble;
      int pupilCY = constrain(py + droop, eyeT + 4, eyeT + eyeH - 4);
      display.fillCircle(pupilCX, pupilCY, 5, SSD1306_BLACK);
      display.fillCircle(pupilCX - 2, pupilCY - 1, 1, SSD1306_WHITE);

      for (int t2 = 0; t2 < 2; t2++) {
        unsigned long tearPeriod = 2000;
        unsigned long offset = (isLeft ? 0 : 1000) + (unsigned long)t2 * 1000;
        unsigned long tt = (t + offset) % tearPeriod;
        if (tt < 1500) {
          int tearX = isLeft ? cx - 18 + tremble : cx + 18 - tremble;
          int tearY = eyeT + eyeH + 1 + (int)(tt / 28);
          if (tearY < OLED_HEIGHT) {
            display.fillCircle(tearX, tearY, 2, SSD1306_WHITE);
            display.fillTriangle(tearX-2, tearY-1, tearX+2, tearY-1, tearX, tearY-5, SSD1306_WHITE);
          }
        }
      }
      break;
    }
    case EMO_ANGRY: {
      int sx = (int)(sin(t * 0.06) * 1.0f);
      int sy = (int)(cos(t * 0.05) * 1.0f);
      int browPulse = (int)((sin(t * 0.009) + 1.0f) * 1.0f);

      if (isLeft) {
        for (int k = 0; k < 4; k++) {
          display.drawLine(28 + sx, 4 - browPulse + k, 60 + sx, 18 + browPulse + k, SSD1306_WHITE);
        }
      } else {
        for (int k = 0; k < 4; k++) {
          display.drawLine(68 + sx, 18 + browPulse + k, 100 + sx, 4 - browPulse + k, SSD1306_WHITE);
        }
      }

      int eyeL = 24 + sx;
      int eyeR = 104 + sx;
      int eyeT = cy - 12 + sy;
      int eyeB = cy + 12 + sy;
      display.fillRoundRect(eyeL, eyeT, eyeR - eyeL, eyeB - eyeT, 6, SSD1306_WHITE);

      int slantDepth = 14;
      if (isLeft) {
        display.fillTriangle(eyeL - 1, eyeT - 2,
                             eyeR + 1, eyeT - 2,
                             eyeR + 1, eyeT + slantDepth,
                             SSD1306_BLACK);
        display.drawLine(eyeL, eyeT + 1, eyeR, eyeT + slantDepth, SSD1306_WHITE);
        display.drawLine(eyeL, eyeT + 2, eyeR, eyeT + slantDepth + 1, SSD1306_WHITE);
        display.drawLine(eyeL, eyeT + 3, eyeR, eyeT + slantDepth + 2, SSD1306_WHITE);
      } else {
        display.fillTriangle(eyeL - 1, eyeT - 2,
                             eyeR + 1, eyeT - 2,
                             eyeL - 1, eyeT + slantDepth,
                             SSD1306_BLACK);
        display.drawLine(eyeR, eyeT + 1, eyeL, eyeT + slantDepth, SSD1306_WHITE);
        display.drawLine(eyeR, eyeT + 2, eyeL, eyeT + slantDepth + 1, SSD1306_WHITE);
        display.drawLine(eyeR, eyeT + 3, eyeL, eyeT + slantDepth + 2, SSD1306_WHITE);
      }

      int pupilCX = px + sx;
      int pupilCY = constrain(py + sy, eyeT + slantDepth + 2, eyeB - 6);
      display.fillCircle(pupilCX, pupilCY, 6, SSD1306_BLACK);
      display.fillCircle(pupilCX - 2, pupilCY - 2, 1, SSD1306_WHITE);

      int steamPhase = (t / 80) % 24;
      int puffX = isLeft ? 6 : 122;
      int puffY = 4 + steamPhase;
      if (steamPhase < 18) {
        display.drawCircle(puffX, puffY, 2, SSD1306_WHITE);
      }
      if (steamPhase > 6 && steamPhase < 20) {
        display.drawCircle(puffX + (isLeft ? 5 : -5), puffY - 4, 1, SSD1306_WHITE);
      }

      int markPhase = (t / 180) % 8;
      if (markPhase < 4) {
        int mx = isLeft ? 96 : 24;
        int my = 50;
        display.drawLine(mx,     my,     mx + 5, my + 5, SSD1306_WHITE);
        display.drawLine(mx + 5, my,     mx,     my + 5, SSD1306_WHITE);
        display.drawLine(mx + 1, my,     mx + 6, my + 5, SSD1306_WHITE);
        display.drawLine(mx + 6, my,     mx + 1, my + 5, SSD1306_WHITE);
      }
      break;
    }
    case EMO_SURPRISED: {
      int browY = 4 + (int)(sin(t * 0.005) * 1);
      int eyeR = 17;
      int eyeCY = cy + 4;

      display.drawLine(36, browY,   58, browY,   SSD1306_WHITE);
      display.drawLine(36, browY+1, 58, browY+1, SSD1306_WHITE);
      display.drawLine(36, browY+2, 58, browY+2, SSD1306_WHITE);
      display.drawLine(70, browY,   92, browY,   SSD1306_WHITE);
      display.drawLine(70, browY+1, 92, browY+1, SSD1306_WHITE);
      display.drawLine(70, browY+2, 92, browY+2, SSD1306_WHITE);

      display.fillCircle(cx, eyeCY, eyeR, SSD1306_WHITE);
      display.drawCircle(cx, eyeCY, eyeR + 1, SSD1306_WHITE);

      int wobbleX = (int)(sin(t * 0.012) * 3);
      int wobbleY = (int)(cos(t * 0.014) * 2);
      int pupilR = 5;
      int dx = px + wobbleX;
      int dy = py + wobbleY;
      int maxOff = eyeR - pupilR - 1;
      dx = constrain(dx, cx - maxOff, cx + maxOff);
      dy = constrain(dy, eyeCY - maxOff, eyeCY + maxOff);
      display.fillCircle(dx, dy, pupilR, SSD1306_BLACK);
      display.fillCircle(dx - 2, dy - 2, 1, SSD1306_WHITE);

      int markPhase = (t / 200) % 10;
      if (markPhase < 5) {
        int mx = isLeft ? 12 : 116;
        display.fillRect(mx, 22, 2, 8, SSD1306_WHITE);
        display.fillRect(mx, 32, 2, 2, SSD1306_WHITE);
      }
      break;
    }
    case EMO_SLY: {
      int lookX = (int)(sin(t * 0.002) * 4);

      if (isLeft) {
        int browWiggle = (int)(sin(t * 0.003) * 1);
        display.drawLine(38, 10 + browWiggle, 54, 6 + browWiggle, SSD1306_WHITE);
        display.drawLine(38, 11 + browWiggle, 54, 7 + browWiggle, SSD1306_WHITE);
        display.drawPixel(55, 6 + browWiggle, SSD1306_WHITE);
        display.fillRoundRect(24, cy-14, 80, 28, 14, SSD1306_WHITE);
        display.fillRect(24, cy-14, 80, 8, SSD1306_BLACK);
        display.drawFastHLine(24, cy-6, 80, SSD1306_WHITE);
        display.fillCircle(px + lookX, py, 10, SSD1306_BLACK);
        display.fillCircle(px-3 + lookX, py-3, 2, SSD1306_WHITE);
      } else {
        float wp = (sin(t * 0.0035) + 1.0f) * 0.5f;
        int wink = (int)(wp * 6);
        display.drawLine(74, 12 - wink/2, 90, 8 - wink/2, SSD1306_WHITE);
        display.drawLine(74, 13 - wink/2, 90, 9 - wink/2, SSD1306_WHITE);
        int slitH = 14 - wink;
        if (slitH < 4) slitH = 4;
        display.fillRoundRect(24, cy - slitH/2, 80, slitH, 6, SSD1306_WHITE);
        if (wink < 4) {
          display.fillCircle(px + lookX, cy, 5, SSD1306_BLACK);
          display.fillCircle(px-1 + lookX, cy-1, 1, SSD1306_WHITE);
        }
      }
      break;
    }
    case EMO_THINKING: {
      unsigned long ta = t - thinkAnimStart;

      if (isLeft) {
        int raise = 5 + (int)(sin(ta * 0.003) * 2);
        for (int k = 0; k < 3; k++) {
          display.drawLine(36, 14 - raise + k, 56, 8 - raise + k, SSD1306_WHITE);
        }
      } else {
        int wobble = (int)(sin(ta * 0.003) * 1);
        for (int k = 0; k < 2; k++) {
          display.drawLine(72, 8 + wobble + k, 94, 10 + wobble + k, SSD1306_WHITE);
        }
      }

      display.fillRoundRect(24, cy-13, 80, 26, 11, SSD1306_WHITE);

      int gazeX = (int)(sin(ta * 0.0012) * 3);
      int gazeY = (int)(sin(ta * 0.001) * 2);
      int thinkX = px + gazeX;
      int thinkY = py + gazeY;
      display.fillCircle(thinkX, thinkY, 9, SSD1306_BLACK);
      display.fillCircle(thinkX-3, thinkY-3, 2, SSD1306_WHITE);

      int lidH = 12 + (int)((sin(ta * 0.002) + 1.0f) * 1.5f);
      display.fillRect(24, cy-13, 80, lidH, SSD1306_BLACK);
      display.drawFastHLine(24, cy-13 + lidH, 80, SSD1306_WHITE);

      int lowerH = 4 + (int)((sin(ta * 0.0025) + 1.0f) * 1.0f);
      display.fillRect(24, cy + 13 - lowerH, 80, lowerH, SSD1306_BLACK);
      display.drawFastHLine(24, cy + 13 - lowerH, 80, SSD1306_WHITE);

      int dotPhase = (ta / 380) % 6;
      if (!isLeft) {
        if (dotPhase >= 1) display.fillCircle(108, 24, 1, SSD1306_WHITE);
        if (dotPhase >= 2) display.fillCircle(116, 16, 2, SSD1306_WHITE);
        if (dotPhase >= 3) {
          display.setTextSize(1);
          display.setTextColor(SSD1306_WHITE);
          display.setCursor(118, 2);
          display.print("?");
        }
      } else {
        if (dotPhase >= 1) display.fillCircle(20, 24, 1, SSD1306_WHITE);
        if (dotPhase >= 2) display.fillCircle(12, 16, 2, SSD1306_WHITE);
      }
      break;
    }
    case EMO_SLEEPING: {
      unsigned long ta = t - sleepAnimStart;
      int breath = (int)(sin(ta * 0.0016) * 1.2);

      display.fillRect(20, cy-2 + breath, 88, 4, SSD1306_WHITE);
      for (int i = 0; i < 6; i++) {
        int lx = 28 + i * 12;
        display.drawLine(lx, cy+2 + breath, lx-2, cy+5 + breath, SSD1306_WHITE);
      }

      if ((ta % 5000) < 250) {
        display.fillRoundRect(24, cy-6 + breath, 80, 10, 4, SSD1306_WHITE);
      }
      if ((ta % 7000) > 6800) {
        display.drawFastHLine(20, cy-2 + breath, 88, SSD1306_BLACK);
      }

      if (isLeft) {
        display.setTextSize(1);
        display.setTextColor(SSD1306_WHITE);
        for (int i = 0; i < 3; i++) {
          unsigned long zt = ta + i * 1400;
          int zPhase = (int)((zt / 40) % 80);
          int zy = 32 - zPhase / 2;
          int zx = 80 + zPhase / 3;
          if (zy >= 0 && zy < OLED_HEIGHT - 8 && zx < OLED_WIDTH - 8) {
            display.setCursor(zx, zy);
            display.print(i == 2 ? "Z" : "z");
          }
        }
        display.setTextSize(2);
        int bigPhase = (int)((ta / 50) % 120);
        int bzy = 40 - bigPhase / 3;
        int bzx = 70 + bigPhase / 4;
        if (bzy >= 0 && bzy < OLED_HEIGHT - 14 && bzx < OLED_WIDTH - 14) {
          display.setCursor(bzx, bzy);
          display.print("Z");
        }
      }
      break;
    }
    case EMO_LAUGH: {
      float ph = sin(t * 0.014);
      int bounce = (int)(ph * 4);
      int shake = (int)(sin(t * 0.025) * 1);

      display.drawLine(34 + shake, 4 + bounce/2, 54 + shake, 1 + bounce/2, SSD1306_WHITE);
      display.drawLine(34 + shake, 5 + bounce/2, 54 + shake, 2 + bounce/2, SSD1306_WHITE);
      display.drawLine(74 + shake, 1 + bounce/2, 94 + shake, 4 + bounce/2, SSD1306_WHITE);
      display.drawLine(74 + shake, 2 + bounce/2, 94 + shake, 5 + bounce/2, SSD1306_WHITE);

      int peakY = cy - 4 + bounce;
      int sideY = cy + 8 + bounce;
      int peakX = cx + shake;
      for (int k = 0; k < 5; k++) {
        display.drawLine(peakX - 26, sideY + k, peakX, peakY + k, SSD1306_WHITE);
        display.drawLine(peakX, peakY + k, peakX + 26, sideY + k, SSD1306_WHITE);
      }

      for (int t2 = 0; t2 < 2; t2++) {
        unsigned long offset = (isLeft ? 0 : 600) + (unsigned long)t2 * 700;
        unsigned long tt = (t + offset) % 1400;
        if (tt < 1100) {
          int tx = isLeft ? peakX - 22 : peakX + 22;
          int ty = sideY + 4 + (int)(tt / 22);
          if (ty < OLED_HEIGHT) {
            display.fillCircle(tx, ty, 2, SSD1306_WHITE);
            display.fillTriangle(tx-2, ty-1, tx+2, ty-1, tx, ty-5, SSD1306_WHITE);
          }
        }
      }

      int slX = isLeft ? 2 : OLED_WIDTH - 8;
      if ((t / 80) % 2) {
        display.drawFastHLine(slX, cy - 14, 6, SSD1306_WHITE);
        display.drawFastHLine(slX, cy,      6, SSD1306_WHITE);
        display.drawFastHLine(slX, cy + 14, 6, SSD1306_WHITE);
      }

      display.setTextSize(2);
      display.setTextColor(SSD1306_WHITE);
      int haPhase = (int)((t / 25) % 60);
      int hax = (isLeft ? 8 : 100) + (int)(sin(t * 0.005) * 2);
      int hay = 48 - haPhase;
      if (hay > 2 && hay < OLED_HEIGHT - 14) {
        display.setCursor(hax, hay);
        display.print("HA");
      }
      break;
    }
    case EMO_LISTENING: {
      int alert = (int)((sin(t * 0.005) + 1.0f) * 0.8f);
      int pulseX = (int)(sin(t * 0.008) * 3);

      display.drawLine(38, 9 - alert, 56, 6 - alert, SSD1306_WHITE);
      display.drawLine(38, 10 - alert, 56, 7 - alert, SSD1306_WHITE);
      display.drawLine(72, 6 - alert, 90, 9 - alert, SSD1306_WHITE);
      display.drawLine(72, 7 - alert, 90, 10 - alert, SSD1306_WHITE);

      display.fillRoundRect(28, cy - 12 - alert, 72, 24 + alert * 2, 12, SSD1306_WHITE);
      display.fillCircle(px + pulseX, py, 8, SSD1306_BLACK);
      display.fillCircle(px - 3 + pulseX, py - 3, 2, SSD1306_WHITE);
      display.drawCircle(px + pulseX, py, 8, SSD1306_WHITE);

      int earCX = isLeft ? 10 : OLED_WIDTH - 11;
      int earCY = cy;
      int earWobble = (int)(sin(t * 0.012) * 1);

      display.drawCircle(earCX, earCY + earWobble, 7, SSD1306_WHITE);
      display.drawCircle(earCX, earCY + earWobble, 5, SSD1306_WHITE);
      display.fillCircle(earCX, earCY + earWobble, 1, SSD1306_WHITE);
      if (isLeft) {
        display.drawFastVLine(earCX + 3, earCY - 1 + earWobble, 3, SSD1306_WHITE);
      } else {
        display.drawFastVLine(earCX - 3, earCY - 1 + earWobble, 3, SSD1306_WHITE);
      }

      int wavePhase = (t / 50) % 36;
      for (int i = 0; i < 3; i++) {
        int phase = (wavePhase + i * 12) % 36;
        if (phase < 18) {
          int wr = phase + 8;
          int wx = isLeft ? earCX - 1 : earCX + 1;
          for (int a = -28; a <= 28; a += 3) {
            float rad = a * 0.0174533f;
            int dx = (int)(cos(rad) * wr) * (isLeft ? -1 : 1);
            int dy = (int)(sin(rad) * wr);
            int px = wx + dx;
            int py = earCY + dy;
            if (px >= 0 && px < OLED_WIDTH && py >= 0 && py < OLED_HEIGHT) {
              display.drawPixel(px, py, SSD1306_WHITE);
            }
          }
        }
      }

      int dotPhase = (t / 180) % 8;
      int dotBaseX = isLeft ? 24 : OLED_WIDTH - 25;
      int dotDir = isLeft ? 1 : -1;
      for (int i = 0; i < 3; i++) {
        if (dotPhase >= i + 1) {
          display.fillCircle(dotBaseX + i * 4 * dotDir, OLED_HEIGHT - 6, 1, SSD1306_WHITE);
        }
      }
      break;
    }
  }
  display.display();
}

void ensureWifi() {
  if (WiFi.status() == WL_CONNECTED) {
    return;
  }
  if (strlen(WIFI_SSID) == 0) {
    Serial.println("WiFi credentials are empty");
    return;
  }

  Serial.println("WiFi connecting, SSID: " + String(WIFI_SSID));
  WiFi.persistent(false);
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);
  WiFi.setAutoReconnect(true);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  Serial.print("WiFi connecting");
  unsigned long start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < 12000) {
    delay(250);
    Serial.print(".");
  }
  Serial.println();
  if (WiFi.status() == WL_CONNECTED) {
    Serial.print("WiFi OK: ");
    Serial.println(WiFi.localIP());
  } else {
    Serial.println("WiFi failed");
  }
}

void keepWifiAlive() {
  static unsigned long lastCheck = 0;
  static wl_status_t lastStatus = WL_IDLE_STATUS;

  if (millis() - lastCheck < 5000) return;
  lastCheck = millis();

  wl_status_t status = WiFi.status();
  if (status != lastStatus) {
    Serial.print("WiFi status: ");
    Serial.println((int)status);
    lastStatus = status;
  }

  if (status != WL_CONNECTED) {
    Serial.println("WiFi reconnecting...");
    WiFi.disconnect();
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  } else {
    startMdnsIfNeeded();
    if (!httpServerStarted) setupHttpServer();
  }
}

String requestBody() {
  if (server.hasArg("plain")) return server.arg("plain");
  if (server.hasArg("value")) return server.arg("value");
  return "";
}

void sendOk(String body) {
  server.sendHeader("Access-Control-Allow-Origin", "*");
  server.send(200, "text/plain", body);
}

void handleRoot() {
  String body = "voice-robot OK\n";
  body += "IP: " + WiFi.localIP().toString() + "\n";
  body += "Status: /status\n";
  body += "Servos POST /servo: центр angle1,angle2 (0-180); покачивание POST /servo_wobble on|off\n";
  server.send(200, "text/plain", body);
}

void handleStatus() {
  String json = "{";
  json += "\"wifi\":" + String(WiFi.status() == WL_CONNECTED ? "true" : "false") + ",";
  json += "\"ip\":\"" + WiFi.localIP().toString() + "\",";
  json += "\"emotion\":" + String((int)currentEmotion) + ",";
  json += "\"servo1\":" + String(servoAngle1) + ",";
  json += "\"servo2\":" + String(servoAngle2) + ",";
  json += "\"servo_wobble\":" + String(servoWobbleEnabled ? "true" : "false");
  json += "}";
  server.send(200, "application/json", json);
}

void handleEmotion() {
  String cmd = requestBody();
  cmd.trim();
  if (cmd == "n") setEmotion(EMO_NEUTRAL);
  else if (cmd == "h") setEmotion(EMO_HAPPY);
  else if (cmd == "s") setEmotion(EMO_SAD);
  else if (cmd == "a") setEmotion(EMO_ANGRY);
  else if (cmd == "u") setEmotion(EMO_SURPRISED);
  else if (cmd == "y") setEmotion(EMO_SLY);
  else if (cmd == "t") setEmotion(EMO_THINKING);
  else if (cmd == "z") setEmotion(EMO_SLEEPING);
  else if (cmd == "l") setEmotion(EMO_LAUGH);
  else if (cmd == "i") setEmotion(EMO_LISTENING);
  sendOk("emotion:" + cmd);
}

void handleLook() {
  String body = requestBody();
  body.trim();
  int comma = body.indexOf(',');
  if (comma > 0) {
    int x = body.substring(0, comma).toInt();
    int y = body.substring(comma + 1).toInt();
    x = constrain(x, 30, 98);   // X: 30-98 (центр 64, диапазон ±34)
    y = constrain(y, 22, 42);   // Y: 22-42 (центр 32, диапазон ±10 = 20 пикселей)
    targetX = x;
    targetY = y;
    externalLook = true;
    lastExternalLook = millis();
    sendOk("look:" + String(x) + "," + String(y));
  } else {
    server.send(400, "text/plain", "format: x,y");
  }
}

void handleWifi() {
  sendOk("wifi");
  ensureWifi();
}

void applyServoAngles(int a1, int a2) {
  servoAngle1 = constrain(a1, 0, 180);
  servoAngle2 = constrain(a2, 0, 180);
}

void refreshServosWithWobble() {
  if (!servoWobbleEnabled) {
    servo1.write(servoAngle1);
    servo2.write(servoAngle2);
    return;
  }
  float ph = millis() * SERVO_SWING_RAD_PER_MS;
  float ph2 = millis() * SERVO_SWING_RAD_PER_MS_2;
  int off1 = (int)(SERVO_SWING_AMPLITUDE_2 * sin(ph2));
  int off2 = (int)(SERVO_SWING_AMPLITUDE * sin(ph + 1.0f));
  servo1.write(constrain(servoAngle1 + off1, 0, 180));
  servo2.write(constrain(servoAngle2 + off2, 0, 180));
}

void setupServos() {
  ESP32PWM::allocateTimer(0);
  ESP32PWM::allocateTimer(1);
  servo1.setPeriodHertz(50);
  servo2.setPeriodHertz(50);
  servo1.attach(SERVO1_PIN, SERVO_MIN_US, SERVO_MAX_US);
  servo2.attach(SERVO2_PIN, SERVO_MIN_US, SERVO_MAX_US);
  applyServoAngles(SERVO1_CENTER, SERVO2_CENTER);
  refreshServosWithWobble();
}

void handleServo() {
  String body = requestBody();
  body.trim();
  int comma = body.indexOf(',');
  if (comma > 0) {
    int a1 = body.substring(0, comma).toInt();
    int a2 = body.substring(comma + 1).toInt();
    applyServoAngles(a1, a2);
    sendOk("servo:" + String(servoAngle1) + "," + String(servoAngle2));
  } else {
    server.send(400, "text/plain", "format: angle1,angle2 (0-180 each)");
  }
}

void handleServoWobble() {
  String b = requestBody();
  b.trim();
  b.toLowerCase();
  if (b == "on" || b == "1" || b == "true") {
    servoWobbleEnabled = true;
  } else if (b == "off" || b == "0" || b == "false") {
    servoWobbleEnabled = false;
  } else {
    server.send(400, "text/plain", "body: on or off");
    return;
  }
  sendOk(servoWobbleEnabled ? "servo_wobble:on" : "servo_wobble:off");
}

void startMdnsIfNeeded() {
  if (mdnsStarted || WiFi.status() != WL_CONNECTED) return;
  if (MDNS.begin("voice-robot")) {
    MDNS.addService("http", "tcp", 80);
    mdnsStarted = true;
    Serial.println("mDNS OK: http://voice-robot.local");
  } else {
    Serial.println("mDNS failed");
  }
}

void showHttpStatus() {
  if (WiFi.status() == WL_CONNECTED) {
    Serial.println("HTTP OK http://" + WiFi.localIP().toString() + " / voice-robot.local");
  } else {
    Serial.println("HTTP server started, WiFi not connected yet");
  }
}

void setupHttpServer() {
  startMdnsIfNeeded();

  server.on("/", HTTP_GET, handleRoot);
  server.on("/status", HTTP_GET, handleStatus);
  server.on("/emotion", HTTP_POST, handleEmotion);
  server.on("/look", HTTP_POST, handleLook);
  server.on("/wifi", HTTP_POST, handleWifi);
  server.on("/servo", HTTP_POST, handleServo);
  server.on("/servo_wobble", HTTP_POST, handleServoWobble);
  server.begin();
  httpServerStarted = true;
  Serial.println("HTTP server OK");
  showHttpStatus();
}

void setEmotion(Emotion emo) {
  currentEmotion = emo;
  if (emo == EMO_THINKING) thinkAnimStart = millis();
  if (emo == EMO_SLEEPING) sleepAnimStart = millis();
  // targetX/targetY управляются только через /look (face tracking)
}

void setup() {
  Serial.begin(115200);
  I2C_1.begin(21, 22);
  I2C_2.begin(19, 18);

  if (!eye1.begin(SSD1306_SWITCHCAPVCC, 0x3C, false, false)) {
    Serial.println("OLED 1 не найден!");
    while (1);
  }
  if (!eye2.begin(SSD1306_SWITCHCAPVCC, 0x3C, false, false)) {
    Serial.println("OLED 2 не найден!");
    while (1);
  }

  setupServos();
  Serial.println("READY (OLED eyes + HTTP + Serial; Python: L:/S:/W:)");
  ensureWifi();
  setupHttpServer();

  Serial.println("OK");
}

void loop() {
  unsigned long t = millis();
  server.handleClient();
  keepWifiAlive();

  if (Serial.available()) {
    String cmd = Serial.readStringUntil('\n');
    cmd.trim();
    if (cmd == "n") setEmotion(EMO_NEUTRAL);
    else if (cmd == "h") setEmotion(EMO_HAPPY);
    else if (cmd == "s") setEmotion(EMO_SAD);
    else if (cmd == "a") setEmotion(EMO_ANGRY);
    else if (cmd == "u") setEmotion(EMO_SURPRISED);
    else if (cmd == "y") setEmotion(EMO_SLY);
    else if (cmd == "t") setEmotion(EMO_THINKING);
    else if (cmd == "z") setEmotion(EMO_SLEEPING);
    else if (cmd == "l") setEmotion(EMO_LAUGH);
    else if (cmd == "i") setEmotion(EMO_LISTENING);
    else if (cmd == "WIFI") ensureWifi();
    else if (cmd.startsWith("S:")) {
      String rest = cmd.substring(2);
      int comma = rest.indexOf(',');
      if (comma > 0) {
        int a1 = rest.substring(0, comma).toInt();
        int a2 = rest.substring(comma + 1).toInt();
        Serial.print("[S] t=");
        Serial.print(millis());
        Serial.print(" pan=");
        Serial.print(a1);
        Serial.print(" tilt=");
        Serial.println(a2);
        applyServoAngles(a1, a2);
        refreshServosWithWobble();
      }
    } else if (cmd.startsWith("L:")) {
      String rest = cmd.substring(2);
      rest.trim();
      int comma = rest.indexOf(',');
      if (comma > 0) {
        int x = rest.substring(0, comma).toInt();
        int y = rest.substring(comma + 1).toInt();
        x = constrain(x, 30, 98);
        y = constrain(y, 22, 42);
        targetX = x;
        targetY = y;
        externalLook = true;
        lastExternalLook = millis();
      }
    } else if (cmd.startsWith("W:")) {
      String rest = cmd.substring(2);
      rest.trim();
      rest.toLowerCase();
      if (rest == "on" || rest == "1" || rest == "true") {
        servoWobbleEnabled = true;
      } else if (rest == "off" || rest == "0" || rest == "false") {
        servoWobbleEnabled = false;
      }
    }
  }

  // Параллакс (конвергенция глаз)
  int offset = abs(targetX - 64) / 4;
  int target1X = targetX + offset;  // eye1
  int target2X = targetX - offset;  // eye2
  
  pupilX1 += (target1X - pupilX1) * 0.1;
  pupilY1 += (targetY - pupilY1) * 0.1;
  pupilX2 += (target2X - pupilX2) * 0.1;
  pupilY2 += (targetY - pupilY2) * 0.1;

  // Автоматическое движение зрачков ОТКЛЮЧЕНО
  // Зрачки: Serial L:x,y или HTTP POST /look

  uint8_t blinkPhase = 0;
  if (currentEmotion != EMO_SLEEPING && currentEmotion != EMO_SURPRISED &&
      currentEmotion != EMO_LAUGH) {
    unsigned long blinkPeriod;
    switch (currentEmotion) {
      case EMO_HAPPY:     blinkPeriod = 70;  break;
      case EMO_SAD:       blinkPeriod = 200; break;
      case EMO_ANGRY:     blinkPeriod = 90;  break;
      case EMO_SLY:       blinkPeriod = 250; break;
      case EMO_THINKING:  blinkPeriod = 180; break;
      case EMO_LISTENING: blinkPeriod = 220; break;
      default:            blinkPeriod = 120; break;
    }
    unsigned long phase = (t / blinkPeriod) % 40;
    blinkPhase = (uint8_t)(phase < 8 ? phase : 0);
  }

  drawEye(eye1, pupilX1, pupilY1, currentEmotion, true, blinkPhase);
  drawEye(eye2, pupilX2, pupilY2, currentEmotion, false, blinkPhase);

  refreshServosWithWobble();

  delay(15);
}