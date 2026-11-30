#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ST7789.h>
#include <SPI.h>

// ==========================================
// 0. WIFI & NTFY STREAM SETTINGS
// ==========================================
const char* ssid     = "asktheboss";
const char* password = "widecow994";
const char* ntfy_url = "https://ntfy.sh/jonathan_system_ai_visor_1187/raw";

WiFiClientSecure ntfyClient;
HTTPClient ntfyHttp;
unsigned long lastStreamRetry = 0;

// ==========================================
// 1. VERIFIED DISPLAY PINS (GPIO 1 - 5)
// ==========================================
#define TFT_SCLK         1   // Grey
#define TFT_MOSI         2   // Purple
#define TFT_RST          3   // Blue
#define TFT_DC           4   // Green
#define TFT_CS           5   // Yellow
#define RGB_LED          21  // Onboard WS2812 (GRB)

// ==========================================
// 2. AIPI LITE INPUT PINS
// ==========================================
#define AIPI_AUDIO_PIN   6   // Analog audio envelope from AIPI speaker
#define AIPI_LISTEN_PIN  7   // Digital HIGH from AIPI wake/status LED
#define AIPI_ANGRY_PIN   8   // Digital HIGH trigger for Angry mode

Adafruit_ST7789 tft = Adafruit_ST7789(&SPI, TFT_CS, TFT_DC, TFT_RST);

const int ZONE_W = 132;
const int ZONE_H = 172;
const int LEFT_ZONE_X  = 24;
const int RIGHT_ZONE_X = 164;
const int ZONE_Y       = 34;

GFXcanvas16 canvasL(ZONE_W, ZONE_H);
GFXcanvas16 canvasR(ZONE_W, ZONE_H);

// ==========================================
// 3. COLOR PALETTE & SMOOTH MORPH PARAMETERS
// ==========================================
#define BG_COLOR         0x0000

enum VisorMood {
  MOOD_IDLE, MOOD_LISTENING, MOOD_SPEAKING, MOOD_HAPPY, MOOD_ANGRY,
  MOOD_FURIOUS, MOOD_CURIOUS, MOOD_SURPRISED, MOOD_SAD, MOOD_SLEEPY
};

struct EyeParams {
  float wL, hL;
  float wR, hR;
  float rad;
  float innerBrow;
  float outerBrow;
  float smileCut;
  float pupilAlpha;
  float r, g, b;
};

EyeParams cur = {80, 110, 80, 110, 22, 0, 0, 0, 0, 0, 255, 255};
EyeParams tgt = {80, 110, 80, 110, 22, 0, 0, 0, 0, 0, 255, 255};

VisorMood currentMood = MOOD_IDLE;
VisorMood lastMood    = MOOD_IDLE;
VisorMood serialMood  = MOOD_IDLE;

// Emotional Queue for multi-beat theatrical speech
const int MAX_QUEUE = 8;
VisorMood moodQueue[MAX_QUEUE];
int queueHead = 0;
int queueTail = 0;
unsigned long nextQueueBeatTime = 0;
const unsigned long BEAT_DURATION_MS = 2800; // Shifts emotion every 2.8s during multi-mood speech

bool autoDemoMode = false;
unsigned long nextBlinkTime  = 0;
unsigned long nextGlanceTime = 0;
unsigned long nextDemoTime   = 0;
unsigned long lastSpeakTime  = 0;
unsigned long serialOverrideUntil = 0;

// 5-Mode Ambient Idle Engine
int idleSubMode = 0;
unsigned long nextIdleModeTime = 0;
int idleStep = 0;

float curLookX = 0, curLookY = 0;
float tgtLookX = 0, tgtLookY = 0;
float blinkOpen = 1.0;
bool isBlinking = false;
int blinkPhase = 0;
int pendingDoubleBlink = 0;

int audioBaseline = 0;
const int AUDIO_SPEAK_THRESHOLD = 140;

uint16_t rgb565(float r, float g, float b) {
  uint8_t ri = constrain((int)r, 0, 255);
  uint8_t gi = constrain((int)g, 0, 255);
  uint8_t bi = constrain((int)b, 0, 255);
  return ((ri & 0xF8) << 8) | ((gi & 0xFC) << 3) | (bi >> 3);
}

