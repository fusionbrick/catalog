// FbSerial — canal USB (serial) de observabilidade da plataforma FusionBrick
// (spec 005). Sem WiFi, sem broker, sem segredos: escreve linhas
// "@fb {json}" (envelope v1, o mesmo do MQTT) que o fusion-monitor do Pi
// lê, transforma em métricas/eventos e publica em SerialPort.status.device.
//
// Uso mínimo:
//   #include <FbSerial.h>
//   FbSerial fb;
//   void setup() { Serial.begin(115200); fb.begin("meu-firmware", "v1.0.0"); }
//   void loop()  { fb.loop(); ... }
//
// Chips: ESP32 (família toda) e AVR (Arduino Uno, Mega; spec 007). A saída é
// escrita em pedaços direto na serial (sem buffer grande), então cabe nos 2 KB
// de RAM do Uno; os campos de cada chip são os que ele sabe de si.
//
// No boot publica kind=boot com tudo que o chip sabe de si. ESP32: motivo do
// reset (inclusive pânico/watchdog/brownout do boot anterior), contagem de boots
// (RTC), wakeup, versão do SDK/IDF/core, chip, flash, PSRAM, partição em
// execução, MD5 do firmware, MAC. AVR: chip, clock, RAM/flash, motivo do reset
// quando o bootloader não apaga, contagem de boots (RAM .noinit).
// A cada intervalo (default 5 s) publica kind=health: uptime, memória livre,
// frequência e pior latência do loop (ESP32: heap, PSRAM, temperatura, tasks,
// pilha) e as métricas do usuário (gauge()).
//
// Métricas/eventos próprios:  fb.gauge("rpm", 1200); fb.event("botao", "pressionado");
//
// Controles (studio spec 009, platform spec 006): a placa anuncia o que
// responde e obedece comandos que o fusion-monitor escreve na serial.
//   fb.onoff("led", 2);                          // saída digital pronta (LED, relé)
//   fb.level("brilho", [](double v) { analogWrite(9, v * 2.55); return v; }, 0, 100);
//   fb.onoff("bomba", [](double v) { ...; return v; });   // do seu jeito
// Host → placa:  @fb {"kind":"cmd","id":7,"to":"led","set":1}
// Placa → host:  @fb {"v":1,...,"kind":"state","state":{"id":7,"to":"led","value":1}}
// O que a placa serve vai em info/boot: "serve":[{"id":"led","type":"onoff","value":0}].
#pragma once

#include <Arduino.h>

#if defined(ESP32)
#include <esp_system.h>
#include <esp_ota_ops.h>
#include <esp_sleep.h>
#include <esp_idf_version.h>
#include <esp_mac.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#elif defined(__AVR__)
#include <avr/io.h>
#else
#error "FbSerial: chip sem suporte (ESP32 ou AVR)"
#endif

#ifndef FB_SERIAL_INFO_MS
#define FB_SERIAL_INFO_MS 15000
#endif
#ifndef FB_SERIAL_INTERVAL_MS
#define FB_SERIAL_INTERVAL_MS 5000
#endif

// Limites por chip (o Uno tem 2 KB de RAM). Redefina antes do #include se precisar.
#if defined(__AVR__)
#ifndef FB_SERIAL_MAX_GAUGES
#define FB_SERIAL_MAX_GAUGES 6
#endif
#ifndef FB_SERIAL_MAX_EVENTS
#define FB_SERIAL_MAX_EVENTS 2
#endif
#ifndef FB_SERIAL_MAX_CONTROLS
#define FB_SERIAL_MAX_CONTROLS 4
#endif
#define FB_SERIAL_NAME_LEN 16
#define FB_SERIAL_DETAIL_LEN 32
#define FB_SERIAL_LINE_LEN 96
#else
#ifndef FB_SERIAL_MAX_GAUGES
#define FB_SERIAL_MAX_GAUGES 12
#endif
#ifndef FB_SERIAL_MAX_EVENTS
#define FB_SERIAL_MAX_EVENTS 4
#endif
#ifndef FB_SERIAL_MAX_INFO
#define FB_SERIAL_MAX_INFO 4
#endif
#ifndef FB_SERIAL_MAX_CONTROLS
#define FB_SERIAL_MAX_CONTROLS 8
#endif
#define FB_SERIAL_NAME_LEN 24
#define FB_SERIAL_DETAIL_LEN 64
#ifndef FB_SERIAL_LINE_LEN
#define FB_SERIAL_LINE_LEN 200
#endif
#endif

