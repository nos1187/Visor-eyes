#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ST7789.h>
#include <SPI.h>

// ==========================================
// 0. FORWARD DECLARATIONS (Fixes arduino-cli prototype hoisting)
// ==========================================
enum VisorMood : uint8_t;
struct EyeParams;

uint16_t rgb565(float r, float g, float b);
float lerpVal(float a, float b, float t);
void setOnboardLED(VisorMood m);
void setTargetForMood(VisorMood m, float pulse, unsigned long now);
void drawStar5(GFXcanvas16 &cv, int cx, int cy, float rOuter, float rInner, float angleRad, uint16_t col);
void drawSparkle(GFXcanvas16 &cv, int sx, int sy, int sz, uint16_t col);
void drawGoldCoins(GFXcanvas16 &cv, int cx, int cy, unsigned long now, bool isLeft);
void renderEyeToCanvas(GFXcanvas16 &cv, bool isLeft, float w, float h, float ox, float oy, unsigned long now);
void pushCanvasesToScreen();
bool applySingleMoodChar(char rawCmd, unsigned long now);
void queueVisorSequence(String rawStr, unsigned long now);
void connectNtfyStream();

// ==========================================
// 1. WIFI & NTFY STREAM SETTINGS
// ==========================================
const char* ssid     = "asktheboss";
const char* password = "widecow994";
const char* ntfy_url = "https://ntfy.sh/jonathan_system_ai_visor_1187/raw";

WiFiClientSecure ntfyClient;
HTTPClient ntfyHttp;
unsigned long lastStreamRetry = 0;

// ==========================================
// 2. VERIFIED DISPLAY PINS (GPIO 1 - 5)
// ==========================================
#define TFT_SCLK         1   // Grey
#define TFT_MOSI         2   // Purple
#define TFT_RST          3   // Blue
#define TFT_DC           4   // Green
#define TFT_CS           5   // Yellow
#define RGB_LED          21  // Onboard WS2812 (GRB)

// ==========================================
// 3. AIPI LITE INPUT PINS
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
// 4. COLOR PALETTE & SMOOTH MORPH PARAMETERS
// ==========================================
#define BG_COLOR         0x0000

enum VisorMood : uint8_t {
  MOOD_IDLE, MOOD_LISTENING, MOOD_SPEAKING, MOOD_HAPPY, MOOD_ANGRY,
  MOOD_FURIOUS, MOOD_CURIOUS, MOOD_SURPRISED, MOOD_SAD, MOOD_SLEEPY,
  MOOD_ACHIEVEMENT, MOOD_REWARD
};

struct EyeParams {
  float wL, hL;          // Left eye width & height
  float wR, hR;          // Right eye width & height
  float rad;             // Corner radius
  float innerBrow;       // Inward angry brow slant (0..45)
  float outerBrow;       // Outward sad/piqued brow slant (0..35)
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
unsigned long listenWindowUntil   = 0;

// 5 Rotating Idle Variants
int idleVariant = 0;
unsigned long nextIdleSwitch = 0;
bool idleSnapWake = false;

// 16-Beat Speech Choreography Sequence Queue
const int MAX_SEQ = 16;
const unsigned long BEAT_INTERVAL = 1600;
char moodSeq[MAX_SEQ + 1] = "";
int seqLen = 0;
int seqIdx = 0;
unsigned long nextBeatTime = 0;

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
    case MOOD_IDLE:        neopixelWrite(RGB_LED, 10, 0, 15); break;
    case MOOD_LISTENING:   neopixelWrite(RGB_LED, 18, 18, 24); break;
    case MOOD_SPEAKING:    neopixelWrite(RGB_LED, 24, 0, 8);  break;
    case MOOD_HAPPY:       neopixelWrite(RGB_LED, 28, 0, 0);  break;
    case MOOD_ACHIEVEMENT: neopixelWrite(RGB_LED, 26, 32, 0); break;
    case MOOD_REWARD:      neopixelWrite(RGB_LED, 20, 32, 0); break;
    case MOOD_ANGRY:       neopixelWrite(RGB_LED, 0, 28, 0);  break;
    case MOOD_FURIOUS:     neopixelWrite(RGB_LED, 6, 32, 0);  break;
    case MOOD_CURIOUS:     neopixelWrite(RGB_LED, 0, 22, 28); break;
    case MOOD_SURPRISED:   neopixelWrite(RGB_LED, 24, 28, 0); break;
    case MOOD_SAD:         neopixelWrite(RGB_LED, 4,  0, 26); break;
    case MOOD_SLEEPY:      neopixelWrite(RGB_LED, 2,  10, 16); break;
  }
}

