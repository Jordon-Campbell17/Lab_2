#include <WiFi.h>
#include <PubSubClient.h>
#include <FastLED.h>
#include <DHT.h>
#include <ArduinoJson.h>
#include <WiFiUdp.h>
#include <NTPClient.h>

// ==== NETWORK SETTINGS ====
const char* ssid = "MonaConnect";
const char* password = "";

const char* mqtt_server = "www.yanacreations.com";
const int mqtt_port = 1883;

const char* mqtt_pub_topic = "hydroponics/sensor";
const char* mqtt_sub_topic = "hydroponics/control";

// ==== DEVICE INFO ====
String student_id = "620162191";

// ==== PIN DEFINITIONS ====
#define DHTPIN 4
#define DHTTYPE DHT22

#define LED_PIN 13
#define NUM_LEDS 7

// ==== GLOBAL OBJECTS ====
WiFiClient espClient;
PubSubClient mqttClient(espClient);
WiFiUDP ntpUDP;
NTPClient timeClient(ntpUDP, "pool.ntp.org", 0, 1000);

DHT dht(DHTPIN, DHTTYPE);
CRGB leds[NUM_LEDS];

// ==== FORWARD DECLARATIONS ====
void setup_wifi();
void reconnect();
void callback(char* topic, byte* payload, unsigned int length);
double convert_Celsius_to_fahrenheit(double c);
double convert_fahrenheit_to_Celsius(double f);
double calcHeatIndex(double Temp, double Humid);
void vUpdate(void * pvParameters);

// ==== SETUP ====
void setup() {
  Serial.begin(115200);
  Serial.println("BOOTING...");

  dht.begin();

  // REQUIRED for ESP32 + WS2812
  delay(2000);

  FastLED.addLeds<WS2812B, LED_PIN, GRB>(leds, NUM_LEDS);
  FastLED.setBrightness(120);
  FastLED.clear();

  
  FastLED.show();

  Serial.println("LEDs initialized");

  setup_wifi();

  mqttClient.setServer(mqtt_server, mqtt_port);
  mqttClient.setCallback(callback);

  timeClient.begin();

  xTaskCreate(
    vUpdate,
    "SensorUpdate",
    4096,
    NULL,
    1,
    NULL
  );
}

// ==== LOOP ====
void loop() {
  if (!mqttClient.connected()) {
    reconnect();
  }
  mqttClient.loop();
  timeClient.update();
}

// ==== WIFI ====
void setup_wifi() {
  Serial.print("Connecting to WiFi: ");
  Serial.println(ssid);

  WiFi.begin(ssid, password);

  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
  }

  Serial.println("\nWiFi connected");
  Serial.print("IP address: ");
  Serial.println(WiFi.localIP());
}

// ==== MQTT RECONNECT ====
void reconnect() {
  while (!mqttClient.connected()) {
    Serial.print("Attempting MQTT connection...");
    if (mqttClient.connect("ESP32Client")) {
      Serial.println("connected");
      mqttClient.subscribe(mqtt_sub_topic);
    } else {
      Serial.print("failed, rc=");
      Serial.println(mqttClient.state());
      delay(2000);
    }
  }
}

// ==== MQTT CALLBACK (LED CONTROL) ====
void callback(char* topic, byte* payload, unsigned int length) {
  Serial.println("MQTT message received");

  char message[length + 1];
  memcpy(message, payload, length);
  message[length] = '\0';

  StaticJsonDocument<256> doc;
  if (deserializeJson(doc, message)) {
    Serial.println("JSON parse failed");
    return;
  }

  if (strcmp(doc["type"], "controls") != 0) return;

  int brightness = doc["brightness"] | 255;
  int ledsToLight = doc["leds"] | NUM_LEDS;
  int r = doc["color"]["r"] | 255;
  int g = doc["color"]["g"] | 255;
  int b = doc["color"]["b"] | 255;

  brightness = constrain(brightness, 0, 255);
  ledsToLight = constrain(ledsToLight, 0, NUM_LEDS);

  FastLED.setBrightness(brightness);

  for (int i = 0; i < NUM_LEDS; i++) {
    leds[i] = (i < ledsToLight) ? CRGB(r, g, b) : CRGB::Black;
  }

  FastLED.show();
}

// ==== TEMPERATURE UTILS ====
double convert_Celsius_to_fahrenheit(double c) {
  return (c * 9.0 / 5.0) + 32.0;
}

double convert_fahrenheit_to_Celsius(double f) {
  return (f - 32.0) * 5.0 / 9.0;
}

double calcHeatIndex(double Temp, double Humid) {
  double T = convert_Celsius_to_fahrenheit(Temp);
  double R = Humid;

  double HI = 0.5 * (T + 61.0 + ((T - 68.0) * 1.2) + (R * 0.094));

  if (HI >= 80.0) {
    HI = -42.379
         + 2.04901523 * T
         + 10.14333127 * R
         - 0.22475541 * T * R
         - 0.00683783 * T * T
         - 0.05481717 * R * R
         + 0.00122874 * T * T * R
         + 0.00085282 * T * R * R
         - 0.00000199 * T * T * R * R;
  }

  return convert_fahrenheit_to_Celsius(HI);
}

// ==== SENSOR TASK ====
void vUpdate(void * pvParameters) {
  const TickType_t xDelay = pdMS_TO_TICKS(2000);

  // Allow DHT22 to stabilize
  vTaskDelay(pdMS_TO_TICKS(3000));

  while (true) {
    float temperature = dht.readTemperature();
    float humidity = dht.readHumidity();

    Serial.println("---- SENSOR READ ----");

    if (isnan(temperature) || isnan(humidity)) {
      Serial.println("❌ DHT read failed");
    } else {
      Serial.print("Temperature: ");
      Serial.print(temperature);
      Serial.println(" °C");

      Serial.print("Humidity: ");
      Serial.print(humidity);
      Serial.println(" %");
    }

    double heatIndex = calcHeatIndex(temperature, humidity);

    StaticJsonDocument<256> doc;
    doc["id"] = student_id;
    doc["timestamp"] = timeClient.getEpochTime();
    doc["temperature"] = temperature;
    doc["humidity"] = humidity;
    doc["heatindex"] = heatIndex;

    char buffer[256];
    serializeJson(doc, buffer);

    Serial.print("MQTT JSON: ");
    Serial.println(buffer);

    if (mqttClient.connected()) {
      mqttClient.publish(mqtt_pub_topic, buffer);
    } else {
      Serial.println("⚠ MQTT not connected");
    }

    vTaskDelay(xDelay);
  }
}