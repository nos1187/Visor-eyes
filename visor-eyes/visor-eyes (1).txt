#include <Arduino.h>
#include <WiFi.h>
#include <PubSubClient.h>
#include <SPI.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ST7789.h>

// =========================================================================
// 1. FORWARD DECLARATIONS (Prevents arduino-cli prototype hoisting errors)
// =========================================================================
enum VisorMood : uint8_t;
struct EyePose;

EyePose buildTargetPose(VisorMood m, int ox, int oy, float openRatio, int pulseLevel);
void renderSingleEye(Adafruit_GFX &cv, bool isLeft, const EyePose &p, VisorMood m);

// =========================================================================
// 2. USER CONFIGURATION (Update Wi-Fi, MQTT, and Pins to match your wiring)
// =========================================================================
const char* WIFI_SSID     = "YOUR_WIFI_SSID";
const char* WIFI_PASS     = "YOUR_WIFI_PASSWORD";

const char* MQTT_HOST     = "YOUR_MQTT_BROKER_HOST";
const uint16_t MQTT_PORT  = 1883;
const char* MQTT_USER     = "YOUR_MQTT_USER";
const char* MQTT_PASS     = "YOUR_MQTT_PASS";
const char* MQTT_TOPIC    = "systemai/visor/mode";

// Waveshare ESP32-S3-Zero -> ST7789VW 2.0" (240x320) SPI Pins
#define TFT_CS    1
#define TFT_DC    2
#define TFT_RST   3
#define TFT_MOSI  4
#define TFT_SCLK  5
#define TFT_BL    6   // Set to -1 if BLK is tied directly to 3.3V

// Screen dimensions (Landscape 320x240)
#define SCREEN_W  320
#define SCREEN_H  240

// Color Palette (RGB565)
#define COL_BG      0x0000  // Pure Black
#define COL_CYAN    0x07FF  // Bright Cyan Eyes
#define COL_DIMCYAN 0x03EF  // Subtle Cyan Glow/Accent
#define COL_GOLD    0xFEA0  // Achievement / Coin Gold
#define COL_RED     0xF800  // Angry / Warning Red
#define COL_PINK    0xF81F  // Flirty Magenta/Pink

// =========================================================================
// 3. TYPES & STATE DEFINITIONS
// =========================================================================
enum VisorMood : uint8_t {
  MOOD_IDLE = 0,        // 'I' - Neutral / Idle
  MOOD_HAPPY,           // 'H' - Happy / Amused
  MOOD_ANGRY,           // 'A' - Angry / Annoyed
  MOOD_FLIRTY,          // 'F' - Flirty / Playful
  MOOD_CONFUSED,        // 'C' - Confused / Skeptical
  MOOD_OVERJOYED,       // 'O' - Overjoyed / Manic
  MOOD_DISAPPOINTED,    // 'D' - Disappointed / Deadpan
  MOOD_ACHIEVEMENT,     // 'V' - Gold Achievement Stars
  MOOD_GOLD             // 'G' - Spinning Gold Coins
};

struct EyePose {
  float cx;
  float cy;
  float w;
  float h;
  float topLid;
  float bottomLid;
  float browAngle;
  uint16_t color;
};

// =========================================================================
// 4. GLOBALS & HARDWARE OBJECTS
// =========================================================================
SPIClass spiBus(FSPI);
Adafruit_ST7789 tft = Adafruit_ST7789(&spiBus, TFT_CS, TFT_DC, TFT_RST);
GFXcanvas16 canvas(SCREEN_W, SCREEN_H);

WiFiClient wifiClient;
PubSubClient mqtt(wifiClient);

VisorMood activeMood = MOOD_IDLE;
VisorMood idleMood   = MOOD_IDLE;

unsigned long activeUntilMs = 0;
unsigned long nextBlinkMs   = 3000;
unsigned long blinkStartMs  = 0;
bool isBlinking             = false;

unsigned long nextLookMs    = 2000;
int targetLookX             = 0;
int targetLookY             = 0;
float curLookX              = 0.0f;
float curLookY              = 0.0f;

unsigned long lastMqttRetry = 0;

// =========================================================================
// 5. MOOD PARSING & MQTT CALLBACK
// =========================================================================
VisorMood charToMood(char c) {
  switch (toupper(c)) {
    case 'H': return MOOD_HAPPY;
    case 'A': return MOOD_ANGRY;
    case 'F': return MOOD_FLIRTY;
    case 'C': return MOOD_CONFUSED;
    case 'O': return MOOD_OVERJOYED;
    case 'D': return MOOD_DISAPPOINTED;
    case 'V': return MOOD_ACHIEVEMENT;
    case 'G': return MOOD_GOLD;
    case 'I':
    default:  return MOOD_IDLE;
  }
}

