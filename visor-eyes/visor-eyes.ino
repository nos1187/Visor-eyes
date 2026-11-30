#include <Adafruit_GFX.h>
#include <Adafruit_ST7789.h>
#include <SPI.h>

#define TFT_SCLK         1
#define TFT_MOSI         2
#define TFT_RST          3
#define TFT_DC           4
#define TFT_CS           5
#define RGB_LED          21
#define AIPI_AUDIO_PIN   6
#define AIPI_LISTEN_PIN  7
#define AIPI_ANGRY_PIN   8

Adafruit_ST7789 tft = Adafruit_ST7789(TFT_CS, TFT_DC, TFT_MOSI, TFT_SCLK, TFT_RST);

#define BG_COLOR       0x0000
#define COL_IDLE       0x07FF
#define COL_LISTEN     0x05FF
#define COL_SPEAK      0x07F5
#define COL_HAPPY      0x07E8
#define COL_ANGRY      0xF800
#define COL_FURIOUS    0xFA20
#define COL_CURIOUS    0x3FFF
#define COL_SURPRISED  0xFFE0
#define COL_SAD        0x34DF
#define COL_SLEEPY     0x035F

const int LEFT_EYE_X  = 50;
const int RIGHT_EYE_X = 190;
const int BASE_Y      = 65;
const int EYE_W       = 80;
const int BASE_H      = 110;
const int RADIUS      = 22;

enum VisorMood {
  MOOD_IDLE, MOOD_LISTENING, MOOD_SPEAKING, MOOD_HAPPY, MOOD_ANGRY,
  MOOD_FURIOUS, MOOD_CURIOUS, MOOD_SURPRISED, MOOD_SAD, MOOD_SLEEPY
};

VisorMood currentMood = MOOD_IDLE;
VisorMood lastMood    = MOOD_IDLE;
VisorMood serialMood  = MOOD_IDLE;

bool autoDemoMode = false;
unsigned long nextBlinkTime = 0, nextGlanceTime = 0, nextDemoTime = 0;
unsigned long lastSpeakTime = 0, serialOverrideUntil = 0;
int lookX = 0, lookY = 0, audioBaseline = 0;
const int AUDIO_SPEAK_THRESHOLD = 140;

void setOnboardLED(VisorMood m) {
  switch (m) {
    case MOOD_IDLE:      neopixelWrite(RGB_LED, 10, 0, 15); break;
    case MOOD_LISTENING: neopixelWrite(RGB_LED, 6,  0, 28); break;
    case MOOD_SPEAKING:  neopixelWrite(RGB_LED, 24, 0, 8);  break;
    case MOOD_HAPPY:     neopixelWrite(RGB_LED, 28, 0, 0);  break;
    case MOOD_ANGRY:     neopixelWrite(RGB_LED, 0, 28, 0);  break;
    case MOOD_FURIOUS:   neopixelWrite(RGB_LED, 6, 32, 0);  break;
    case MOOD_CURIOUS:   neopixelWrite(RGB_LED, 14, 0, 22); break;
    case MOOD_SURPRISED: neopixelWrite(RGB_LED, 22, 24, 0); break;
    case MOOD_SAD:       neopixelWrite(RGB_LED, 4,  0, 22); break;
    case MOOD_SLEEPY:    neopixelWrite(RGB_LED, 2,  0, 8);  break;
  }
}

void clearEyeZones() {
  tft.fillRect(24, 34, 132, 172, BG_COLOR);
  tft.fillRect(164, 34, 132, 172, BG_COLOR);
}

