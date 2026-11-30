#include <Adafruit_GFX.h>
#include <Adafruit_ST7789.h>
#include <SPI.h>

// ==========================================
// 1. VERIFIED DISPLAY PINS (GPIO 1 - 5)
// ==========================================
#define TFT_SCLK         1
#define TFT_MOSI         2
#define TFT_RST          3
#define TFT_DC           4
#define TFT_CS           5
#define RGB_LED          21

// ==========================================
// 2. AIPI LITE INPUT PINS
// ==========================================
#define AIPI_AUDIO_PIN   6
#define AIPI_LISTEN_PIN  7
#define AIPI_ANGRY_PIN   8

Adafruit_ST7789 tft = Adafruit_ST7789(TFT_CS, TFT_DC, TFT_MOSI, TFT_SCLK, TFT_RST);

// Off-screen canvases for zero-wipe smooth rendering (132x172 RGB565)
#define ZONE_W 132
#define ZONE_H 172
GFXcanvas16 leftCanvas(ZONE_W, ZONE_H);
GFXcanvas16 rightCanvas(ZONE_W, ZONE_H);

// ==========================================
// 3. COLOR PALETTE & GEOMETRY
// ==========================================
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

const int LEFT_ZONE_X  = 24;
const int RIGHT_ZONE_X = 164;
const int ZONE_Y       = 34;

// Eye centers relative to each 132x172 canvas
const int REL_EYE_CX   = 66;
const int REL_EYE_CY   = 86;
const int BASE_W       = 80;
const int BASE_H       = 110;

enum VisorMood {
  MOOD_IDLE, MOOD_LISTENING, MOOD_SPEAKING, MOOD_HAPPY, MOOD_ANGRY,
  MOOD_FURIOUS, MOOD_CURIOUS, MOOD_SURPRISED, MOOD_SAD, MOOD_SLEEPY
};

// ==========================================
// 4. BEAT QUEUE & CUSTOM DURATION ENGINE
// ==========================================
struct BeatStep {
  VisorMood mood;
  unsigned long durationMs;
};

#define MAX_QUEUE_LEN 24
BeatStep beatQueue[MAX_QUEUE_LEN];
int qHead = 0;
int qTail = 0;
int qCount = 0;

unsigned long baseBeatMs = 950;          // 1 beat = 950ms (adjustable via '+' / '-')
unsigned long currentBeatEndTime = 0;
bool beatActive = false;
VisorMood activeBeatMood = MOOD_IDLE;

bool hasPendingMood = false;
VisorMood pendingMood = MOOD_IDLE;
int pendingMultiplier = 0;

void enqueueBeat(VisorMood m, int multiplier) {
  if (multiplier < 1) multiplier = 1;
  if (multiplier > 9) multiplier = 9;
  if (qCount >= MAX_QUEUE_LEN) {
    // Drop oldest if full so newest cues always play
    qHead = (qHead + 1) % MAX_QUEUE_LEN;
    qCount--;
  }
  beatQueue[qTail].mood = m;
  beatQueue[qTail].durationMs = baseBeatMs * (unsigned long)multiplier;
  qTail = (qTail + 1) % MAX_QUEUE_LEN;
  qCount++;
}

void flushPendingMood() {
  if (hasPendingMood) {
    int mult = (pendingMultiplier > 0) ? pendingMultiplier : 1;
    enqueueBeat(pendingMood, mult);
    hasPendingMood = false;
    pendingMultiplier = 0;
  }
}

void clearBeatQueue() {
  qHead = 0;
  qTail = 0;
  qCount = 0;
  beatActive = false;
  hasPendingMood = false;
  pendingMultiplier = 0;
}

// ==========================================
// 5. MORPH INTERPOLATION STATE
// ==========================================
struct EyePose {
  float wL, hL;
  float wR, hR;
  float ox, oy;
  float browInner; // >0 = angry inward slant, <0 = sad outward slant
  float archCut;   // >0 = happy bottom arch radius
  float pupilR;    // >0 = surprised dark pupil + glint
  float coreFlare; // >0 = furious inner hot bar
  uint8_t r, g, b;
};

EyePose curPose;
EyePose tgtPose;

VisorMood currentMood = MOOD_IDLE;
VisorMood lastMood    = MOOD_IDLE;

bool autoDemoMode = false;
unsigned long nextBlinkTime  = 0;
unsigned long nextGlanceTime = 0;
unsigned long nextDemoTime   = 0;
unsigned long lastSpeakTime  = 0;
unsigned long blinkUntil     = 0;

int lookX = 0, lookY = 0;
int audioBaseline = 0;
const int AUDIO_SPEAK_THRESHOLD = 140;

