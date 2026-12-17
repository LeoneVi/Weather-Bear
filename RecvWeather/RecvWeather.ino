// Testing info fetched by esp32
// Wiring: ESP32 GPIO17 (TX2) -> Nano D0 (RX), ESP32 GPIO16 (RX2) <- Nano D1 (TX), shared GND.

constexpr uint32_t USB_BAUD = 115200;
constexpr uint32_t LINK_BAUD = 9600;

arduino::UART Esp32Link(D1, D0);

int expectedCount = 0;  // from the "N,<count>" line
int receivedCount = 0;  // how many "L," lines have arrived since then

void setup() {
  Serial.begin(USB_BAUD);
  Esp32Link.begin(LINK_BAUD);
  Serial.println("Waiting for data from ESP32...");
}

// "N,<count>"  -> a new batch is starting
void handleCountLine(char *line) {
  strtok(line, ",");                      // skip the "N"
  expectedCount = atoi(strtok(NULL, ","));
  receivedCount = 0;
  Serial.print("--- New batch, expecting ");
  Serial.print(expectedCount);
  Serial.println(" locations ---");
}

// "L,<city>,<country>,<time>,<tempF>,<lowF>,<highF>,<precip 0/1>,<humidity>,<isDay 0/1>"
void handleLocationLine(char *line) {
  strtok(line, ",");                      // skip the "L"
  char *city     = strtok(NULL, ",");
  char *country  = strtok(NULL, ",");
  char *time     = strtok(NULL, ",");
  int temp       = atoi(strtok(NULL, ","));
  int low        = atoi(strtok(NULL, ","));
  int high       = atoi(strtok(NULL, ","));
  bool precip    = atoi(strtok(NULL, ",")) == 1;
  int humidity   = atoi(strtok(NULL, ","));
  bool isDay     = atoi(strtok(NULL, ",")) == 1;

  Serial.print("City:        "); Serial.println(city);
  Serial.print("Country:     "); Serial.println(country);
  Serial.print("Local time:  "); Serial.println(time);
  Serial.print("Temp (F):    "); Serial.println(temp);
  Serial.print("Low (F):     "); Serial.println(low);
  Serial.print("High (F):    "); Serial.println(high);
  Serial.print("Precip:      "); Serial.println(precip ? "Yes" : "No");
  Serial.print("Humidity:    "); Serial.print(humidity); Serial.println("%");
  Serial.print("Daytime:     "); Serial.println(isDay ? "Day" : "Night");
  Serial.println();

  receivedCount++;
  if (receivedCount == expectedCount) {
    Serial.println("--- Batch complete ---\n");
  }
}

void loop() {
  if (!Esp32Link.available()) return;

  char line[128];
  int len = Esp32Link.readBytesUntil('\n', line, sizeof(line) - 1);
  line[len] = '\0';
  if (len > 0 && line[len - 1] == '\r') line[len - 1] = '\0';  // println sends \r\n

  Serial.print("Raw: ");
  Serial.println(line);

  if (line[0] == 'N') {
    handleCountLine(line);
  } else if (line[0] == 'L') {
    handleLocationLine(line);
  }
}