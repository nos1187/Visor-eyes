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

// Hardware SPI routed to GPIO 1-5 for fast, zero-wipe canvas pushes
Adafruit_ST7789 tft = Adafruit_ST7789(&SPI, TFT_CS, TFT_DC, TFT_RST);

// Off-screen RAM canvases (132x172 each = ~90KB total SRAM)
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
  float wL, hL;          // Left eye width & height
  float wR, hR;          // Right eye width & height
  float rad;             // Corner radius
  float innerBrow;       // Inward angry brow slant (0..45)
  float outerBrow;       // Outward sad brow slant (0..35)
  float smileCut;        // Bottom arch cutout ratio (0..1)
  float pupilAlpha;      // Pupil/highlight visibility (0..1)
  float r, g, b;         // RGB888 color channels for smooth color blending
};

EyeParams cur = {80, 110, 80, 110, 22, 0, 0, 0, 0, 0, 255, 255};
EyeParams tgt = {80, 110, 80, 110, 22, 0, 0, 0, 0, 0, 255, 255};

VisorMood currentMood = MOOD_IDLE;
VisorMood lastMood    = MOOD_IDLE;
VisorMood serialMood  = MOOD_IDLE;

bool autoDemoMode = false;
unsigned long nextBlinkTime  = 0;
unsigned long nextGlanceTime = 0;
unsigned long nextDemoTime   = 0;
unsigned long lastSpeakTime  = 0;
unsigned long serialOverrideUntil = 0;

// Multi-beat emotional sequence queue (e.g., "CH", "OHA")
char moodQueue[8];
int queueHead = 0;
int queueTail = 0;
unsigned long nextBeatTime = 0;
const unsigned long BEAT_INTERVAL_MS = 2800;
const unsigned long MOOD_HOLD_MS     = 30000;

// 5 rotating ambient idle behaviors
int idleBehavior = 0;
unsigned long nextIdleSwitch = 0;

float curLookX = 0, curLookY = 0;
float tgtLookX = 0, tgtLookY = 0;
float blinkOpen = 1.0;
bool isBlinking = false;
int blinkPhase = 0;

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

