#include <Arduino.h>
#include <WiFi.h>
#include <LittleFS.h>
#include <ESPAsyncWebServer.h>
#include <Preferences.h>
#include "time.h"

#include "secrets.h"   // Wi-Fi credentials (not uploaded to GitHub)

// --- Lebanon Timezone Configuration ---
const char* NTP_SERVER = "pool.ntp.org";
const char* TIME_ZONE  = "EET-2EEST,M3.5.0/0,M10.5.0/0";

// --- Pin Definitions ---
const int DIGIT_PINS[4]  = {13, 12, 14, 27};
const int PIN_OE         = 26;
const int PIN_DS         = 21;
const int PIN_SHCP       = 18;
const int PIN_STCP       = 19;
const int PIN_LDR        = 33;
const int PIN_BUZZER     = 25; // 2N2222 Transistor Base for 5V Buzzer
const int PIN_STOP_ALARM = 32; // Stop Buzzer Button (Active-LOW)

// --- PWM Settings (ESP32 Core v2.x) ---
const int PWM_CHANNEL    = 0;     // LEDC channel (0-15)
const int PWM_FREQ       = 5000;  // 5 kHz frequency
const int PWM_RESOLUTION = 8;     // 8-bit resolution (0-255)

// --- 7-Segment Map ---
const uint8_t DIGIT_MAP[10] = {
  0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F
};

// --- Web Server & Preferences ---
AsyncWebServer server(80);
Preferences preferences;

// --- State Machine Enums ---
enum ClockMode { MODE_CLOCK, MODE_TIMER, MODE_STOPWATCH };
ClockMode currentMode = MODE_CLOCK;

// --- Alarm Variables ---
int alarmHour = -1;
int alarmMin  = -1;
bool alarmEnabled = false;
bool alarmRinging = false;

// --- Button Debounce State ---
bool lastButtonState = HIGH;
unsigned long lastDebounceTime = 0;
const unsigned long DEBOUNCE_DELAY = 50; // 50ms debounce window

// --- Timer Variables ---
unsigned long timerEndMs = 0;
bool timerRunning = false;

// --- Stopwatch Variables ---
unsigned long swStartMs = 0;
unsigned long swElapsedMs = 0;
bool swRunning = false;

// --- Display Buffer (Shared between Core 1 and Core 0) ---
volatile int displayHour = 0;
volatile int displayMin  = 0;

// --- NVS Helper Functions ---
void saveAlarmToNVS() {
  preferences.begin("clock", false); // Open namespace "clock" in RW mode
  preferences.putInt("alarmHour", alarmHour);
  preferences.putInt("alarmMin", alarmMin);
  preferences.putBool("alarmEnabled", alarmEnabled);
  preferences.end();
  Serial.println("[NVS] Alarm settings successfully saved to Flash.");
}

void loadAlarmFromNVS() {
  preferences.begin("clock", true); // Open namespace "clock" in Read-Only mode
  alarmHour = preferences.getInt("alarmHour", -1);
  alarmMin = preferences.getInt("alarmMin", -1);
  alarmEnabled = preferences.getBool("alarmEnabled", false);
  preferences.end();
  
  if (alarmEnabled && alarmHour != -1 && alarmMin != -1) {
    Serial.printf("[NVS] Restored Alarm: %02d:%02d\n", alarmHour, alarmMin);
  } else {
    Serial.println("[NVS] No active alarm restored.");
  }
}

void updateBrightness() {
  int ldrRaw = analogRead(PIN_LDR);
  int pwmDuty = map(ldrRaw, 0, 4095, 250, 5); 
  ledcWrite(PWM_CHANNEL, pwmDuty);
}

