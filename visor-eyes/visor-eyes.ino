#include <Adafruit_GFX.h>
#include <Adafruit_ST7789.h>
#include <SPI.h>

#define TFT_CS    38
#define TFT_DC    39
#define TFT_RST   40
#define TFT_MOSI  41
#define TFT_SCLK  42
#define RGB_LED   21

Adafruit_ST7789 tft = Adafruit_ST7789(TFT_CS, TFT_DC, TFT_RST);

void setup() {
  neopixelWrite(RGB_LED, 0, 0, 25); // Blue LED = diagnostic running

  pinMode(TFT_RST, OUTPUT);
  digitalWrite(TFT_RST, HIGH);
  delay(50);
  digitalWrite(TFT_RST, LOW);
  delay(50);
  digitalWrite(TFT_RST, HIGH);
  delay(150);

  SPI.begin(TFT_SCLK, -1, TFT_MOSI, TFT_CS);
  tft.init(240, 320, SPI_MODE3);
  tft.setSPISpeed(10000000);
  tft.setRotation(1);
}

void loop() {
  tft.fillScreen(ST77XX_RED);
  delay(1500);
  tft.fillScreen(ST77XX_GREEN);
  delay(1500);
  tft.fillScreen(ST77XX_BLUE);
  delay(1500);

  tft.fillScreen(ST77XX_BLACK);
  tft.fillRoundRect(60, 70, 70, 100, 20, ST77XX_CYAN);
  tft.fillRoundRect(190, 70, 70, 100, 20, ST77XX_CYAN);
  delay(3000);
}
