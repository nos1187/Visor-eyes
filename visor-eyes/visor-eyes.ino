#include <Adafruit_GFX.h>
#include <Adafruit_ILI9341.h>
#include <SPI.h>

#define TFT_CS    38
#define TFT_DC    39
#define TFT_RST   40
#define TFT_MOSI  41
#define TFT_SCLK  42
#define RGB_LED   21

// Software SPI constructor for ILI9341
Adafruit_ILI9341 tft = Adafruit_ILI9341(TFT_CS, TFT_DC, TFT_MOSI, TFT_SCLK, TFT_RST);

void setup() {
  neopixelWrite(RGB_LED, 0, 25, 25); // Purple LED = ILI9341 test running

  tft.begin();
  tft.setRotation(1);
}

void loop() {
  tft.fillScreen(ILI9341_RED);
  delay(1000);
  tft.fillScreen(ILI9341_GREEN);
  delay(1000);
  tft.fillScreen(ILI9341_BLUE);
  delay(1000);

  tft.fillScreen(ILI9341_BLACK);
  tft.fillRoundRect(60, 70, 70, 100, 20, ILI9341_CYAN);
  tft.fillRoundRect(190, 70, 70, 100, 20, ILI9341_CYAN);
  delay(3000);
}
