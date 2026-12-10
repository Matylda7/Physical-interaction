#define BLYNK_TEMPLATE_ID   "TMPgx"
#define BLYNK_TEMPLATE_NAME "CAls2"
#define BLYNK_AUTH_TOKEN    "00R"

#define BLYNK_PRINT Serial

#include <WiFi.h>
#include <WiFiClient.h>
#include <BlynkSimpleEsp32.h>
#include <Adafruit_NeoPixel.h>
#include <Wire.h>
#include <U8g2lib.h>

// Edge Impulse & Camera includes
#include <gesture_recognition_inferencing.h>
#include "edge-impulse-sdk/dsp/image/image.hpp"
#include "esp_camera.h"
#include "img_converters.h"

// Your WiFi credentials
char ssid[] = "M wifi";
char pass[] = "d44";

// ---- XIAO ESP32S3 Sense Camera Pins ----
#define PWDN_GPIO_NUM     -1
#define RESET_GPIO_NUM    -1
#define XCLK_GPIO_NUM     10
#define SIOD_GPIO_NUM     40
#define SIOC_GPIO_NUM     39

#define Y9_GPIO_NUM       48
#define Y8_GPIO_NUM       11
#define Y7_GPIO_NUM       12
#define Y6_GPIO_NUM       14
#define Y5_GPIO_NUM       16
#define Y4_GPIO_NUM       18
#define Y3_GPIO_NUM       17
#define Y2_GPIO_NUM       15

#define VSYNC_GPIO_NUM    38
#define HREF_GPIO_NUM     47
#define PCLK_GPIO_NUM     13

#define CAMERA_WIDTH      320
#define CAMERA_HEIGHT     240
#define CAMERA_FRAME_SIZE FRAMESIZE_QVGA
#define JPEG_QUALITY      12

// ---- Gesture Recognition Settings ----
#define CONFIDENCE_THRESHOLD 0.35f   // Triggers immediately on first frame >= 35%
static uint8_t *snapshot_buf = nullptr;

bool gestureGateOpen = true;
unsigned long lastInferenceMs = 0;
const unsigned long INFERENCE_INTERVAL_MS = 100;

// ---- NeoPixel settings ----
#define LED_PIN    D0
#define NUM_LEDS   60

Adafruit_NeoPixel strip(NUM_LEDS, LED_PIN, NEO_GRB + NEO_KHZ800);

// ---- Ultrasonic sensor settings (D1 / D2) ----
#define TRIG_PIN D1
#define ECHO_PIN D2
const unsigned long SENSOR_CHECK_MS = 300;
const unsigned long ECHO_TIMEOUT_US = 20000;
const float GATE_MIN_CM = 30.0f;
const float GATE_MAX_CM = 55.0f;

// ---- Buzzer settings (A3) ----
const int BUZZER_PIN = A3;
const unsigned int CONNECT_BEEP_FREQ = 2000;
const unsigned long CONNECT_BEEP_MS  = 250;

const unsigned int COLOR_HUM_FREQ    = 100;
const unsigned long COLOR_HUM_MS     = 250;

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
const unsigned long DISPLAY_INTERVAL_MS = 350;

bool wasWifiConnected = false;
unsigned long lastWifiAttempt = 0;
const unsigned long WIFI_RETRY_INTERVAL_MS = 15000;

unsigned long lastBlynkAttempt = 0;
const unsigned long BLYNK_RETRY_INTERVAL_MS = 15000;

BlynkTimer timer;

// ---- Control state ----
bool powerOn = false;        // V0 (Switch: 0 or 1)
int colorMode = 1;           // 1 = Red (Scissors), 2 = Blue (Rock), 3 = Green (Paper)
int lastActiveColorMode = 0;
bool lastPowerState = false;
bool needsUpdate = true;
bool sensorConnected = true;

bool isWifiConnected() {
  return (WiFi.status() == WL_CONNECTED) && (WiFi.localIP() != INADDR_NONE);
}

void sendModeLabel(const char* modeText) {
  Serial.print("LED Mode: ");
  Serial.println(modeText);
  if (Blynk.connected()) {
    Blynk.virtualWrite(V2, modeText);
  }
}

