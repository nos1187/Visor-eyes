#include <Adafruit_GFX.h>
#include <Adafruit_ST7789.h>
#include <SPI.h>

#define TFT_SCLK  1   // Grey
#define TFT_MOSI  2   // Purple
#define TFT_RST   3   // Blue
#define TFT_DC    4   // Green
#define TFT_CS    5   // Yellow
#define RGB_LED   21

Adafruit_ST7789 tft = Adafruit_ST7789(TFT_CS, TFT_DC, TFT_MOSI, TFT_SCLK, TFT_RST);

void setup() {
  neopixelWrite(RGB_LED, 15, 30, 0); // Amber LED = direct GPIO 1-5 sketch running

  tft.init(240, 320);
  tft.setRotation(1);
  tft.fillScreen(ST77XX_BLACK);

  // Draw two cyan test eyes
  tft.fillRoundRect(60, 70, 70, 100, 20, ST77XX_CYAN);
  tft.fillRoundRect(190, 70, 70, 100, 20, ST77XX_CYAN);
}

void loop() {}
