#include <Adafruit_GFX.h>
#include <Adafruit_TFTLCD_NanoOnly.h>
#include <vector>
#include "BearAssets.h"

// Adafruit 3.5-inch HX8357D TFT control pins. The 8-bit data bus remains on
// Nano pins D2-D9, leaving D0/D1 free for the ESP32 serial connection.
#define LCD_CS A3
#define LCD_CD A2
#define LCD_WR A1
#define LCD_RD A0
#define LCD_RESET 0

#define BLACK 0x0000
#define BLUE 0x001F
#define RED 0xF800
#define GREEN 0x07E0
#define CYAN 0x07FF
#define MAGENTA 0xF81F
#define YELLOW 0xFFE0
#define WHITE 0xFFFF

constexpr uint32_t USB_BAUD = 115200;
constexpr uint32_t LINK_BAUD = 9600;
constexpr uint32_t LINK_TIMEOUT_MS = 3000;
constexpr int16_t BANNER_HEIGHT = 54;
constexpr uint8_t NEXT_BUTTON_PIN = 10;
constexpr uint8_t PREVIOUS_BUTTON_PIN = 11;
constexpr uint32_t BUTTON_DEBOUNCE_MS = 40;
constexpr uint32_t RENDER_SETTLE_MS = 150;

bool redrawPending = false;
uint32_t lastSelectionChangeAt = 0;

Adafruit_TFTLCD tft(LCD_CS, LCD_CD, LCD_WR, LCD_RD, LCD_RESET);

// The installed Nano 33 BLE core maps its built-in Serial1 object opposite to
// the board labels. Bind the UART explicitly to the user's D1/TX and D0/RX
// wiring instead.
arduino::UART Esp32Link(D1, D0);

char receiveBuffer[128];
size_t receiveLength = 0;
char lastMessage[64] = "No response yet";
uint32_t packetsReceived = 0;
uint32_t lastResponseAt = 0;

enum class WeatherOutfit : uint8_t {
  Normal,
  Cold,
  Hot,
  Rain,
};

struct WeatherSnapshot {
  char city[24];
  char country[24];
  char localTime[10];
  float temperatureF;
  float highF;
  float lowF;
  bool hasPrecipitation;
  uint8_t humidityPercent;
  bool isDay;
};

std::vector<WeatherSnapshot> weatherLocations;
size_t selectedLocationIndex = 0;

// Batch tracking: the ESP32 sends "N,<count>" and then that many "L," lines.
int expectedCount = 0;
int receivedCount = 0;

struct DebouncedButton {
  uint8_t pin;
  bool lastReading;
  bool stableReading;
  uint32_t lastChangedAt;
};

DebouncedButton nextButton = {NEXT_BUTTON_PIN, HIGH, HIGH, 0};
DebouncedButton previousButton = {PREVIOUS_BUTTON_PIN, HIGH, HIGH, 0};

void drawBearAsset(const BearAsset &asset, int16_t x, int16_t y,
                   uint8_t scale = 2) {
  for (uint16_t index = 0; index < asset.runCount; ++index) {
    const BearAssetRun &run = asset.runs[index];
    tft.fillRect(x + run.x * scale, y + run.y * scale,
                 run.length * scale, scale, run.color);
  }
}

WeatherOutfit chooseOutfit(const WeatherSnapshot &weather) {
  if (weather.hasPrecipitation) {
    return WeatherOutfit::Rain;
  }
  if (weather.temperatureF >= 70.0f) {
    return WeatherOutfit::Hot;
  }
  if (weather.temperatureF <= 32.0f) {
    return WeatherOutfit::Cold;
  }
  return WeatherOutfit::Normal;
}

const char *outfitName(WeatherOutfit outfit) {
  switch (outfit) {
    case WeatherOutfit::Cold:
      return "Cold";
    case WeatherOutfit::Hot:
      return "Hot";
    case WeatherOutfit::Rain:
      return "Rain";
    default:
      return "Normal";
  }
}

void drawBear(const WeatherSnapshot &weather) {
  constexpr int16_t BEAR_X = 6;
  constexpr int16_t BEAR_Y = 72;
  constexpr uint8_t BEAR_SCALE = 2;
  const WeatherOutfit outfit = chooseOutfit(weather);

  drawBearAsset(BearAssets::BearBody, BEAR_X, BEAR_Y, BEAR_SCALE);
  switch (outfit) {
    case WeatherOutfit::Cold:
      drawBearAsset(BearAssets::ColdOutfit, BEAR_X, BEAR_Y, BEAR_SCALE);
      break;
    case WeatherOutfit::Hot:
      drawBearAsset(BearAssets::HotOutfit, BEAR_X, BEAR_Y, BEAR_SCALE);
      break;
    case WeatherOutfit::Rain:
      drawBearAsset(BearAssets::RainOutfit, BEAR_X, BEAR_Y, BEAR_SCALE);
      break;
    case WeatherOutfit::Normal:
      break;
  }

  // The hot outfit already contains sunglasses, so a separate eye layer
  // would show through them. Other outfits use time of day for eye state.
  if (outfit != WeatherOutfit::Hot) {
    drawBearAsset(weather.isDay ? BearAssets::EyesOpen
                                : BearAssets::EyesClosed,
                  BEAR_X, BEAR_Y, BEAR_SCALE);
  }
}

