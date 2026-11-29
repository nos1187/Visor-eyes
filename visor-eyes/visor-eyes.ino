#include <Adafruit_GFX.h>
#include <Adafruit_ST7789.h>
#include <SPI.h>

#define TFT_CS    38
#define TFT_DC    39
#define TFT_RST   40
#define TFT_MOSI  41
#define TFT_SCLK  42
#define RGB_LED   21

// 5-argument software SPI constructor
Adafruit_ST7789 tft = Adafruit_ST7789(TFT_CS, TFT_DC, TFT_MOSI, TFT_SCLK, TFT_RST);

void setup() {
  neopixelWrite(RGB_LED, 20, 0, 20); // Teal LED = software SPI running

  tft.init(240, 320);
  tft.setRotation(1);
}

void loop() {
  tft.fillScreen(ST77XX_RED);
  delay(1000);
  tft.fillScreen(ST77XX_GREEN);
  delay(1000);
  tft.fillScreen(ST77XX_BLUE);
  delay(1000);

  tft.fillScreen(ST77XX_BLACK);
  tft.fillRoundRect(60, 70, 70, 100, 20, ST77XX_CYAN);
  tft.fillRoundRect(190, 70, 70, 100, 20, ST77XX_CYAN);
  delay(3000);
}