void setTargetForMood(VisorMood m, float pulse, unsigned long now) {
  switch (m) {
    case MOOD_IDLE:
      if (idleBehavior == 1) {
        // Curious desk inspection squint
        tgt = {84, 122, 76, 74, 22, 0, 0, 0, 0.5, 40, 255, 255};
      } else if (idleBehavior == 2) {
        // Rapid dungeon stat calculation flicker
        float micro = sin(now / 70.0f) * 4.0f;
        tgt = {78, 104 + micro, 78, 104 - micro, 18, 0, 0, 0, 0.8, 0, 235, 255};
      } else if (idleBehavior == 3) {
        // Drowsy power-save drift
        tgt = {82, 58, 82, 58, 16, 0, 0, 0, 0, 0, 160, 230};
      } else {
        // Standard alert cyan or ceiling roll
        tgt = {80, 110, 80, 110, 22, 0, 0, 0, 0, 0, 255, 255};
      }
      break;
    case MOOD_LISTENING:
      tgt = {84, 122, 84, 114, 24, 0, 0, 0, 1.0, 0, 185, 255};
      break;
    case MOOD_SPEAKING:
      tgt = {82, 98 + pulse, 82, 98 + pulse, 34, 0, 0, 1.0, 0, 0, 255, 170};
      break;
    case MOOD_HAPPY:
      tgt = {82, 96 + pulse * 0.7f, 82, 96 + pulse * 0.7f, 38, 0, 0, 1.0, 0, 0, 255, 65};
      break;
    case MOOD_ANGRY:
      tgt = {80 + pulse, 74 + pulse, 80 + pulse, 74 + pulse, 14, 34, 0, 0, 0, 255, 15, 0};
      break;
    case MOOD_FURIOUS:
      tgt = {86 + pulse, 84 + pulse, 86 + pulse, 84 + pulse, 12, 42, 0, 0, 0.8, 255, 55, 0};
      break;
    case MOOD_CURIOUS:
      tgt = {84, 126 + pulse * 0.5f, 78, 70, 22, 0, 0, 0, 0.5, 60, 255, 255};
      break;
    case MOOD_SURPRISED:
      tgt = {88 + pulse * 0.5f, 134 + pulse * 0.6f, 88 + pulse * 0.5f, 134 + pulse * 0.6f, 26, 0, 0, 0, 1.0, 255, 220, 0};
      break;
    case MOOD_SAD:
      tgt = {80, 82 + pulse * 0.4f, 80, 82 + pulse * 0.4f, 18, 0, 30, 0, 0, 50, 150, 255};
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
// 4. MULTI-BEAT SEQUENCE & STREAM HANDLERS
// ==========================================
bool applySingleMoodChar(char rawCmd, unsigned long now) {
  char cmd = toupper(rawCmd);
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
    case 'M': autoDemoMode = !autoDemoMode; return true;
    default:  return false;
  }
  serialOverrideUntil = now + MOOD_HOLD_MS;
  return true;
}

void applyVisorSequence(String seq, unsigned long now) {
  seq.trim();
  seq.toUpperCase();
  if (seq.length() == 0) return;

  queueHead = 0;
  queueTail = 0;
  for (unsigned int i = 0; i < seq.length() && queueTail < 8; i++) {
    char c = seq.charAt(i);
    if (strchr("ILSHAFCOZD", c)) {
      moodQueue[queueTail++] = c;
    } else if (c == 'M') {
      autoDemoMode = !autoDemoMode;
      return;
    }
  }

  if (queueTail > 0) {
    applySingleMoodChar(moodQueue[0], now);
    queueHead = 1;
    nextBeatTime = now + BEAT_INTERVAL_MS;
    Serial.printf("Loaded %d-beat visor sequence: %s\n", queueTail, seq.c_str());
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
    Serial.printf("ntfy stream connect failed: %d\n", code);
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
  setTargetForMood(MOOD_IDLE, 0, millis());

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

  nextBlinkTime  = millis() + 2400;
  nextGlanceTime = millis() + 1600;
  nextDemoTime   = millis() + 5500;
  nextIdleSwitch = millis() + 8000;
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
        String line = stream->readStringUntil('\n');
        line.trim();
        if (line.length() >= 1 && line.length() <= 8) {
          applyVisorSequence(line, now);
        }
      }
    }
  }

  // 1B. Read local Serial commands
  if (Serial.available()) {
    String sCmd = Serial.readStringUntil('\n');
    applyVisorSequence(sCmd, now);
  }

  // 1C. Step through multi-beat mood queue while speaking
  if (queueHead < queueTail && now >= nextBeatTime) {
    applySingleMoodChar(moodQueue[queueHead++], now);
    nextBeatTime = now + BEAT_INTERVAL_MS;
  }

  // 2. Read Hardware Triggers & Audio Envelope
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

  // 3. Determine Active Mood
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

  // Rotate ambient idle behavior every 7-12 seconds when in IDLE
  if (currentMood == MOOD_IDLE && now >= nextIdleSwitch) {
    idleBehavior = (idleBehavior + 1) % 5;
    nextIdleSwitch = now + random(7000, 12000);
  }

  // 4. Dynamic Live Pulse Calculation (voice bounce applies even during mood overrides)
  float pulse = 0;
  float shakeX = 0;
  bool isAudioActive = (now - lastSpeakTime < 300 && lastSpeakTime != 0);
  if (currentMood == MOOD_SPEAKING || isAudioActive) {
    float level = (audioDelta > 30) ? (float)audioDelta : (sin(now / 85.0f) * 180.0f + 180.0f);
    pulse = constrain(level / 20.0f, 0.0f, 18.0f);
  }
  if (currentMood == MOOD_ANGRY) {
    pulse += sin(now / 150.0f) * 7.0f;
  } else if (currentMood == MOOD_FURIOUS) {
    pulse += sin(now / 95.0f) * 10.0f;
    shakeX = (float)random(-4, 5);
  }
  setTargetForMood(currentMood, pulse, now);

  // 5. Non-Blocking Smooth Blink State Machine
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
        nextBlinkTime = (currentMood == MOOD_LISTENING || currentMood == MOOD_SURPRISED)
                          ? now + random(3400, 6200)
                          : now + random(2200, 4800);
      }
    }
  }

  // 6. Passive Eye Glance Targets (driven by mood & idle sub-mode)
  if (now >= nextGlanceTime) {
    if (currentMood == MOOD_IDLE && idleBehavior == 4) {
      // Bored ceiling roll
      tgtLookX = (tgtLookX < 0) ? 14 : -14;
      tgtLookY = -12;
      nextGlanceTime = now + 1800;
    } else if (currentMood == MOOD_IDLE && idleBehavior == 2) {
      // Rapid stat-crunching micro-glances
      tgtLookX = random(-12, 13);
      tgtLookY = random(-4, 5);
      nextGlanceTime = now + random(450, 900);
    } else if (currentMood == MOOD_IDLE && idleBehavior == 3) {
      // Drowsy downward drift
      tgtLookX = 0;
      tgtLookY = 10;
      nextGlanceTime = now + 2500;
    } else if (currentMood == MOOD_LISTENING) {
      float lx[] = {-7, -3, 0, 0, 3, 7};
      float ly[] = {-4, 0, 0, 4};
      tgtLookX = lx[random(0, 6)];
      tgtLookY = ly[random(0, 4)];
      nextGlanceTime = now + random(900, 1800);
    } else if (currentMood == MOOD_IDLE || currentMood == MOOD_CURIOUS || currentMood == MOOD_SAD) {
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