uint16_t packRGB565(uint8_t r, uint8_t g, uint8_t b) {
  return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3);
}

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

EyePose buildTargetPose(VisorMood m, int ox, int oy, float openRatio, int pulseLevel) {
  EyePose p;
  p.ox = ox;
  p.oy = oy;
  p.browInner = 0;
  p.archCut = 0;
  p.pupilR = 0;
  p.coreFlare = 0;

  switch (m) {
    case MOOD_IDLE:
      p.wL = BASE_W; p.hL = BASE_H * openRatio;
      p.wR = BASE_W; p.hR = BASE_H * openRatio;
      p.r = 0; p.g = 255; p.b = 255;
      break;
    case MOOD_LISTENING:
      p.wL = BASE_W + 4; p.hL = BASE_H * 1.12 * openRatio;
      p.wR = BASE_W + 4; p.hR = BASE_H * 1.04 * openRatio;
      p.r = 0; p.g = 190; p.b = 255;
      break;
    case MOOD_SPEAKING: {
      float bounce = constrain(pulseLevel / 22.0, 0.0, 16.0);
      p.wL = BASE_W; p.hL = (BASE_H * 0.90 + bounce) * openRatio;
      p.wR = BASE_W; p.hR = (BASE_H * 0.90 + bounce) * openRatio;
      p.archCut = 48.0;
      p.r = 0; p.g = 255; p.b = 170;
      break;
    }
    case MOOD_HAPPY:
      p.wL = BASE_W; p.hL = BASE_H * 0.88 * openRatio;
      p.wR = BASE_W; p.hR = BASE_H * 0.88 * openRatio;
      p.archCut = 48.0;
      p.r = 0; p.g = 255; p.b = 65;
      break;
    case MOOD_ANGRY:
      p.wL = BASE_W + pulseLevel; p.hL = (BASE_H * 0.68 + pulseLevel) * openRatio;
      p.wR = BASE_W + pulseLevel; p.hR = (BASE_H * 0.68 + pulseLevel) * openRatio;
      p.browInner = 34.0;
      p.r = 255; p.g = 0; p.b = 0;
      break;
    case MOOD_FURIOUS:
      p.wL = BASE_W + 6 + pulseLevel; p.hL = (BASE_H * 0.78 + pulseLevel) * openRatio;
      p.wR = BASE_W + 6 + pulseLevel; p.hR = (BASE_H * 0.78 + pulseLevel) * openRatio;
      p.browInner = 42.0;
      p.coreFlare = 14.0;
      p.r = 255; p.g = 68; p.b = 0;
      break;
    case MOOD_CURIOUS:
      p.wL = BASE_W + 4; p.hL = BASE_H * 1.15 * openRatio;
      p.wR = BASE_W;     p.hR = BASE_H * 0.65 * openRatio;
      p.r = 60; p.g = 255; p.b = 255;
      break;
    case MOOD_SURPRISED:
      p.wL = BASE_W + 8; p.hL = BASE_H * 1.22 * openRatio;
      p.wR = BASE_W + 8; p.hR = BASE_H * 1.22 * openRatio;
      p.pupilR = (openRatio > 0.65) ? 14.0 : 0.0;
      p.r = 255; p.g = 255; p.b = 0;
      break;
    case MOOD_SAD:
      p.wL = BASE_W; p.hL = BASE_H * 0.75 * openRatio;
      p.wR = BASE_W; p.hR = BASE_H * 0.75 * openRatio;
      p.browInner = -30.0;
      p.r = 55; p.g = 155; p.b = 255;
      break;
    case MOOD_SLEEPY:
      p.wL = BASE_W; p.hL = BASE_H * 0.42 * openRatio;
      p.wR = BASE_W; p.hR = BASE_H * 0.42 * openRatio;
      p.r = 0; p.g = 105; p.b = 255;
      break;
  }
  return p;
}

float lerpF(float a, float b, float t) {
  return a + (b - a) * t;
}

void stepPose(float t) {
  curPose.wL        = lerpF(curPose.wL, tgtPose.wL, t);
  curPose.hL        = lerpF(curPose.hL, tgtPose.hL, t);
  curPose.wR        = lerpF(curPose.wR, tgtPose.wR, t);
  curPose.hR        = lerpF(curPose.hR, tgtPose.hR, t);
  curPose.ox        = lerpF(curPose.ox, tgtPose.ox, t);
  curPose.oy        = lerpF(curPose.oy, tgtPose.oy, t);
  curPose.browInner = lerpF(curPose.browInner, tgtPose.browInner, t);
  curPose.archCut   = lerpF(curPose.archCut, tgtPose.archCut, t);
  curPose.pupilR    = lerpF(curPose.pupilR, tgtPose.pupilR, t);
  curPose.coreFlare = lerpF(curPose.coreFlare, tgtPose.coreFlare, t);
  curPose.r         = (uint8_t)lerpF(curPose.r, tgtPose.r, t);
  curPose.g         = (uint8_t)lerpF(curPose.g, tgtPose.g, t);
  curPose.b         = (uint8_t)lerpF(curPose.b, tgtPose.b, t);
}

