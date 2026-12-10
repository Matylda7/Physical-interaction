
/*
 * Rock Paper Scissors Gesture Recognition
 * Seeed XIAO ESP32S3 Sense + Edge Impulse
 *
 * Camera-based image classification using Edge Impulse.
 *
 * Model: gesture_recognition
 * Input: 96 x 96 RGB
 * Resize: Fit longest axis
 *
 * Camera captures a JPEG image, converts it to RGB888,
 * resizes it while preserving aspect ratio, and passes
 * it to the Edge Impulse inference engine.
 */

#include <gesture_recognition_inferencing.h>
#include <cstring>
#include "esp_camera.h"
#include "img_converters.h"
#include "edge-impulse-sdk/dsp/image/image.hpp"


// XIAO ESP32S3 Sense camera pins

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


// Camera settings

#define CAMERA_WIDTH      320
#define CAMERA_HEIGHT     240
#define CAMERA_FRAME_SIZE FRAMESIZE_QVGA

#define JPEG_QUALITY      10

// Minimum confidence required to accept a prediction
#define CONFIDENCE_THRESHOLD 0.60f


// Image buffers

static uint8_t *raw_rgb_buffer = nullptr;
static uint8_t *model_rgb_buffer = nullptr;

String previousGesture = "";
int consecutivePredictions = 0;

const int REQUIRED_PREDICTIONS = 3;
// Initialise camera

bool ei_camera_init() {

  camera_config_t config = {};

  config.ledc_channel = LEDC_CHANNEL_0;
  config.ledc_timer = LEDC_TIMER_0;

  config.pin_d0 = Y2_GPIO_NUM;
  config.pin_d1 = Y3_GPIO_NUM;
  config.pin_d2 = Y4_GPIO_NUM;
  config.pin_d3 = Y5_GPIO_NUM;
  config.pin_d4 = Y6_GPIO_NUM;
  config.pin_d5 = Y7_GPIO_NUM;
  config.pin_d6 = Y8_GPIO_NUM;
  config.pin_d7 = Y9_GPIO_NUM;

  config.pin_xclk = XCLK_GPIO_NUM;
  config.pin_pclk = PCLK_GPIO_NUM;
  config.pin_vsync = VSYNC_GPIO_NUM;
  config.pin_href = HREF_GPIO_NUM;

  config.pin_sccb_sda = SIOD_GPIO_NUM;
  config.pin_sccb_scl = SIOC_GPIO_NUM;

  config.pin_pwdn = PWDN_GPIO_NUM;
  config.pin_reset = RESET_GPIO_NUM;

  config.xclk_freq_hz = 20000000;

  config.pixel_format = PIXFORMAT_JPEG;
  config.frame_size = CAMERA_FRAME_SIZE;
  config.jpeg_quality = JPEG_QUALITY;

  config.fb_count = 1;
  config.fb_location = CAMERA_FB_IN_PSRAM;
  config.grab_mode = CAMERA_GRAB_WHEN_EMPTY;

esp_err_t err = esp_camera_init(&config);

if (err != ESP_OK) {
  Serial.printf("Camera initialisation failed: 0x%x\n", err);
  return false;
}

// Configure camera image settings
sensor_t *s = esp_camera_sensor_get();

if (s) {
  s->set_brightness(s, 0);
  s->set_contrast(s, 1);
  s->set_saturation(s, 0);
  s->set_whitebal(s, 1);
  s->set_awb_gain(s, 1);
  s->set_exposure_ctrl(s, 1);
  s->set_gain_ctrl(s, 1);
}

  Serial.println("Camera initialised successfully!");

  return true;
}



// Capture image and prepare it for inference



bool ei_camera_capture() {

  camera_fb_t *fb = esp_camera_fb_get();

  if (!fb) {
    Serial.println("Camera capture failed!");
    return false;
  }

  // Convert JPEG to RGB888
  bool converted = fmt2rgb888(
    fb->buf,
    fb->len,
    PIXFORMAT_JPEG,
    raw_rgb_buffer
  );

  esp_camera_fb_return(fb);

  if (!converted) {
    Serial.println("JPEG conversion failed!");
    return false;
  }

  // Clear the 96 x 96 output image (black padding)
  memset(
    model_rgb_buffer,
    0,
    EI_CLASSIFIER_INPUT_WIDTH *
    EI_CLASSIFIER_INPUT_HEIGHT * 3
  );

  // Calculate Fit Longest Axis dimensions
  float scaleX =
    (float)EI_CLASSIFIER_INPUT_WIDTH / CAMERA_WIDTH;

  float scaleY =
    (float)EI_CLASSIFIER_INPUT_HEIGHT / CAMERA_HEIGHT;

  float scale = (scaleX < scaleY) ? scaleX : scaleY;

  int resizedWidth = (int)(CAMERA_WIDTH * scale);
  int resizedHeight = (int)(CAMERA_HEIGHT * scale);

  int offsetX =
    (EI_CLASSIFIER_INPUT_WIDTH - resizedWidth) / 2;

  int offsetY =
    (EI_CLASSIFIER_INPUT_HEIGHT - resizedHeight) / 2;

  // Resize using nearest-neighbour interpolation
  for (int y = 0; y < resizedHeight; y++) {

    int sourceY = (int)(y / scale);

    for (int x = 0; x < resizedWidth; x++) {

      int sourceX = (int)(x / scale);

      int sourceIndex =
        (sourceY * CAMERA_WIDTH + sourceX) * 3;

      int destinationIndex =
        ((y + offsetY) * EI_CLASSIFIER_INPUT_WIDTH
        + (x + offsetX)) * 3;

      model_rgb_buffer[destinationIndex] =
        raw_rgb_buffer[sourceIndex];

      model_rgb_buffer[destinationIndex + 1] =
        raw_rgb_buffer[sourceIndex + 1];

      model_rgb_buffer[destinationIndex + 2] =
        raw_rgb_buffer[sourceIndex + 2];
    }
  }

  return true;
}