void applyModeString(const String &raw) {
  String s = raw;
  s.trim();
  if (s.length() == 0) return;

  // Support single-letter ("O", "V") or two-letter active+idle pairs ("OI", "HI")
  activeMood = charToMood(s.charAt(0));
  if (s.length() >= 2) {
    idleMood = charToMood(s.charAt(1));
  } else {
    idleMood = MOOD_IDLE;
  }

  // Hold active reaction/celebration for 4.5 seconds before reverting to idleMood
  activeUntilMs = millis() + 4500UL;
}

void onMqttMessage(char* topic, byte* payload, unsigned int length) {
  String msg;
  msg.reserve(length + 1);
  for (unsigned int i = 0; i < length; i++) {
    msg += (char)payload[i];
  }
  applyModeString(msg);
}

void ensureConnections() {
  if (WiFi.status() != WL_CONNECTED) return;
  if (!mqtt.connected() && millis() - lastMqttRetry > 4000UL) {
    lastMqttRetry = millis();
    String clientId = "ESP32S3-Visor-" + String((uint32_t)ESP.getEfuseMac(), HEX);
    bool ok = (strlen(MQTT_USER) > 0)
      ? mqtt.connect(clientId.c_str(), MQTT_USER, MQTT_PASS)
      : mqtt.connect(clientId.c_str());
    if (ok) {
      mqtt.subscribe(MQTT_TOPIC);
    }
  }
}

// =========================================================================
// 6. POSE BUILDER & EYE RENDERER
// =========================================================================
EyePose buildTargetPose(VisorMood m, int ox, int oy, float openRatio, int pulseLevel) {
  EyePose p;
  p.cx = ox;
  p.cy = oy;
  p.w  = 78.0f + pulseLevel * 2.0f;
  p.h  = (88.0f + pulseLevel * 2.0f) * openRatio;
  p.topLid    = 0.0f;
  p.bottomLid = 0.0f;
  p.browAngle = 0.0f;
  p.color     = COL_CYAN;

  switch (m) {
    case MOOD_HAPPY:
      p.bottomLid = 0.42f;
      p.w += 6.0f;
      break;

    case MOOD_ANGRY:
      p.topLid    = 0.34f;
      p.browAngle = 18.0f;
      p.color     = COL_RED;
      break;

    case MOOD_FLIRTY:
      p.topLid    = 0.28f;
      p.bottomLid = 0.22f;
      p.color     = COL_PINK;
      break;

    case MOOD_CONFUSED:
      p.topLid    = 0.18f;
      p.browAngle = -12.0f;
      break;

    case MOOD_OVERJOYED:
      p.w += 12.0f;
      p.h += 14.0f;
      break;

    case MOOD_DISAPPOINTED:
      p.topLid    = 0.46f;
      p.bottomLid = 0.12f;
      break;

    case MOOD_ACHIEVEMENT:
    case MOOD_GOLD:
      p.color = COL_GOLD;
      break;

    case MOOD_IDLE:
    default:
      break;
  }
  return p;
}

void drawStar(Adafruit_GFX &cv, int cx, int cy, int rOuter, int rInner, float angleRad, uint16_t color) {
  int x[10], y[10];
  for (int i = 0; i < 10; i++) {
    float a = angleRad + i * (PI / 5.0f);
    int r = (i % 2 == 0) ? rOuter : rInner;
    x[i] = cx + (int)(cosf(a) * r);
    y[i] = cy + (int)(sinf(a) * r);
  }
  for (int i = 0; i < 10; i++) {
    int next = (i + 1) % 10;
    cv.fillTriangle(cx, cy, x[i], y[i], x[next], y[next], color);
  }
}

void drawSpinningCoin(Adafruit_GFX &cv, int cx, int cy, int radius, float phase, uint16_t color) {
  int rx = max(5, (int)(fabsf(cosf(phase)) * radius));
  cv.fillRoundRect(cx - rx, cy - radius, rx * 2, radius * 2, rx / 2, color);
  cv.drawRoundRect(cx - rx, cy - radius, rx * 2, radius * 2, rx / 2, 0xFFFF);
  if (rx > 12) {
    cv.fillRect(cx - 2, cy - (radius / 2), 4, radius, COL_BG);
  }
}

