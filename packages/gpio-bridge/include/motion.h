#pragma once

// ESP32 only. One bounded group owns up to four outputs at a time.
#include <esp_timer.h>
#include <freertos/semphr.h>

namespace motion {
struct Output { uint8_t pin; char mode; uint8_t value; };
static Output active[4]{};
static unsigned count = 0;
static int64_t deadline = 0;
static SemaphoreHandle_t mutex = nullptr;
static esp_timer_handle_t timer = nullptr;
static constexpr int64_t duration = 300000;

static void write(Output output, unsigned value) {
  if (output.mode == 'p') analogWrite(output.pin, (value * 255 + 50) / 100);
  else digitalWrite(output.pin, value ? HIGH : LOW);
}

static void stop() {
  for (unsigned i = 0; i < count; ++i) write(active[i], 0);
  count = 0;
}

static void expire(void *) {
  xSemaphoreTake(mutex, portMAX_DELAY);
  if (count && esp_timer_get_time() >= deadline) stop();
  xSemaphoreGive(mutex);
}

static bool begin() {
  mutex = xSemaphoreCreateMutex();
  esp_timer_create_args_t args{};
  args.callback = expire;
  args.name = "fb-motion";
  return mutex && esp_timer_create(&args, &timer) == ESP_OK;
}

static bool allow(const char *id) {
  if (id[0] != 'p' && id[0] != 'g') return true;
  const long pin = atol(id + 1);
  xSemaphoreTake(mutex, portMAX_DELAY);
  bool free = true;
  for (unsigned i = 0; i < count; ++i) if (active[i].pin == pin) free = false;
  xSemaphoreGive(mutex);
  return free;
}

static bool apply(const char *input) {
  Output next[4]{};
  unsigned length = 0;
  bool running = false;
  while (*input != '"') {
    if (length == 4 || (*input != 'p' && *input != 'g')) return false;
    const char mode = *input++;
    char *end = nullptr;
    long pin = strtol(input, &end, 10);
    if (end == input || *end != '=' || pin < 0 || pin > 255) return false;
    bool allowed = false;
    for (uint8_t safe : OUT) if (safe == pin) allowed = true;
    if (!allowed) return false;
    for (unsigned i = 0; i < length; ++i) if (next[i].pin == pin) return false;
    input = end + 1;
    const long value = strtol(input, &end, 10);
    if (end == input || value < 0 || value > (mode == 'p' ? 100 : 1)) return false;
    next[length++] = { static_cast<uint8_t>(pin), mode, static_cast<uint8_t>(value) };
    running |= value != 0;
    if (*end == '"') { input = end; break; }
    if (*end != ',') return false;
    input = end + 1;
  }
  if (!length) return false;
  xSemaphoreTake(mutex, portMAX_DELAY);
  const auto now = esp_timer_get_time();
  if (count && now >= deadline) stop();
  bool changed = length != count;
  for (unsigned i = 0; !changed && i < length; ++i) {
    changed = active[i].pin != next[i].pin || active[i].mode != next[i].mode ||
      (active[i].value != 0) != (next[i].value != 0);
  }
  if (changed) {
    const bool switching = count != 0;
    stop();
    for (unsigned i = 0; i < length; ++i) write(next[i], 0);
    if (switching && running) delayMicroseconds(100);
  }
  esp_timer_stop(timer);
  bool ok = true;
  if (running) {
    deadline = esp_timer_get_time() + duration;
    ok = esp_timer_start_once(timer, duration) == ESP_OK;
    if (ok) {
      count = length;
      for (unsigned i = 0; i < length; ++i) { active[i] = next[i]; write(active[i], active[i].value); }
    } else stop();
  } else stop();
  xSemaphoreGive(mutex);
  return ok;
}
} // namespace motion
