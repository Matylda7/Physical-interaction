/*
 * Rock Paper Scissors - Object Detection (Production / Physical Interaction Ready)
 * Hardware: Seeed Studio XIAO ESP32S3 Sense
 * Library: gesture_recognition_inferencing (Object Detection)
 *
 * Key settings:
 * - Direct RGB byte order (ESP32 Arduino Core 3.x)
 * - In-place center-crop & resize matching Edge Impulse Studio
 * - Consecutive-frame debouncing for reliable physical triggers
 */

#include <gesture_recognition_inferencing.h>
#include "edge-impulse-sdk/dsp/image/image.hpp"
#include "esp_camera.h"
#include "img_converters.h"

// XIAO ESP32S3 Sense Camera Pins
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

// Camera capture resolution
#define CAMERA_WIDTH      320
#define CAMERA_HEIGHT     240
#define CAMERA_FRAME_SIZE FRAMESIZE_QVGA
#define JPEG_QUALITY      12

// Adjust these two values to tune responsiveness vs. false triggers
#define CONFIDENCE_THRESHOLD 0.60f  // Minimum confidence (0.0 - 1.0)
const int REQUIRED_PREDICTIONS = 3; // Consecutive matching frames needed

// Full-frame PSRAM buffer
static uint8_t *snapshot_buf = nullptr;

// Stability tracking state
String previousGesture = "";
int consecutivePredictions = 0;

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
  config.fb_count     = 1;
  config.fb_location  = CAMERA_FB_IN_PSRAM;
  config.grab_mode    = CAMERA_GRAB_WHEN_EMPTY;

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
    Serial.println("Camera capture failed!");
    return false;
  }

  size_t fb_w = fb->width;
  size_t fb_h = fb->height;

  if (fb_w * fb_h > CAMERA_WIDTH * CAMERA_HEIGHT) {
    esp_camera_fb_return(fb);
    return false;
  }

  // Convert JPEG to RGB888 (outputs direct RGB in ESP32 Core 3.x)
  bool converted = fmt2rgb888(fb->buf, fb->len, PIXFORMAT_JPEG, snapshot_buf);
  esp_camera_fb_return(fb);

  if (!converted) {
    Serial.println("JPEG conversion failed!");
    return false;
  }

  // Center-crop and resize in-place to match Edge Impulse input dimensions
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
    // Direct RGB packing (ESP32 Arduino Core 3.x)
    uint8_t r = snapshot_buf[pixel_ix];
    uint8_t g = snapshot_buf[pixel_ix + 1];
    uint8_t b = snapshot_buf[pixel_ix + 2];

    out_ptr[i] = (float)((r << 16) | (g << 8) | b);
    pixel_ix += 3;
  }

  return 0;
}

/**
 * Trigger your physical interaction (servos, LEDs, motors, serial commands, etc.)
 * whenever a gesture is confirmed across REQUIRED_PREDICTIONS frames.
 */
void onGestureConfirmed(String gesture, uint32_t centerX, uint32_t centerY) {
  Serial.printf(">>> CONFIRMED: %s at (%u, %u)\n", gesture.c_str(), centerX, centerY);

  if (gesture == "rock") {
    // Add physical action for Rock here
  } else if (gesture == "paper") {
    // Add physical action for Paper here
  } else if (gesture == "scissors") {
    // Add physical action for Scissors here
  }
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
  uint32_t bestX = 0, bestY = 0, bestW = 0, bestH = 0;
  bool objectFound = false;

  for (uint32_t i = 0; i < result.bounding_boxes_count; i++) {
    ei_impulse_result_bounding_box_t bb = result.bounding_boxes[i];
    if (bb.value == 0) continue;

    if (bb.value > highestConfidence) {
      highestConfidence = bb.value;
      bestLabel = String(bb.label);
      bestX = bb.x;
      bestY = bb.y;
      bestW = bb.width;
      bestH = bb.height;
      objectFound = true;
    }
  }

  if (objectFound && highestConfidence >= CONFIDENCE_THRESHOLD) {
    Serial.printf("Detected: %s (%.1f%%) | %d ms\n",
                  bestLabel.c_str(),
                  highestConfidence * 100.0f,
                  result.timing.dsp + result.timing.classification);

    if (bestLabel == previousGesture) {
      consecutivePredictions++;
    } else {
      previousGesture = bestLabel;
      consecutivePredictions = 1;
    }

    if (consecutivePredictions == REQUIRED_PREDICTIONS) {
      uint32_t centerX = bestX + (bestW / 2);
      uint32_t centerY = bestY + (bestH / 2);
      onGestureConfirmed(bestLabel, centerX, centerY);
    }
  } else {
    previousGesture = "";
    consecutivePredictions = 0;
  }
}

void setup() {
  Serial.begin(115200);
  delay(1000);

  Serial.println("\n====================================");
  Serial.println(" RPS OBJECT DETECTION (DIRECT RGB)");
  Serial.println(" Seeed XIAO ESP32S3 Sense");
  Serial.println("====================================");

  if (!psramFound()) {
    Serial.println("ERROR: Enable OPI PSRAM in Arduino Tools menu!");
    while (1) delay(1000);
  }

  snapshot_buf = (uint8_t *)ps_malloc(CAMERA_WIDTH * CAMERA_HEIGHT * 3);
  if (!snapshot_buf) {
    Serial.println("ERROR: PSRAM allocation failed!");
    while (1) delay(1000);
  }

  if (!ei_camera_init()) {
    Serial.println("ERROR: Camera init failed!");
    while (1) delay(1000);
  }

  Serial.println("Ready!");
}

void loop() {
  detectGesture();
  delay(100); // ~7-8 FPS including inference time
}