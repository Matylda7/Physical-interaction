#define BLYNK_TEMPLATE_ID   "TMPL4lduL5sgx" 
#define BLYNK_TEMPLATE_NAME "CA2" 
#define BLYNK_AUTH_TOKEN    "0dhVHddffGzVdzTousJOzgya0Yh6wc0R" 

/* Comment this out to disable prints and save space */
#define BLYNK_PRINT Serial

#include <WiFi.h>
#include <WiFiClient.h>
#include <BlynkSimpleEsp32_SSL.h>   // SSL version: blynk.cloud on port 443
#include <Adafruit_NeoPixel.h>
#include <Wire.h>
#include <U8g2lib.h>

// Your WiFi credentials

char ssid[] = "M wifi"; 
char pass[] = "doggo344";

// ---- NeoPixel settings ----
#define LED_PIN    D0   // Matches pin D0 on XIAO ESP32S3 Sense
#define NUM_LEDS   60   // Total number of LEDs on your 1m strip

Adafruit_NeoPixel strip(NUM_LEDS, LED_PIN, NEO_GRB + NEO_KHZ800);

// ---- Ultrasonic sensor settings (D1 / D2) ----
#define TRIG_PIN D1
#define ECHO_PIN D2
const unsigned long SENSOR_CHECK_MS = 250;   // Fast polling for responsive testing
const unsigned long ECHO_TIMEOUT_US = 30000; // ~5m max range timeout

// ---- Buzzer settings (A3) ----
const int BUZZER_PIN = A3;
const unsigned int CONNECT_BEEP_FREQ = 2000;
const unsigned long CONNECT_BEEP_MS  = 250;

const unsigned int COLOR_HUM_FREQ    = 100;   // Low hum frequency (Hz)
const unsigned long COLOR_HUM_MS     = 250;  // 1-second hum duration

bool buzzerIsPlaying = false;
unsigned long buzzerStartedAt = 0;
unsigned long buzzerDurationMs = 0;

bool connectBeepPending = false;
bool colorHumPending = false;

// ---- OLED settings (XIAO ESP32S3: SDA = D4, SCL = D5) ----
U8X8_SSD1306_128X64_NONAME_HW_I2C oled(
  /* reset=*/ U8X8_PIN_NONE,
  /* clock=*/ SCL,
  /* data=*/ SDA
);

unsigned long lastDisplayUpdate = 0;
const unsigned long DISPLAY_INTERVAL_MS = 250;

bool wasWifiConnected = false;
unsigned long lastWifiAttempt = 0;
const unsigned long WIFI_RETRY_INTERVAL_MS = 10000;

unsigned long lastBlynkAttempt = 0;
const unsigned long BLYNK_RETRY_INTERVAL_MS = 5000;

BlynkTimer timer;

// ---- Control state ----
bool powerOn = false;        // V0 (Switch: 0 or 1) or triggered by sensor band
int colorMode = 1;           // 1 = Red, 2 = Blue, 3 = Green
int lastActiveColorMode = 0; // Tracks last active color mode for hum trigger
bool lastPowerState = false;
bool needsUpdate = true;
bool sensorConnected = true;

// Checks whether Wi-Fi has an active link and valid local IP
bool isWifiConnected() {
  return (WiFi.status() == WL_CONNECTED) && (WiFi.localIP() != INADDR_NONE);
}

// Sends mode/power status to Serial and Blynk Label V2
void sendModeLabel(const char* modeText) {
  Serial.println(modeText);
  if (Blynk.connected()) {
    Blynk.virtualWrite(V2, modeText);
  }
}

// Sends error text to Serial and "error" to Blynk Label V3
void sendErrorMessage(const char* msg) {
  Serial.print("Error: ");
  Serial.println(msg);
  if (Blynk.connected()) {
    Blynk.virtualWrite(V3, "error");
  }
}

// Sends detected distance (e.g. "18.4 cm") to Blynk Label V3
void sendUltrasonicDistance(float distanceCm) {
  char buf[24];
  snprintf(buf, sizeof(buf), "%.1f cm", distanceCm);
  Serial.print("Ultrasonic distance: ");
  Serial.println(buf);
  if (Blynk.connected()) {
    Blynk.virtualWrite(V3, buf);
  }
}

