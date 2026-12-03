
#define BLYNK_TEMPLATE_ID   "" 
#define BLYNK_TEMPLATE_NAME "" 
#define BLYNK_AUTH_TOKEN    "" 

#define BLYNK_PRINT Serial

#include <Arduino.h>
#include <Wire.h>
#include <U8x8lib.h>

#include <WiFi.h>
#include <WiFiClient.h>
#include <BlynkSimpleEsp32_SSL.h>

#include <Adafruit_NeoPixel.h>


char ssid[] = ""; 
char pass[] = ""; 


const int BUZZER_PIN = A3;

const int TRIG_PIN = D1;
const int ECHO_PIN = D2;

#define LED_PIN    D0   // NeoPixel data pin
#define NUM_LEDS   60   // Total number of LEDs on your 1m strip

// The XIAO ESP32S3 uses D4 as SDA and D5 as SCL.
U8X8_SSD1306_128X64_NONAME_HW_I2C oled(
  /* reset=*/ U8X8_PIN_NONE,
  /* clock=*/ SCL,
  /* data=*/ SDA
);

// Initialize the strip (NEO_GRB + NEO_KHZ800 works for 99% of 5V WS2812B strips)
Adafruit_NeoPixel strip(NUM_LEDS, LED_PIN, NEO_GRB + NEO_KHZ800);

// connection / buzzer state 

bool wifiConnected = false;
bool blynkConnected = false;

bool connectionBeepRequested = false;
bool buzzerIsPlaying = false;

unsigned long buzzerStartedAt = 0;
const unsigned long BUZZER_DURATION_MS = 1000;
const unsigned int BUZZER_FREQUENCY = 2000;

unsigned long lastDisplayUpdate = 0;
const unsigned long DISPLAY_INTERVAL_MS = 500;

unsigned long lastWifiAttempt = 0;
const unsigned long WIFI_RETRY_INTERVAL_MS = 10000;

unsigned long lastBlynkAttempt = 0;
const unsigned long BLYNK_RETRY_INTERVAL_MS = 5000;

// ultrasonic sensor state

const float DETECTION_DISTANCE_CM = 10.0;
bool objectWasInRange = false;

// Buzzer detection debounce

unsigned long lastDetectionBeep = 0;
const unsigned long BEEP_INTERVAL_MS = 3000;
const unsigned long DETECTION_BEEP_DURATION_MS = 500;

unsigned long detectionBeepStartedAt = 0;

bool detectionBeepPlaying = false;

int consecutiveDetections = 0;
const int REQUIRED_DETECTIONS = 3;

// LED state

unsigned long lastColorChange = 0;
const unsigned long COLOR_INTERVAL_MS = 1000;

int currentColor = 0;


// oled display 

void updateDisplay() {
  oled.clear();
  oled.setFont(u8x8_font_chroma48medium8_r);

  oled.setCursor(0, 0);
  oled.print("STATUS DEVICE");

  oled.setCursor(0, 2);
  if (WiFi.status() == WL_CONNECTED) {
    oled.print("WiFi: Connected");
  } else {
    oled.print("WiFi: Connecting");
  }

  oled.setCursor(0, 4);
  if (Blynk.connected()) {
    oled.print("Blynk: Connected");
  } else {
    oled.print("Blynk: Waiting");
  }

  oled.setCursor(0, 6);
  if (WiFi.status() != WL_CONNECTED) {
    oled.print("WiFi unavailable");
  } else if (!Blynk.connected()) {
    oled.print("Cloud unavailable");
  } else {
    oled.print("System online");
  }
}

// buzzer

void startConnectionBeep() {
  tone(BUZZER_PIN, BUZZER_FREQUENCY);
  buzzerStartedAt = millis();
  buzzerIsPlaying = true;
}

void updateBuzzer() {

  // Start the confirmation sound after the Blynk connection callback.
  if (connectionBeepRequested &&
      !buzzerIsPlaying &&
      !detectionBeepPlaying) {

    connectionBeepRequested = false;
    startConnectionBeep();
  }

  // Stop the sound after exactly 1 seconds (without blocking the loop).
  if (buzzerIsPlaying &&
      millis() - buzzerStartedAt >= BUZZER_DURATION_MS) {

    noTone(BUZZER_PIN);
    buzzerIsPlaying = false;
  }
}

// blynk call back

// runs whenever the device successfully connects to Blynk Cloud.
BLYNK_CONNECTED() {
  Serial.println("Connected to Blynk Cloud!");
  connectionBeepRequested = true;
}


// ultrasonic sensor

void setupUltrasonicSensor() {
  pinMode(TRIG_PIN, OUTPUT);
  pinMode(ECHO_PIN, INPUT);
}

float readDistanceCM() {
  digitalWrite(TRIG_PIN, LOW);
  delayMicroseconds(2);

  digitalWrite(TRIG_PIN, HIGH);
  delayMicroseconds(5);
  digitalWrite(TRIG_PIN, LOW);

  // Timeout after 25ms to avoid waiting indefinitely.
  unsigned long duration = pulseIn(ECHO_PIN, HIGH, 25000);

  if (duration == 0) {
    return -1;  // No valid echo received.
  }

  return (duration * 0.0343) / 2.0;
}