void sendErrorMessage(const char* msg) {
  Serial.print("Error: ");
  Serial.println(msg);
  if (Blynk.connected()) {
    Blynk.virtualWrite(V3, "error");
  }
}

void sendUltrasonicDistance(float distanceCm) {
  char buf[24];
  snprintf(buf, sizeof(buf), "%.1f cm", distanceCm);
  Serial.print("Ultrasonic: ");
  Serial.println(buf);
}

int gestureToColorMode(const String& gesture) {
  if (gesture == "scissors") return 1; // Red
  if (gesture == "rock")     return 2; // Blue
  if (gesture == "paper")    return 3; // Green
  return 0;
}

// Reads ultrasonic sensor (30...55cm). Fail-safe keeps camera active if disconnected.
void checkUltrasonicSensor() {
  digitalWrite(TRIG_PIN, LOW);
  delayMicroseconds(2);
  digitalWrite(TRIG_PIN, HIGH);
  delayMicroseconds(10);
  digitalWrite(TRIG_PIN, LOW);

  // 1. Wait up to 2ms for ECHO to go HIGH; if it never does, a pin/power line is disconnected
  unsigned long waitStart = micros();
  while (digitalRead(ECHO_PIN) == LOW) {
    if (micros() - waitStart > 2000) {
      if (sensorConnected) {
        sendErrorMessage("Ultrasonic disconnected -> Fail-safe ACTIVE");
      }
      sensorConnected = false;
      gestureGateOpen = true;
      return;
    }
  }

  // 2. Measure how long ECHO stays HIGH (caps at ECHO_TIMEOUT_US)
  unsigned long echoStart = micros();
  unsigned long duration = 0;
  while (digitalRead(ECHO_PIN) == HIGH) {
    duration = micros() - echoStart;
    if (duration >= ECHO_TIMEOUT_US) {
      break;
    }
  }

  if (!sensorConnected) {
    Serial.println("Ultrasonic sensor reconnected!");
  }
  sensorConnected = true;

  // Echo timed out (e.g. facing ceiling): sensor is connected, just out of range
  if (duration >= ECHO_TIMEOUT_US) {
    if (gestureGateOpen) {
      Serial.println("Out of range -> Gesture recognition PAUSED");
    }
    gestureGateOpen = false;
    return;
  }

  float distanceCm = (duration * 0.0343f) / 2.0f;
  sendUltrasonicDistance(distanceCm);

  bool inRange = (distanceCm >= GATE_MIN_CM && distanceCm <= GATE_MAX_CM);

  if (inRange && !gestureGateOpen) {
    Serial.println("In 30-55 cm range -> Gesture recognition ACTIVE");
  } else if (!inRange && gestureGateOpen) {
    Serial.println("Out of range -> Gesture recognition PAUSED");
  }

  gestureGateOpen = inRange;
}

const char* getColorName(int mode) {
  switch (mode) {
    case 1:  return "Red";
    case 2:  return "Blue";
    case 3:  return "Green";
    default: return "Red";
  }
}

void fillColor(uint32_t color) {
  for (int i = 0; i < strip.numPixels(); i++) {
    strip.setPixelColor(i, color);
  }
  strip.show();
}