// Routes any message starting with "Error:" to V3 as "error",
// or other status text to V2
void reportMessage(const char* rawMsg) {
  const char prefix[] = "Error:";
  const size_t prefixLen = sizeof(prefix) - 1;

  if (strncmp(rawMsg, prefix, prefixLen) == 0) {
    const char* body = rawMsg + prefixLen;
    while (*body == ' ') {
      body++;
    }
    sendErrorMessage(body);
  } else {
    sendModeLabel(rawMsg);
  }
}

// Reads ultrasonic sensor and updates V3 with distance or "error"
void checkUltrasonicSensor() {
  digitalWrite(TRIG_PIN, LOW);
  delayMicroseconds(2);
  digitalWrite(TRIG_PIN, HIGH);
  delayMicroseconds(10);
  digitalWrite(TRIG_PIN, LOW);

  unsigned long duration = pulseIn(ECHO_PIN, HIGH, ECHO_TIMEOUT_US);

  if (duration == 0) {
    sensorConnected = false;
    reportMessage("Error: Ultrasonic sensor not connected or no echo");
    return;
  }

  sensorConnected = true;

  float distanceCm = (duration * 0.0343f) / 2.0f;
  sendUltrasonicDistance(distanceCm);

  int detectedMode = distanceToColorMode(distanceCm);
  if (detectedMode != 0) {
    bool modeChanged = (!powerOn) || (colorMode != detectedMode);
    powerOn = true;
    colorMode = detectedMode;

    if (modeChanged) {
      needsUpdate = true;
      if (Blynk.connected()) {
        Blynk.virtualWrite(V0, 1);
        Blynk.virtualWrite(V1, colorMode);
      }
    }
  }
}

// Returns the color name for modes 1..3
const char* getColorName(int mode) {
  switch (mode) {
    case 1:  return "Red";
    case 2:  return "Blue";
    case 3:  return "Green";
    default: return "Red";
  }
}

// Helper function to set the entire strip to one color
void fillColor(uint32_t color) {
  for (int i = 0; i < strip.numPixels(); i++) {
    strip.setPixelColor(i, color);
  }
  strip.show();
}

// Resolve current color mode (1 = Red, 2 = Blue, 3 = Green)
uint32_t getModeColor(int mode) {
  switch (mode) {
    case 1:  return strip.Color(255, 0, 0);   // Red
    case 2:  return strip.Color(0, 0, 255);   // Blue
    case 3:  return strip.Color(0, 255, 0);   // Green
    default: return strip.Color(255, 0, 0);   // Fallback to Red
  }
}

void applyStripState() {
  if (!powerOn) {
    fillColor(strip.Color(0, 0, 0));
    sendModeLabel("OFF");
    lastPowerState = false;
  } else {
    fillColor(getModeColor(colorMode));
    sendModeLabel(getColorName(colorMode));

    if (colorMode != lastActiveColorMode || !lastPowerState) {
      colorHumPending = true;
      lastActiveColorMode = colorMode;
    }
    lastPowerState = true;
  }
  needsUpdate = false;
}

// Maps distance in cm to color mode:
// 10..20 cm -> Green (3)
// 21..30 cm -> Blue  (2)
// 31..41 cm -> Red   (1)
int distanceToColorMode(float cm) {
  if (cm >= 10.0f && cm <= 20.0f) {
    return 3; // Green
  }
  if (cm >= 21.0f && cm <= 30.0f) {
    return 2; // Blue
  }
  if (cm >= 31.0f && cm <= 41.0f) {
    return 1; // Red
  }
  return 0;
}

// Updates OLED with Wi-Fi status, Blynk status, and current color mode
void updateDisplay() {
  bool wifiOk = isWifiConnected();
  bool blynkOk = wifiOk && Blynk.connected();

  oled.clear();
  oled.setFont(u8x8_font_chroma48medium8_r);

  oled.setCursor(0, 0);
  oled.print("STATUS DEVICE");

  oled.setCursor(0, 2);
  oled.print(wifiOk ? "WiFi: Connected" : "WiFi: Disconnected");

  oled.setCursor(0, 4);
  oled.print(blynkOk ? "Blynk: Connected" : "Blynk: Waiting");

  oled.setCursor(0, 6);
  if (!powerOn) {
    oled.print("Mode: OFF");
  } else {
    oled.print("Mode: ");
    oled.print(getColorName(colorMode));
  }
}