typedef double (*FbHandler)(double);

// Sobrevive a reset por software/pânico/watchdog (não a power-on).
#if defined(ESP32)
RTC_NOINIT_ATTR static uint32_t fb_boot_count;
RTC_NOINIT_ATTR static uint32_t fb_boot_magic;
RTC_NOINIT_ATTR static uint32_t fb_unstable_boots;
#else
static uint32_t fb_boot_count __attribute__((section(".noinit")));
static uint32_t fb_boot_magic __attribute__((section(".noinit")));
static uint32_t fb_unstable_boots __attribute__((section(".noinit")));
#endif

// Modo seguro (ideia do safe_mode do ESPHome): boots seguidos que não chegam a ficar estáveis
// (fonte fraca/brownout, pânico em loop) contam aqui. A partir de FB_SERIAL_SAFE_BOOTS a placa
// anuncia safe_mode e o Studio sugere conferir a alimentação. Zera depois de FB_SERIAL_STABLE_MS.
#ifndef FB_SERIAL_STABLE_MS
#define FB_SERIAL_STABLE_MS 60000UL
#endif
#ifndef FB_SERIAL_SAFE_BOOTS
#define FB_SERIAL_SAFE_BOOTS 3
#endif

class FbSerial {
 public:
  void begin(const char *name, const char *version, Stream &out = Serial) {
    _out = &out;
    _name = name;
    _version = version;
#if defined(__AVR__)
    _mcusr = MCUSR;  // o optiboot costuma zerar; quando não zera, diz o motivo
    MCUSR = 0;
    _out->println();  // fecha linha cortada pelo reset ao abrir a porta (spec 007 FR-5)
#endif
    if (fb_boot_magic != 0xFB5E1A15) {
      fb_boot_magic = 0xFB5E1A15;
      fb_boot_count = 0;
      fb_unstable_boots = 0;
    }
    fb_boot_count++;
    fb_unstable_boots++;
    _safeMode = fb_unstable_boots >= FB_SERIAL_SAFE_BOOTS;
    _lastLoopUs = micros();
    publishInfo("boot");
    _lastFlush = millis();
    if (_safeMode) event("safe_mode", "unstable boots: check the power supply");
  }

  // gauge: métrica do usuário (último valor vence até o próximo health).
  void gauge(const char *key, double v) {
    for (int i = 0; i < _ng; i++)
      if (!strcmp(_g[i].k, key)) { _g[i].v = v; return; }
    if (_ng < FB_SERIAL_MAX_GAUGES) {
      strncpy(_g[_ng].k, key, sizeof(_g[0].k) - 1);
      _g[_ng++].v = v;
    }
  }

  // event: acontecimento pontual (vai no próximo health; flush imediato).
  void event(const char *name, const char *detail = "") {
    if (_ne < FB_SERIAL_MAX_EVENTS) {
      strncpy(_e[_ne].n, name, sizeof(_e[0].n) - 1);
      strncpy(_e[_ne].d, detail, sizeof(_e[0].d) - 1);
      _ne++;
    }
    _forceFlush = true;
  }