void displayDigit(uint8_t digitIndex, uint8_t number, bool enableDP) {
  // Turn OFF all digits first to prevent ghosting
  for (int i = 0; i < 4; i++) {
    digitalWrite(DIGIT_PINS[i], LOW);
  }

  // Prepare segment data
  uint8_t segmentData = DIGIT_MAP[number % 10];
  if (enableDP) segmentData |= 0x80;

  // Shift out data
  digitalWrite(PIN_STCP, LOW);
  shiftOut(PIN_DS, PIN_SHCP, MSBFIRST, segmentData);
  digitalWrite(PIN_STCP, HIGH);

  // Turn ON target digit
  digitalWrite(DIGIT_PINS[digitIndex], HIGH);
}

void handleBuzzer() {
  // --- Check Physical Stop Button (GPIO 32) ---
  int reading = digitalRead(PIN_STOP_ALARM);

  if (reading != lastButtonState) {
    lastDebounceTime = millis();
  }

  if ((millis() - lastDebounceTime) > DEBOUNCE_DELAY) {
    // Pressed (LOW due to INPUT_PULLUP)
    if (reading == LOW && alarmRinging) {
      alarmRinging = false; // Silence the alarm
    }
  }
  lastButtonState = reading;

  // --- Drive Buzzer ---
  if (alarmRinging) {
    // Pulse buzzer every 500ms
    digitalWrite(PIN_BUZZER, (millis() / 500) % 2);
  } else {
    digitalWrite(PIN_BUZZER, LOW);
  }
}

void setupWebServer() {
  // Serve HTML from LittleFS
  server.on("/", HTTP_GET, [](AsyncWebServerRequest *request){
    request->send(LittleFS, "/index.html", "text/html");
  });

  // API: Stop Alarm (/api/stop)
  server.on("/api/stop", HTTP_GET, [](AsyncWebServerRequest *request){
    alarmRinging = false;
    request->send(200, "text/plain", "Alarm silenced");
  });

  // API: Set Alarm (/api/alarm?time=HH:MM)
  server.on("/api/alarm", HTTP_GET, [](AsyncWebServerRequest *request){
    if (request->hasParam("time")) {
      String t = request->getParam("time")->value();
      alarmHour = t.substring(0, 2).toInt();
      alarmMin  = t.substring(3, 5).toInt();
      alarmEnabled = true;
      saveAlarmToNVS(); // Commit new setting to Flash
      request->send(200, "text/plain", "Alarm set to " + t);
    } else {
      alarmEnabled = false;
      alarmRinging = false;
      saveAlarmToNVS(); // Commit disabled state to Flash
      request->send(200, "text/plain", "Alarm turned off");
    }
  });

  // API: Start Timer (/api/timer?sec=SECONDS)
  server.on("/api/timer", HTTP_GET, [](AsyncWebServerRequest *request){
    if (request->hasParam("sec")) {
      int secs = request->getParam("sec")->value().toInt();
      timerEndMs = millis() + (secs * 1000UL);
      timerRunning = true;
      currentMode = MODE_TIMER;
      request->send(200, "text/plain", "Timer started");
    } else {
      timerRunning = false;
      currentMode = MODE_CLOCK;
      request->send(200, "text/plain", "Timer canceled");
    }
  });

  // API: Stopwatch Control (/api/sw?action=start|stop|reset)
  server.on("/api/sw", HTTP_GET, [](AsyncWebServerRequest *request){
    if (request->hasParam("action")) {
      String act = request->getParam("action")->value();
      if (act == "start") {
        swStartMs = millis() - swElapsedMs;
        swRunning = true;
        currentMode = MODE_STOPWATCH;
      } else if (act == "stop") {
        swRunning = false;
      } else if (act == "reset") {
        swRunning = false;
        swElapsedMs = 0;
        currentMode = MODE_CLOCK;
      }
      request->send(200, "text/plain", "Stopwatch " + act);
    } else {
      request->send(400, "text/plain", "Missing action parameter");
    }
  });

  server.begin();
  Serial.println("Async Web Server started!");
}