// Starts a non-blocking tone on BUZZER_PIN
void startTone(unsigned int freq, unsigned long durationMs) {
  tone(BUZZER_PIN, freq);
  buzzerStartedAt = millis();
  buzzerDurationMs = durationMs;
  buzzerIsPlaying = true;
}

// Manages queued tones and stops active tone after its duration
void updateBuzzer() {
  unsigned long now = millis();

  if (buzzerIsPlaying && (now - buzzerStartedAt >= buzzerDurationMs)) {
    noTone(BUZZER_PIN);
    buzzerIsPlaying = false;
  }

  if (!buzzerIsPlaying) {
    if (connectBeepPending) {
      connectBeepPending = false;
      startTone(CONNECT_BEEP_FREQ, CONNECT_BEEP_MS);
    } else if (colorHumPending) {
      colorHumPending = false;
      startTone(COLOR_HUM_FREQ, COLOR_HUM_MS);
    }
  }
}

// V0: Power On / Off Switch
BLYNK_WRITE(V0) {
  powerOn = (param.asInt() != 0);
  needsUpdate = true;
}

// V1: Color Mode Slider (1 to 3)
BLYNK_WRITE(V1) {
  colorMode = constrain(param.asInt(), 1, 3);
  needsUpdate = true;
}

// Runs whenever the device connects or reconnects to Blynk Cloud
BLYNK_CONNECTED() {
  Serial.println("Connected to Blynk Cloud!");
  connectBeepPending = true;
  Blynk.syncVirtual(V0, V1);
  needsUpdate = true;
}

void setup() {
  Serial.begin(115200);
  delay(150);

  pinMode(BUZZER_PIN, OUTPUT);
  noTone(BUZZER_PIN);

  pinMode(TRIG_PIN, OUTPUT);
  pinMode(ECHO_PIN, INPUT);
  digitalWrite(TRIG_PIN, LOW);

  Wire.begin(SDA, SCL);
  oled.begin();
  oled.setFlipMode(1);
  oled.clear();
  oled.setFont(u8x8_font_chroma48medium8_r);
  oled.setCursor(0, 0);
  oled.print("Starting...");
  oled.setCursor(0, 2);
  oled.print("WiFi: Disconnected");
  oled.setCursor(0, 4);
  oled.print("Blynk: Waiting");
  oled.setCursor(0, 6);
  oled.print("Mode: OFF");

  strip.begin();
  strip.setBrightness(80); // Capped at ~30% (max 255) for safe current draw
  strip.show();

  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(false);
  WiFi.begin(ssid, pass);
  lastWifiAttempt = millis();

  Blynk.config(BLYNK_AUTH_TOKEN);
  timer.setInterval(SENSOR_CHECK_MS, checkUltrasonicSensor);

  Serial.println("Device started. Running in online/offline mode...");
}

void loop() {
  unsigned long now = millis();

  bool wifiOk = isWifiConnected();

  // Detect transition from connected to disconnected and clear stale state
  if (wasWifiConnected && !wifiOk) {
    Serial.println("Wi-Fi disconnected.");
    WiFi.disconnect(false, false);
    if (Blynk.connected()) {
      Blynk.disconnect();
    }
    wifiOk = false;
  }
  wasWifiConnected = wifiOk;

  if (!wifiOk && (now - lastWifiAttempt >= WIFI_RETRY_INTERVAL_MS)) {
    Serial.println("Attempting Wi-Fi connection...");
    WiFi.begin(ssid, pass);
    lastWifiAttempt = now;
  }

  if (wifiOk) {
    if (Blynk.connected()) {
      Blynk.run();
    } else if (now - lastBlynkAttempt >= BLYNK_RETRY_INTERVAL_MS) {
      Serial.println("Attempting Blynk connection...");
      lastBlynkAttempt = now;
      Blynk.connect(1000);
    }
  }

  timer.run();

  if (needsUpdate) {
    applyStripState();
  }

  if (now - lastDisplayUpdate >= DISPLAY_INTERVAL_MS) {
    updateDisplay();
    lastDisplayUpdate = now;
  }

  updateBuzzer();
}