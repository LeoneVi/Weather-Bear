#include <HardwareSerial.h>
#include <WiFi.h>
#include "../arduino_secrets.h"

constexpr int NANO_RX_PIN = 16; // ESP32 receives from Nano D1/TX
constexpr int NANO_TX_PIN = 17; // ESP32 transmits to Nano D0/RX
constexpr uint32_t USB_BAUD = 115200;
constexpr uint32_t LINK_BAUD = 9600;
constexpr uint32_t PING_INTERVAL_MS = 1000;

HardwareSerial NanoLink(2);

char receiveBuffer[64];
size_t receiveLength = 0;
uint32_t pingsReceived = 0;
uint32_t pongsReceived = 0;
uint32_t pingSequence = 0;
uint32_t lastPingAt = 0;
wl_status_t lastWiFiStatus = WL_NO_SHIELD;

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
}
