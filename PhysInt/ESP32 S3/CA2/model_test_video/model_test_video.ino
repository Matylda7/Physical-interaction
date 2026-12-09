/*
 * Rock Paper Scissors - Object Detection Debugger (with RGB/BGR Toggle)
 * Hardware: Seeed Studio XIAO ESP32S3 Sense
 * 
 * Connect to Wi-Fi: "XIAO-RPS-CAM" (password: 12345678)
 * Open browser to: http://192.168.4.1
 */

#include <WiFi.h>
#include <WebServer.h>
#include <gesture_recognition_inferencing.h>
#include "edge-impulse-sdk/dsp/image/image.hpp"
#include "esp_camera.h"
#include "img_converters.h"

const char* AP_SSID = "XIAO-RPS-CAM";
const char* AP_PASS = "12345678";

WebServer server(80);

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

#define CAMERA_WIDTH      320
#define CAMERA_HEIGHT     240
#define CAMERA_FRAME_SIZE FRAMESIZE_QVGA
#define JPEG_QUALITY      12

static uint8_t *snapshot_buf = nullptr;
static uint8_t *jpeg_out_buf = nullptr;
static size_t   jpeg_out_len = 0;

// Toggleable color order (true = BGR->RGB for ESP32 core 2.x, false = direct RGB for core 3.x)
bool swapRedBlue = true;

String latestResultText = "Waiting for frame...";
String latestBoxesJSON  = "[]";