void renderSingleEye(GFXcanvas16 &cv, bool isLeft, const EyePose &p, VisorMood m) {
  cv.fillScreen(BG_COLOR);

  int w = (int)(isLeft ? p.wL : p.wR);
  int h = (int)(isLeft ? p.hL : p.hR);
  if (h < 8) h = 8;

  int x = REL_EYE_CX - w / 2 + (int)p.ox;
  int y = REL_EYE_CY - h / 2 + (int)p.oy;
  int rad = min(26, h / 2);
  uint16_t col = packRGB565(p.r, p.g, p.b);

  cv.fillRoundRect(x, y, w, h, rad, col);

  if (p.archCut > 4.0 && h > 18) {
    int cutR = (int)p.archCut;
    cv.fillCircle(x + w / 2, y + h + 18, cutR, BG_COLOR);
  }

  if (p.browInner > 2.0 && h > 18) {
    int drop = (int)p.browInner;
    if (isLeft) {
      cv.fillTriangle(x + w - 52, y - 4, x + w + 6, y - 4, x + w + 6, y + drop, BG_COLOR);
    } else {
      cv.fillTriangle(x - 6, y - 4, x + 52, y - 4, x - 6, y + drop, BG_COLOR);
    }
  } else if (p.browInner < -2.0 && h > 18) {
    int drop = (int)(-p.browInner);
    if (isLeft) {
      cv.fillTriangle(x - 4, y - 4, x + 46, y - 4, x - 4, y + drop, BG_COLOR);
    } else {
      cv.fillTriangle(x + w - 46, y - 4, x + w + 4, y - 4, x + w + 4, y + drop, BG_COLOR);
    }
  }

  if (p.coreFlare > 2.0 && h > 24) {
    cv.fillRoundRect(x + 14, y + h / 2 - 6, w - 28, (int)p.coreFlare, 6, COL_SURPRISED);
  }

  if (p.pupilR > 2.0 && h > 36) {
    int pr = (int)p.pupilR;
    cv.fillCircle(x + w / 2, y + h / 2, pr, BG_COLOR);
    cv.fillCircle(x + w / 2 - 4, y + h / 2 - 4, 5, ST77XX_WHITE);
  } else if (m == MOOD_LISTENING && h > 40) {
    cv.fillCircle(x + w / 2 + (int)(p.ox * 0.4), y + 22, 6, ST77XX_WHITE);
  }
}

void pushCanvasesToScreen() {
  renderSingleEye(leftCanvas, true, curPose, currentMood);
  renderSingleEye(rightCanvas, false, curPose, currentMood);
  tft.drawRGBBitmap(LEFT_ZONE_X, ZONE_Y, leftCanvas.getBuffer(), ZONE_W, ZONE_H);
  tft.drawRGBBitmap(RIGHT_ZONE_X, ZONE_Y, rightCanvas.getBuffer(), ZONE_W, ZONE_H);
}

// ==========================================
// 6. SETUP
// ==========================================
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

  curPose = buildTargetPose(MOOD_IDLE, 0, 0, 1.0, 0);
  tgtPose = curPose;
  pushCanvasesToScreen();

  nextBlinkTime  = millis() + 2400;
  nextGlanceTime = millis() + 1800;
  nextDemoTime   = millis() + 6000;
}

