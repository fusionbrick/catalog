// Rover: LED plus two drive motors (-100..100) through an H-bridge.
// PWM pins set speed, direction pins set the sign. With no motors wired the
// board still confirms each value, so the Studio animates the model.
#include <Arduino.h>
#include <FbSerial.h>
#include "fusionbrick_config.h"

FbSerial fb;

struct Motor { int pwm, dir; };
static const Motor LEFT = {LEFT_PWM_PIN, LEFT_DIR_PIN}, RIGHT = {RIGHT_PWM_PIN, RIGHT_DIR_PIN};

static double drive(const Motor &m, double v) {
  v = constrain(v, -100, 100);
  digitalWrite(m.dir, v < 0 ? HIGH : LOW);
  ledcWrite(m.pwm, (uint32_t)(fabs(v) * 2.55));
  return v;
}

void setup() {
  Serial.begin(115200);
  for (const Motor *m : {&LEFT, &RIGHT}) {
    pinMode(m->dir, OUTPUT);
    ledcAttach(m->pwm, PWM_HZ, 8);
  }
  fb.begin(FB_PACKAGE_ID, FB_PACKAGE_VERSION);
  fb.onoff("led", LED_PIN);
  fb.level("motor_left", [](double v) { return drive(LEFT, v); }, -100, 100);
  fb.level("motor_right", [](double v) { return drive(RIGHT, v); }, -100, 100);
}

void loop() {
  fb.gauge("motor_left", fb.value("motor_left"));
  fb.gauge("motor_right", fb.value("motor_right"));
  fb.loop();
  delay(1);
}
