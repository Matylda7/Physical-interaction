/* 
  This sketch uses non-blocking Wi-Fi reconnection and periodically attempts 
  to reconnect to Blynk, so local functions remain available offline. 
*/ 

#define BLYNK_TEMPLATE_ID   "TMPL4lduL5sgx" 
#define BLYNK_TEMPLATE_NAME "CA2" 
#define BLYNK_AUTH_TOKEN    "0dhVHddffGzVdzTousJOzgya0Yh6wc0R" 
#define BLYNK_PRINT Serial 

#include <Arduino.h> 
#include <Wire.h> 
#include <U8x8lib.h> 

#include <WiFi.h> 
#include <WiFiClient.h> 
#include <BlynkSimpleEsp32_SSL.h> 

char ssid[] = "M wifi"; 
char pass[] = "doggo344"; 
const int BUZZER_PIN = A3; 

// The XIAO ESP32S3 uses D4 as SDA and D5 as SCL. 
U8X8_SSD1306_128X64_NONAME_HW_I2C oled( 
  /* reset=*/ U8X8_PIN_NONE, 
  /* clock=*/ SCL, 
  /* data=*/ SDA 
); 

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

  if (connectionBeepRequested && !buzzerIsPlaying) { 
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

  // Wi-Fi connection, the loop will monitor and retry it. 
  WiFi.mode(WIFI_STA); 
  WiFi.setAutoReconnect(true); 
  WiFi.begin(ssid, pass); 
  lastWifiAttempt = millis(); 

  // configuring Blynk without using Blynk.begin(), because it blocks while connecting. 
  Blynk.config(BLYNK_AUTH_TOKEN); 
  Serial.println("Device started. Connecting to Wi-Fi and Blynk..."); 

  //ultrasonic sensor 
  setupUltrasonicSensor(); 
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

  //ultrasonic sensor 
  updateUltrasonicSensor(); 
} 

//ultrasonic distance senor test 

//wiring: 
//   HC-SR04 VCC  -> 3V3 
//   HC-SR04 GND  -> GND 
//   HC-SR04 TRIG -> XIAO D1 
//   HC-SR04 ECHO -> XIAO D2  

// This makes one short beep when an object first enters the detection range. 
// It will not continuously beep while the object remains there. 

 
const int TRIG_PIN = D1; 
const int ECHO_PIN = D2; 

const float DETECTION_DISTANCE_CM = 10.0; 
bool objectWasInRange = false; 

 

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

 

void updateUltrasonicSensor() { 
  float distance = readDistanceCM(); 

  if (distance > 0 && distance <= DETECTION_DISTANCE_CM) { 
    if (!objectWasInRange) { 
      Serial.println("Object detected within range!"); 
      //confirmation bleep
      tone(BUZZER_PIN, 1500, 200); 
      objectWasInRange = true; 
    } 
  } else { 

    objectWasInRange = false; 

  } 

} 

 