  // loop: chame a cada iteração; mede o loop e publica health no intervalo.
  void loop() {
    uint32_t nowUs = micros();
    uint32_t gap = nowUs - _lastLoopUs;
    _lastLoopUs = nowUs;
    if (gap > _maxGapUs) _maxGapUs = gap;
    _loops++;
    readCommands();
    if (!_stable && millis() >= FB_SERIAL_STABLE_MS) {
      _stable = true;
      fb_unstable_boots = 0;
      if (_safeMode) { _safeMode = false; event("safe_mode", "cleared"); _infoDue = true; }
    }
    if (_infoDue && _out) { _infoDue = false; publishInfo("info"); }
    if (_forceFlush || millis() - _lastFlush >= FB_SERIAL_INTERVAL_MS) publishHealth();
  }

  uint32_t bootCount() const { return fb_boot_count; }
  // safeMode: verdadeiro enquanto a placa vem de boots seguidos instáveis (o firmware pode
  // pular o que consome mais energia, como o flash da câmera).
  bool safeMode() const { return _safeMode; }
  uint32_t unstableBoots() const { return fb_unstable_boots; }

  // info: fato extra que vai no anúncio info/boot (ex.: "cam_url" da câmera).
  // Repetir a mesma chave troca o valor. Só no ESP32 (memória do AVR é curta).
#if defined(ESP32)
  using GroupHandler = bool (*)(const char *);
  using FrameHandler = bool (*)(const char *);
  void frames(FrameHandler handler) { _frames = handler; }
  using CommandGuard = bool (*)(const char *);
  void grouped(GroupHandler fn, CommandGuard guard) { _group = fn; _guard = guard; }
  void info(const char *key, const char *value) {
    for (int i = 0; i < _nx; i++) if (!strcmp(_x[i].k, key)) { strncpy(_x[i].v, value, sizeof(_x[i].v) - 1); _infoDue = true; return; }
    if (_nx >= FB_SERIAL_MAX_INFO) return;
    X &x = _x[_nx++];
    strncpy(x.k, key, sizeof(x.k) - 1);
    strncpy(x.v, value, sizeof(x.v) - 1);
    _infoDue = true;
  }
#endif

  // onoff: liga/desliga um pino (LED, relé). activeLow para módulos que ligam em LOW.
  void onoff(const char *id, int pin, bool activeLow = false) {
    pinMode(pin, OUTPUT);
    digitalWrite(pin, activeLow ? HIGH : LOW);
    add(id, ONOFF, pin, activeLow, nullptr, 0, 1);
  }
  // onoff/level com handler próprio: recebe o valor pedido, devolve o aplicado.
  void onoff(const char *id, FbHandler fn) { add(id, ONOFF, -1, false, fn, 0, 1); }
  void level(const char *id, FbHandler fn, double min = 0, double max = 100) { add(id, LEVEL, -1, false, fn, min, max); }
  double value(const char *id) const { for (int i = 0; i < _nc; i++) if (!strcmp(_c[i].id, id)) return _c[i].v; return 0; }

#if defined(ESP32)
  static const char *resetReason(esp_reset_reason_t r) {
    switch (r) {
      case ESP_RST_POWERON: return "POWERON";
      case ESP_RST_EXT: return "EXTERNAL_PIN";
      case ESP_RST_SW: return "SOFTWARE";
      case ESP_RST_PANIC: return "PANIC";
      case ESP_RST_INT_WDT: return "INT_WATCHDOG";
      case ESP_RST_TASK_WDT: return "TASK_WATCHDOG";
      case ESP_RST_WDT: return "OTHER_WATCHDOG";
      case ESP_RST_DEEPSLEEP: return "DEEPSLEEP";
      case ESP_RST_BROWNOUT: return "BROWNOUT";
      case ESP_RST_SDIO: return "SDIO";
      default: return "UNKNOWN";
    }
  }
#endif

 private:
  enum Type : uint8_t { ONOFF, LEVEL };
  struct G { char k[FB_SERIAL_NAME_LEN]; double v; };
  struct E { char n[FB_SERIAL_NAME_LEN]; char d[FB_SERIAL_DETAIL_LEN]; };
  struct C { char id[FB_SERIAL_NAME_LEN]; Type type; int pin; bool low; FbHandler fn; double min, max, v; };

