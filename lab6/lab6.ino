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
String student_id = "620162191";  // Your student ID

// ==== PIN DEFINITIONS ====
#define DHTPIN 4
#define DHTTYPE DHT22  // Use DHT22 here

#define LED_PIN 13
#define NUM_LEDS 7

// ==== GLOBAL OBJECTS ====
WiFiClient espClient;
PubSubClient mqttClient(espClient);
WiFiUDP ntpUDP;
NTPClient timeClient(ntpUDP, "pool.ntp.org", 0, 1000);

DHT dht(DHTPIN, DHTTYPE);
CRGB leds[NUM_LEDS];

// Forward declarations
void setup_wifi();
void reconnect();
void callback(char* topic, byte* payload, unsigned int length);
double convert_Celsius_to_fahrenheit(double c);
double convert_fahrenheit_to_Celsius(double f);
double calcHeatIndex(double Temp, double Humid);
void vUpdate(void * pvParameters);

void setup() {
  Serial.begin(115200);

  dht.begin();  // Start DHT22 sensor

  FastLED.addLeds<WS2812, LED_PIN, GRB>(leds, NUM_LEDS);
  FastLED.clear();
  FastLED.show();
  delay(10);

  setup_wifi();

  mqttClient.setServer(mqtt_server, mqtt_port);
  mqttClient.setCallback(callback);

  timeClient.begin();

  // Create FreeRTOS task for sensor updates
  xTaskCreate(
    vUpdate,
    "SensorUpdate",
    4096,
    NULL,
    1,
    NULL
  );
}

void loop() {
  if (!mqttClient.connected()) {
    reconnect();
  }
  mqttClient.loop();
  timeClient.update();
}

void setup_wifi() {
  delay(10);
  Serial.println();
  Serial.print("Connecting to WiFi: ");
  Serial.println(ssid);

  WiFi.begin(ssid, password);

  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
  }

  Serial.println("\nWiFi connected!");
  Serial.print("IP address: ");
  Serial.println(WiFi.localIP());
}

void reconnect() {
  while (!mqttClient.connected()) {
    Serial.print("Attempting MQTT connection...");
    if (mqttClient.connect("ESP32Client")) {
      Serial.println("connected");
      mqttClient.subscribe(mqtt_sub_topic);
    } else {
      Serial.print("failed, rc=");
      Serial.print(mqttClient.state());
      Serial.println(" try again in 2 seconds");
      delay(2000);
    }
  }
}

void callback(char* topic, byte* payload, unsigned int length) {
  Serial.printf("\nMessage received on topic: %s\n", topic);

  char* received = new char[length + 1]{0};
  for (unsigned int i = 0; i < length; i++) {
    received[i] = (char)payload[i];
  }
  Serial.printf("Payload: %s\n", received);

  StaticJsonDocument<256> doc;
  DeserializationError error = deserializeJson(doc, received);
  delete[] received;

  if (error) {
    Serial.print("JSON parse failed: ");
    Serial.println(error.c_str());
    return;
  }

  const char* type = doc["type"];
  if (!type || strcmp(type, "controls") != 0) {
    Serial.println("Message is not of type 'controls'. Ignoring.");
    return;
  }

  int brightness = doc["brightness"] | 255;
  int ledsToLight = doc["leds"] | NUM_LEDS;
  int r = doc["color"]["r"] | 255;
  int g = doc["color"]["g"] | 255;
  int b = doc["color"]["b"] | 255;

  brightness = constrain(brightness, 0, 255);
  ledsToLight = constrain(ledsToLight, 0, NUM_LEDS);
  r = constrain(r, 0, 255);
  g = constrain(g, 0, 255);
  b = constrain(b, 0, 255);

  Serial.printf("Control command - brightness: %d, leds: %d, color: (%d,%d,%d)\n",
                brightness, ledsToLight, r, g, b);

  FastLED.setBrightness(brightness);

  for (int i = 0; i < NUM_LEDS; i++) {
    if (i < ledsToLight) {
      leds[i] = CRGB(r, g, b);
    } else {
      leds[i] = CRGB::Black;
    }
  }
  FastLED.show();
}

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

void vUpdate(void * pvParameters) {
  const TickType_t xDelay = pdMS_TO_TICKS(1000);

  while (true) {
    float temperature = dht.readTemperature();
    float humidity = dht.readHumidity();

    if (isnan(temperature) || isnan(humidity)) {
      Serial.println("Failed to read from DHT sensor!");
      temperature = 0.0;
      humidity = 0.0;
    }

    double heatIndex = calcHeatIndex(temperature, humidity);
    unsigned long epochTime = timeClient.getEpochTime();

    StaticJsonDocument<256> doc;
    doc["id"] = student_id;
    doc["timestamp"] = epochTime;
    doc["temperature"] = temperature;
    doc["humidity"] = humidity;
    doc["heatindex"] = heatIndex;

    char jsonBuffer[256];
    serializeJson(doc, jsonBuffer);

    Serial.println(jsonBuffer);

    if (mqttClient.connected()) {
      mqttClient.publish(mqtt_pub_topic, jsonBuffer);
    } else {
      Serial.println("MQTT not connected - cannot publish sensor data");
    }

    vTaskDelay(xDelay);
  }
}