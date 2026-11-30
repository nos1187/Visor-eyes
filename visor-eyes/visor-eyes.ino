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
  MOOD_FURIOUS, MOOD_CURIOUS, MOOD_SURPRISED, MOOD_SAD, MOOD_SLEEPY,
  MOOD_ACHIEVEMENT, MOOD_REWARD
};

struct EyeParams {
  float wL, hL;          // Left eye width & height
  float wR, hR;          // Right eye width & height
  float rad;             // Corner radius
  float innerBrow;       // Inward angry brow slant (0..45)
  float outerBrow;       // Outward sad brow slant (0..35)
  float smileCut;        // Bottom arch cutout ratio (0..1)
  float pupilAlpha;      // Pupil/highlight visibility (0..1)
  float r, g, b;         // RGB888 color channels
};

EyeParams cur = {80, 110, 80, 110, 22, 0, 0, 0, 0, 0, 255, 255};
EyeParams tgt = {80, 110, 80, 110, 22, 0, 0, 0, 0, 0, 255, 255};

VisorMood currentMood = MOOD_IDLE;
VisorMood lastMood    = MOOD_IDLE;
VisorMood serialMood  = MOOD_IDLE;

// Extended Multi-Beat Sequence Queue (Supports up to 16 beats!)
const int MAX_SEQ = 16;
char seqQueue[MAX_SEQ];
int seqCount = 0;
int seqIndex = 0;
unsigned long nextBeatTime = 0;
const unsigned long BEAT_DURATION_MS = 1800; // 1.8s per beat for fast, expressive mid-speech shifts

// 5 Ambient Idle Animation Modes
int idleVariant = 0;
unsigned long nextIdleVariantTime = 0;
const unsigned long IDLE_VARIANT_MS = 6500;

bool autoDemoMode = false;
unsigned long nextBlinkTime  = 0;
unsigned long nextGlanceTime = 0;
unsigned long nextDemoTime   = 0;
unsigned long lastSpeakTime  = 0;
unsigned long serialOverrideUntil = 0;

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
  // WS2812 is GRB order on ESP32-S3-Zero
  switch (m) {
    case MOOD_IDLE:        neopixelWrite(RGB_LED, 12, 0, 18); break;
    case MOOD_LISTENING:   neopixelWrite(RGB_LED, 8,  0, 32); break;
    case MOOD_SPEAKING:    neopixelWrite(RGB_LED, 28, 0, 10); break;
    case MOOD_HAPPY:       neopixelWrite(RGB_LED, 34, 4, 0);  break;
    case MOOD_ANGRY:       neopixelWrite(RGB_LED, 0, 34, 0);  break;
    case MOOD_FURIOUS:     neopixelWrite(RGB_LED, 8, 38, 0);  break;
    case MOOD_CURIOUS:     neopixelWrite(RGB_LED, 18, 0, 28); break;
    case MOOD_SURPRISED:   neopixelWrite(RGB_LED, 28, 30, 0); break;
    case MOOD_SAD:         neopixelWrite(RGB_LED, 4,  0, 26); break;
    case MOOD_SLEEPY:      neopixelWrite(RGB_LED, 2,  0, 10); break;
    case MOOD_ACHIEVEMENT: neopixelWrite(RGB_LED, 26, 36, 0); break; // Bright Gold
    case MOOD_REWARD:      neopixelWrite(RGB_LED, 28, 32, 0); break; // Coin Gold
  }
}

