// GPIO bridge: announces every safe pin of the board over FbSerial so the
// Studio (Hardware > Actions) can drive it without writing code.
//   g<pin>  on/off (digital out)
//   p<pin>  level 0-100 % (PWM)
// Pin lists must match studio/apps/studio/src/features/hardware/entities/gpio.ts.
// Safe = no flash, no boot-strapping trap, no input-only, no USB serial pins.
#include <stdint.h>
#if defined(ESP32)
#define FB_SERIAL_MAX_CONTROLS 34
static const uint8_t OUT[] = {2, 4, 5, 13, 14, 16, 17, 18, 19, 21, 22, 23, 25, 26, 27, 32, 33};
static const uint8_t PWM[] = {2, 4, 5, 13, 14, 16, 17, 18, 19, 21, 22, 23, 25, 26, 27, 32, 33};
#elif defined(__AVR_ATmega2560__)
#define FB_SERIAL_MAX_CONTROLS 34
static const uint8_t OUT[] = {2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31};
static const uint8_t PWM[] = {2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13};
#else  // ATmega328P (Uno)
#define FB_SERIAL_MAX_CONTROLS 18
static const uint8_t OUT[] = {2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13};
static const uint8_t PWM[] = {3, 5, 6, 9, 10, 11};
#endif

#include <Arduino.h>
#include <FbSerial.h>
#include "fusionbrick_config.h"
#if defined(ESP32)
#include "motion.h"
#endif

FbSerial fb;

#if defined(ESP32)
struct InputObservation {
  uint8_t pin;
  uint32_t transitions;
  uint32_t lastEdgeMs;
};
static InputObservation inputs[] = {{34, 0, 0}, {35, 0, 0}};
static portMUX_TYPE inputLock = portMUX_INITIALIZER_UNLOCKED;
static uint32_t lastSampleMs;

static void ARDUINO_ISR_ATTR recordEdge(void *arg) {
  auto *input = static_cast<InputObservation *>(arg);
  portENTER_CRITICAL_ISR(&inputLock);
  ++input->transitions;
  input->lastEdgeMs = millis();
  portEXIT_CRITICAL_ISR(&inputLock);
}

static void sampleInputs() {
  for (auto &input : inputs) {
    portENTER_CRITICAL(&inputLock);
    const uint32_t transitions = input.transitions;
    const uint32_t lastEdgeMs = input.lastEdgeMs;
    const int level = digitalRead(input.pin);
    portEXIT_CRITICAL(&inputLock);
    int64_t ageMs = transitions ? static_cast<uint32_t>(millis() - lastEdgeMs) : -1LL;
    Serial.printf("@fb {\"v\":1,\"kind\":\"gpio_sample\",\"gpio\":{\"pin\":%u,\"level\":%d,"
                  "\"transitions\":%lu,\"lastEdgeAgeMs\":%lld}}\n",
                  static_cast<unsigned>(input.pin), level, static_cast<unsigned long>(transitions),
                  static_cast<long long>(ageMs));
  }
}
#endif

// FbHandler is a plain function pointer: one instance per pin via template.
template <uint8_t P>
double pwm(double v) {
  if (v < 0) v = 0;
  if (v > 100) v = 100;
  analogWrite(P, (int)(v * 2.55 + 0.5));
  return v;
}

typedef double (*Fn)(double);
static Fn pwmFor(uint8_t pin) {
  switch (pin) {
#define C(n) case n: return pwm<n>;
#if defined(ESP32)
    C(2) C(4) C(5) C(13) C(14) C(16) C(17) C(18) C(19) C(21) C(22) C(23) C(25) C(26) C(27) C(32) C(33)
#elif defined(__AVR_ATmega2560__)
    C(2) C(3) C(4) C(5) C(6) C(7) C(8) C(9) C(10) C(11) C(12) C(13)
#else
    C(3) C(5) C(6) C(9) C(10) C(11)
#endif
#undef C
  }
  return nullptr;
}

void setup() {
  Serial.begin(115200);
  fb.begin(FB_PACKAGE_ID, FB_PACKAGE_VERSION);
#if defined(ESP32)
  for (auto &input : inputs) {
    pinMode(input.pin, INPUT);
    attachInterruptArg(input.pin, recordEdge, &input, CHANGE);
  }
  fb.info("gpio_observe_v1", "34,35");
  if (motion::begin()) {
    fb.grouped(motion::apply, motion::allow);
    fb.info("motion", "lease-v1");
  }
#endif
  char id[6];
  for (uint8_t n : OUT) { snprintf(id, sizeof id, "g%u", n); fb.onoff(id, n); }
  for (uint8_t n : PWM) { snprintf(id, sizeof id, "p%u", n); fb.level(id, pwmFor(n), 0, 100); }
}

void loop() {
  fb.loop();
#if defined(ESP32)
  const uint32_t now = millis();
  if (now - lastSampleMs >= 1000) {
    lastSampleMs = now;
    sampleInputs();
  }
#endif
}