uint32_t getModeColor(int mode) {
  switch (mode) {
    case 1:  return strip.Color(255, 0, 0);   // Red (Scissors)
    case 2:  return strip.Color(0, 0, 255);   // Blue (Rock)
    case 3:  return strip.Color(0, 255, 0);   // Green (Paper)
    default: return strip.Color(255, 0, 0);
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

// ---- Camera & Edge Impulse Functions ----
bool ei_camera_init() {
  camera_config_t config = {};
  config.ledc_channel = LEDC_CHANNEL_0;
  config.ledc_timer   = LEDC_TIMER_0;
  config.pin_d0       = Y2_GPIO_NUM;
  config.pin_d1       = Y3_GPIO_NUM;
  config.pin_d2       = Y4_GPIO_NUM;
  config.pin_d3       = Y5_GPIO_NUM;
  config.pin_d4       = Y6_GPIO_NUM;
  config.pin_d5       = Y7_GPIO_NUM;
  config.pin_d6       = Y8_GPIO_NUM;
  config.pin_d7       = Y9_GPIO_NUM;
  config.pin_xclk     = XCLK_GPIO_NUM;
  config.pin_pclk     = PCLK_GPIO_NUM;
  config.pin_vsync    = VSYNC_GPIO_NUM;
  config.pin_href     = HREF_GPIO_NUM;
  config.pin_sccb_sda = SIOD_GPIO_NUM;
  config.pin_sccb_scl = SIOC_GPIO_NUM;
  config.pin_pwdn     = PWDN_GPIO_NUM;
  config.pin_reset    = RESET_GPIO_NUM;
  config.xclk_freq_hz = 20000000;
  config.pixel_format = PIXFORMAT_JPEG;
  config.frame_size   = CAMERA_FRAME_SIZE;
  config.jpeg_quality = JPEG_QUALITY;
  config.fb_count     = 2;
  config.fb_location  = CAMERA_FB_IN_PSRAM;
  config.grab_mode    = CAMERA_GRAB_LATEST;

  esp_err_t err = esp_camera_init(&config);
  if (err != ESP_OK) {
    Serial.printf("Camera init failed: 0x%x\n", err);
    return false;
  }
  return true;
}

bool ei_camera_capture() {
  camera_fb_t *fb = esp_camera_fb_get();
  if (!fb) {
    Serial.println("WARN: Camera frame grab failed!");
    return false;
  }

  size_t fb_w = fb->width;
  size_t fb_h = fb->height;

  if (fb_w * fb_h > CAMERA_WIDTH * CAMERA_HEIGHT) {
    esp_camera_fb_return(fb);
    return false;
  }

  bool converted = fmt2rgb888(fb->buf, fb->len, PIXFORMAT_JPEG, snapshot_buf);
  esp_camera_fb_return(fb);

  if (!converted) {
    Serial.println("WARN: JPEG conversion failed!");
    return false;
  }

  int res = ei::image::processing::crop_and_interpolate_rgb888(
    snapshot_buf,
    fb_w,
    fb_h,
    snapshot_buf,
    EI_CLASSIFIER_INPUT_WIDTH,
    EI_CLASSIFIER_INPUT_HEIGHT
  );

  return (res == 0);
}

static int ei_camera_get_data(size_t offset, size_t length, float *out_ptr) {
  size_t pixel_ix = offset * 3;
  for (size_t i = 0; i < length; i++) {
    uint8_t r = snapshot_buf[pixel_ix];
    uint8_t g = snapshot_buf[pixel_ix + 1];
    uint8_t b = snapshot_buf[pixel_ix + 2];
    out_ptr[i] = (float)((r << 16) | (g << 8) | b);
    pixel_ix += 3;
  }
  return 0;
}

void detectGesture() {
  if (!ei_camera_capture()) {
    return;
  }

  ei::signal_t signal;
  signal.total_length = EI_CLASSIFIER_INPUT_WIDTH * EI_CLASSIFIER_INPUT_HEIGHT;
  signal.get_data = &ei_camera_get_data;

  ei_impulse_result_t result = { 0 };
  EI_IMPULSE_ERROR err = run_classifier(&signal, &result, false);

  if (err != EI_IMPULSE_OK) {
    Serial.printf("Classifier error: %d\n", err);
    return;
  }

  float highestConfidence = 0.0f;
  String bestLabel = "";
  bool objectFound = false;

  for (uint32_t i = 0; i < result.bounding_boxes_count; i++) {
    ei_impulse_result_bounding_box_t bb = result.bounding_boxes[i];
    if (bb.value == 0) continue;

    // Print every box returned by the model so you can see live confidence
    Serial.printf("Box: %s (%.1f%%)\n", bb.label, bb.value * 100.0f);

    if (bb.value > highestConfidence) {
      highestConfidence = bb.value;
      bestLabel = String(bb.label);
      bestLabel.toLowerCase();
      objectFound = true;
    }
  }

  // Instant switch on the very first frame above CONFIDENCE_THRESHOLD
  if (objectFound && highestConfidence >= CONFIDENCE_THRESHOLD) {
    int detectedMode = gestureToColorMode(bestLabel);
    if (detectedMode != 0) {
      bool modeChanged = (!powerOn) || (colorMode != detectedMode);
      powerOn = true;
      colorMode = detectedMode;

      if (modeChanged) {
        Serial.printf(">>> SWITCHING TO %s (%s)\n", getColorName(colorMode), bestLabel.c_str());
        needsUpdate = true;
        if (Blynk.connected()) {
          Blynk.virtualWrite(V0, 1);
          Blynk.virtualWrite(V1, colorMode);
        }
      }
    }
  }
}

void updateDisplay() {
  bool wifiOk = isWifiConnected();
  bool blynkOk = wifiOk && Blynk.connected();

  oled.clear();
  oled.setFont(u8x8_font_chroma48medium8_r);

  oled.setCursor(0, 0);
  if (!sensorConnected) {
    oled.print("CAM: FAILSAFE");
  } else {
    oled.print(gestureGateOpen ? "CAM: ACTIVE" : "STATUS DEVICE");
  }

  oled.setCursor(0, 2);
  oled.print(wifiOk ? "WiFi: Connected" : "WiFi: Offline");

  oled.setCursor(0, 4);
  oled.print(blynkOk ? "Blynk: Connected" : "Blynk: Offline");

  oled.setCursor(0, 6);
  if (!powerOn) {
    oled.print("Mode: OFF");
  } else {
    oled.print("Mode: ");
    oled.print(getColorName(colorMode));
  }
}

void startTone(unsigned int freq, unsigned long durationMs) {
  tone(BUZZER_PIN, freq);
  buzzerStartedAt = millis();
  buzzerDurationMs = durationMs;
  buzzerIsPlaying = true;
}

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

BLYNK_WRITE(V0) {
  powerOn = (param.asInt() != 0);
  needsUpdate = true;
}

BLYNK_WRITE(V1) {
  colorMode = constrain(param.asInt(), 1, 3);
  needsUpdate = true;
}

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
  pinMode(ECHO_PIN, INPUT_PULLDOWN);
  digitalWrite(TRIG_PIN, LOW);

  Wire.begin(SDA, SCL);
  oled.begin();
  oled.setFlipMode(1);
  oled.clear();
  oled.setFont(u8x8_font_chroma48medium8_r);
  oled.setCursor(0, 0);
  oled.print("Starting...");
  oled.setCursor(0, 2);
  oled.print("WiFi: Offline");
  oled.setCursor(0, 4);
  oled.print("Blynk: Offline");
  oled.setCursor(0, 6);
  oled.print("Mode: OFF");

  strip.begin();
  strip.setBrightness(40);
  strip.show();

  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(false);
  WiFi.begin(ssid, pass);
  lastWifiAttempt = millis();

  Blynk.config(BLYNK_AUTH_TOKEN);
  timer.setInterval(SENSOR_CHECK_MS, checkUltrasonicSensor);

  if (!psramFound()) {
    Serial.println("ERROR: PSRAM not detected! Enable OPI PSRAM in Tools menu.");
    while (1) delay(1000);
  }

  snapshot_buf = (uint8_t *)ps_malloc(CAMERA_WIDTH * CAMERA_HEIGHT * 3);
  if (!snapshot_buf || !ei_camera_init()) {
    Serial.println("ERROR: Camera/PSRAM init failed!");
    while (1) delay(1000);
  }

  Serial.println("Device started. Ready!");
}

void loop() {
  unsigned long now = millis();

  bool wifiOk = isWifiConnected();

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
    WiFi.begin(ssid, pass);
    lastWifiAttempt = now;
  }

  if (wifiOk) {
    if (Blynk.connected()) {
      Blynk.run();
    } else if (now - lastBlynkAttempt >= BLYNK_RETRY_INTERVAL_MS) {
      lastBlynkAttempt = now;
      Blynk.connect(500);
    }
  }

  timer.run();

  if (gestureGateOpen && (now - lastInferenceMs >= INFERENCE_INTERVAL_MS)) {
    detectGesture();
    lastInferenceMs = now;
  }

  if (needsUpdate) {
    applyStripState();
  }

  if (now - lastDisplayUpdate >= DISPLAY_INTERVAL_MS) {
    updateDisplay();
    lastDisplayUpdate = now;
  }

  updateBuzzer();
}