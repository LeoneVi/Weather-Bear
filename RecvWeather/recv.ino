arduino::UART Esp32Link(D1, D0);  

constexpr uint32_t LINK_BAUD = 9600;   

struct LocationData {
  float temp;
  int snow;
  int rain;
};

LocationData yukon, amherst, singapore;

bool gotWeather = false;
uint32_t lastRequestAt = 0;
uint32_t lastBeatAt = 0;
uint32_t bytesSeen = 0;

void printLocation(const char *name, const LocationData &loc) {
  Serial.print(name);
  Serial.print(": ");
  Serial.print(loc.temp, 1);
  Serial.print("F snow=");
  Serial.print(loc.snow);
  Serial.print(" rain=");
  Serial.println(loc.rain);
}

// Expects: W,yTemp,ySnow,yRain,aTemp,aSnow,aRain,sTemp,sSnow,sRain
bool parseWeather(const char *message) {
  char copy[96];
  strncpy(copy, message, sizeof(copy) - 1);
  copy[sizeof(copy) - 1] = '\0';

  char *tok = strtok(copy, ",");  // "W"
  if (!tok || strcmp(tok, "W") != 0) return false;

  LocationData parsed[3];
  for (int i = 0; i < 3; i++) {
    tok = strtok(nullptr, ",");  if (!tok) return false;
    parsed[i].temp = atof(tok);
    tok = strtok(nullptr, ",");  if (!tok) return false;
    parsed[i].snow = atoi(tok);
    tok = strtok(nullptr, ",");  if (!tok) return false;
    parsed[i].rain = atoi(tok);
  }

  yukon = parsed[0];
  amherst = parsed[1];
  singapore = parsed[2];
  return true;
}

void setup() {
  Serial.begin(115200);
  uint32_t t = millis();
  while (!Serial && millis() - t < 3000) {}

  Esp32Link.begin(LINK_BAUD);
  Serial.println("Nano ready, waiting for ESP32...");
}

void loop() {
  if (Esp32Link.available()) {
    String line = "";
    uint32_t start = millis();
    while (millis() - start < 200) {           // read one line, 200 ms cap
      if (Esp32Link.available()) {
        char c = Esp32Link.read();
        ++bytesSeen;
        if (c == '\n') break;
        if (c != '\r') line += c;
      }
    }
    if (line.length() == 0) return;

    if (line.startsWith("W,")) {
      if (parseWeather(line.c_str())) {
        gotWeather = true;
        printLocation("Yukon    ", yukon);
        printLocation("Amherst  ", amherst);
        printLocation("Singapore", singapore);
      } else {
        Serial.println("Weather parse failed");
      }
    }
  }
}