void setTargetForMood(VisorMood m, float pulse, unsigned long now) {
  switch (m) {
    case MOOD_IDLE:
      switch (idleVariant) {
        case 0: // Alert Room Scan (Classic Ice Cyan)
          tgt = {80, 110, 80, 110, 22, 0, 0, 0, 0, 0, 245, 255};
          break;
        case 1: // Curious Desk Inspection (Electric Violet / Magenta)
          tgt = {86, 126, 76, 66, 20, 0, 0, 0, 0.7, 215, 65, 255};
          break;
        case 2: // Dungeon Data-Crunch (Matrix Mint / Emerald)
          tgt = {78, 96 + pulse, 78, 96 + pulse, 16, 0, 0, 0, 0.9, 30, 255, 145};
          break;
        case 3: // Power-Save Drowsy Drift (Soft Lavender)
          tgt = {82, 44, 82, 44, 14, 0, 0, 0, 0, 165, 120, 255};
          break;
        case 4: // Sarcastic Ceiling Roll (Warm Peach / Coral)
          tgt = {80, 92, 80, 92, 24, 0, 12, 0, 0, 255, 125, 85};
          break;
      }
      break;

    case MOOD_LISTENING: {
      // Piqued Interest: Pure White-Ice eyes, wide awake, subtle inquisitive head-tilt pulse
      float tilt = sin(now / 420.0f) * 6.0f;
      tgt = {86, 128 + tilt, 86, 128 - tilt, 26, 0, 10, 0, 1.0, 235, 248, 255};
      break;
    }

    case MOOD_SPEAKING:
      tgt = {82, 98 + pulse, 82, 98 + pulse, 34, 0, 0, 1.0, 0, 50, 255, 180};
      break;

    case MOOD_HAPPY:
      // Vibrant Neon Lime Green upward arches
      tgt = {86, 92 + pulse, 86, 92 + pulse, 42, 0, 0, 1.15, 0, 60, 255, 35};
      break;

    case MOOD_ACHIEVEMENT:
      // Rich Gold starburst eyes
      tgt = {92 + pulse, 122 + pulse, 92 + pulse, 122 + pulse, 24, 0, 0, 0, 1.0, 255, 205, 0};
      break;

    case MOOD_REWARD:
      // Warm Amber-Gold bouncing coins
      tgt = {88, 126, 88, 126, 22, 0, 0, 0, 1.0, 255, 175, 15};
      break;

    case MOOD_ANGRY:
      // Fiery Orange-Red
      tgt = {80 + pulse, 74 + pulse, 80 + pulse, 74 + pulse, 14, 34, 0, 0, 0, 255, 55, 0};
      break;

    case MOOD_FURIOUS:
      // Deep Crimson Red
      tgt = {88 + pulse, 84 + pulse, 88 + pulse, 84 + pulse, 12, 44, 0, 0, 0.9, 255, 10, 15};
      break;

    case MOOD_CURIOUS:
      // Neon Purple / Violet
      tgt = {86, 128, 76, 66, 22, 0, 0, 0, 0.7, 195, 50, 255};
      break;

    case MOOD_SURPRISED:
      // Bright Electric Yellow
      tgt = {90, 136, 90, 136, 28, 0, 0, 0, 1.0, 255, 240, 20};
      break;

    case MOOD_SAD:
      // Deep Indigo / Cobalt
      tgt = {80, 82, 80, 82, 18, 0, 32, 0, 0, 45, 95, 255};
      break;

    case MOOD_SLEEPY:
      // Dim Plum / Violet
      tgt = {80, 44, 80, 44, 14, 0, 0, 0, 0, 115, 55, 185};
      break;
  }
}

void drawStar5(GFXcanvas16 &cv, int cx, int cy, float rOuter, float rInner, float angleRad, uint16_t col) {
  int px[10], py[10];
  for (int i = 0; i < 10; i++) {
    float r = (i % 2 == 0) ? rOuter : rInner;
    float a = angleRad + i * 0.6283185f - 1.570796f;
    px[i] = cx + (int)(cos(a) * r);
    py[i] = cy + (int)(sin(a) * r);
  }
  for (int i = 0; i < 10; i++) {
    int next = (i + 1) % 10;
    cv.fillTriangle(cx, cy, px[i], py[i], px[next], py[next], col);
  }
}

void drawSparkle(GFXcanvas16 &cv, int sx, int sy, int sz, uint16_t col) {
  if (sz <= 1) return;
  cv.drawFastHLine(sx - sz, sy, sz * 2 + 1, col);
  cv.drawFastVLine(sx, sy - sz, sz * 2 + 1, col);
}