void renderSingleEye(Adafruit_GFX &cv, bool isLeft, const EyePose &p, VisorMood m) {
  float t = millis() * 0.004f;

  // Special celebration modes ('V' = Achievement Stars, 'G' = Spinning Gold Coins)
  if (m == MOOD_ACHIEVEMENT) {
    float spin = isLeft ? t : -t;
    drawStar(cv, (int)p.cx, (int)p.cy, 46, 20, spin, COL_GOLD);
    return;
  }
  if (m == MOOD_GOLD) {
    float phase = t * 1.4f + (isLeft ? 0.0f : 0.6f);
    drawSpinningCoin(cv, (int)p.cx, (int)p.cy, 42, phase, COL_GOLD);
    return;
  }

  int w = max(12, (int)p.w);
  int h = max(6,  (int)p.h);

  // Asymmetric twist for Confused ('C') or wink for Flirty ('F')
  if (m == MOOD_CONFUSED) {
    h = isLeft ? (int)(h * 1.15f) : (int)(h * 0.72f);
  } else if (m == MOOD_FLIRTY && !isLeft) {
    h = 10;
  }

  int x0 = (int)(p.cx - w / 2.0f);
  int y0 = (int)(p.cy - h / 2.0f);
  int rad = min(18, min(w, h) / 3);

  cv.fillRoundRect(x0, y0, w, h, rad, p.color);

  // Top eyelid mask
  if (p.topLid > 0.01f) {
    int lidH = (int)(h * p.topLid);
    cv.fillRect(x0 - 2, y0 - 2, w + 4, lidH, COL_BG);
  }

  // Bottom eyelid smile/squint mask
  if (p.bottomLid > 0.01f) {
    int lidH = (int)(h * p.bottomLid);
    cv.fillRect(x0 - 2, y0 + h - lidH + 2, w + 4, lidH + 2, COL_BG);
  }

  // Angled brow cut for Angry ('A') or Confused ('C')
  if (fabsf(p.browAngle) > 1.0f) {
    int cut = (int)(tanf(fabsf(p.browAngle) * DEG_TO_RAD) * w * 0.55f);
    if ((isLeft && p.browAngle > 0) || (!isLeft && p.browAngle < 0)) {
      cv.fillTriangle(x0, y0, x0 + w, y0, x0 + w, y0 + cut, COL_BG);
    } else {
      cv.fillTriangle(x0, y0, x0 + w, y0, x0, y0 + cut, COL_BG);
    }
  }
}

// =========================================================================
// 7. SETUP & MAIN LOOP
// =========================================================================
void setup() {
  Serial.begin(115200);

  if (TFT_BL >= 0) {
    pinMode(TFT_BL, OUTPUT);
    digitalWrite(TFT_BL, HIGH);
  }

  spiBus.begin(TFT_SCLK, -1, TFT_MOSI, TFT_CS);
  tft.init(240, 320);
  tft.setRotation(1); // Landscape 320x240
  tft.fillScreen(COL_BG);

  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS);

  mqtt.setServer(MQTT_HOST, MQTT_PORT);
  mqtt.setCallback(onMqttMessage);
}

void loop() {
  ensureConnections();
  mqtt.loop();

  unsigned long now = millis();

  // Revert active reaction mood back to resting idleMood after timeout
  if (activeMood != idleMood && now > activeUntilMs) {
    activeMood = idleMood;
  }

  // Natural periodic blink
  float openRatio = 1.0f;
  if (!isBlinking && now >= nextBlinkMs) {
    isBlinking   = true;
    blinkStartMs = now;
  }
  if (isBlinking) {
    unsigned long elapsed = now - blinkStartMs;
    if (elapsed < 90) {
      openRatio = 1.0f - (elapsed / 90.0f) * 0.92f;
    } else if (elapsed < 180) {
      openRatio = 0.08f + ((elapsed - 90) / 90.0f) * 0.92f;
    } else {
      isBlinking  = false;
      openRatio   = 1.0f;
      nextBlinkMs = now + random(2400, 5200);
    }
  }

  // Subtle ambient eye drift
  if (now >= nextLookMs) {
    targetLookX = random(-14, 15);
    targetLookY = random(-8, 9);
    nextLookMs  = now + random(1500, 3800);
  }
  curLookX += (targetLookX - curLookX) * 0.08f;
  curLookY += (targetLookY - curLookY) * 0.08f;

  int pulse = (activeMood == MOOD_OVERJOYED) ? (int)(sinf(now * 0.015f) * 4.0f) : 0;

  EyePose leftPose  = buildTargetPose(activeMood, (SCREEN_W / 2) - 72 + (int)curLookX, (SCREEN_H / 2) + (int)curLookY, openRatio, pulse);
  EyePose rightPose = buildTargetPose(activeMood, (SCREEN_W / 2) + 72 + (int)curLookX, (SCREEN_H / 2) + (int)curLookY, openRatio, pulse);

  canvas.fillScreen(COL_BG);
  renderSingleEye(canvas, true,  leftPose,  activeMood);
  renderSingleEye(canvas, false, rightPose, activeMood);

  tft.drawRGBBitmap(0, 0, canvas.getBuffer(), SCREEN_W, SCREEN_H);
  delay(16); // ~60 FPS smooth animation
}