void drawBanner(const WeatherSnapshot &weather) {
  constexpr uint16_t BANNER = 0x19CE;
  tft.fillRect(0, 0, tft.width(), BANNER_HEIGHT, BANNER);
  tft.drawFastHLine(0, BANNER_HEIGHT - 1, tft.width(), WHITE);

  tft.setTextColor(WHITE);
  tft.setTextSize(2);
  tft.setCursor(10, 18);
  tft.print(weather.city);
  tft.print(", ");
  tft.print(weather.country);

  const int16_t timeWidth = static_cast<int16_t>(strlen(weather.localTime) * 12);
  tft.setCursor(tft.width() - timeWidth - 10, 18);
  tft.print(weather.localTime);
}

void drawWeatherPanel(const WeatherSnapshot &weather) {
  constexpr int16_t PANEL_X = 196;
  constexpr int16_t PANEL_Y = 66;
  constexpr int16_t PANEL_W = 276;
  constexpr int16_t PANEL_H = 244;
  constexpr int16_t LABEL_X = PANEL_X + 14;
  constexpr int16_t VALUE_X = PANEL_X + 150;
  constexpr uint16_t PANEL_BACKGROUND = 0xEF5D;
  constexpr uint16_t PANEL_BORDER = 0x19CE;
  const WeatherOutfit outfit = chooseOutfit(weather);

  tft.fillRoundRect(PANEL_X, PANEL_Y, PANEL_W, PANEL_H, 10, PANEL_BACKGROUND);
  tft.drawRoundRect(PANEL_X, PANEL_Y, PANEL_W, PANEL_H, 10, PANEL_BORDER);
  tft.setTextColor(PANEL_BORDER);
  tft.setTextSize(2);
  tft.setCursor(PANEL_X + 42, PANEL_Y + 12);
  tft.print("CURRENT WEATHER");
  tft.drawFastHLine(PANEL_X + 10, PANEL_Y + 35, PANEL_W - 20, PANEL_BORDER);

  tft.setTextColor(BLACK);
  tft.setCursor(LABEL_X, 111);
  tft.print("Temp");
  tft.setCursor(VALUE_X, 111);
  tft.print(weather.temperatureF, 1);
  tft.print(" F");

  tft.setCursor(LABEL_X, 142);
  tft.print("High/Low");
  tft.setCursor(VALUE_X, 142);
  tft.print(weather.highF, 0);
  tft.print("/");
  tft.print(weather.lowF, 0);
  tft.print(" F");

  tft.setCursor(LABEL_X, 173);
  tft.print("Precip");
  tft.setCursor(VALUE_X, 173);
  tft.print(weather.hasPrecipitation ? "Yes" : "No");

  tft.setCursor(LABEL_X, 204);
  tft.print("Humidity");
  tft.setCursor(VALUE_X, 204);
  tft.print(weather.humidityPercent);
  tft.print("%");

  tft.setCursor(LABEL_X, 235);
  tft.print("Daylight");
  tft.setCursor(VALUE_X, 235);
  tft.print(weather.isDay ? "Day" : "Night");

  tft.setCursor(LABEL_X, 266);
  tft.print("Outfit");
  tft.setCursor(VALUE_X, 266);
  tft.print(outfitName(outfit));
}

void drawWeatherScreen(const WeatherSnapshot &weather) {
  constexpr uint16_t SKY = 0x867D;
  constexpr uint16_t GRASS = 0x6D67;

  tft.fillScreen(SKY);
  tft.fillRect(0, 282, tft.width(), tft.height() - 282, GRASS);
  drawBanner(weather);
  drawWeatherPanel(weather);
  drawBear(weather);
}

// Shown at startup until the first full batch arrives from the ESP32.
void drawWaitingScreen() {
  tft.fillScreen(BLACK);
  tft.setTextColor(WHITE);
  tft.setTextSize(2);
  tft.setCursor(10, 140);
  tft.print("Waiting for ESP32...");
}

