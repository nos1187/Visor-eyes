#include <TFT_eSPI.h>

#define RGB_LED 21
TFT_eSPI tft = TFT_eSPI();

void setup() {
  neopixelWrite(RGB_LED, 25, 25, 0); // Yellow LED = TFT_eSPI ST7789VW running

  tft.init();
  tft.setRotation(1);
  tft.fillScreen(TFT_BLACK);

  tft.fillRoundRect(60, 70, 70, 100, 20, TFT_CYAN);
  tft.fillRoundRect(190, 70, 70, 100, 20, TFT_CYAN);
}

void loop() {}