void drawGoldCoins(GFXcanvas16 &cv, int cx, int cy, unsigned long now, bool isLeft) {
  const int coinW = 68;
  const int coinH = 22;
  const int stackGap = 28;
  uint16_t goldBody = rgb565(255, 195, 10);
  uint16_t goldRim  = rgb565(215, 130, 0);
  uint16_t goldHigh = rgb565(255, 248, 160);

  for (int i = 0; i < 4; i++) {
    float phase = (now / 150.0f) - i * 0.85f - (isLeft ? 0.0f : 0.45f);
    float bounce = max(0.0f, sin(phase)) * 11.0f;
    int yPos = (cy + 44) - (i * stackGap) - (int)bounce;

    // 3D coin thickness rim + top face
    cv.fillRoundRect(cx - coinW / 2, yPos - coinH / 2 + 5, coinW, coinH, 10, goldRim);
    cv.fillRoundRect(cx - coinW / 2, yPos - coinH / 2,     coinW, coinH, 10, goldBody);
    cv.drawRoundRect(cx - coinW / 2 + 4, yPos - coinH / 2 + 3, coinW - 8, coinH - 6, 7, goldHigh);

    // Dollar emblem on coin face
    cv.drawFastVLine(cx, yPos - 6, 13, goldRim);
    cv.drawFastHLine(cx - 4, yPos - 4, 9, goldRim);
    cv.drawFastHLine(cx - 4, yPos,     9, goldRim);
    cv.drawFastHLine(cx - 4, yPos + 4, 9, goldRim);

    // Metallic clink glint when coin bounces
    if (bounce > 6.5f) {
      drawSparkle(cv, cx + (i % 2 == 0 ? 28 : -28), yPos - 8, 6, ST77XX_WHITE);
    }
  }
}