void changeLocation(int8_t direction) {
  if (weatherLocations.empty()) return;  // nothing to show yet
  const size_t count = weatherLocations.size();
  if (direction > 0) {
    selectedLocationIndex = (selectedLocationIndex + 1) % count;
  } 
  else if (selectedLocationIndex == 0) {
    selectedLocationIndex = count - 1;
  } 
  else {
    --selectedLocationIndex;
  }

  Serial.print("Selected location: ");
  Serial.println(weatherLocations[selectedLocationIndex].city);
  
  // buffer between button presses
  redrawPending = true;
  lastSelectionChangeAt = millis();
}

void updateButton(DebouncedButton &button, int8_t direction) {
  const bool reading = digitalRead(button.pin);
  const uint32_t now = millis();

  if (reading != button.lastReading) {
    button.lastReading = reading;
    button.lastChangedAt = now;
  }

  if (static_cast<uint32_t>(now - button.lastChangedAt) <
      BUTTON_DEBOUNCE_MS || reading == button.stableReading) {
    return;
  }

  button.stableReading = reading;
  if (button.stableReading == LOW) {
    changeLocation(direction);
  }
}

void checkLocationButtons() {
  updateButton(nextButton, 1);
  updateButton(previousButton, -1);
}

void serviceDisplay() {
  if (!redrawPending) return;
  if (static_cast<uint32_t>(millis() - lastSelectionChangeAt) < RENDER_SETTLE_MS) return;

  redrawPending = false;
  drawWeatherScreen(weatherLocations[selectedLocationIndex]);  // or showWeather(...) if you keep the split
}

// NOTE: cities are matched by name, so two locations with the same city name will collide
void storeWeather(const WeatherSnapshot &incoming) {
  for (WeatherSnapshot &existing : weatherLocations) {
    if (strcmp(existing.city, incoming.city) == 0) {
      existing = incoming;
      return;
    }
  }
  weatherLocations.push_back(incoming);
}

// "N,<count>" -> a new batch is starting
void handleCountLine(char *line) {
  strtok(line, ",");  // skip the "N"
  const char *count = strtok(NULL, ",");
  if (!count) return;

  expectedCount = atoi(count);
  receivedCount = 0;
}

// "L,<city>,<country>,<time>,<tempF>,<lowF>,<highF>,<precip 0/1>,<humidity>,<isDay 0/1>"
void handleLocationLine(char *line) {
  strtok(line, ",");  // skip the "L"
  const char *city     = strtok(NULL, ",");
  const char *country  = strtok(NULL, ",");
  const char *time     = strtok(NULL, ",");
  const char *temp     = strtok(NULL, ",");
  const char *low      = strtok(NULL, ",");
  const char *high     = strtok(NULL, ",");
  const char *precip   = strtok(NULL, ",");
  const char *humidity = strtok(NULL, ",");
  const char *isDay    = strtok(NULL, ",");

  WeatherSnapshot w = {};  // zeroed, so the strncpy below always ends in '\0'
  strncpy(w.city, city, sizeof(w.city) - 1);
  strncpy(w.country, country, sizeof(w.country) - 1);
  strncpy(w.localTime, time, sizeof(w.localTime) - 1);
  w.temperatureF = atof(temp);
  w.lowF = atof(low);
  w.highF = atof(high);
  w.hasPrecipitation = atoi(precip) == 1;
  w.humidityPercent = atoi(humidity);
  w.isDay = atoi(isDay) == 1;

  storeWeather(w);

  ++receivedCount;
  if (receivedCount == expectedCount) {
    redrawPending = false;
    drawWeatherScreen(weatherLocations[selectedLocationIndex]);
  }
}

void processMessage(char *message) {
  Serial.print("ESP32 -> Nano: ");
  Serial.println(message);
  lastResponseAt = millis();
  
  if (message[0] == 'N') {
    handleCountLine(message);
  } else if (message[0] == 'L') {
    handleLocationLine(message);
  }
}

void readEsp32() {
  while (Esp32Link.available()) {
    const char incoming = static_cast<char>(Esp32Link.read());

    if (incoming == '\n') {
      receiveBuffer[receiveLength] = '\0';
      if (receiveLength > 0) {
        processMessage(receiveBuffer);
      }
      receiveLength = 0;
    } else if (incoming != '\r' && receiveLength < sizeof(receiveBuffer) - 1) {
      receiveBuffer[receiveLength++] = incoming;
    }
  }
}

void setup() {
  Serial.begin(USB_BAUD);
  Esp32Link.begin(LINK_BAUD); // Nano D1/TX and D0/RX
  pinMode(NEXT_BUTTON_PIN, INPUT_PULLUP);
  pinMode(PREVIOUS_BUTTON_PIN, INPUT_PULLUP);

  tft.begin(0x8357);
  tft.setRotation(1);
  drawWaitingScreen();

  Esp32Link.println("NANO_READY");
}

void loop() {
  readEsp32();
  checkLocationButtons();
  serviceDisplay();
}
