
/*
 * Image Recorder for Seeed XIAO ESP32S3 Sense
 *
 * Requires PSRAM: Tools > PSRAM: "OPI PSRAM"
 *
 * Usage (Serial Monitor, 115200 baud, newline line ending):
 *   1. Type a label name, e.g. "rock", and press Enter
 *   2. Type "rec" and press Enter to capture one image
 *   3. Repeat "rec" for more images, or type a new label
 *
 * Files are saved to the SD card as /rock.1.jpg, /rock.2.jpg, ...
 *
 * Uses the onboard OV2640 camera and SD card.
 */

#include "esp_camera.h"
#include "FS.h"
#include "SD.h"
#include "SPI.h"


// Camera pins for Seeed XIAO ESP32S3 Sense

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

#define IMAGE_WIDTH FRAMESIZE_VGA
#define JPEG_QUALITY 12


String baseFileName = "";
int fileNumber = 40;


// Initialise camera

void setupCamera() {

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

  config.frame_size = IMAGE_WIDTH;
  config.jpeg_quality = JPEG_QUALITY;

  config.fb_count = 1;
  config.fb_location = CAMERA_FB_IN_PSRAM;
  config.grab_mode = CAMERA_GRAB_WHEN_EMPTY;

  if (psramFound()) {
    Serial.println("PSRAM detected.");
  } else {
    Serial.println("WARNING: PSRAM not detected!");
  }

  esp_err_t err = esp_camera_init(&config);

  if (err != ESP_OK) {
    Serial.printf("Camera initialisation failed: 0x%x\n", err);
    while (1);
  }

  Serial.println("Camera initialised successfully!");
}


// Initialise SD card

void setupSD() {

  if (!SD.begin(21)) {
    Serial.println("Failed to mount SD card!");
    while (1);
  }

  Serial.println("SD card initialised successfully!");
}


// Capture image and save to SD card

void captureImage() {

  Serial.println("Capturing image...");

  camera_fb_t *fb = esp_camera_fb_get();

  if (!fb) {
    Serial.println("Camera capture failed!");
    return;
  }

  String fileName = "/" + baseFileName + "." + String(fileNumber) + ".jpg";

  fileNumber++;

  File file = SD.open(fileName.c_str(), FILE_WRITE);

  if (!file) {

    Serial.println("Failed to open file for writing!");

  } else {

    if (file.write(fb->buf, fb->len) == fb->len) {

      Serial.printf("Saved %s (%u bytes)\n",
                    fileName.c_str(), fb->len);

    } else {

      Serial.println("Image write failed!");

    }

    file.close();
  }

  // Return camera frame buffer
  esp_camera_fb_return(fb);

  Serial.println("Send rec for another image or enter a new label.\n");
}


// Setup

void setup() {

  Serial.begin(115200);
  while (!Serial);

  delay(1000);

  Serial.println();
  Serial.println("===== IMAGE RECORDER =====");

  setupCamera();
  setupSD();

  Serial.println();
  Serial.println("Enter a label name:");
  Serial.println("Examples: rock, paper, scissors");
}


// Main loop

void loop() {

  if (Serial.available() > 0) {

    String command = Serial.readStringUntil('\n');
    command.trim();

    if (command == "rec") {

      if (baseFileName == "") {

        Serial.println("Enter a label name first.");

      } else {

        captureImage();

      }

    } else if (command.length() > 0) {

      // Select a new gesture label
      if (command == "rock" ||
          command == "paper" ||
          command == "scissors") {

        baseFileName = command;
        fileNumber = 1;

        Serial.println("Selected label: " + baseFileName);
        Serial.println("Send rec to capture an image.");

      } else {

        Serial.println("Invalid label!");
        Serial.println("Use rock, paper or scissors.");

      }
    }
  }
}
