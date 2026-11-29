#include <Adafruit_GFX.h>
#include <Adafruit_ST7789.h>
#include <SPI.h>

#define TFT_CS    38
#define TFT_DC    39
#define TFT_RST   40
#define TFT_MOSI  41
#define TFT_SCLK  42
#define TFT_BL    18
#define RGB_LED   21

Adafruit_ST7789 tft = Adafruit_ST7789(&SPI, TFT_CS, TFT_DC, TFT_RST);

void setup() {
  pinMode(TFT_BL, OUTPUT);
  digitalWrite(TFT_BL, HIGH);
  neopixelWrite(RGB_LED, 0, 20, 0); // Lights onboard LED green to confirm boot

  SPI.begin(TFT_SCLK, -1, TFT_MOSI, TFT_CS);
  tft.init(240, 320);
  tft.setRotation(1);
  tft.fillScreen(ST77XX_BLACK);

  // Draw two cyan test eyes
  tft.fillRoundRect(60, 70, 70, 100, 20, ST77XX_CYAN);
  tft.fillRoundRect(190, 70, 70, 100, 20, ST77XX_CYAN);
}

void loop() {}
