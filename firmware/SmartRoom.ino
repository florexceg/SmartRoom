// Required headers (these were missing in the previous file)
#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <PubSubClient.h>
#include <ArduinoJson.h>
#include <LiquidCrystal_I2C.h>
#include <Wire.h>
#include <Preferences.h>
#include <time.h>

/*
  SmartRoom ESP32 firmware - EMQX Cloud version
  Hardware:
    ESP32 NodeMCU
    MQ-2 analog output -> voltage divider -> GPIO34
    IR sensor OUT -> GPIO27
    LDR divider output -> GPIO35
    LED -> GPIO26 through 330 ohm resistor
    I2C LCD: SDA GPIO21, SCL GPIO22

  Libraries (Arduino IDE Library Manager):
    - PubSubClient by Nick O'Leary
    - ArduinoJson by Benoit Blanchon (v7)
    - LiquidCrystal_I2C by Frank de Brabander

  IMPORTANT:
    - ESP32 GPIOs are 3.3V ONLY.
    - Never connect 5V sensor output directly to ESP32.
    - MQ-2 analog output must be voltage-divided if it can exceed 3.3V.
    - This is a college demo, NOT a certified fire/smoke alarm.
*/

// ===================== 1. YOUR CREDENTIALS =====================
const char* WIFI_SSID     = "God save us";
const char* WIFI_PASSWORD = "7358215602";

// EMQX Cloud connection information from your screenshot
const char* MQTT_HOST = "i25d8421.ala.eu-central-1.emqxsl.com";
const int   MQTT_PORT = 8883;  // MQTT over TLS

// Create these in EMQX Dashboard -> Authentication
const char* MQTT_USER = "Florence";
const char* MQTT_PASS = "florence";
// ===============================================================

// ===================== 2. HARDWARE PINS =========================
const int PIN_MQ2 = 34;  // ADC input
const int PIN_IR  = 27;  // digital input
const int PIN_LDR = 35;  // ADC input
const int PIN_LED = 26;  // LED through 330 ohm resistor

const bool IR_ACTIVE_LOW = true; // Most IR modules: LOW means detection
const uint8_t LCD_ADDR = 0x27;  // If blank, try 0x3F
// ===============================================================

// ===================== 3. MQTT TOPICS ===========================
const char* T_SENSORS = "smartroom/sensors";
const char* T_MODE    = "smartroom/mode";
const char* T_ALERTS  = "smartroom/alerts";
const char* T_STATUS  = "smartroom/status";
const char* T_CONFIG  = "smartroom/config";
// ===============================================================

enum RoomMode { NORMAL = 0, MEETING = 1, VACATION = 2 };
const char* MODE_NAMES[] = {"normal", "meeting", "vacation"};

LiquidCrystal_I2C lcd(LCD_ADDR, 16, 2);
WiFiClientSecure secureClient;
PubSubClient mqtt(secureClient);
Preferences prefs;

RoomMode roomMode = NORMAL;

// Thresholds:
// Your earlier MQ-2 normal readings were around 400. 600 is only a starting
// point; calibrate after the sensor warms up and check your own readings.
int smokeThreshold = 600;
int ldrThreshold   = 1500;

bool smokeAlert = false;
bool irAlert = false;
bool ldrAlert = false;

bool timeReady = false;
unsigned long lastSensorPublish = 0;
unsigned long lastLcdUpdate = 0;
unsigned long lastWifiAttempt = 0;
unsigned long lastMqttAttempt = 0;
unsigned long alertCounter = 0;

String clientId;

// -------------------- TIME / MODE HELPERS ------------------------
bool getISTTime(struct tm &t) {
  return getLocalTime(&t, 100);
}

// Vacation LDR monitoring starts at 6:30 PM Chennai/India time.
bool ldrTimeWindowActive() {
  struct tm t;
  if (!getISTTime(t)) return false; // no time sync = no LDR alert
  return (t.tm_hour > 18) || (t.tm_hour == 18 && t.tm_min >= 30);
}

bool irMonitoringEnabled() {
  return roomMode == MEETING || roomMode == VACATION;
}