// ==========================================
// 7. MAIN LOOP (BEAT QUEUE + CUSTOM DURATIONS)
// ==========================================
void loop() {
  unsigned long now = millis();

  // --- A. Parse Serial Commands with Optional Beat Duration Multiplier (e.g., A2, O1, H3) ---
  while (Serial.available()) {
    char c = Serial.read();
    if (c >= '1' && c <= '9') {
      if (hasPendingMood) {
        pendingMultiplier = c - '0';
        flushPendingMood();
      }
      continue;
    }

    char cmd = toupper(c);
    // Ignore whitespace/delimiters cleanly while flushing any pending single-char mood
    if (cmd == ' ' || cmd == ',' || cmd == '\n' || cmd == '\r' || cmd == ';' || cmd == ':') {
      flushPendingMood();
      continue;
    }

    // Any new letter flushes the previous pending mood (with default 1-beat duration)
    flushPendingMood();

    switch (cmd) {
      case 'I': pendingMood = MOOD_IDLE;      hasPendingMood = true; autoDemoMode = false; break;
      case 'L': pendingMood = MOOD_LISTENING; hasPendingMood = true; autoDemoMode = false; break;
      case 'S': pendingMood = MOOD_SPEAKING;  hasPendingMood = true; autoDemoMode = false; break;
      case 'H': pendingMood = MOOD_HAPPY;     hasPendingMood = true; autoDemoMode = false; break;
      case 'A': pendingMood = MOOD_ANGRY;     hasPendingMood = true; autoDemoMode = false; break;
      case 'F': pendingMood = MOOD_FURIOUS;   hasPendingMood = true; autoDemoMode = false; break;
      case 'C': pendingMood = MOOD_CURIOUS;   hasPendingMood = true; autoDemoMode = false; break;
      case 'O': pendingMood = MOOD_SURPRISED; hasPendingMood = true; autoDemoMode = false; break;
      case 'D': pendingMood = MOOD_SAD;       hasPendingMood = true; autoDemoMode = false; break;
      case 'Z': pendingMood = MOOD_SLEEPY;    hasPendingMood = true; autoDemoMode = false; break;
      case 'M':
        clearBeatQueue();
        autoDemoMode = !autoDemoMode;
        break;
      case 'X':
        clearBeatQueue();
        autoDemoMode = false;
        break;
      case '+':
        if (baseBeatMs > 350) baseBeatMs -= 150;
        break;
      case '-':
        if (baseBeatMs < 3000) baseBeatMs += 150;
        break;
      default:
        break;
    }
  }
  // If stream paused without trailing space/newline, flush single-letter mood immediately
  flushPendingMood();

  // --- B. Advance Beat Queue on Schedule ---
  if (beatActive && now >= currentBeatEndTime) {
    beatActive = false;
  }
  if (!beatActive && qCount > 0) {
    BeatStep nextStep = beatQueue[qHead];
    qHead = (qHead + 1) % MAX_QUEUE_LEN;
    qCount--;

    activeBeatMood = nextStep.mood;
    currentBeatEndTime = now + nextStep.durationMs;
    beatActive = true;
  }

  // --- C. Read Hardware Triggers ---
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

  // --- D. Resolve Active Mood Priority ---
  if (autoDemoMode) {
    if (now >= nextDemoTime) {
      currentMood = (VisorMood)((currentMood + 1) % 10);
      nextDemoTime = now + 5000;
    }
  } else if (beatActive) {
    currentMood = activeBeatMood;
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
    lastMood = currentMood;
  }

  // --- E. Natural Blinking ---
  if (now >= nextBlinkTime) {
    blinkUntil = now + 115;
    nextBlinkTime = (currentMood == MOOD_LISTENING || currentMood == MOOD_SURPRISED)
                      ? now + random(3400, 6200)
                      : now + random(2400, 5000);
  }
  float openRatio = (now < blinkUntil) ? 0.08 : 1.0;

  // --- F. Passive Eye Glances (1.8s - 3.6s preferred Idle timing) ---
  if (now >= nextGlanceTime) {
    if (currentMood == MOOD_LISTENING) {
      int lx[] = {-7, -3, 0, 0, 3, 7};
      int ly[] = {-4, 0, 0, 4};
      lookX = lx[random(0, 6)];
      lookY = ly[random(0, 4)];
      nextGlanceTime = now + random(900, 1800);
    } else if (currentMood == MOOD_IDLE || currentMood == MOOD_CURIOUS || currentMood == MOOD_SAD) {
      int ix[] = {-14, -6, 0, 0, 6, 14};
      int iy[] = {-8, 0, 0, 8};
      lookX = ix[random(0, 6)];
      lookY = iy[random(0, 4)];
      nextGlanceTime = now + random(1800, 3600);
    } else {
      lookX = 0;
      lookY = 0;
      nextGlanceTime = now + 1800;
    }
  }

  // --- G. Live Dynamic Pulse + Smooth Morph ---
  int pulse = 0;
  int activeX = lookX;
  if (currentMood == MOOD_SPEAKING) {
    pulse = (audioDelta > 30) ? audioDelta : (int)(sin(now / 90.0) * 180 + 180);
  } else if (currentMood == MOOD_ANGRY) {
    pulse = (int)(sin(now / 180.0) * 6.0);
  } else if (currentMood == MOOD_FURIOUS) {
    pulse = (int)(sin(now / 110.0) * 8.0);
    activeX += random(-3, 4);
  }

  tgtPose = buildTargetPose(currentMood, activeX, lookY, openRatio, pulse);
  stepPose(0.42);
  pushCanvasesToScreen();
  delay(22);
}