// Provide image data to Edge Impulse


static int ei_camera_get_data(
  size_t offset,
  size_t length,
  float *out_ptr
) {
  size_t pixelIndex = offset * 3;

  for (size_t i = 0; i < length; i++) {

    // Pack RGB888 in the order expected by Edge Impulse
    uint32_t pixel =
      ((uint32_t)model_rgb_buffer[pixelIndex] << 16) |
      ((uint32_t)model_rgb_buffer[pixelIndex + 1] << 8) |
      ((uint32_t)model_rgb_buffer[pixelIndex + 2]);

    out_ptr[i] = (float)pixel;

    pixelIndex += 3;
  }

  return 0;
}


// Run gesture recognition

void classifyGesture() {

  if (!ei_camera_capture()) {
    return;
  }

  ei::signal_t signal;

  signal.total_length =
    EI_CLASSIFIER_INPUT_WIDTH *
    EI_CLASSIFIER_INPUT_HEIGHT;

  signal.get_data = &ei_camera_get_data;

  ei_impulse_result_t result = { 0 };

  EI_IMPULSE_ERROR err =
    run_classifier(&signal, &result, false);

  if (err != EI_IMPULSE_OK) {

    Serial.printf(
      "Classifier failed: %d\n",
      err
    );

    return;
  }


  // Display individual prediction probabilities

  // Display individual prediction probabilities

Serial.println();
Serial.println("===== GESTURE PREDICTIONS =====");

Serial.printf("Number of labels: %d\n",
              EI_CLASSIFIER_LABEL_COUNT);

float highestConfidence = 0;
int bestClass = -1;

for (uint16_t i = 0;
     i < EI_CLASSIFIER_LABEL_COUNT;
     i++) {

    Serial.printf("Processing class %u\n", i);

    const char *label = result.classification[i].label;

    if (label == nullptr) {
        Serial.println("ERROR: Classification label is NULL!");
        continue;
    }

    float confidence = result.classification[i].value;

    Serial.print(label);
    Serial.print(": ");
    Serial.print(confidence * 100.0f);
    Serial.println("%");

    if (confidence > highestConfidence) {
        highestConfidence = confidence;
        bestClass = i;
    }
}

Serial.println("Prediction loop completed!");

  /*
  Serial.println();
  Serial.println("===== GESTURE PREDICTIONS =====");

  float highestConfidence = 0;
  int bestClass = -1;

  for (uint16_t i = 0; i < EI_CLASSIFIER_LABEL_COUNT; i++) {

    float confidence = result.classification[i].value;

    Serial.printf(
      "%s: %.2f%%\n",
      result.classification[i].label,
      confidence * 100.0f
    );

    if (confidence > highestConfidence) {

      highestConfidence = confidence;
      bestClass = i;
    }
  }


  // Display final prediction

  Serial.println("-------------------------------");

  if (bestClass >= 0 &&
    highestConfidence >= CONFIDENCE_THRESHOLD) {

  String currentGesture =
    result.classification[bestClass].label;

  if (currentGesture == previousGesture) {
    consecutivePredictions++;
  } else {
    previousGesture = currentGesture;
    consecutivePredictions = 1;
  }

  if (consecutivePredictions >= REQUIRED_PREDICTIONS) {
    Serial.print("STABLE GESTURE: ");
    Serial.println(currentGesture);
  } else {
    Serial.println("Confirming gesture...");
  }

} else {

  previousGesture = "";
  consecutivePredictions = 0;

  Serial.println("GESTURE: UNCERTAIN");
}

  Serial.printf(
    "Inference time: %d ms\n",
    result.timing.dsp + result.timing.classification
  );

  Serial.println("===============================");
}
*/


void setup() {

  Serial.begin(115200);
  delay(1000);

  Serial.println();
  Serial.println("================================");
  Serial.println(" ROCK PAPER SCISSORS RECOGNITION");
  Serial.println(" XIAO ESP32S3 Sense");
  Serial.println("================================");

  // Check PSRAM
  if (!psramFound()) {

    Serial.println("ERROR: PSRAM not detected!");
    while (1) {
      delay(1000);
    }
  }

  Serial.println("PSRAM detected!");

  // Allocate image buffers
  raw_rgb_buffer = (uint8_t *)ps_malloc(
    CAMERA_WIDTH * CAMERA_HEIGHT * 3
  );

  model_rgb_buffer = (uint8_t *)ps_malloc(
    EI_CLASSIFIER_INPUT_WIDTH *
    EI_CLASSIFIER_INPUT_HEIGHT * 3
  );

  if (!raw_rgb_buffer || !model_rgb_buffer) {

    Serial.println("ERROR: Image buffer allocation failed!");

    while (1) {
      delay(1000);
    }
  }

  Serial.println("Image buffers allocated!");

  // Initialise camera
  if (!ei_camera_init()) {

    Serial.println("Camera initialisation failed!");

    while (1) {
      delay(1000);
    }
  }

  Serial.println();
  Serial.println("Gesture recognition ready!");
  Serial.println("Starting inference...");
  delay(2000);
}


void loop() {

  classifyGesture();

  // Short delay between predictions
  delay(1000);
}