bool ldrMonitoringEnabled() {
  return roomMode == VACATION && ldrTimeWindowActive();
}

void saveSettings() {
  prefs.putUChar("mode", (uint8_t)roomMode);
  prefs.putInt("smoke", smokeThreshold);
  prefs.putInt("ldr", ldrThreshold);
}

void publishStatus(const char* statusText) {
  if (mqtt.connected()) {
    mqtt.publish(T_STATUS, statusText, true); // retained status
  }
}

void publishAlert(const char* type, const char* sensor,
                  const char* severity, int value) {
  if (!mqtt.connected()) return;

  JsonDocument doc;
  doc["id"] = clientId + "-" + String(++alertCounter);
  doc["type"] = type;
  doc["sensor"] = sensor;
  doc["severity"] = severity;
  doc["value"] = value;
  doc["mode"] = MODE_NAMES[roomMode];
  doc["timestamp"] = (unsigned long)time(nullptr); // Unix timestamp; may be 0 before NTP
  doc["uptimeSeconds"] = millis() / 1000;

  char payload[320];
  serializeJson(doc, payload, sizeof(payload));
  bool ok = mqtt.publish(T_ALERTS, payload);
  Serial.println(ok ? "[MQTT] Alert published" : "[MQTT] Alert publish failed");
}

// -------------------- MQTT MESSAGE HANDLER -----------------------
void mqttCallback(char* topic, byte* payload, unsigned int length) {
  String message;
  message.reserve(length + 1);
  for (unsigned int i = 0; i < length; i++) {
    message += (char)payload[i];
  }
  message.trim();

  String topicName(topic);
  Serial.print("[MQTT] Message on ");
  Serial.print(topicName);
  Serial.print(": ");
  Serial.println(message);

  if (topicName == T_MODE) {
    message.toLowerCase();

    if (message == "normal") {
      roomMode = NORMAL;
    } else if (message == "meeting") {
      roomMode = MEETING;
    } else if (message == "vacation") {
      roomMode = VACATION;
    } else {
      Serial.println("[MQTT] Unknown mode command ignored");
      return;
    }

    saveSettings();
    // Reset edge-trigger flags so the new mode can be evaluated cleanly.
    irAlert = false;
    ldrAlert = false;

    Serial.print("[MODE] Changed to ");
    Serial.println(MODE_NAMES[roomMode]);

    // Publish an immediate sensor update as confirmation.
    lastSensorPublish = 0;
  }

  else if (topicName == T_CONFIG) {
    JsonDocument doc;
    DeserializationError err = deserializeJson(doc, message);
    if (err) {
      Serial.println("[MQTT] Invalid config JSON");
      return;
    }

    if (doc["smokeThreshold"].is<int>()) {
      smokeThreshold = constrain((int)doc["smokeThreshold"], 100, 4095);
    }
    if (doc["ldrThreshold"].is<int>()) {
      ldrThreshold = constrain((int)doc["ldrThreshold"], 100, 4095);
    }

    saveSettings();
    Serial.println("[CONFIG] Thresholds updated");
    lastSensorPublish = 0;
  }
}

// -------------------- WIFI / MQTT CONNECTION ---------------------
void connectWiFi() {
  if (WiFi.status() == WL_CONNECTED) return;

  Serial.print("[WiFi] Connecting to ");
  Serial.println(WIFI_SSID);

  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print("WiFi connecting");

  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);

  unsigned long start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < 15000) {
    delay(300);
    Serial.print(".");
  }
  Serial.println();

  if (WiFi.status() == WL_CONNECTED) {
    Serial.println("[WiFi] Connected!");
    Serial.print("[WiFi] IP: ");
    Serial.println(WiFi.localIP());

    // Chennai/India timezone (UTC+5:30)
    configTzTime("IST-5:30", "pool.ntp.org", "time.google.com", "time.nist.gov");

    struct tm timeInfo;
    timeReady = getLocalTime(&timeInfo, 10000);
    Serial.println(timeReady ? "[TIME] IST synchronized" : "[TIME] NTP not ready yet");
  } else {
    Serial.println("[WiFi] Connection failed. Will retry.");
  }
}