void drawVisorMood(VisorMood m, int ox, int oy, float openRatio, int pulseLevel) {
  clearEyeZones();
  int lx = LEFT_EYE_X + ox;
  int rx = RIGHT_EYE_X + ox;
  int by = BASE_Y + oy;

  if (openRatio <= 0.12) {
    int midY = by + BASE_H / 2;
    uint16_t lineCol = COL_IDLE;
    if (m == MOOD_ANGRY || m == MOOD_FURIOUS) lineCol = COL_ANGRY;
    else if (m == MOOD_LISTENING) lineCol = COL_LISTEN;
    else if (m == MOOD_HAPPY) lineCol = COL_HAPPY;
    tft.fillRoundRect(lx, midY - 4, EYE_W, 8, 4, lineCol);
    tft.fillRoundRect(rx, midY - 4, EYE_W, 8, 4, lineCol);
    return;
  }

  switch (m) {
    case MOOD_IDLE: {
      int h = (int)(BASE_H * openRatio);
      int y = by + (BASE_H - h) / 2;
      tft.fillRoundRect(lx, y, EYE_W, h, RADIUS, COL_IDLE);
      tft.fillRoundRect(rx, y, EYE_W, h, RADIUS, COL_IDLE);
      break;
    }
    case MOOD_LISTENING: {
      int hL = (int)(BASE_H * 1.12 * openRatio);
      int hR = (int)(BASE_H * 1.04 * openRatio);
      int yL = by - 6 + (BASE_H - hL) / 2;
      int yR = by - 2 + (BASE_H - hR) / 2;
      tft.fillRoundRect(lx - 2, yL, EYE_W + 4, hL, 24, COL_LISTEN);
      tft.fillRoundRect(rx - 2, yR, EYE_W + 4, hR, 24, COL_LISTEN);
      if (openRatio > 0.7) {
        tft.fillCircle(lx + EYE_W / 2 + ox / 2, yL + 24, 6, ST77XX_WHITE);
        tft.fillCircle(rx + EYE_W / 2 + ox / 2, yR + 24, 6, ST77XX_WHITE);
      }
      break;
    }
    case MOOD_SPEAKING: {
      int bounce = constrain(pulseLevel / 22, 0, 16);
      int h = (int)((BASE_H * 0.90 + bounce) * openRatio);
      int y = by + 6 - bounce / 2;
      tft.fillRoundRect(lx, y, EYE_W, h, 34, COL_SPEAK);
      tft.fillRoundRect(rx, y, EYE_W, h, 34, COL_SPEAK);
      tft.fillCircle(lx + EYE_W / 2, y + h + 20, 48, BG_COLOR);
      tft.fillCircle(rx + EYE_W / 2, y + h + 20, 48, BG_COLOR);
      break;
    }
    case MOOD_HAPPY: {
      int h = (int)(BASE_H * 0.88 * openRatio);
      int y = by + 8;
      tft.fillRoundRect(lx, y, EYE_W, h, 38, COL_HAPPY);
      tft.fillRoundRect(rx, y, EYE_W, h, 38, COL_HAPPY);
      tft.fillCircle(lx + EYE_W / 2, y + h + 16, 48, BG_COLOR);
      tft.fillCircle(rx + EYE_W / 2, y + h + 16, 48, BG_COLOR);
      break;
    }
    case MOOD_ANGRY: {
      int w = EYE_W + pulseLevel;
      int h = (int)((BASE_H * 0.68 + pulseLevel) * openRatio);
      int y = by + 22 - pulseLevel / 2;
      tft.fillRoundRect(lx - pulseLevel / 2, y, w, h, 14, COL_ANGRY);
      tft.fillRoundRect(rx - pulseLevel / 2, y, w, h, 14, COL_ANGRY);
      tft.fillTriangle(lx + w - 45, y - 4, lx + w + 6, y - 4, lx + w + 6, y + 32, BG_COLOR);
      tft.fillTriangle(rx - 6, y - 4, rx + 45, y - 4, rx - 6, y + 32, BG_COLOR);
      break;
    }
    case MOOD_FURIOUS: {
      int w = EYE_W + 6 + pulseLevel;
      int h = (int)((BASE_H * 0.78 + pulseLevel) * openRatio);
      int y = by + 16 - pulseLevel / 2;
      tft.fillRoundRect(lx - 3 - pulseLevel / 2, y, w, h, 12, COL_FURIOUS);
      tft.fillRoundRect(rx - 3 - pulseLevel / 2, y, w, h, 12, COL_FURIOUS);
      tft.fillRoundRect(lx + 14, y + h / 2 - 6, EYE_W - 28, 14, 6, COL_SURPRISED);
      tft.fillRoundRect(rx + 14, y + h / 2 - 6, EYE_W - 28, 14, 6, COL_SURPRISED);
      tft.fillTriangle(lx + w - 58, y - 4, lx + w + 6, y - 4, lx + w + 6, y + 40, BG_COLOR);
      tft.fillTriangle(rx - 6, y - 4, rx + 58, y - 4, rx - 6, y + 40, BG_COLOR);
      break;
    }
    case MOOD_CURIOUS: {
      int hL = (int)(BASE_H * 1.15 * openRatio);
      int hR = (int)(BASE_H * 0.65 * openRatio);
      tft.fillRoundRect(lx - 2, by - 8, EYE_W + 4, hL, 24, COL_CURIOUS);
      tft.fillRoundRect(rx, by + 22, EYE_W, hR, 16, COL_CURIOUS);
      break;
    }
    case MOOD_SURPRISED: {
      int h = (int)(BASE_H * 1.22 * openRatio);
      int y = by - 12;
      tft.fillRoundRect(lx - 4, y, EYE_W + 8, h, 26, COL_SURPRISED);
      tft.fillRoundRect(rx - 4, y, EYE_W + 8, h, 26, COL_SURPRISED);
      if (openRatio > 0.7) {
        tft.fillCircle(lx + EYE_W / 2, y + h / 2, 14, BG_COLOR);
        tft.fillCircle(rx + EYE_W / 2, y + h / 2, 14, BG_COLOR);
        tft.fillCircle(lx + EYE_W / 2 - 4, y + h / 2 - 4, 5, ST77XX_WHITE);
        tft.fillCircle(rx + EYE_W / 2 - 4, y + h / 2 - 4, 5, ST77XX_WHITE);
      }
      break;
    }
    case MOOD_SAD: {
      int h = (int)(BASE_H * 0.75 * openRatio);
      int y = by + 20;
      tft.fillRoundRect(lx, y, EYE_W, h, 18, COL_SAD);
      tft.fillRoundRect(rx, y, EYE_W, h, 18, COL_SAD);
      tft.fillTriangle(lx - 4, y - 4, lx + 46, y - 4, lx - 4, y + 30, BG_COLOR);
      tft.fillTriangle(rx + EYE_W - 46, y - 4, rx + EYE_W + 4, y - 4, rx + EYE_W + 4, y + 30, BG_COLOR);
      break;
    }
    case MOOD_SLEEPY: {
      int h = (int)(BASE_H * 0.42 * openRatio);
      int y = by + 38;
      tft.fillRoundRect(lx, y, EYE_W, h, 14, COL_SLEEPY);
      tft.fillRoundRect(rx, y, EYE_W, h, 14, COL_SLEEPY);
      break;
    }
  }
}

