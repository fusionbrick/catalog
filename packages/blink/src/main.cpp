// Blink: toggles LED_PIN every BLINK_MS milliseconds.
// Values come from fusionbrick_config.h, generated from fusionbrick.yaml.
#include <Arduino.h>
#include "fusionbrick_config.h"

void setup() {
  pinMode(LED_PIN, OUTPUT);
  Serial.begin(115200);
}

void loop() {
  digitalWrite(LED_PIN, HIGH);
  delay(BLINK_MS);
  digitalWrite(LED_PIN, LOW);
  delay(BLINK_MS);
  Serial.println("blink");
}
