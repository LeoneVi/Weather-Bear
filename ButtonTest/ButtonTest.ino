void setup() {
  Serial.begin(115200);

  pinMode(10, INPUT_PULLUP);
  pinMode(11, INPUT_PULLUP);
}

void loop() {
  Serial.print("D10: ");
  Serial.print(digitalRead(10));

  Serial.print(" | D11: ");
  Serial.println(digitalRead(11));

  delay(500);
}