void doBlink(VisorMood m) {
  drawVisorMood(m, lookX, lookY, 0.42, 0);
  delay(28);
  drawVisorMood(m, lookX, lookY, 0.08, 0);
  delay(60);
  drawVisorMood(m, lookX, lookY, 0.52, 0);
  delay(28);
  drawVisorMood(m, lookX, lookY, 1.0, 0);
}

void setup() {
  Serial.begin(115200);
  pinMode(AIPI_LISTEN_PIN, INPUT_PULLDOWN);
  pinMode(AIPI_ANGRY_PIN,  INPUT_PULLDOWN);

  long sum = 0;
  for (int i = 0; i < 32; i++) {
    sum += analogRead(AIPI_AUDIO_PIN);
    delay(2);
  }
  audioBaseline = sum / 32;

  tft.init(240, 320);
  tft.setRotation(1);
  tft.fillScreen(BG_COLOR);

  randomSeed(analogRead(AIPI_AUDIO_PIN));
  setOnboardLED(MOOD_IDLE);
  drawVisorMood(MOOD_IDLE, 0, 0, 1.0, 0);

  nextBlinkTime  = millis() + 2400;
  nextGlanceTime = millis() + 1600;
  nextDemoTime   = millis() + 6000;
}

void loop() {
  unsigned long now = millis();

  while (Serial.available()) {
    char cmd = toupper(Serial.read());
    bool matched = true;
    switch (cmd) {
      case 'I': serialMood = MOOD_IDLE;      autoDemoMode = false; break;
      case 'L': serialMood = MOOD_LISTENING; autoDemoMode = false; break;
      case 'S': serialMood = MOOD_SPEAKING;  autoDemoMode = false; lastSpeakTime = now; break;
      case 'H': serialMood = MOOD_HAPPY;     autoDemoMode = false; break;
      case 'A': serialMood = MOOD_ANGRY;     autoDemoMode = false; break;
      case 'F': serialMood = MOOD_FURIOUS;   autoDemoMode = false; break;
      case 'C': serialMood = MOOD_CURIOUS;   autoDemoMode = false; break;
      case 'O': serialMood = MOOD_SURPRISED; autoDemoMode = false; break;
      case 'D': serialMood = MOOD_SAD;       autoDemoMode = false; break;
      case 'Z': serialMood = MOOD_SLEEPY;    autoDemoMode = false; break;
      case 'M': autoDemoMode = !autoDemoMode; break;
      default:  matched = false; break;
    }
    if (matched && !autoDemoMode) {
      serialOverrideUntil = now + 15000;
    }
  }

  bool listenHigh = (digitalRead(AIPI_LISTEN_PIN) == HIGH);
  bool angryHigh  = (digitalRead(AIPI_ANGRY_PIN)  == HIGH);

  int rawAudio = analogRead(AIPI_AUDIO_PIN);
  int audioDelta = abs(rawAudio - audioBaseline);
  if (audioDelta < 60) {
    audioBaseline = (audioBaseline * 15 + rawAudio) / 16;
  }
  if (audioDelta > AUDIO_SPEAK_THRESHOLD) {
    lastSpeakTime = now;
  }

  if (autoDemoMode) {
    if (now >= nextDemoTime) {
      currentMood = (VisorMood)((currentMood + 1) % 10);
      nextDemoTime = now + 5000;
    }
  } else if (now < serialOverrideUntil) {
    currentMood = serialMood;
  } else if (angryHigh) {
    currentMood = MOOD_ANGRY;
  } else if (now - lastSpeakTime < 350 && lastSpeakTime != 0) {
    currentMood = MOOD_SPEAKING;
  } else if (listenHigh) {
    currentMood = MOOD_LISTENING;
  } else {
    currentMood = MOOD_IDLE;
  }

  if (currentMood != lastMood) {
    setOnboardLED(currentMood);
    lookX = 0;
    lookY = 0;
    doBlink(currentMood);
    lastMood = currentMood;
  }

  if (now >= nextBlinkTime) {
    doBlink(currentMood);
    if (currentMood == MOOD_IDLE && random(0, 4) == 0) {
      delay(130);
      doBlink(currentMood);
    }
    nextBlinkTime = (currentMood == MOOD_LISTENING || currentMood == MOOD_SURPRISED)
                      ? now + random(3400, 6200)
                      : now + random(2400, 5000);
  }

  if (now >= nextGlanceTime) {
    if (currentMood == MOOD_LISTENING) {
      int lx[] = {-7, -3, 0, 0, 3, 7};
      int ly[] = {-4, 0, 0, 4};
      lookX = lx[random(0, 6)];
      lookY = ly[random(0, 4)];
      drawVisorMood(MOOD_LISTENING, lookX, lookY, 1.0, 0);
      nextGlanceTime = now + random(900, 1800);
    } else if (currentMood == MOOD_IDLE || currentMood == MOOD_CURIOUS || currentMood == MOOD_SAD) {
      int ix[] = {-14, -6, 0, 0, 6, 14};
      int iy[] = {-8, 0, 0, 8};
      lookX = ix[random(0, 6)];
      lookY = iy[random(0, 4)];
      drawVisorMood(currentMood, lookX, lookY, 1.0, 0);
      nextGlanceTime = now + random(1800, 3600);
    }
  }

  if (currentMood == MOOD_SPEAKING) {
    int level = (audioDelta > 30) ? audioDelta : (int)(sin(now / 90.0) * 180 + 180);
    drawVisorMood(MOOD_SPEAKING, 0, 0, 1.0, level);
    delay(45);
  } else if (currentMood == MOOD_ANGRY) {
    int pulse = (int)(sin(now / 180.0) * 6.0);
    drawVisorMood(MOOD_ANGRY, 0, 0, 1.0, pulse);
    delay(55);
  } else if (currentMood == MOOD_FURIOUS) {
    int pulse = (int)(sin(now / 110.0) * 8.0);
    int shakeX = random(-3, 4);
    drawVisorMood(MOOD_FURIOUS, shakeX, 0, 1.0, pulse);
    delay(45);
  } else {
    delay(20);
  }
}
