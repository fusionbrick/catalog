// LED control: the Live panel turns LED_PIN on and off over USB serial.
// FbSerial announces the "led" control and reports health every 5 s.
#include <Arduino.h>
#include <FbSerial.h>
#include "fusionbrick_config.h"

FbSerial fb;

void setup() {
  Serial.begin(115200);
  fb.begin(FB_PACKAGE_ID, FB_PACKAGE_VERSION);
  fb.onoff("led", LED_PIN);
}

void loop() {
  fb.gauge("led", fb.value("led"));
  fb.loop();
}