  void add(const char *id, Type type, int pin, bool low, FbHandler fn, double min, double max) {
    if (_nc >= FB_SERIAL_MAX_CONTROLS) return;
    C &c = _c[_nc++];
    strncpy(c.id, id, sizeof(c.id) - 1);
    c.type = type; c.pin = pin; c.low = low; c.fn = fn; c.min = min; c.max = max; c.v = 0;
    _infoDue = true;  // anuncia já, não só no próximo info (~15 s)
  }

  // ── saída em pedaços ────────────────────────────────────────────────────────
  void p(const char *s) { _out->print(s); }
  void p(const __FlashStringHelper *s) { _out->print(s); }
  void p(unsigned long v) { _out->print(v); }
  // num: mesmo formato do %g do ESP32 ("1", "0.7", "1200"); no AVR (sem %g), inteiro ou 3 casas.
  void num(double v) {
#if defined(ESP32)
    char b[24];
    snprintf(b, sizeof(b), "%g", v);
    _out->print(b);
#else
    if (v == (double)(long)v) _out->print((long)v);
    else _out->print(v, 3);
#endif
  }
  void fixed(double v, int d) { _out->print(v, d); }
  // kv: ,"k":"v"  (valor string)
  void kv(const __FlashStringHelper *k, const char *v, bool first = false) {
    if (!first) p(F(","));
    p(F("\"")); p(k); p(F("\":\"")); p(v); p(F("\""));
  }
  void kvu(const __FlashStringHelper *k, unsigned long v, bool first = false) {
    if (!first) p(F(","));
    p(F("\"")); p(k); p(F("\":\"")); p(v); p(F("\""));
  }
  void head(const char *kind) {
    p(F("@fb {\"v\":1,\"device\":\"")); p(_name); p(F("\",\"ts\":")); p((unsigned long)(millis() / 1000));
    p(F(",\"kind\":\"")); p(kind); p(F("\""));
  }

  // Lê linhas da serial sem bloquear; só "@fb {...kind:cmd...}" interessa.
  void readCommands() {
    while (_out && _out->available()) {
      int ch = _out->read();
      if (ch == '\n' || ch == '\r') {
        if (_in > 0) { _ib[_in] = 0; handleLine(_ib); _in = 0; }
      } else if (_in < (int)sizeof(_ib) - 1) {
        _ib[_in++] = (char)ch;
      } else {
        _in = 0;  // linha grande demais: descarta
      }
    }
  }

  // JSON mínimo: só os campos do comando (id, to, set). Sem alocação.
  static const char *field(const char *s, const char *key) {
    char k[16];
    snprintf(k, sizeof(k), "\"%s\":", key);
    const char *f = strstr(s, k);
    return f ? f + strlen(k) : nullptr;
  }

  void handleLine(const char *l) {
    const char *at = strstr(l, "@fb ");  // tolera lixo antes (reset no meio da linha)
    if (!at) return;
#if defined(ESP32)
    if (_frames && _frames(at)) return;
    const char *kind = field(at, "kind");
    if (kind && !strncmp(kind, "\"lease\"", 7) && _group) {
      const char *data = field(at, "group"), *id = field(at, "id");
      bool ok = data && *data == '"' && _group(data + 1);
      publishState(id ? atol(id) : 0, "lease", 0, ok ? nullptr : "grupo invalido");
      return;
    }
#endif
    if (!strstr(at, "\"cmd\"")) return;
    const char *pid = field(at, "id"), *pto = field(at, "to"), *pset = field(at, "set");
    if (!pto || !pset || *pto != '"') return;
    char to[FB_SERIAL_NAME_LEN] = {0};
    const char *e = strchr(pto + 1, '"');
    if (!e || e - pto - 1 >= (int)sizeof(to)) return;
    memcpy(to, pto + 1, e - pto - 1);
    double want = !strncmp(pset, "true", 4) ? 1 : !strncmp(pset, "false", 5) ? 0 : atof(pset);
    long id = pid ? atol(pid) : 0;
    double v = 0;
    const char *err = apply(to, want, v);
    publishState(id, to, v, err);
  }