void renderEyeToCanvas(GFXcanvas16 &cv, bool isLeft, float w, float h, float ox, float oy, unsigned long now) {
  cv.fillScreen(BG_COLOR);

  int cx = (ZONE_W / 2) + (int)ox;
  int cy = (ZONE_H / 2) + (int)oy;

  // Special Mode 1: Gold Starburst Eyes ("NEW ACHIEVEMENT!")
  if (currentMood == MOOD_ACHIEVEMENT) {
    float spin = sin(now / 320.0f) * 0.25f * (isLeft ? 1.0f : -1.0f);
    float beat = 44.0f + sin(now / 140.0f) * 5.0f;
    drawStar5(cv, cx, cy, beat, beat * 0.44f, spin, rgb565(255, 195, 0));
    drawStar5(cv, cx, cy, beat * 0.58f, beat * 0.25f, spin, rgb565(255, 250, 150));

    int sp1 = 3 + (int)(abs(sin(now / 180.0f)) * 6.0f);
    int sp2 = 3 + (int)(abs(cos(now / 210.0f)) * 6.0f);
    drawSparkle(cv, cx - 44, cy - 48, sp1, ST77XX_WHITE);
    drawSparkle(cv, cx + 46, cy + 44, sp2, rgb565(255, 240, 120));
    return;
  }

  // Special Mode 2: Clinking Gold Coins ("Reward")
  if (currentMood == MOOD_REWARD) {
    drawGoldCoins(cv, cx, cy, now, isLeft);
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
      int cutY = y + eh + (int)(26 - cur.smileCut * 10);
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

    // Sad / Listening outward brow slant
    if (cur.outerBrow > 1.0f) {
      int slant = (int)cur.outerBrow;
      if (isLeft) {
        cv.fillTriangle(x - 4, y - 2, x + slant + 14, y - 2, x - 4, y + slant, BG_COLOR);
      } else {
        cv.fillTriangle(x + ew - slant - 14, y - 2, x + ew + 4, y - 2, x + ew + 4, y + slant, BG_COLOR);
      }
    }

    // Focus glints / pupils for Listening, Surprised, Furious, Idle Data-Crunch
    if (cur.pupilAlpha > 0.2f && cur.smileCut < 0.3f) {
      if (currentMood == MOOD_LISTENING) {
        // Piqued interest: tracking dark iris with twin white catchlights
        int px = cx + (int)(ox * 0.55f);
        int py = cy + (int)(oy * 0.55f);
        cv.fillCircle(px, py, 16, rgb565(10, 35, 65));
        cv.fillCircle(px - 6, py - 6, 5, ST77XX_WHITE);
        cv.fillCircle(px + 5, py + 5, 2, ST77XX_WHITE);
      } else if (currentMood == MOOD_SURPRISED) {
        cv.fillCircle(cx, cy, 15, BG_COLOR);
        cv.fillCircle(cx - 5, cy - 5, 5, ST77XX_WHITE);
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
// 5. UNIFIED COMMAND & CLOUD STREAM HANDLERS
// ==========================================
bool applySingleMoodChar(char rawCmd, unsigned long now) {
  char cmd = toupper(rawCmd);
  switch (cmd) {
    case 'I': serialMood = MOOD_IDLE;        autoDemoMode = false; return true;
    case 'L': serialMood = MOOD_LISTENING;   autoDemoMode = false; return true;
    case 'S': serialMood = MOOD_SPEAKING;    autoDemoMode = false; lastSpeakTime = now; return true;
    case 'H': serialMood = MOOD_HAPPY;       autoDemoMode = false; return true;
    case 'W': serialMood = MOOD_ACHIEVEMENT; autoDemoMode = false; return true;
    case 'R': serialMood = MOOD_REWARD;      autoDemoMode = false; return true;
    case 'A': serialMood = MOOD_ANGRY;       autoDemoMode = false; return true;
    case 'F': serialMood = MOOD_FURIOUS;     autoDemoMode = false; return true;
    case 'C': serialMood = MOOD_CURIOUS;     autoDemoMode = false; return true;
    case 'O': serialMood = MOOD_SURPRISED;   autoDemoMode = false; return true;
    case 'D': serialMood = MOOD_SAD;         autoDemoMode = false; return true;
    case 'Z': serialMood = MOOD_SLEEPY;      autoDemoMode = false; return true;
    case 'M': autoDemoMode = !autoDemoMode;  return true;
    default:  return false;
  }
}

void queueVisorSequence(String rawStr, unsigned long now) {
  String clean = "";
  for (unsigned int i = 0; i < rawStr.length(); i++) {
    char c = toupper(rawStr.charAt(i));
    if (strchr("ILSHWRAFCODZM", c)) {
      clean += c;
    }
  }
  if (clean.length() == 0) return;

  seqLen = min((int)clean.length(), MAX_SEQ);
  for (int i = 0; i < seqLen; i++) {
    moodSeq[i] = clean.charAt(i);
  }
  moodSeq[seqLen] = '\0';
  seqIdx = 0;

  if (applySingleMoodChar(moodSeq[0], now) && !autoDemoMode) {
    // Hold each beat for 1.6s + 1.2s finish, then transition to Listening
    serialOverrideUntil = now + (seqLen * BEAT_INTERVAL) + 1200;
    listenWindowUntil   = serialOverrideUntil + 15000;
    nextBeatTime        = now + BEAT_INTERVAL;
    Serial.printf("Visor Sequence Queued -> %s (%d beats)\n", moodSeq, seqLen);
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
    connectNtfyStream();
  }

  nextBlinkTime  = millis() + 2400;
  nextGlanceTime = millis() + 1200;
  nextIdleSwitch = millis() + 4500;
  nextDemoTime   = millis() + 5500;
}

void loop() {
  unsigned long now = millis();

  // 1A. Read live ntfy.sh stream commands from AIPI Lite (non-blocking)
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
          queueVisorSequence(line, now);
        }
      }
    }
  }

  // 1B. Read local Serial commands
  if (Serial.available()) {
    String sLine = Serial.readStringUntil('\n');
    sLine.trim();
    if (sLine.length() >= 1) {
      queueVisorSequence(sLine, now);
    }
  }

  // 1C. Advance multi-beat emotional sequence while AI speaks
  if (seqLen > 1 && seqIdx + 1 < seqLen && now >= nextBeatTime) {
    seqIdx++;
    applySingleMoodChar(moodSeq[seqIdx], now);
    nextBeatTime = now + BEAT_INTERVAL;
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

  // 3. Determine Active Mood (Speech Choreography -> Piqued Listening -> Rotating Idle)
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
  } else if (listenHigh || now < listenWindowUntil) {
    currentMood = MOOD_LISTENING;
  } else {
    currentMood = MOOD_IDLE;
  }

  if (currentMood != lastMood) {
    setOnboardLED(currentMood);
    tgtLookX = 0;
    tgtLookY = 0;
    if (currentMood == MOOD_IDLE) {
      nextIdleSwitch = now + 4500;
      nextGlanceTime = now + 400;
    } else if (currentMood == MOOD_LISTENING) {
      nextGlanceTime = now + 300;
    }
    lastMood = currentMood;
  }

  // 4. Rotate 5 Distinct Idle Animations Every 4.5 Seconds
  if (currentMood == MOOD_IDLE && now >= nextIdleSwitch) {
    int prevVar = idleVariant;
    idleVariant = (idleVariant + 1) % 5;
    nextIdleSwitch = now + 4500;
    nextGlanceTime = now;
    if (prevVar == 3) {
      idleSnapWake = true;
      isBlinking = true;
      blinkPhase = 1;
    }
  }

  // 5. Dynamic Live Pulse Calculation
  float pulse = 0;
  float shakeX = 0;
  float audioBounce = (now - lastSpeakTime < 250 && lastSpeakTime != 0)
                        ? constrain(audioDelta / 25.0f, 0.0f, 12.0f)
                        : 0.0f;

  if (currentMood == MOOD_SPEAKING) {
    float level = (audioDelta > 30) ? (float)audioDelta : (sin(now / 85.0f) * 180.0f + 180.0f);
    pulse = constrain(level / 22.0f, 0.0f, 16.0f);
  } else if (currentMood == MOOD_HAPPY || currentMood == MOOD_ACHIEVEMENT) {
    pulse = audioBounce + sin(now / 140.0f) * 4.0f;
  } else if (currentMood == MOOD_ANGRY) {
    pulse = sin(now / 160.0f) * 7.0f + audioBounce * 0.6f;
  } else if (currentMood == MOOD_FURIOUS) {
    pulse = sin(now / 105.0f) * 9.0f + audioBounce * 0.8f;
    shakeX = (float)random(-3, 4);
  } else if (currentMood == MOOD_IDLE && idleVariant == 2) {
    pulse = sin(now / 75.0f) * 8.0f;
  }
  setTargetForMood(currentMood, pulse, now);

  // 6. Non-Blocking Smooth Blink State Machine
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
        if (idleSnapWake) {
          idleSnapWake = false;
          blinkPhase = 1;
        } else {
          isBlinking = false;
          nextBlinkTime = (currentMood == MOOD_LISTENING || currentMood == MOOD_SURPRISED)
                            ? now + random(4200, 7200)
                            : now + random(2400, 5000);
        }
      }
    }
  }

  // 7. Gaze & Motion Targets Per Mode
  if (currentMood == MOOD_IDLE) {
    if (idleVariant == 4) {
      tgtLookX = sin(now / 650.0f) * 16.0f;
      tgtLookY = -18.0f;
    } else if (now >= nextGlanceTime) {
      if (idleVariant == 0) {
        float ix[] = {-16, -8, 0, 8, 16};
        tgtLookX = ix[random(0, 5)];
        tgtLookY = random(-5, 6);
        nextGlanceTime = now + random(1100, 2000);
      } else if (idleVariant == 1) {
        tgtLookX = (random(0, 2) == 0) ? -14.0f : 14.0f;
        tgtLookY = 7.0f;
        nextGlanceTime = now + random(1300, 2200);
      } else if (idleVariant == 2) {
        tgtLookX = random(-15, 16);
        tgtLookY = random(-9, 10);
        nextGlanceTime = now + random(260, 520);
      } else if (idleVariant == 3) {
        tgtLookX = sin(now / 900.0f) * 6.0f;
        tgtLookY = 14.0f;
        nextGlanceTime = now + 500;
      }
    }
  } else if (currentMood == MOOD_LISTENING) {
    if (now >= nextGlanceTime) {
      float lx[] = {-8, -4, 0, 4, 8};
      float ly[] = {-6, -3, 0, 3};
      tgtLookX = lx[random(0, 5)];
      tgtLookY = ly[random(0, 4)];
      nextGlanceTime = now + random(750, 1400);
    }
  } else if (now >= nextGlanceTime) {
    if (currentMood == MOOD_CURIOUS || currentMood == MOOD_SAD) {
      float ix[] = {-14, -6, 0, 6, 14};
      float iy[] = {-8, 0, 8};
      tgtLookX = ix[random(0, 5)];
      tgtLookY = iy[random(0, 3)];
      nextGlanceTime = now + random(1600, 3000);
    } else {
      tgtLookX = 0;
      tgtLookY = 0;
    }
  }

  // 8. Smoothly Interpolate Shape, Color & Gaze Toward Target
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

  curLookX = lerpVal(curLookX, tgtLookX, 0.26f);
  curLookY = lerpVal(curLookY, tgtLookY, 0.26f);

  // 9. Render Both Eyes in Off-Screen RAM & Push Seamlessly
  renderEyeToCanvas(canvasL, true,  cur.wL, cur.hL, curLookX + shakeX, curLookY, now);
  renderEyeToCanvas(canvasR, false, cur.wR, cur.hR, curLookX + shakeX, curLookY, now);
  pushCanvasesToScreen();

  delay(22);
}