void connectMQTT() {
  if (WiFi.status() != WL_CONNECTED || mqtt.connected()) return;

  Serial.print("[MQTT] Connecting to EMQX: ");
  Serial.println(MQTT_HOST);

  String willPayload = "offline";

  bool connected = mqtt.connect(
    clientId.c_str(),
    MQTT_USER,
    MQTT_PASS,
    T_STATUS,
    1,       // QoS
    true,    // retained Last Will
    willPayload.c_str()
  );

  if (connected) {
    Serial.println("[MQTT] Connected to EMQX!");

    publishStatus("online");
    mqtt.subscribe(T_MODE, 1);
    mqtt.subscribe(T_CONFIG, 1);

    Serial.print("[MQTT] Subscribed: ");
    Serial.println(T_MODE);
    Serial.print("[MQTT] Subscribed: ");
    Serial.println(T_CONFIG);

    lastSensorPublish = 0;
  } else {
    Serial.print("[MQTT] Connection failed, state = ");
    Serial.println(mqtt.state());
  }
}

// -------------------- SENSOR READINGS ----------------------------
int readAveragedADC(int pin) {
  long total = 0;
  for (int i = 0; i < 8; i++) {
    total += analogRead(pin);
    delay(2);
  }
  return (int)(total / 8);
}

// -------------------- SETUP --------------------------------------
void setup() {
  Serial.begin(115200);
  delay(300);

  pinMode(PIN_LED, OUTPUT);
  digitalWrite(PIN_LED, LOW);
  pinMode(PIN_IR, INPUT);

  analogReadResolution(12); // ESP32 ADC values: 0 to 4095
  analogSetPinAttenuation(PIN_MQ2, ADC_11db);
  analogSetPinAttenuation(PIN_LDR, ADC_11db);

  Wire.begin(21, 22);
  lcd.init();
  lcd.backlight();
  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print("SmartRoom boot");

  prefs.begin("smartroom", false);
  roomMode = (RoomMode)constrain((int)prefs.getUChar("mode", 0), 0, 2);
  smokeThreshold = prefs.getInt("smoke", 600);
  ldrThreshold = prefs.getInt("ldr", 1500);

  // Unique client ID based on ESP32 MAC
  clientId = "smartroom-" + String((uint32_t)ESP.getEfuseMac(), HEX);

  // TLS encryption enabled. For a quick college demo this skips CA verification.
  // For production, validate EMQX's CA certificate instead of setInsecure().
  secureClient.setInsecure();

  mqtt.setServer(MQTT_HOST, MQTT_PORT);
  mqtt.setCallback(mqttCallback);
  mqtt.setBufferSize(512);
  mqtt.setKeepAlive(30);
  mqtt.setSocketTimeout(10);

  Serial.println();
  Serial.println("========== SmartRoom / EMQX ==========");
  Serial.print("Client ID: ");
  Serial.println(clientId);
  Serial.print("MQTT host: ");
  Serial.println(MQTT_HOST);
  Serial.print("MQTT port: ");
  Serial.println(MQTT_PORT);
  Serial.print("Starting mode: ");
  Serial.println(MODE_NAMES[roomMode]);

  connectWiFi();
  connectMQTT();
}