// --- Background Task (Core 0): Multiplexes display independently ---
void multiplexTask(void *pvParameters) {
  uint8_t currentDigit = 0;
  
  for(;;) {
    int h = displayHour;
    int m = displayMin;

    uint8_t d1 = (h / 10) % 10;
    uint8_t d2 = h % 10;
    uint8_t d3 = (m / 10) % 10;
    uint8_t d4 = m % 10;

    if (currentDigit == 0)      displayDigit(0, d1, false);
    else if (currentDigit == 1) displayDigit(1, d2, true);
    else if (currentDigit == 2) displayDigit(2, d3, false);
    else if (currentDigit == 3) displayDigit(3, d4, false);

    currentDigit = (currentDigit + 1) % 4;

    vTaskDelay(pdMS_TO_TICKS(4)); 
  }
}

void setup() {
  // 1. Lower CPU speed to 80 MHz (Reduces CPU current & thermal output)
  setCpuFrequencyMhz(80);
  Serial.begin(115200);

  for (int i = 0; i < 4; i++) {
    pinMode(DIGIT_PINS[i], OUTPUT);
    digitalWrite(DIGIT_PINS[i], LOW);
  }
  pinMode(PIN_DS, OUTPUT);
  pinMode(PIN_SHCP, OUTPUT);
  pinMode(PIN_STCP, OUTPUT);
  pinMode(PIN_BUZZER, OUTPUT);
  
  // Configure button pin with internal pull-up resistor
  pinMode(PIN_STOP_ALARM, INPUT_PULLUP);

  ledcSetup(PWM_CHANNEL, PWM_FREQ, PWM_RESOLUTION);
  ledcAttachPin(PIN_OE, PWM_CHANNEL);

  if (!LittleFS.begin(true)) {
    Serial.println("An error occurred while mounting LittleFS");
    return;
  }

  // Restore saved alarm settings from Flash memory
  loadAlarmFromNVS();

  WiFi.mode(WIFI_STA);
  WiFi.begin(SSID, PASSWORD);
  
  // 2. Enable automatic Wi-Fi Modem Sleep to drastically lower thermal footprint
  WiFi.setSleep(true);

  Serial.print("Connecting to Wi-Fi");
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
  }
  Serial.println("\nWi-Fi Connected!");
  Serial.print("IP Address: ");
  Serial.println(WiFi.localIP());

  // 3. Lower Wi-Fi Transmit Power (13dBm is optimal for indoor power management)
  WiFi.setTxPower(WIFI_POWER_13dBm);
  configTzTime(TIME_ZONE, NTP_SERVER);

  setupWebServer();

  // Pin the multiplexing task strictly to Core 0
  xTaskCreatePinnedToCore(
    multiplexTask, 
    "Multiplex",   
    10000,         
    NULL,          
    1,             
    NULL,          
    0              // Core 0
  );
}

void loop() {
  // --- Runs on Core 1 ---
  time_t now;
  time(&now);
  struct tm *timeinfo = localtime(&now);

  if (timeinfo) {
    int curH = timeinfo->tm_hour;
    int curM = timeinfo->tm_min;

    // Trigger Alarm when match occurs on the 0th second
    if (alarmEnabled && curH == alarmHour && curM == alarmMin && timeinfo->tm_sec == 0) {
      alarmRinging = true;
    }

    if (currentMode == MODE_CLOCK) {
      displayHour = curH;
      displayMin  = curM;
    }
  }

  // Handle Timer Mode
  if (currentMode == MODE_TIMER) {
    if (timerRunning) {
      long remainSecs = (timerEndMs - millis()) / 1000;
      if (remainSecs <= 0) {
        timerRunning = false;
        alarmRinging = true;
        currentMode = MODE_CLOCK;
      } else {
        displayHour = remainSecs / 60;
        displayMin  = remainSecs % 60;
      }
    }
  }

  // Handle Stopwatch Mode
  if (currentMode == MODE_STOPWATCH) {
    if (swRunning) {
      swElapsedMs = millis() - swStartMs;
    }
    long totalSecs = swElapsedMs / 1000;
    displayHour = (totalSecs / 60) % 100;
    displayMin  = totalSecs % 60;        
  }

  handleBuzzer();
  updateBrightness();
}