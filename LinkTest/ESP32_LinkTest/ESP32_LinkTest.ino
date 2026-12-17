#include <ArduinoJson.h>
#include <HardwareSerial.h>
#include <HTTPClient.h>
#include <WiFi.h>
#include "../../arduino_secrets.h"

constexpr int NANO_RX_PIN = 16; // ESP32 receives from Nano D1/TX
constexpr int NANO_TX_PIN = 17; // ESP32 transmits to Nano D0/RX
constexpr uint32_t USB_BAUD = 115200;
constexpr uint32_t LINK_BAUD = 9600;
constexpr uint32_t PING_INTERVAL_MS = 1000;
constexpr size_t LOCATION_COUNT = 3;

// One Open-Meteo request returns current conditions for all three coordinates.
// City and country are fixed metadata because the forecast endpoint returns
// coordinates and weather data, but not place names.
constexpr char WEATHER_API_URL[] =
    "https://api.open-meteo.com/v1/forecast"
    "?latitude=42.3736,-23.5480,78.2167"
    "&longitude=-72.5208,-46.6360,15.6333"
    "&current=temperature_2m,relative_humidity_2m,precipitation,is_day"
    "&temperature_unit=fahrenheit"
    "&precipitation_unit=inch"
    "&timezone=auto"
    "&forecast_days=1";

struct Location {
  const char *city;
  const char *country;
};

struct WeatherReading {
  const char *city;
  const char *country;
  char time[24];
  float precipitationInches;
  uint8_t humidityPercent;
  float temperatureFahrenheit;
  bool isDay;
};

constexpr Location LOCATIONS[LOCATION_COUNT] = {
    {"Amherst", "United States"},
    {"Sao Paulo", "Brazil"},
    {"Longyearbyen", "Svalbard"},
};

HardwareSerial NanoLink(2);

WeatherReading weatherReadings[LOCATION_COUNT];
char receiveBuffer[64];
size_t receiveLength = 0;
uint32_t pingsReceived = 0;
uint32_t pongsReceived = 0;
uint32_t pingSequence = 0;
uint32_t lastPingAt = 0;
wl_status_t lastWiFiStatus = WL_NO_SHIELD;
bool weatherRequestedForConnection = false;

bool parseWeatherResponse(Stream &response) {
  JsonDocument document;
  const DeserializationError error = deserializeJson(document, response);
  if (error) {
    Serial.print("Weather JSON error: ");
    Serial.println(error.c_str());
    return false;
  }

  const JsonArray locations = document.as<JsonArray>();
  if (locations.size() != LOCATION_COUNT) {
    Serial.print("Weather location count mismatch: ");
    Serial.println(locations.size());
    return false;
  }

  for (size_t i = 0; i < LOCATION_COUNT; ++i) {
    const JsonObject current = locations[i]["current"];
    const char *time = current["time"] | "";
    if (time[0] == '\0' || current["temperature_2m"].isNull() ||
        current["relative_humidity_2m"].isNull() ||
        current["precipitation"].isNull() || current["is_day"].isNull()) {
      Serial.print("Weather response is missing fields for location ");
      Serial.println(i);
      return false;
    }

    WeatherReading &reading = weatherReadings[i];
    reading.city = LOCATIONS[i].city;
    reading.country = LOCATIONS[i].country;
    strncpy(reading.time, time, sizeof(reading.time) - 1);
    reading.time[sizeof(reading.time) - 1] = '\0';
    reading.precipitationInches = current["precipitation"].as<float>();
    reading.humidityPercent = current["relative_humidity_2m"].as<uint8_t>();
    reading.temperatureFahrenheit = current["temperature_2m"].as<float>();
    reading.isDay = current["is_day"].as<uint8_t>() == 1;
  }

  return true;
}

void printWeatherReadings() {
  for (const WeatherReading &reading : weatherReadings) {
    Serial.print("Weather for ");
    Serial.print(reading.city);
    Serial.print(", ");
    Serial.println(reading.country);
    Serial.print("  Time: ");
    Serial.println(reading.time);
    Serial.print("  Temperature (F): ");
    Serial.println(reading.temperatureFahrenheit, 1);
    Serial.print("  Humidity (%): ");
    Serial.println(reading.humidityPercent);
    Serial.print("  Precipitation (in): ");
    Serial.println(reading.precipitationInches, 3);
    Serial.print("  Is day: ");
    Serial.println(reading.isDay ? "yes" : "no");
  }
}

void requestWeather() {
  HTTPClient http;
  http.useBuiltinCACertBundle();
  http.setConnectTimeout(10000);
  http.setTimeout(10000);

  if (!http.begin(WEATHER_API_URL)) {
    Serial.println("Unable to start Open-Meteo request");
    return;
  }

  Serial.println("Requesting Open-Meteo weather for all three locations");
  const int statusCode = http.GET();
  if (statusCode != HTTP_CODE_OK) {
    Serial.print("Open-Meteo HTTP status: ");
    Serial.println(statusCode);
    http.end();
    return;
  }

  if (parseWeatherResponse(http.getStream())) {
    printWeatherReadings();
  }

  http.end();
}

void replyToNano(const char *message) {
  Serial.print("Nano -> ESP32: ");
  Serial.println(message);

  if (strncmp(message, "NANO_PING:", 10) == 0) {
    ++pingsReceived;
    NanoLink.print("ESP32_PONG:");
    NanoLink.println(message + 10);
    Serial.print("ESP32 -> Nano: ESP32_PONG:");
    Serial.println(message + 10);
  } else if (strncmp(message, "NANO_PONG:", 10) == 0) {
    ++pongsReceived;
    Serial.print("Two-way ping confirmed: ");
    Serial.println(message);
  }
}

void sendPing() {
  if (static_cast<uint32_t>(millis() - lastPingAt) < PING_INTERVAL_MS) {
    return;
  }

  lastPingAt = millis();
  ++pingSequence;
  NanoLink.print("ESP32_PING:");
  NanoLink.println(pingSequence);
  Serial.print("ESP32 -> Nano: ESP32_PING:");
  Serial.println(pingSequence);
}

void reportWiFiStatus() {
  const wl_status_t currentStatus = WiFi.status();
  if (currentStatus == lastWiFiStatus) {
    return;
  }

  lastWiFiStatus = currentStatus;
  if (currentStatus == WL_CONNECTED) {
    Serial.println("Hotspot connected");
  } else {
    Serial.print("Hotspot status: ");
    Serial.println(static_cast<int>(currentStatus));
  }
}

void requestWeatherAfterHotspotConnects() {
  if (WiFi.status() == WL_CONNECTED) {
    if (!weatherRequestedForConnection) {
      weatherRequestedForConnection = true;
      requestWeather();
    }
  } else {
    weatherRequestedForConnection = false;
  }
}

void setup() {
  Serial.begin(USB_BAUD);
  NanoLink.begin(LINK_BAUD, SERIAL_8N1, NANO_RX_PIN, NANO_TX_PIN);

  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  Serial.println("ESP32 ping and hotspot test ready");
}

void loop() {
  while (NanoLink.available()) {
    const char incoming = static_cast<char>(NanoLink.read());

    if (incoming == '\n') {
      receiveBuffer[receiveLength] = '\0';
      if (receiveLength > 0) {
        replyToNano(receiveBuffer);
      }
      receiveLength = 0;
    } else if (incoming != '\r' && receiveLength < sizeof(receiveBuffer) - 1) {
      receiveBuffer[receiveLength++] = incoming;
    }
  }

  sendPing();
  reportWiFiStatus();
  requestWeatherAfterHotspotConnects();
}