// LED colour control

// Helper function to set the entire strip to one color
void fillColor(uint32_t color) {
  for (int i = 0; i < strip.numPixels(); i++) {
    strip.setPixelColor(i, color);
  }
  strip.show(); // Push the updated colors to the strip
}

void updateLEDs() {

  // If an object is outside the detection range, turn off all LEDs.
  if (!objectWasInRange) {
    strip.clear();
    strip.show();
    return;
  }

  // Change LED colour every second while an object is detected.
  if (millis() - lastColorChange >= COLOR_INTERVAL_MS) {

    lastColorChange = millis();

    // 1. Light up all LEDs Red
    if (currentColor == 0) {
      Serial.println("Setting strip to RED...");
      fillColor(strip.Color(255, 0, 0));
    }

    // 2. Light up all LEDs Green
    else if (currentColor == 1) {
      Serial.println("Setting strip to GREEN...");
      fillColor(strip.Color(0, 255, 0));
    }

    // 3. Light up all LEDs Blue
    else if (currentColor == 2) {
      Serial.println("Setting strip to BLUE...");
      fillColor(strip.Color(0, 0, 255));
    }

    currentColor++;

    if (currentColor > 2) {
      currentColor = 0;
    }
  }
}


// ultrasonic sensor detection

void updateUltrasonicSensor() {
  float distance = readDistanceCM();

  if (distance > 0 && distance <= DETECTION_DISTANCE_CM) {

    // Require 3 consecutive readings before confirming detection.
    consecutiveDetections++;

    if (consecutiveDetections >= REQUIRED_DETECTIONS) {

      if (!objectWasInRange) {

        Serial.print("Object detected within range! ");
        Serial.println(distance);

        objectWasInRange = true;

        // Reset colour sequence when a new object is detected.
        currentColor = 0;
        lastColorChange = millis() - COLOR_INTERVAL_MS;

        // Only beep if the 3-second cooldown has passed.
        if (millis() - lastDetectionBeep >= BEEP_INTERVAL_MS) {

          tone(BUZZER_PIN, 1500);

          detectionBeepStartedAt = millis();
          lastDetectionBeep = millis();

          detectionBeepPlaying = true;

        }
      }
    }

  } else {

    // Reset consecutive detections when the object leaves range.
    consecutiveDetections = 0;

    objectWasInRange = false;
  }

  // Stop detection beep after 0.5 seconds.
  if (detectionBeepPlaying &&
      millis() - detectionBeepStartedAt >= DETECTION_BEEP_DURATION_MS) {

    noTone(BUZZER_PIN);
    detectionBeepPlaying = false;
  }
}


void setup() {
  Serial.begin(115200);
  delay(100);

  pinMode(BUZZER_PIN, OUTPUT);
  noTone(BUZZER_PIN);

  // Start OLED using default I2C pins.
  Wire.begin(SDA, SCL);
  oled.begin();
  oled.setFlipMode(1); 

  oled.clear();
  oled.setFont(u8x8_font_chroma48medium8_r);
  oled.setCursor(0, 0);
  oled.print("Starting...");
  oled.setCursor(0, 2);
  oled.print("WiFi: Connecting");
  oled.setCursor(0, 4);
  oled.print("Blynk: Waiting");

  // Initialize NeoPixel library
  strip.begin();
  strip.setBrightness(80); // Capped at ~30% (max 255) to keep current safe for your 2.4A power bank
  strip.show();            // Turn all pixels off at startup
  Serial.println("NeoPixel strip initialized.");

  // Initialize ultrasonic sensor
  setupUltrasonicSensor();

  // Wi-Fi connection, the loop will monitor and retry it.
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.begin(ssid, pass);
  lastWifiAttempt = millis();

  // configuring Blynk without using Blynk.begin(), because it blocks while connecting.
  Blynk.config(BLYNK_AUTH_TOKEN);

  Serial.println("Device started. Connecting to Wi-Fi and Blynk...");
}


void loop() {
  unsigned long now = millis();

  //retry if disconnected.
  wifiConnected = (WiFi.status() == WL_CONNECTED);

  if (!wifiConnected &&
      now - lastWifiAttempt >= WIFI_RETRY_INTERVAL_MS) {
    Serial.println("Retrying Wi-Fi connection...");
    WiFi.disconnect();
    WiFi.begin(ssid, pass);
    lastWifiAttempt = now;
  }

  // Blynk connection only when Wi-Fi is available.
  if (wifiConnected) {
    if (Blynk.connected()) {
      Blynk.run();
    } else if (now - lastBlynkAttempt >= BLYNK_RETRY_INTERVAL_MS) {
      Serial.println("Attempting Blynk connection...");
      lastBlynkAttempt = now;
      Blynk.connect(1000); 
    }
  }

  blynkConnected = Blynk.connected();

  // update OLED periodically rather than clearing it on every loop.
  if (now - lastDisplayUpdate >= DISPLAY_INTERVAL_MS) {
    updateDisplay();
    lastDisplayUpdate = now;
  }

  // 1sec confirmation beep.
  updateBuzzer();

  // Check ultrasonic sensor for objects within range.
  updateUltrasonicSensor();

  // Change LED colours depending on ultrasonic sensor detection.
  updateLEDs();
}
