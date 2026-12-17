//#include <Adafruit_GFX.h>
//#include <Adafruit_TFTLCD_NanoOnly.h>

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
constexpr uint32_t PING_INTERVAL_MS = 1000;
constexpr uint32_t LINK_TIMEOUT_MS = 3000;

// Adafruit_TFTLCD tft(LCD_CS, LCD_CD, LCD_WR, LCD_RD, LCD_RESET);

// The installed Nano 33 BLE core maps its built-in Serial1 object opposite to
// the board labels. Bind the UART explicitly to the user's D1/TX and D0/RX
// wiring instead.
arduino::UART Esp32Link(D1, D0);

char receiveBuffer[64];
size_t receiveLength = 0;
char lastMessage[64] = "No response yet";
uint32_t pingSequence = 0;
uint32_t packetsReceived = 0;
uint32_t lastPingAt = 0;
uint32_t lastResponseAt = 0;
uint32_t lastPongAt = 0;
int8_t displayedLinkState = -1;

// void drawGraphicsTest() {
//   const uint16_t colors[] = {RED, YELLOW, GREEN, CYAN, BLUE, MAGENTA};
//   const int16_t barWidth = tft.width() / 6;

//   tft.fillScreen(BLACK);
//   for (uint8_t i = 0; i < 6; ++i) {
//     tft.fillRect(i * barWidth, 0, barWidth + 1, tft.height(), colors[i]);
//   }

//   tft.fillRoundRect(45, 85, tft.width() - 90, 150, 16, BLACK);
//   tft.drawRoundRect(45, 85, tft.width() - 90, 150, 16, WHITE);
//   tft.setTextColor(WHITE);
//   tft.setTextSize(4);
//   tft.setCursor(78, 115);
//   tft.println("WEATHER BEAR");
//   tft.setTextColor(CYAN);
//   tft.setTextSize(3);
//   tft.setCursor(92, 175);
//   tft.println("GRAPHICS TEST");

//   for (int16_t radius = 12; radius <= 36; radius += 12) {
//     tft.drawCircle(25, 25, radius, WHITE);
//     tft.drawCircle(tft.width() - 26, tft.height() - 26, radius, WHITE);
//   }

//   delay(2500);
// }

// void drawDashboard() {
//   tft.fillScreen(BLACK);
//   tft.drawRect(0, 0, tft.width(), tft.height(), CYAN);

//   tft.setTextColor(CYAN);
//   tft.setTextSize(4);
//   tft.setCursor(35, 20);
//   tft.println("ESP32 LINK TEST");

//   tft.drawFastHLine(20, 68, tft.width() - 40, CYAN);
//   tft.setTextColor(WHITE);
//   tft.setTextSize(2);
//   tft.setCursor(25, 220);
//   tft.println("Nano TX: D1  -> ESP32 RX");
//   tft.setCursor(25, 246);
//   tft.println("Nano RX: D0  <- ESP32 TX");
//   tft.setCursor(25, 272);
//   tft.println("Grounds must be connected");
// }

// void drawLinkState(bool forceRedraw = false) {
//   const bool esp32ToNano = lastResponseAt != 0 &&
//                            static_cast<uint32_t>(millis() - lastResponseAt) < LINK_TIMEOUT_MS;
//   const bool roundTrip = lastPongAt != 0 &&
//                          static_cast<uint32_t>(millis() - lastPongAt) < LINK_TIMEOUT_MS;
//   const int8_t linkState = roundTrip ? 2 : (esp32ToNano ? 1 : 0);

//   if (!forceRedraw && linkState == displayedLinkState) {
//     return;
//   }

//   displayedLinkState = linkState;
//   const uint16_t statusColor = linkState == 2 ? GREEN : (linkState == 1 ? YELLOW : RED);
//   tft.fillRoundRect(25, 88, tft.width() - 50, 68, 12, statusColor);
//   tft.setTextColor(linkState == 0 ? WHITE : BLACK);
//   tft.setTextSize(3);
//   if (linkState == 2) {
//     tft.setCursor(82, 109);
//     tft.print("TWO-WAY CONNECTED");
//   } else if (linkState == 1) {
//     tft.setCursor(74, 109);
//     tft.print("ESP32 -> NANO ONLY");
//   } else {
//     tft.setCursor(55, 109);
//     tft.print("WAITING FOR ESP32");
//   }
// }

// void drawPacketDetails() {
//   tft.fillRect(20, 170, tft.width() - 40, 42, BLACK);
//   tft.setTextColor(YELLOW);
//   tft.setTextSize(2);
//   tft.setCursor(25, 170);
//   tft.print("Messages: ");
//   tft.print(packetsReceived);
//   tft.setCursor(25, 192);
//   tft.print("Last: ");
//   tft.print(lastMessage);
// }

void processMessage(const char *message) {
  Serial.print("ESP32 -> Nano: ");
  Serial.println(message);

  if (strncmp(message, "ESP32_", 6) == 0) {
    lastResponseAt = millis();
    if (strncmp(message, "ESP32_PING:", 11) == 0) {
      Esp32Link.print("NANO_PONG:");
      Esp32Link.println(message + 11);
      Serial.print("Nano -> ESP32: NANO_PONG:");
      Serial.println(message + 11);
    }
    if (strncmp(message, "ESP32_PONG:", 11) == 0) {
      lastPongAt = lastResponseAt;
    }
    ++packetsReceived;
    strncpy(lastMessage, message, sizeof(lastMessage) - 1);
    lastMessage[sizeof(lastMessage) - 1] = '\0';
    // drawLinkState(true);
    // drawPacketDetails();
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

void sendPing() {
  if (static_cast<uint32_t>(millis() - lastPingAt) < PING_INTERVAL_MS) {
    return;
  }

  lastPingAt = millis();
  ++pingSequence;
  Esp32Link.print("NANO_PING:");
  Esp32Link.println(pingSequence);
  Serial.print("Nano -> ESP32: NANO_PING:");
  Serial.println(pingSequence);
}

void setup() {
  Serial.begin(USB_BAUD);
  Esp32Link.begin(LINK_BAUD);  // Nano D1/TX and D0/RX

  // tft.begin(0x8357);
  // tft.setRotation(1);
  // drawGraphicsTest();
  // drawDashboard();
  // drawLinkState(true);
  // drawPacketDetails();

  Esp32Link.println("NANO_READY");
}

void loop() {
  readEsp32();
  sendPing();
  // drawLinkState();
}
