# DOIT ESP32 DevKit V1 (30 pins): sources

| Section | Source |
|---|---|
| GPIO list, built-in LED (GPIO2), default buses | [arduino-esp32 variant doitESP32devkitV1](https://github.com/espressif/arduino-esp32/blob/master/variants/doitESP32devkitV1/pins_arduino.h) |
| Chip facts (input-only, flash, ADC, DAC, touch, strapping) | [ESP-IDF GPIO (ESP32)](https://docs.espressif.com/projects/esp-idf/en/stable/esp32/api-reference/peripherals/gpio.html), [ESP32 datasheet](https://www.espressif.com/sites/default/files/documentation/esp32_datasheet_en.pdf) |
| GPIO6–11 not on the 30-pin header | [Random Nerd Tutorials, ESP32 pinout](https://randomnerdtutorials.com/esp32-pinout-reference-gpios/) (secondary source) |
| Physical header order | **Not stated** by any source found; pins have no position. |
| USB identities | **No vendor source**: CH340 (1a86:7523) and CP2102 (10c4:ea60) are what FusionBrick benches report. |
