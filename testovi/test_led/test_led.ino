#include <Adafruit_NeoPixel.h>

const uint8_t LED_PIN = 6;
const uint8_t LED_COUNT = 10;

Adafruit_NeoPixel strip(LED_COUNT, LED_PIN, NEO_GRB + NEO_KHZ800);

void showColor(uint8_t r, uint8_t g, uint8_t b) {
  for (uint8_t i = 0; i < LED_COUNT; i++) {
    strip.setPixelColor(i, strip.Color(r, g, b));
  }
  strip.show();
}

void setup() {
  strip.begin();
  strip.setBrightness(30);
  strip.clear();
  strip.show();
}

void loop() {
  showColor(0, 255, 0);
  delay(2000);
  showColor(255, 80, 0);
  delay(2000);
  showColor(255, 0, 0);
  delay(2000);
}