 public:
  // apply: o mesmo comando da serial, para outros transportes (ex.: rede,
  // FbNetControl.h). Devolve nullptr e o valor aplicado, ou o erro.
  const char *apply(const char *to, double want, double &applied) {
#if defined(ESP32)
    if (_guard && !_guard(to)) return "saida em controle temporario";
#endif
    for (int i = 0; i < _nc; i++) {
      C &c = _c[i];
      if (strcmp(c.id, to)) continue;
      if (want < c.min) want = c.min;
      if (want > c.max) want = c.max;
      if (c.type == ONOFF) want = want >= 0.5 ? 1 : 0;
      if (c.fn) c.v = c.fn(want);
      else { digitalWrite(c.pin, (want >= 0.5) != c.low ? HIGH : LOW); c.v = want; }
      applied = c.v;
      return nullptr;
    }
    return "nao atendo";
  }

 private:

  void publishState(long id, const char *to, double v, const char *err) {
    head("state");
    p(F(",\"state\":{\"id\":")); _out->print(id); p(F(",\"to\":\"")); p(to); p(F("\""));
    if (err) { p(F(",\"error\":\"")); p(err); p(F("\"")); }
    else { p(F(",\"value\":")); num(v); }
    _out->println(F("}}"));
  }

  void serve() {
    p(F(",\"serve\":["));
    for (int i = 0; i < _nc; i++) {
      if (i) p(F(","));
      p(F("{\"id\":\"")); p(_c[i].id); p(F("\",\"type\":\"")); p(_c[i].type == ONOFF ? "onoff" : "level");
      p(F("\",\"min\":")); num(_c[i].min); p(F(",\"max\":")); num(_c[i].max); p(F(",\"value\":")); num(_c[i].v); p(F("}"));
    }
    p(F("]"));
  }

#if defined(ESP32)
  static const char *wakeup() {
    switch (esp_sleep_get_wakeup_cause()) {
      case ESP_SLEEP_WAKEUP_TIMER: return "timer";
      case ESP_SLEEP_WAKEUP_EXT0: return "ext0";
      case ESP_SLEEP_WAKEUP_EXT1: return "ext1";
      case ESP_SLEEP_WAKEUP_TOUCHPAD: return "touch";
      case ESP_SLEEP_WAKEUP_ULP: return "ulp";
      case ESP_SLEEP_WAKEUP_GPIO: return "gpio";
      case ESP_SLEEP_WAKEUP_UART: return "uart";
      default: return "none";
    }
  }
#else
  const char *avrReset() const {
    if (_mcusr & _BV(WDRF)) return "OTHER_WATCHDOG";
    if (_mcusr & _BV(BORF)) return "BROWNOUT";
    if (_mcusr & _BV(EXTRF)) return "EXTERNAL_PIN";
    if (_mcusr & _BV(PORF)) return "POWERON";
    return "UNKNOWN";
  }
  static const char *avrChip() {
#if defined(__AVR_ATmega328P__)
    return "ATmega328P";
#elif defined(__AVR_ATmega328__)
    return "ATmega328";
#elif defined(__AVR_ATmega2560__)
    return "ATmega2560";
#elif defined(__AVR_ATmega32U4__)
    return "ATmega32U4";
#else
    return "AVR";
#endif
  }
  static unsigned long freeRam() {
    extern int __heap_start, *__brkval;
    int v;
    return (unsigned long)((int)&v - (__brkval == 0 ? (int)&__heap_start : (int)__brkval));
  }
#endif