// -------------------- MAIN LOOP ----------------------------------
void loop() {
  unsigned long now = millis();

  // Retry WiFi without blocking the entire program for too long.
  if (WiFi.status() != WL_CONNECTED && now - lastWifiAttempt >= 10000) {
    lastWifiAttempt = now;
    connectWiFi();
  }

  // Retry MQTT connection.
  if (WiFi.status() == WL_CONNECTED && !mqtt.connected() &&
      now - lastMqttAttempt >= 5000) {
    lastMqttAttempt = now;
    connectMQTT();
  }

  mqtt.loop();

  // Read all sensors.
  int smoke = readAveragedADC(PIN_MQ2);
  int ldr = readAveragedADC(PIN_LDR);
  int irRaw = digitalRead(PIN_IR);

  bool irDetected = IR_ACTIVE_LOW ? (irRaw == LOW) : (irRaw == HIGH);

  // SmartRoom rules:
  // NORMAL: smoke monitoring only
  // MEETING: smoke + IR monitoring
  // VACATION: smoke + IR; LDR only after 6:30 PM IST
  // LDR alerts when LIGHT IS PRESENT and value is above threshold.
  bool currentSmokeAlert = smoke > smokeThreshold;
  bool currentIRAlert = irMonitoringEnabled() && irDetected;
  bool currentLDRAlert = ldrMonitoringEnabled() && (ldr > ldrThreshold);

  // Publish alerts only on transition from inactive -> active,
  // avoiding an alert message every loop.
  if (mqtt.connected()) {
    if (currentSmokeAlert && !smokeAlert) {
      publishAlert("Smoke detected", "MQ-2", "critical", smoke);
    }
    if (currentIRAlert && !irAlert) {
      publishAlert("Intrusion detected", "IR", "critical", irRaw);
    }
    if (currentLDRAlert && !ldrAlert) {
      publishAlert("Light detected during vacation mode", "LDR", "warning", ldr);
    }
  }

  smokeAlert = currentSmokeAlert;
  irAlert = currentIRAlert;
  ldrAlert = currentLDRAlert;

  bool anyAlert = smokeAlert || irAlert || ldrAlert;
  digitalWrite(PIN_LED, anyAlert ? HIGH : LOW);

  // Publish current readings every 2 seconds.
  if (mqtt.connected() && now - lastSensorPublish >= 2000) {
    lastSensorPublish = now;

    JsonDocument doc;
    doc["smoke"] = smoke;
    doc["ir"] = irDetected ? 1 : 0;
    doc["irRaw"] = irRaw;
    doc["ldr"] = ldr;
    doc["led"] = anyAlert;
    doc["mode"] = MODE_NAMES[roomMode];

    doc["wifiConnected"] = (WiFi.status() == WL_CONNECTED);
    doc["mqttConnected"] = mqtt.connected();
    doc["irEnabled"] = irMonitoringEnabled();
    doc["ldrEnabled"] = ldrMonitoringEnabled();
    doc["ldrTimeWindowActive"] = ldrTimeWindowActive();

    doc["smokeThreshold"] = smokeThreshold;
    doc["ldrThreshold"] = ldrThreshold;
    doc["smokeAlert"] = smokeAlert;
    doc["irAlert"] = irAlert;
    doc["ldrAlert"] = ldrAlert;
    doc["rssi"] = WiFi.RSSI();
    doc["timestamp"] = (unsigned long)time(nullptr);
    doc["uptimeSeconds"] = now / 1000;

    char payload[512];
    serializeJson(doc, payload, sizeof(payload));

    bool sent = mqtt.publish(T_SENSORS, payload);
    Serial.println(sent ? "[MQTT] Sensor data published" : "[MQTT] Sensor publish failed");
    Serial.println(payload);
  }

  // Update LCD twice per second.
  if (now - lastLcdUpdate >= 500) {
    lastLcdUpdate = now;

    lcd.setCursor(0, 0);
    char line1[17];
    snprintf(line1, sizeof(line1), "%-8s S:%-5d", MODE_NAMES[roomMode], smoke);
    lcd.print(line1);

    lcd.setCursor(0, 1);
    char line2[17];

    if (smokeAlert) {
      snprintf(line2, sizeof(line2), "%-16s", "!! SMOKE ALERT");
    } else if (irAlert) {
      snprintf(line2, sizeof(line2), "%-16s", "!! INTRUSION");
    } else if (ldrAlert) {
      snprintf(line2, sizeof(line2), "%-16s", "!! LIGHT ALERT");
    } else {
      snprintf(line2, sizeof(line2), "%-4s %-11s",
               mqtt.connected() ? "MQTT" : "OFF", "Safe");
    }
    lcd.print(line2);
  }

  // A little delay keeps the loop from hammering the ADC continuously.
  delay(20);
}
