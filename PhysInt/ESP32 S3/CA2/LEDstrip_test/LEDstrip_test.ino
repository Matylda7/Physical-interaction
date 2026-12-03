#include <Adafruit_NeoPixel.h>

#define LED_PIN    D0   // Matches pin D0 on your XIAO ESP32S3
#define NUM_LEDS   60   // Total number of LEDs on your 1m strip

// Initialize the strip (NEO_GRB + NEO_KHZ800 works for 99% of 5V WS2812B strips)
Adafruit_NeoPixel strip(NUM_LEDS, LED_PIN, NEO_GRB + NEO_KHZ800);

void setup() {
  Serial.begin(115200);
  delay(2000); // Give the XIAO ESP32S3 USB Serial Monitor 2 seconds to connect

  Serial.println("--- XIAO ESP32S3 NeoPixel Test Starting ---");
  Serial.print("Data Pin (D0) maps to GPIO: ");
  Serial.println(LED_PIN);

  strip.begin();           // Initialize NeoPixel library
  strip.setBrightness(80); // Capped at ~30% (max 255) to keep current safe for your 2.4A power bank
  strip.show();            // Turn all pixels off at startup
  Serial.println("NeoPixel strip initialized.");
}

void loop() {
  // 1. Light up all LEDs Red
  Serial.println("Setting strip to RED...");
  fillColor(strip.Color(255, 0, 0));
  delay(1000);

  // 2. Light up all LEDs Green
  Serial.println("Setting strip to GREEN...");
  fillColor(strip.Color(0, 255, 0));
  delay(1000);

  // 3. Light up all LEDs Blue
  Serial.println("Setting strip to BLUE...");
  fillColor(strip.Color(0, 0, 255));
  delay(1000);
}

// Helper function to set the entire strip to one color
void fillColor(uint32_t color) {
  for (int i = 0; i < strip.numPixels(); i++) {
    strip.setPixelColor(i, color);
  }
  strip.show(); // Push the updated colors to the strip
}