void setTargetForMood(VisorMood m, float pulse) {
  switch (m) {
    case MOOD_IDLE:
      if (idleVariant == 1) {
        // Curious Desk Inspection (asymmetric eyes)
        tgt = {86, 124, 76, 66, 22, 0, 0, 0, 0.6, 20, 255, 240};
      } else if (idleVariant == 2) {
        // Rapid Dungeon Data-Crunch (energetic vertical pulse)
        float dataPulse = sin(millis() / 90.0f) * 14.0f;
        tgt = {78, 95 + dataPulse, 78, 95 - dataPulse, 16, 0, 0, 0, 0.8, 0, 220, 255};
      } else if (idleVariant == 3) {
        // Power-Save Drowsy Drift (half-lidded)
        tgt = {82, 48, 82, 48, 14, 0, 0, 0, 0, 0, 140, 230};
      } else if (idleVariant == 4) {
        // Sarcastic Ceiling Roll
        tgt = {80, 102, 80, 102, 24, 0, 0, 0.3, 0, 0, 245, 255};
      } else {
        // 0: Standard Alert Scan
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
      // Bold, unmistakable neon-lime upward crescent arches (^ ^)
      tgt = {92, 68 + pulse * 0.5f, 92, 68 + pulse * 0.5f, 42, 0, 0, 1.0, 0, 40, 255, 30};
      break;
    case MOOD_ANGRY:
      tgt = {82 + pulse, 72 + pulse, 82 + pulse, 72 + pulse, 14, 38, 0, 0, 0, 255, 15, 0};
      break;
    case MOOD_FURIOUS:
      tgt = {88 + pulse, 82 + pulse, 88 + pulse, 82 + pulse, 12, 44, 0, 0, 0.8, 255, 50, 0};
      break;
    case MOOD_CURIOUS:
      tgt = {86, 128, 76, 64, 22, 0, 0, 0, 0.6, 80, 255, 255};
      break;
    case MOOD_SURPRISED:
      tgt = {92, 140, 92, 140, 28, 0, 0, 0, 1.0, 255, 220, 0};
      break;
    case MOOD_SAD:
      tgt = {80, 78, 80, 78, 18, 0, 34, 0, 0, 50, 140, 255};
      break;
    case MOOD_SLEEPY:
      tgt = {80, 44, 80, 44, 14, 0, 0, 0, 0, 0, 105, 220};
      break;
    case MOOD_ACHIEVEMENT:
      tgt = {96, 96, 96, 96, 48, 0, 0, 0, 0, 255, 215, 0};
      break;
    case MOOD_REWARD:
      tgt = {94, 120, 94, 120, 24, 0, 0, 0, 0, 255, 200, 0};
      break;
  }
}

// Helper: Draw a 5-pointed star on canvas
void drawStar(GFXcanvas16 &cv, int cx, int cy, int rOuter, int rInner, float angleOffset, uint16_t color) {
  int px[10], py[10];
  for (int i = 0; i < 10; i++) {
    float angle = angleOffset + (i * PI / 5.0f) - (PI / 2.0f);
    int r = (i % 2 == 0) ? rOuter : rInner;
    px[i] = cx + (int)(cos(angle) * r);
    py[i] = cy + (int)(sin(angle) * r);
  }
  for (int i = 0; i < 10; i++) {
    int next = (i + 1) % 10;
    cv.fillTriangle(cx, cy, px[i], py[i], px[next], py[next], color);
  }
}

// Helper: Draw a 4-point sparkle
void drawSparkle(GFXcanvas16 &cv, int cx, int cy, int size, uint16_t color) {
  if (size <= 1) return;
  cv.drawFastHLine(cx - size, cy, size * 2 + 1, color);
  cv.drawFastVLine(cx, cy - size, size * 2 + 1, color);
  int diag = size / 2;
  cv.drawLine(cx - diag, cy - diag, cx + diag, cy + diag, color);
  cv.drawLine(cx - diag, cy + diag, cx + diag, cy - diag, color);
}

// Helper: Draw 4 bouncing, clinking gold coins per eyeball
void drawClinkingCoins(GFXcanvas16 &cv, int cx, int cy, float pulse) {
  unsigned long now = millis();
  uint16_t coinGold   = rgb565(255, 210, 0);
  uint16_t coinShadow = rgb565(190, 125, 0);
  uint16_t coinBright = rgb565(255, 250, 160);

  // 4 stacked coins bouncing in a staggered wave ("clink-clink-clink-clink")
  for (int i = 0; i < 4; i++) {
    float phase = (now / 140.0f) - (i * 0.85f);
    float bounce = max(0.0f, sin(phase)) * (10.0f + pulse * 0.4f);
    int coinY = (cy + 36) - (i * 22) - (int)bounce;
    int coinW = 68;
    int coinH = 16;

    // Coin edge thickness
    cv.fillRoundRect(cx - coinW / 2, coinY + 3, coinW, coinH, 8, coinShadow);
    // Coin top face
    cv.fillRoundRect(cx - coinW / 2, coinY, coinW, coinH, 8, coinGold);
    // Inner rim highlight
    cv.drawRoundRect(cx - coinW / 2 + 4, coinY + 2, coinW - 8, coinH - 4, 6, coinBright);

    // Metallic glint when coin hits peak bounce
    if (bounce > 7.5f) {
      drawSparkle(cv, cx + ((i % 2 == 0) ? 24 : -24), coinY + 2, 7, ST77XX_WHITE);
    }
  }
}

void renderEyeToCanvas(GFXcanvas16 &cv, bool isLeft, float w, float h, float ox, float oy, float pulse) {
  cv.fillScreen(BG_COLOR);

  int cx = (ZONE_W / 2) + (int)ox;
  int cy = (ZONE_H / 2) + (int)oy;

  // Special Rendering for Achievement Stars (W)
  if (currentMood == MOOD_ACHIEVEMENT) {
    float spin = sin(millis() / 220.0f) * 0.28f + (isLeft ? 0.08f : -0.08f);
    int starR = 54 + (int)(sin(millis() / 130.0f) * 5.0f + pulse * 0.3f);
    drawStar(cv, cx, cy, starR, starR * 0.44f, spin, rgb565(255, 200, 0));
    drawStar(cv, cx, cy, starR * 0.65f, starR * 0.28f, spin, rgb565(255, 250, 140));

    int sp1 = 6 + (int)(sin(millis() / 110.0f) * 5.0f);
    int sp2 = 6 + (int)(cos(millis() / 120.0f) * 5.0f);
    drawSparkle(cv, cx - 42, cy - 42, sp1, ST77XX_WHITE);
    drawSparkle(cv, cx + 44, cy + 38, sp2, rgb565(255, 255, 180));
    return;
  }

  // Special Rendering for Clinking Gold Coins (R)
  if (currentMood == MOOD_REWARD) {
    drawClinkingCoins(cv, cx, cy, pulse);
    return;
  }

  uint16_t mainCol = rgb565(cur.r, cur.g, cur.b);
  float effectiveH = max(8.0f, h * blinkOpen);
  int ew = (int)w;
  int eh = (int)effectiveH;
  int rad = (blinkOpen < 0.2f) ? 4 : (int)cur.rad;

  int x = cx - ew / 2;
  int y = cy - eh / 2;

  cv.fillRoundRect(x, y, ew, eh, rad, mainCol);

  if (blinkOpen > 0.35f) {
    // Happy / Speaking bottom crescent arch cutout
    if (cur.smileCut > 0.05f) {
      int cutY = y + eh + (int)(16 - cur.smileCut * 8);
      cv.fillCircle(cx, cutY, (int)(52 * cur.smileCut), BG_COLOR);
    }

    // Angry / Furious inward brow slant
    if (cur.innerBrow > 1.0f) {
      int slant = (int)cur.innerBrow;
      if (isLeft) {
        cv.fillTriangle(x + ew - slant - 12, y - 2, x + ew + 4, y - 2, x + ew + 4, y + slant, BG_COLOR);
      } else {
        cv.fillTriangle(x - 4, y - 2, x + slant + 12, y - 2, x - 4, y + slant, BG_COLOR);
      }
    }

    // Sad outward brow slant
    if (cur.outerBrow > 1.0f) {
      int slant = (int)cur.outerBrow;
      if (isLeft) {
        cv.fillTriangle(x - 4, y - 2, x + slant + 14, y - 2, x - 4, y + slant, BG_COLOR);
      } else {
        cv.fillTriangle(x + ew - slant - 14, y - 2, x + ew + 4, y - 2, x + ew + 4, y + slant, BG_COLOR);
      }
    }

    // Focus glints / pupils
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
// 4. MULTI-BEAT SEQUENCE & CLOUD STREAM HANDLERS
// ==========================================
VisorMood charToMood(char cmd, unsigned long now) {
  switch (toupper(cmd)) {
    case 'L': return MOOD_LISTENING;
    case 'S': lastSpeakTime = now; return MOOD_SPEAKING;
    case 'H': return MOOD_HAPPY;
    case 'A': return MOOD_ANGRY;
    case 'F': return MOOD_FURIOUS;
    case 'C': return MOOD_CURIOUS;
    case 'O': return MOOD_SURPRISED;
    case 'D': return MOOD_SAD;
    case 'Z': return MOOD_SLEEPY;
    case 'W': return MOOD_ACHIEVEMENT;
    case 'R': return MOOD_REWARD;
    case 'I':
    default:  return MOOD_IDLE;
  }
}

void applyVisorSequence(String rawSeq, unsigned long now) {
  String cleaned = "";
  for (unsigned int i = 0; i < rawSeq.length(); i++) {
    char c = toupper(rawSeq.charAt(i));
    if (strchr("ILSHAFCOZWRDM", c)) {
      cleaned += c;
    }
  }
  if (cleaned.length() == 0) return;

  if (cleaned.indexOf('M') >= 0) {
    autoDemoMode = !autoDemoMode;
    seqCount = 0;
    return;
  }

  autoDemoMode = false;
  seqCount = min((int)cleaned.length(), MAX_SEQ);
  for (int i = 0; i < seqCount; i++) {
    seqQueue[i] = cleaned.charAt(i);
  }
  seqIndex = 0;
  serialMood = charToMood(seqQueue[0], now);
  nextBeatTime = now + BEAT_DURATION_MS;
  // Hold expression for full sequence + 25s extra so long monologues never cut to idle
  serialOverrideUntil = now + (seqCount * BEAT_DURATION_MS) + 25000;
  Serial.printf("Loaded %d-beat visor sequence: %s\n", seqCount, cleaned.c_str());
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
    delay(120);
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
  setTargetForMood(MOOD_IDLE, 0);

  WiFi.begin(ssid, password);
  unsigned long wifiStart = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - wifiStart < 10000) {
    delay(250);
  }
  if (WiFi.status() == WL_CONNECTED) {
    Serial.println("WiFi connected!");
    neopixelWrite(RGB_LED, 30, 30, 30);
    delay(120);
    connectNtfyStream();
  }

  nextBlinkTime       = millis() + 2400;
  nextGlanceTime      = millis() + 1600;
  nextDemoTime        = millis() + 5500;
  nextIdleVariantTime = millis() + IDLE_VARIANT_MS;
}

void loop() {
  unsigned long now = millis();

  // 1A. Read live ntfy.sh stream commands (supports 1 to 16 beat sequences!)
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
        if (line.length() >= 1 && line.length() <= 32) {
          applyVisorSequence(line, now);
        }
      }
    }
  }

  // 1B. Read local Serial commands
  if (Serial.available()) {
    String sCmd = Serial.readStringUntil('\n');
    sCmd.trim();
    if (sCmd.length() >= 1) {
      applyVisorSequence(sCmd, now);
    }
  }

  // 1C. Step through multi-beat emotion sequence while speaking
  if (seqCount > 1 && now < serialOverrideUntil && now >= nextBeatTime) {
    if (seqIndex + 1 < seqCount) {
      seqIndex++;
      serialMood = charToMood(seqQueue[seqIndex], now);
      nextBeatTime = now + BEAT_DURATION_MS;
    }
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
      currentMood = (VisorMood)((currentMood + 1) % 12);
      nextDemoTime = now + 4500;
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

  // 4. Dynamic Live Pulse Calculation (layers speech bounce onto active emotions!)
  float pulse = 0;
  float shakeX = 0;
  bool isSpeakingAudio = (audioDelta > 30) || (now - lastSpeakTime < 350 && lastSpeakTime != 0);

  if (isSpeakingAudio) {
    float level = (audioDelta > 30) ? (float)audioDelta : (sin(now / 85.0f) * 180.0f + 180.0f);
    pulse = constrain(level / 20.0f, 0.0f, 18.0f);
  } else if (currentMood == MOOD_ANGRY) {
    pulse = sin(now / 160.0f) * 7.0f;
  } else if (currentMood == MOOD_FURIOUS) {
    pulse = sin(now / 105.0f) * 9.0f;
    shakeX = (float)random(-4, 5);
  }
  setTargetForMood(currentMood, pulse);

  // 5. Non-Blocking Smooth Blink State Machine (disabled during Stars & Coins)
  if (!isBlinking && now >= nextBlinkTime &&
      currentMood != MOOD_ACHIEVEMENT && currentMood != MOOD_REWARD) {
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
                          : now + random(2400, 5000);
      }
    }
  }

  // 6. Rotate 5 Ambient Idle Variations & Passive Eye Glances
  if (currentMood == MOOD_IDLE && now >= nextIdleVariantTime) {
    idleVariant = (idleVariant + 1) % 5;
    nextIdleVariantTime = now + IDLE_VARIANT_MS;
    if (idleVariant == 0) {
      // Trigger a snappy wake-up blink when returning from drowsy/ceiling roll
      isBlinking = true;
      blinkPhase = 1;
    }
  }

  if (now >= nextGlanceTime) {
    if (currentMood == MOOD_LISTENING) {
      float lx[] = {-7, -3, 0, 0, 3, 7};
      float ly[] = {-4, 0, 0, 4};
      tgtLookX = lx[random(0, 6)];
      tgtLookY = ly[random(0, 4)];
      nextGlanceTime = now + random(900, 1800);
    } else if (currentMood == MOOD_IDLE) {
      if (idleVariant == 1) {
        // Curious desk inspection
        tgtLookX = random(-16, 17);
        tgtLookY = random(4, 14);
        nextGlanceTime = now + random(1400, 2400);
      } else if (idleVariant == 2) {
        // Rapid dungeon data-crunch darting
        float dx[] = {-18, 18, -12, 12, 0};
        tgtLookX = dx[random(0, 5)];
        tgtLookY = random(-6, 7);
        nextGlanceTime = now + random(320, 650);
      } else if (idleVariant == 3) {
        // Power-save drowsy drift downward
        tgtLookX = random(-6, 7);
        tgtLookY = 14;
        nextGlanceTime = now + random(2000, 3200);
      } else if (idleVariant == 4) {
        // Sarcastic ceiling roll upward
        tgtLookX = (tgtLookX <= 0) ? 16 : -16;
        tgtLookY = -16;
        nextGlanceTime = now + random(1200, 2000);
      } else {
        // Standard alert scan
        float ix[] = {-15, -7, 0, 0, 7, 15};
        float iy[] = {-8, 0, 0, 8};
        tgtLookX = ix[random(0, 6)];
        tgtLookY = iy[random(0, 4)];
        nextGlanceTime = now + random(1800, 3400);
      }
    } else if (currentMood == MOOD_CURIOUS || currentMood == MOOD_SAD) {
      float ix[] = {-14, -6, 0, 0, 6, 14};
      float iy[] = {-8, 0, 0, 8};
      tgtLookX = ix[random(0, 6)];
      tgtLookY = iy[random(0, 4)];
      nextGlanceTime = now + random(1800, 3400);
    } else {
      tgtLookX = 0;
      tgtLookY = 0;
      nextGlanceTime = now + 1000;
    }
  }

  // 7. Smoothly Interpolate Shape, Color & Gaze Toward Target
  const float speed = 0.30f;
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

  curLookX = lerpVal(curLookX, tgtLookX, 0.28f);
  curLookY = lerpVal(curLookY, tgtLookY, 0.28f);

  // 8. Render Both Eyes in Off-Screen RAM & Push Seamlessly
  renderEyeToCanvas(canvasL, true,  cur.wL, cur.hL, curLookX + shakeX, curLookY, pulse);
  renderEyeToCanvas(canvasR, false, cur.wR, cur.hR, curLookX + shakeX, curLookY, pulse);
  pushCanvasesToScreen();

  delay(22); // ~40-45 FPS smooth animation cadence
}
