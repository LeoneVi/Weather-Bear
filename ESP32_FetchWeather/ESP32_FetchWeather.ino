#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <cmath>
#include "../arduino_secrets.h"

const char* API_URL =
  "https://api.open-meteo.com/v1/forecast?latitude=60.72,42.38,1.28"
  "&longitude=-135.06,-72.52,103.85"
  "&current=temperature_2m,weather_code"
  "&timezone=America%2FNew_York&forecast_days=1"
  "&wind_speed_unit=mph&temperature_unit=fahrenheit&precipitation_unit=inch";

//const unsigned long FETCH_INTERVAL_MS = 15UL * 60UL * 1000UL;  // 15 minutes
const unsigned long FETCH_INTERVAL_MS = 30UL * 1000UL;  // 15 secs?


// UART to Nano: ESP32 GPIO17 (TX2) -> Nano RX (D0), ESP32 GPIO16 (RX2) <- Nano TX (D1)
constexpr int NANO_RX_PIN = 16; 
constexpr int NANO_TX_PIN = 17; 
constexpr uint32_t USB_BAUD = 115200;
constexpr uint32_t LINK_BAUD = 9600;

HardwareSerial NanoLink(2);

// ---------- DATA ----------
struct LocationData {
  float temp;
  bool  snow;
  bool  rain;
};

LocationData yukon, amherst, singapore;

unsigned long lastFetch = 0;
bool firstRun = true;

// ---------- HELPERS ----------
void classifyWeather(int code, bool &snow, bool &rain) {
  snow = (code >= 71 && code <= 86) || (code >= 80 && code <= 82);
  rain = (code >= 53 && code <= 67) || (code >= 95 && code <= 99);
}

void connectWiFi() {
  if (WiFi.status() == WL_CONNECTED) return;

  Serial.printf("Connecting to %s", WIFI_SSID);
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);

  unsigned long start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < 20000) {
    delay(500);
    Serial.print(".");
  }
  if (WiFi.status() == WL_CONNECTED) {
    Serial.printf("\nConnected, IP: %s\n", WiFi.localIP().toString().c_str());
  } else {
    Serial.println("\nWiFi connect failed, will retry next cycle.");
  }
}

bool fetchWeather() {
  connectWiFi();
  if (WiFi.status() != WL_CONNECTED) return false;

  WiFiClientSecure client;
  client.setInsecure();  // skips cert validation; fine for public weather data

  HTTPClient http;
  http.setTimeout(10000);
  if (!http.begin(client, API_URL)) return false;

  int httpCode = http.GET();
  if (httpCode != HTTP_CODE_OK) {
    Serial.printf("HTTP error: %d\n", httpCode);
    http.end();
    return false;
  }

  String payload = http.getString();
  http.end();

  JsonDocument doc;
  DeserializationError err = deserializeJson(doc, payload);
  if (err) {
    Serial.printf("JSON parse error: %s\n", err.c_str());
    return false;
  }

  // Multi-location requests return an array, in the same order as the coordinates
  JsonArray arr = doc.as<JsonArray>();
  if (arr.size() < 3) {
    Serial.println("Unexpected response size");
    return false;
  }

  LocationData* locs[3] = { &yukon, &amherst, &singapore };
  for (int i = 0; i < 3; i++) {
    JsonObject cur = arr[i]["current"];
    locs[i]->temp = cur["temperature_2m"] | 0.0f;
    int code = cur["weather_code"] | 0;
    classifyWeather(code, locs[i]->snow, locs[i]->rain);
  }
  return true;
}

void sendToNano() {
  // Format: W,yukonTemp,yukonSnow,yukonRain,amherstTemp,amherstSnow,amherstRain,sgTemp,sgSnow,sgRain
  char line[128];
  snprintf(line, sizeof(line), "W,%0f,%d,%d,%.0f,%d,%d,%.0f,%d,%d",
           yukon.temp,     yukon.snow,     yukon.rain,
           amherst.temp,   amherst.snow,   amherst.rain,
           singapore.temp, singapore.snow, singapore.rain);

  NanoLink.println(line);
  Serial.printf("Sent to Nano: %s\n", line);
}

// ---------- MAIN ----------
void setup() {
  Serial.begin(USB_BAUD);
  NanoLink.begin(LINK_BAUD, SERIAL_8N1, NANO_RX_PIN, NANO_TX_PIN);
  connectWiFi();
}

void loop() {
  unsigned long now = millis();

  if (firstRun || now - lastFetch >= FETCH_INTERVAL_MS) {
    if (fetchWeather()) {
      sendToNano();
      lastFetch = now;
      firstRun = false;
    } else {
      // retry in 30 seconds instead of waiting a full 15 minutes
      lastFetch = now - FETCH_INTERVAL_MS + 30000UL;
      firstRun = false;
    }
  }
  delay(100);
}