  // publishInfo: kind=boot no boot; kind=info repete os mesmos fatos a cada
  // ~15 s (FB_SERIAL_INFO_MS), para quem abriu a serial depois do boot (ex.: monitor reabrindo a
  // porta após o flash) ter versão, reset e chip sem reiniciar a placa.
  void publishInfo(const char *kind) {
    head(kind);
    p(F(",\"info\":{"));
    kv(F("fw_name"), _name, true);
    kv(F("fw_version"), _version);
    p(F(",\"fw_built\":\"")); p(__DATE__); p(F(" ")); p(__TIME__); p(F("\""));
#if defined(ESP32)
    uint8_t mac[6] = {0};
    esp_efuse_mac_get_default(mac);
    const esp_partition_t *part = esp_ota_get_running_partition();
    const char *fm = "unknown";
    switch (ESP.getFlashChipMode()) {
      case FM_QIO: fm = "QIO"; break; case FM_QOUT: fm = "QOUT"; break;
      case FM_DIO: fm = "DIO"; break; case FM_DOUT: fm = "DOUT"; break;
      default: break;
    }
    char b[24];
    kv(F("reset_reason"), resetReason(esp_reset_reason()));
    kvu(F("boot_count"), fb_boot_count);
    kvu(F("unstable_boots"), fb_unstable_boots);
    kv(F("safe_mode"), _safeMode ? "1" : "0");
    kv(F("wakeup"), wakeup());
    kv(F("sdk"), ESP.getSdkVersion());
    kv(F("idf"), esp_get_idf_version());
    snprintf(b, sizeof(b), "%d.%d.%d", ESP_ARDUINO_VERSION_MAJOR, ESP_ARDUINO_VERSION_MINOR, ESP_ARDUINO_VERSION_PATCH);
    kv(F("arduino"), b);
    kv(F("chip_model"), ESP.getChipModel());
    kvu(F("chip_rev"), ESP.getChipRevision());
    kvu(F("cores"), ESP.getChipCores());
    kvu(F("cpu_mhz"), getCpuFrequencyMhz());
    kvu(F("xtal_mhz"), getXtalFrequencyMhz());
    kvu(F("flash_size"), ESP.getFlashChipSize());
    kvu(F("flash_mhz"), ESP.getFlashChipSpeed() / 1000000);
    kv(F("flash_mode"), fm);
    kvu(F("psram_size"), ESP.getPsramSize());
    kvu(F("sketch_size"), ESP.getSketchSize());
    kvu(F("sketch_free"), ESP.getFreeSketchSpace());
    kv(F("sketch_md5"), ESP.getSketchMD5().c_str());
    kv(F("partition"), part ? part->label : "?");
    snprintf(b, sizeof(b), "%02x:%02x:%02x:%02x:%02x:%02x", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    kv(F("mac"), b);
    for (int i = 0; i < _nx; i++) { p(F(",\"")); p(_x[i].k); p(F("\":\"")); p(_x[i].v); p(F("\"")); }
    kvu(F("health_interval_s"), FB_SERIAL_INTERVAL_MS / 1000);
    p(F("}"));
    serve();
    p(F(",\"metrics\":{\"heap_size_b\":")); p((unsigned long)ESP.getHeapSize());
    p(F(",\"heap_free_b\":")); p((unsigned long)ESP.getFreeHeap());
#else
    kv(F("reset_reason"), avrReset());
    kvu(F("boot_count"), fb_boot_count);
    kvu(F("unstable_boots"), fb_unstable_boots);
    kv(F("safe_mode"), _safeMode ? "1" : "0");
    kvu(F("arduino"), ARDUINO);
    kv(F("chip_model"), avrChip());
    kvu(F("cpu_mhz"), F_CPU / 1000000UL);
    kvu(F("flash_size"), (unsigned long)FLASHEND + 1);
    kvu(F("ram_size"), (unsigned long)(RAMEND - RAMSTART + 1));
    kvu(F("health_interval_s"), FB_SERIAL_INTERVAL_MS / 1000);
    p(F("}"));
    serve();
    p(F(",\"metrics\":{\"heap_size_b\":")); p((unsigned long)(RAMEND - RAMSTART + 1));
    p(F(",\"heap_free_b\":")); p(freeRam());
#endif
    _out->println(F("}}"));
  }

  void publishHealth() {
    uint32_t now = millis();
    float secs = (now - _lastFlush) / 1000.0f;
    head("health");
#if defined(ESP32)
    uint32_t heap = ESP.getHeapSize(), freeH = ESP.getFreeHeap();
    p(F(",\"metrics\":{\"uptime_s\":")); fixed(esp_timer_get_time() / 1e6, 1);
    p(F(",\"heap_free_b\":")); p((unsigned long)freeH);
    p(F(",\"heap_min_free_b\":")); p((unsigned long)ESP.getMinFreeHeap());
    p(F(",\"heap_max_alloc_b\":")); p((unsigned long)ESP.getMaxAllocHeap());
    p(F(",\"heap_used_pct\":")); fixed(heap ? 100.0 * (heap - freeH) / heap : 0.0, 1);
    p(F(",\"psram_free_b\":")); p((unsigned long)ESP.getFreePsram());
    p(F(",\"temp_c\":")); fixed(temperatureRead(), 1);
    p(F(",\"tasks\":")); p((unsigned long)uxTaskGetNumberOfTasks());
    p(F(",\"loop_stack_free_b\":")); p((unsigned long)uxTaskGetStackHighWaterMark(NULL));
    p(F(",\"loop_rate_hz\":")); fixed(secs > 0 ? _loops / secs : 0.0f, 1);
    p(F(",\"loop_max_ms\":")); fixed(_maxGapUs / 1000.0f, 2);
    p(F(",\"cpu_mhz\":")); p((unsigned long)getCpuFrequencyMhz());
#else
    p(F(",\"metrics\":{\"uptime_s\":")); fixed(now / 1000.0, 1);
    p(F(",\"heap_free_b\":")); p(freeRam());
    p(F(",\"loop_rate_hz\":")); fixed(secs > 0 ? _loops / secs : 0.0f, 1);
    p(F(",\"loop_max_ms\":")); fixed(_maxGapUs / 1000.0f, 2);
    p(F(",\"cpu_mhz\":")); p(F_CPU / 1000000UL);
#endif
    p(F(",\"boot_count\":")); p((unsigned long)fb_boot_count);
    for (int i = 0; i < _ng; i++) { p(F(",\"")); p(_g[i].k); p(F("\":")); num(_g[i].v); }
    p(F("}"));
    if (_ne > 0) {
      p(F(",\"events\":["));
      for (int i = 0; i < _ne; i++) {
        if (i) p(F(","));
        p(F("{\"name\":\"")); p(_e[i].n); p(F("\",\"detail\":\"")); p(_e[i].d); p(F("\"}"));
      }
      p(F("]"));
    }
    _out->println(F("}"));
    if (++_healths % (FB_SERIAL_INFO_MS / FB_SERIAL_INTERVAL_MS) == 0 || _healths <= 2) publishInfo("info");
    _ne = 0;
    _loops = 0;
    _maxGapUs = 0;
    _forceFlush = false;
    _lastFlush = now;
  }

  Stream *_out = nullptr;
  const char *_name = "fw";
  const char *_version = "0";
  G _g[FB_SERIAL_MAX_GAUGES];
  int _ng = 0;
  E _e[FB_SERIAL_MAX_EVENTS];
  int _ne = 0;
  uint32_t _lastFlush = 0, _lastLoopUs = 0, _maxGapUs = 0, _loops = 0, _healths = 0;
  bool _forceFlush = false;
  C _c[FB_SERIAL_MAX_CONTROLS];
  int _nc = 0;
  char _ib[FB_SERIAL_LINE_LEN];
  int _in = 0;
  bool _infoDue = false;
  bool _safeMode = false, _stable = false;
#if defined(ESP32)
  FrameHandler _frames = nullptr;
  GroupHandler _group = nullptr;
  CommandGuard _guard = nullptr;
  struct X { char k[16] = {0}; char v[64] = {0}; };
  X _x[FB_SERIAL_MAX_INFO];
  int _nx = 0;
#endif
#if defined(__AVR__)
  uint8_t _mcusr = 0;
#endif
};