float lerpVal(float a, float b, float t) {
  return a + (b - a) * t;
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

void setTargetForMood(VisorMood m, float pulse, bool isSpeakingNow) {
  // Add speech bounce to whatever emotion is active when audio is detected
  float talkBounce = isSpeakingNow ? pulse : 0.0f;

  switch (m) {
    case MOOD_IDLE:
      if (idleSubMode == 1) {
        tgt = {84, 124, 78, 72, 22, 0, 0, 0, 0.5, 40, 255, 255}; // Curious desk inspect
      } else if (idleSubMode == 2) {
        tgt = {76, 96, 76, 96, 16, 0, 0, 0, 0.8, 0, 220, 255};   // Rapid data scan
      } else if (idleSubMode == 3) {
        tgt = {80, 52, 80, 52, 14, 0, 0, 0, 0, 0, 130, 230};     // Drowsy drift
      } else {
        tgt = {80, 110, 80, 110, 22, 0, 0, 0, 0, 0, 255, 255};   // Standard & ceiling roll
      }
      break;
    case MOOD_LISTENING:
      tgt = {84, 122, 84, 114, 24, 0, 0, 0, 1.0, 0, 185, 255};
      break;
    case MOOD_SPEAKING:
      tgt = {82, 98 + pulse, 82, 98 + pulse, 34, 0, 0, 1.0, 0, 0, 255, 170};
      break;
    case MOOD_HAPPY:
      tgt = {84, 94 + talkBounce, 84, 94 + talkBounce, 38, 0, 0, 1.0, 0, 0, 255, 65};
      break;
    case MOOD_ANGRY:
      tgt = {82 + pulse, 72 + pulse, 82 + pulse, 72 + pulse, 14, 36, 0, 0, 0, 255, 15, 0};
      break;
    case MOOD_FURIOUS:
      tgt = {88 + pulse, 84 + pulse, 88 + pulse, 84 + pulse, 12, 44, 0, 0, 0.8, 255, 55, 0};
      break;
    case MOOD_CURIOUS:
      tgt = {86, 128 + talkBounce * 0.5f, 76, 68, 22, 0, 0, 0, 0.6, 60, 255, 255};
      break;
    case MOOD_SURPRISED:
      tgt = {90 + talkBounce * 0.4f, 136 + talkBounce * 0.5f, 90 + talkBounce * 0.4f, 136 + talkBounce * 0.5f, 28, 0, 0, 0, 1.0, 255, 220, 0};
      break;
    case MOOD_SAD:
      tgt = {80, 80 + talkBounce * 0.5f, 80, 80 + talkBounce * 0.5f, 18, 0, 32, 0, 0, 50, 150, 255};
      break;
    case MOOD_SLEEPY:
      tgt = {80, 46, 80, 46, 14, 0, 0, 0, 0, 0, 105, 220};
      break;
  }
}

void renderEyeToCanvas(GFXcanvas16 &cv, bool isLeft, float w, float h, float ox, float oy) {
  cv.fillScreen(BG_COLOR);

  uint16_t mainCol = rgb565(cur.r, cur.g, cur.b);
  float effectiveH = max(8.0f, h * blinkOpen);
  int ew = (int)w;
  int eh = (int)effectiveH;
  int rad = (blinkOpen < 0.2f) ? 4 : (int)cur.rad;

  int cx = (ZONE_W / 2) + (int)ox;
  int cy = (ZONE_H / 2) + (int)oy;
  int x = cx - ew / 2;
  int y = cy - eh / 2;

  cv.fillRoundRect(x, y, ew, eh, rad, mainCol);

  if (blinkOpen > 0.35f) {
    if (cur.smileCut > 0.05f) {
      int cutY = y + eh + (int)(22 - cur.smileCut * 6);
      cv.fillCircle(cx, cutY, (int)(48 * cur.smileCut), BG_COLOR);
    }

    if (cur.innerBrow > 1.0f) {
      int slant = (int)cur.innerBrow;
      if (isLeft) {
        cv.fillTriangle(x + ew - slant - 12, y - 2, x + ew + 4, y - 2, x + ew + 4, y + slant, BG_COLOR);
      } else {
        cv.fillTriangle(x - 4, y - 2, x + slant + 12, y - 2, x - 4, y + slant, BG_COLOR);
      }
    }

    if (cur.outerBrow > 1.0f) {
      int slant = (int)cur.outerBrow;
      if (isLeft) {
        cv.fillTriangle(x - 4, y - 2, x + slant + 14, y - 2, x - 4, y + slant, BG_COLOR);
      } else {
        cv.fillTriangle(x + ew - slant - 14, y - 2, x + ew + 4, y - 2, x + ew + 4, y + slant, BG_COLOR);
      }
    }

    if (cur.pupilAlpha > 0.2f && cur.smileCut < 0.3f) {
      if (currentMood == MOOD_SURPRISED) {
        cv.fillCircle(cx, cy, 14, BG_COLOR);
        cv.fillCircle(cx - 4, cy - 4, 5, ST77XX_WHITE);
      } else if (currentMood == MOOD_FURIOUS) {
        cv.fillRoundRect(x + 14, cy - 6, ew - 28, 12, 5, rgb565(255, 220, 0));
      } else {
        cv.fillCircle(cx - 10 + (int)(ox * 0.4f), y + 22, 6, ST77XX_WHITE);
      }
    }
  }
}

void pushCanvasesToScreen() {
  tft.drawRGBBitmap(LEFT_ZONE_X,  ZONE_Y, canvasL.getBuffer(), ZONE_W, ZONE_H);
  tft.drawRGBBitmap(RIGHT_ZONE_X, ZONE_Y, canvasR.getBuffer(), ZONE_W, ZONE_H);
}

// ==========================================
// 4. EMOTIONAL SEQUENCE & STREAM HANDLERS
// ==========================================
bool charToMood(char rawCmd, VisorMood &outMood) {
  char cmd = toupper(rawCmd);
  switch (cmd) {
    case 'I': outMood = MOOD_IDLE;      return true;
    case 'L': outMood = MOOD_LISTENING; return true;
    case 'S': outMood = MOOD_SPEAKING;  return true;
    case 'H': outMood = MOOD_HAPPY;     return true;
    case 'A': outMood = MOOD_ANGRY;     return true;
    case 'F': outMood = MOOD_FURIOUS;   return true;
    case 'C': outMood = MOOD_CURIOUS;   return true;
    case 'O': outMood = MOOD_SURPRISED; return true;
    case 'D': outMood = MOOD_SAD;       return true;
    case 'Z': outMood = MOOD_SLEEPY;    return true;
    default:  return false;
  }
}

void applyVisorSequence(String seq, unsigned long now) {
  seq.trim();
  seq.toUpperCase();
  if (seq.length() == 0) return;

  if (seq == "M") {
    autoDemoMode = !autoDemoMode;
    return;
  }

  // Clear old queue and load new sequence (1 to 8 moods, e.g. "O,H,A" or "OHA")
  queueHead = 0;
  queueTail = 0;

  for (unsigned int i = 0; i < seq.length(); i++) {
    VisorMood m;
    if (charToMood(seq.charAt(i), m)) {
      if (queueTail < MAX_QUEUE) {
        moodQueue[queueTail++] = m;
      }
    }
  }

  if (queueTail > 0) {
    autoDemoMode = false;
    serialMood = moodQueue[0];
    queueHead = 1;
    nextQueueBeatTime = now + BEAT_DURATION_MS;
    // Hold emotion for 30 seconds (covers long System AI monologues!)
    serialOverrideUntil = now + 30000;
    Serial.printf("Loaded %d-beat visor sequence: %s
", queueTail, seq.c_str());
  }
}

void connectNtfyStream() {
  if (WiFi.status() != WL_CONNECTED) return;
  ntfyClient.setInsecure();
  ntfyHttp.useHTTP10(true);
  ntfyHttp.setUserAgent("ESP32-Visor/1.0");
  ntfyHttp.begin(ntfyClient, ntfy_url);
  ntfyHttp.setTimeout(65000);
  int code = ntfyHttp.GET();
  if (code == HTTP_CODE_OK) {
    Serial.println("Connected to ntfy.sh visor stream!");
    neopixelWrite(RGB_LED, 0, 0, 40);
    delay(150);
    setOnboardLED(currentMood);
  } else {
    Serial.printf("ntfy stream connect failed: %d
", code);
    ntfyHttp.end();
  }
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

  SPI.begin(TFT_SCLK, -1, TFT_MOSI, TFT_CS);
  tft.init(240, 320);
  tft.setSPISpeed(20000000);
  tft.setRotation(1);
  tft.fillScreen(BG_COLOR);

  randomSeed(analogRead(AIPI_AUDIO_PIN));
  setOnboardLED(MOOD_IDLE);
  setTargetForMood(MOOD_IDLE, 0, false);

  WiFi.begin(ssid, password);
  unsigned long wifiStart = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - wifiStart < 10000) {
    delay(250);
  }
  if (WiFi.status() == WL_CONNECTED) {
    Serial.println("WiFi connected!");
    neopixelWrite(RGB_LED, 30, 30, 30);
    delay(150);
    connectNtfyStream();
  }

  nextBlinkTime    = millis() + 2400;
  nextGlanceTime   = millis() + 1600;
  nextDemoTime     = millis() + 5500;
  nextIdleModeTime = millis() + 8000;
}

void loop() {
  unsigned long now = millis();

  // 1A. Read live ntfy.sh stream sequences from AIPI Lite
  if (WiFi.status() == WL_CONNECTED) {
    if (!ntfyHttp.connected()) {
      if (now - lastStreamRetry > 3000) {
        lastStreamRetry = now;
        ntfyHttp.end();
        connectNtfyStream();
      }
    } else {
      WiFiClient* stream = ntfyHttp.getStreamPtr();
      while (stream->available()) {
        String line = stream->readStringUntil('
');
        line.trim();
        if (line.length() >= 1 && line.length() <= 20) {
          applyVisorSequence(line, now);
        }
      }
    }
  }

  // 1B. Read local Serial commands
  if (Serial.available()) {
    String sCmd = Serial.readStringUntil('
');
    applyVisorSequence(sCmd, now);
  }

  // Advance multi-beat emotion sequence while System AI speaks
  if (queueHead < queueTail && now >= nextQueueBeatTime) {
    serialMood = moodQueue[queueHead++];
    nextQueueBeatTime = now + BEAT_DURATION_MS;
    serialOverrideUntil = now + 20000; // Keep holding while speech continues
  }

  // 2. Read Hardware Triggers & Audio Envelope
  bool listenHigh = (digitalRead(AIPI_LISTEN_PIN) == HIGH);
  bool angryHigh  = (digitalRead(AIPI_ANGRY_PIN)  == HIGH);

  int rawAudio = analogRead(AIPI_AUDIO_PIN);
  int audioDelta = abs(rawAudio - audioBaseline);
  if (audioDelta < 60) {
    audioBaseline = (audioBaseline * 15 + rawAudio) / 16;
  }
  bool isSpeakingNow = (audioDelta > AUDIO_SPEAK_THRESHOLD);
  if (isSpeakingNow) {
    lastSpeakTime = now;
  }

  // 3. Determine Active Mood (30s hold keeps emotion alive through full replies!)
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
    tgtLookX = 0;
    tgtLookY = 0;
    lastMood = currentMood;
  }

  // 4. Dynamic Live Pulse & Speech Bounce Calculation
  float pulse = 0;
  float shakeX = 0;
  if (isSpeakingNow || currentMood == MOOD_SPEAKING) {
    float level = (audioDelta > 30) ? (float)audioDelta : (sin(now / 85.0f) * 180.0f + 180.0f);
    pulse = constrain(level / 22.0f, 0.0f, 16.0f);
  }
  if (currentMood == MOOD_ANGRY) {
    pulse += sin(now / 160.0f) * 6.0f;
  } else if (currentMood == MOOD_FURIOUS) {
    pulse += sin(now / 105.0f) * 8.0f;
    shakeX = (float)random(-4, 5);
  }
  setTargetForMood(currentMood, pulse, isSpeakingNow);

  // 5. Non-Blocking Smooth Blink State Machine (with double-blinks)
  if (!isBlinking && now >= nextBlinkTime) {
    isBlinking = true;
    blinkPhase = 1;
  }
  if (isBlinking) {
    if (blinkPhase == 1) {
      blinkOpen -= 0.32f;
      if (blinkOpen <= 0.08f) { blinkOpen = 0.08f; blinkPhase = 2; }
    } else if (blinkPhase == 2) {
      blinkPhase = 3;
    } else if (blinkPhase == 3) {
      blinkOpen += 0.28f;
      if (blinkOpen >= 1.0f) {
        blinkOpen = 1.0f;
        isBlinking = false;
        if (pendingDoubleBlink > 0) {
          pendingDoubleBlink--;
          nextBlinkTime = now + 180;
        } else {
          if (random(0, 100) < 25) pendingDoubleBlink = 1;
          nextBlinkTime = (currentMood == MOOD_LISTENING || currentMood == MOOD_SURPRISED)
                            ? now + random(3400, 6200)
                            : now + random(2400, 5000);
        }
      }
    }
  }

  // 6. 5-Mode Ambient Idle & Passive Glance Engine
  if (currentMood == MOOD_IDLE && now >= nextIdleModeTime) {
    int prevMode = idleSubMode;
    idleSubMode = random(0, 5);
    idleStep = 0;
    if (prevMode == 3 && idleSubMode != 3) {
      pendingDoubleBlink = 1; // Wake-up double blink after drowsy drift
    }
    nextIdleModeTime = now + random(7000, 13000);
    nextGlanceTime = now;
  }

  if (now >= nextGlanceTime) {
    if (currentMood == MOOD_LISTENING) {
      float lx[] = {-7, -3, 0, 0, 3, 7};
      float ly[] = {-4, 0, 0, 4};
      tgtLookX = lx[random(0, 6)];
      tgtLookY = ly[random(0, 4)];
      nextGlanceTime = now + random(900, 1800);
    } else if (currentMood == MOOD_IDLE) {
      if (idleSubMode == 1) { // Curious desk inspection
        tgtLookX = (idleStep % 2 == 0) ? -12 : 12;
        tgtLookY = 10;
        idleStep++;
        nextGlanceTime = now + 1600;
      } else if (idleSubMode == 2) { // Rapid data scan
        tgtLookX = random(-16, 17);
        tgtLookY = random(-10, 11);
        nextGlanceTime = now + 450;
      } else if (idleSubMode == 3) { // Drowsy drift
        tgtLookX = 0;
        tgtLookY = 12;
        nextGlanceTime = now + 2500;
      } else if (idleSubMode == 4) { // Bored ceiling roll
        float rollX[] = {-14, 0, 14, 0};
        float rollY[] = {-12, -15, -12, 0};
        tgtLookX = rollX[idleStep % 4];
        tgtLookY = rollY[idleStep % 4];
        idleStep++;
        nextGlanceTime = now + 1100;
      } else { // Standard alert scan
        float ix[] = {-14, -6, 0, 0, 6, 14};
        float iy[] = {-8, 0, 0, 8};
        tgtLookX = ix[random(0, 6)];
        tgtLookY = iy[random(0, 4)];
        nextGlanceTime = now + random(1800, 3600);
      }
    } else if (currentMood == MOOD_CURIOUS || currentMood == MOOD_SAD) {
      float ix[] = {-14, -6, 0, 0, 6, 14};
      float iy[] = {-8, 0, 0, 8};
      tgtLookX = ix[random(0, 6)];
      tgtLookY = iy[random(0, 4)];
      nextGlanceTime = now + random(1800, 3600);
    } else {
      tgtLookX = 0;
      tgtLookY = 0;
    }
  }

  // 7. Smoothly Interpolate Shape, Color & Gaze Toward Target
  const float speed = 0.28f;
  cur.wL         = lerpVal(cur.wL, tgt.wL, speed);
  cur.hL         = lerpVal(cur.hL, tgt.hL, speed);
  cur.wR         = lerpVal(cur.wR, tgt.wR, speed);
  cur.hR         = lerpVal(cur.hR, tgt.hR, speed);
  cur.rad        = lerpVal(cur.rad, tgt.rad, speed);
  cur.innerBrow  = lerpVal(cur.innerBrow, tgt.innerBrow, speed);
  cur.outerBrow  = lerpVal(cur.outerBrow, tgt.outerBrow, speed);
  cur.smileCut   = lerpVal(cur.smileCut, tgt.smileCut, speed);
  cur.pupilAlpha = lerpVal(cur.pupilAlpha, tgt.pupilAlpha, speed);
  cur.r          = lerpVal(cur.r, tgt.r, speed);
  cur.g          = lerpVal(cur.g, tgt.g, speed);
  cur.b          = lerpVal(cur.b, tgt.b, speed);

  curLookX = lerpVal(curLookX, tgtLookX, 0.25f);
  curLookY = lerpVal(curLookY, tgtLookY, 0.25f);

  // 8. Render Both Eyes in Off-Screen RAM & Push Seamlessly
  renderEyeToCanvas(canvasL, true,  cur.wL, cur.hL, curLookX + shakeX, curLookY);
  renderEyeToCanvas(canvasR, false, cur.wR, cur.hR, curLookX + shakeX, curLookY);
  pushCanvasesToScreen();

  delay(22);
}