const char INDEX_HTML[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html>
<head>
  <meta name="viewport" content="width=device-width, initial-scale=1">
  <title>XIAO ESP32S3 Edge Impulse Debugger</title>
  <style>
    body { font-family: system-ui, sans-serif; background: #111; color: #eee; text-align: center; margin: 0; padding: 16px; }
    .container { display: flex; flex-wrap: wrap; justify-content: center; gap: 20px; margin-top: 16px; }
    .card { background: #1e1e1e; padding: 12px; border-radius: 10px; }
    canvas { border: 2px solid #444; border-radius: 6px; background: #000; max-width: 100%; }
    #status { font-size: 1.2rem; font-weight: bold; color: #4ade80; margin: 12px 0; }
    button { background: #2563eb; color: white; border: none; padding: 10px 18px; font-size: 1rem; border-radius: 8px; cursor: pointer; margin: 8px; }
    button:active { background: #1d4ed8; }
  </style>
</head>
<body>
  <h2>XIAO ESP32S3 Vision Debugger</h2>
  <button onclick="toggleColor()">Swap RGB / BGR Order</button>
  <div id="modeLabel">Color Mode: BGR -> RGB (Core 2.x)</div>
  <div id="status">Loading...</div>
  <div class="container">
    <div class="card">
      <div><strong>1. Raw Camera Frame (320x240)</strong></div><br>
      <canvas id="rawCanvas" width="320" height="240"></canvas>
    </div>
    <div class="card">
      <div><strong>2. Model Crop & Detections</strong></div><br>
      <canvas id="modelCanvas" width="240" height="240"></canvas>
    </div>
  </div>

  <script>
    const rawCtx = document.getElementById('rawCanvas').getContext('2d');
    const modelCtx = document.getElementById('modelCanvas').getContext('2d');
    const statusDiv = document.getElementById('status');
    const modeLabel = document.getElementById('modeLabel');

    async function toggleColor() {
      const res = await fetch('/toggle');
      const data = await res.json();
      modeLabel.innerText = data.swap ? "Color Mode: BGR -> RGB (Core 2.x)" : "Color Mode: Direct RGB (Core 3.x)";
    }

    async function updateFrame() {
      try {
        const metaRes = await fetch('/status');
        const meta = await metaRes.json();
        statusDiv.innerText = meta.text;
        modeLabel.innerText = meta.swap ? "Color Mode: BGR -> RGB (Core 2.x)" : "Color Mode: Direct RGB (Core 3.x)";

        const img = new Image();
        img.onload = () => {
          rawCtx.drawImage(img, 0, 0, 320, 240);
          rawCtx.strokeStyle = '#22c55e';
          rawCtx.lineWidth = 2;
          rawCtx.strokeRect(40, 0, 240, 240);

          modelCtx.drawImage(img, 40, 0, 240, 240, 0, 0, 240, 240);

          const scale = 240 / meta.input_w;
          meta.boxes.forEach(b => {
            modelCtx.strokeStyle = '#ef4444';
            modelCtx.lineWidth = 3;
            modelCtx.strokeRect(b.x * scale, b.y * scale, b.w * scale, b.h * scale);
            modelCtx.fillStyle = '#ef4444';
            modelCtx.font = 'bold 14px sans-serif';
            modelCtx.fillText(`${b.label} (${Math.round(b.val*100)}%)`, b.x * scale, Math.max(16, b.y * scale - 4));
          });

          setTimeout(updateFrame, 150);
        };
        img.onerror = () => setTimeout(updateFrame, 500);
        img.src = '/capture?t=' + Date.now();
      } catch (e) {
        setTimeout(updateFrame, 500);
      }
    }
    updateFrame();
  </script>
</body>
</html>
)rawliteral";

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

  return (esp_camera_init(&config) == ESP_OK);
}

static int ei_camera_get_data(size_t offset, size_t length, float *out_ptr) {
  size_t pixel_ix = offset * 3;
  for (size_t i = 0; i < length; i++) {
    uint8_t c0 = snapshot_buf[pixel_ix];
    uint8_t c1 = snapshot_buf[pixel_ix + 1];
    uint8_t c2 = snapshot_buf[pixel_ix + 2];

    if (swapRedBlue) {
      out_ptr[i] = (float)((c2 << 16) | (c1 << 8) | c0); // BGR -> RGB
    } else {
      out_ptr[i] = (float)((c0 << 16) | (c1 << 8) | c2); // Direct RGB
    }
    pixel_ix += 3;
  }
  return 0;
}

void runInferenceAndSaveFrame() {
  camera_fb_t *fb = esp_camera_fb_get();
  if (!fb) return;

  if (fb->len <= CAMERA_WIDTH * CAMERA_HEIGHT) {
    memcpy(jpeg_out_buf, fb->buf, fb->len);
    jpeg_out_len = fb->len;
  }

  size_t fb_w = fb->width;
  size_t fb_h = fb->height;
  bool converted = fmt2rgb888(fb->buf, fb->len, PIXFORMAT_JPEG, snapshot_buf);
  esp_camera_fb_return(fb);
  if (!converted) return;

  ei::image::processing::crop_and_interpolate_rgb888(
    snapshot_buf, fb_w, fb_h,
    snapshot_buf, EI_CLASSIFIER_INPUT_WIDTH, EI_CLASSIFIER_INPUT_HEIGHT
  );

  ei::signal_t signal;
  signal.total_length = EI_CLASSIFIER_INPUT_WIDTH * EI_CLASSIFIER_INPUT_HEIGHT;
  signal.get_data = &ei_camera_get_data;

  ei_impulse_result_t result = { 0 };
  if (run_classifier(&signal, &result, false) != EI_IMPULSE_OK) return;

  String json = "[";
  String summary = "No objects detected";
  float bestVal = 0.0f;
  bool first = true;

  for (uint32_t i = 0; i < result.bounding_boxes_count; i++) {
    auto bb = result.bounding_boxes[i];
    if (bb.value == 0) continue;

    if (!first) json += ",";
    first = false;
    json += "{\"label\":\"" + String(bb.label) + "\",";
    json += "\"val\":" + String(bb.value, 3) + ",";
    json += "\"x\":" + String(bb.x) + ",";
    json += "\"y\":" + String(bb.y) + ",";
    json += "\"w\":" + String(bb.width) + ",";
    json += "\"h\":" + String(bb.height) + "}";

    if (bb.value > bestVal) {
      bestVal = bb.value;
      summary = "Detected: " + String(bb.label) + " (" + String(bb.value * 100.0f, 1) + "%)";
    }
  }
  json += "]";

  latestBoxesJSON  = json;
  latestResultText = summary + " | " + String(result.timing.classification) + " ms";
  Serial.println(latestResultText);
}

void setup() {
  Serial.begin(115200);
  delay(1000);

  if (!psramFound()) {
    Serial.println("ERROR: Enable OPI PSRAM in Arduino Tools menu!");
    while (1) delay(1000);
  }

  snapshot_buf = (uint8_t *)ps_malloc(CAMERA_WIDTH * CAMERA_HEIGHT * 3);
  jpeg_out_buf = (uint8_t *)ps_malloc(CAMERA_WIDTH * CAMERA_HEIGHT);

  if (!ei_camera_init()) {
    Serial.println("ERROR: Camera init failed!");
    while (1) delay(1000);
  }

  WiFi.softAP(AP_SSID, AP_PASS);
  server.on("/", []() { server.send_P(200, "text/html", INDEX_HTML); });
  server.on("/toggle", []() {
    swapRedBlue = !swapRedBlue;
    server.send(200, "application/json", String("{\"swap\":") + (swapRedBlue ? "true" : "false") + "}");
  });
  server.on("/capture", []() {
    if (jpeg_out_len > 0) {
      server.sendHeader("Cache-Control", "no-cache");
      server.send_P(200, "image/jpeg", (const char*)jpeg_out_buf, jpeg_out_len);
    } else {
      server.send(503, "text/plain", "No frame yet");
    }
  });
  server.on("/status", []() {
    String payload = "{\"text\":\"" + latestResultText + "\",";
    payload += "\"swap\":" + String(swapRedBlue ? "true" : "false") + ",";
    payload += "\"input_w\":" + String(EI_CLASSIFIER_INPUT_WIDTH) + ",";
    payload += "\"boxes\":" + latestBoxesJSON + "}";
    server.send(200, "application/json", payload);
  });

  server.begin();
}

void loop() {
  server.handleClient();
  runInferenceAndSaveFrame();
  delay(50);
}