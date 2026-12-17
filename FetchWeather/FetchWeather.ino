#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <vector>
#include "../arduino_secrets.h"
#include "locations.h"

const char *API_BASE = "https://api.open-meteo.com/v1/forecast?latitude=";
const char *API_TAIL =
  "&daily=temperature_2m_max,temperature_2m_min"
  "&current=temperature_2m,weather_code,is_day,relative_humidity_2m"
  "&timezone=auto&forecast_days=1"
  "&wind_speed_unit=mph&temperature_unit=fahrenheit&precipitation_unit=inch";

 const unsigned long FETCH_INTERVAL_MS = 15UL * 60UL * 1000UL;  // 15 minutes
//const unsigned long FETCH_INTERVAL_MS = 30UL * 1000UL;  // 30 secs FOR TESTING
const unsigned long RETRY_INTERVAL_MS = 30UL * 1000UL;

constexpr int NANO_RX_PIN = 16;
constexpr int NANO_TX_PIN = 17;
constexpr uint32_t USB_BAUD = 115200;
constexpr uint32_t LINK_BAUD = 9600;
constexpr uint32_t LINE_GAP_MS = 60;

HardwareSerial NanoLink(2);


struct Location { 
  char  city[24];
  char  country[24];
  float lat;
  float lon;
};

struct Weather { 
  char    localTime[10];
  float   temperatureF;
  float   highF;
  float   lowF;
  uint8_t humidityPercent;
  bool    hasPrecipitation;
  bool    isDay;
  bool    valid;  // false until a fetch succeeds for this location
};

struct LocationData {
  Location loc;
  Weather  wx;
};

std::vector<LocationData> locations;

unsigned long lastAttempt = 0;
unsigned long nextInterval = 0;


// "2026-12-17T14:00" -> "2:00pm"
void formatTime(const char *iso, char *out, size_t outSize) {
  int hour24 = atoi(iso + 11);
  int minute = atoi(iso + 14);
  int hour12 = hour24 % 12;
  if (hour12 == 0) hour12 = 12;
  snprintf(out, outSize, "%d:%02d%s", hour12, minute, hour24 >= 12 ? "pm" : "am");
}


// parses one line formatted as "city,country,lat,lon"
bool parseLocationLine(char *line, Location &out) {
  char *city    = strtok(line, ",");
  char *country = strtok(NULL, ",");
  char *lat     = strtok(NULL, ",");
  char *lon     = strtok(NULL, ",");
  if (!lon) return false;  // line didn't have all 4 fields

  strlcpy(out.city, city, sizeof(out.city));
  strlcpy(out.country, country, sizeof(out.country));
  out.lat = atof(lat);
  out.lon = atof(lon);
  return true;
}

bool loadLocations() {
  locations.clear();

  const char *start = LOCATION_CSV;  // start of the current line
  while (*start) {
    const char *end = strchr(start, '\n');  // end of the current line
    if (!end) end = start + strlen(start);

    char buf[96];  // strtok edits the text, so work on a copy
    size_t len = end - start;
    if (len >= sizeof(buf)) len = sizeof(buf) - 1;
    memcpy(buf, start, len);
    buf[len] = '\0';

    LocationData d = {};
    if (parseLocationLine(buf, d.loc)) {
      locations.push_back(d);
    } else {
      Serial.printf("Skipping bad line: %.*s\n", (int)len, start);
    }

    start = *end ? end + 1 : end;  // move to the next line
  }

  Serial.printf("Loaded %u locations\n", (unsigned)locations.size());
  return !locations.empty();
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

//build API URL based on location coordinates
String buildUrl() {
  String lats, lons;
  char num[16];
  for (size_t i = 0; i < locations.size(); i++) {
    if (i > 0) {
      lats += ',';
      lons += ',';
    }
    snprintf(num, sizeof(num), "%.2f", locations[i].loc.lat);
    lats += num;
    snprintf(num, sizeof(num), "%.2f", locations[i].loc.lon);
    lons += num;
  }

  String url = API_BASE;
  url += lats;
  url += "&longitude=";
  url += lons;
  url += API_TAIL;
  return url;
}

bool parseEntry(JsonObject item, Weather &wx) {
  JsonObject cur = item["current"];
  if (cur.isNull()) return false;

  formatTime(cur["time"].as<const char *>(), wx.localTime, sizeof(wx.localTime));
  wx.temperatureF = cur["temperature_2m"] | 0.0f;
  wx.humidityPercent = cur["relative_humidity_2m"] | 0;
  wx.isDay = (cur["is_day"] | 1) != 0;
  wx.hasPrecipitation = (cur["weather_code"] | 0) >= 51;  // 51+ means drizzle/rain/snow/showers/thunderstorm

  wx.highF = item["daily"]["temperature_2m_max"][0] | wx.temperatureF;
  wx.lowF = item["daily"]["temperature_2m_min"][0] | wx.temperatureF;
  wx.valid = true;
  return true;
}

bool fetchWeather() {
  connectWiFi();
  if (WiFi.status() != WL_CONNECTED) return false;

  WiFiClientSecure client;
  client.setInsecure();  // skips cert validation, fine for public weather data

  HTTPClient http;
  http.setTimeout(10000);
  String url = buildUrl();
  if (!http.begin(client, url)) return false;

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

  // Multiple locations come back as an array, in the same order as the CSV
  JsonArray arr = doc.as<JsonArray>();
  for (size_t i = 0; i < locations.size(); i++) {
    locations[i].wx.valid = false;
    if (!parseEntry(arr[i], locations[i].wx)) {
      Serial.printf("No data for %s\n", locations[i].loc.city);
    }
  }
  return true;
}


// N,<count>
// L,<city>,<country>,<time>,<tempF>,<lowF>,<highF>,<precip 0/1>,<humidity>,<isDay 0/1>
// Only locations with valid data are sent; <count> is how many L lines follow.
void sendToNano() {
  size_t count = 0;
  for (const auto &d : locations) {
    if (d.wx.valid) count++;
  }

  NanoLink.printf("N,%u\n", (unsigned)count);
  Serial.printf("Sent to Nano: N,%u\n", (unsigned)count);
  delay(LINE_GAP_MS);

  char line[128];
  for (const auto &d : locations) {
    if (!d.wx.valid) continue;
    snprintf(line, sizeof(line), "L,%s,%s,%s,%.0f,%.0f,%.0f,%d,%u,%d",
             d.loc.city, d.loc.country, d.wx.localTime,
             d.wx.temperatureF, d.wx.lowF, d.wx.highF,
             d.wx.hasPrecipitation ? 1 : 0,
             d.wx.humidityPercent,
             d.wx.isDay ? 1 : 0);
    NanoLink.println(line);
    Serial.printf("Sent to Nano: %s\n", line);
    delay(LINE_GAP_MS);
  }
}


void setup() {
  Serial.begin(USB_BAUD);
  NanoLink.begin(LINK_BAUD, SERIAL_8N1, NANO_RX_PIN, NANO_TX_PIN);

  if (!loadLocations()) {
    Serial.println("No locations loaded; check locations.h");
  }
  connectWiFi();
}

void loop() {
  if (locations.empty()) {
    Serial.println("No locations loaded, nothing to fetch");
    delay(5000);
    return;
  }

  unsigned long now = millis();
  if (lastAttempt == 0 || now - lastAttempt >= nextInterval) {
    lastAttempt = now;
    if (fetchWeather()) {
      sendToNano();
      nextInterval = FETCH_INTERVAL_MS;
    } else {
      nextInterval = RETRY_INTERVAL_MS;  // retry soon instead of waiting a full cycle
    }
  }
  delay(100);
}