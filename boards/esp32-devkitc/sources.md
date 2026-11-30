# ESP32-DevKitC V4: sources

| Section | Source |
|---|---|
| Headers J2/J3 (order, labels, functions) | [ESP32-DevKitC V4 user guide](https://docs.espressif.com/projects/esp-dev-kits/en/latest/esp32/esp32-devkitc/user_guide.html), "Header Block" |
| Input-only GPIO34–39, flash GPIO6–11, ADC, DAC, touch | [ESP-IDF GPIO (ESP32)](https://docs.espressif.com/projects/esp-idf/en/stable/esp32/api-reference/peripherals/gpio.html); touch channels from the user guide |
| Strapping pins (GPIO0, 2, 5, 12, 15) | [ESP32 datasheet](https://www.espressif.com/sites/default/files/documentation/esp32_datasheet_en.pdf), "Strapping Pins" |
| Default I2C/SPI/UART pins | [arduino-esp32 pins_arduino.h](https://github.com/espressif/arduino-esp32/blob/master/variants/doitESP32devkitV1/pins_arduino.h) |
| USB identities | **No vendor source**: Espressif does not name the bridge chip. CP2102 (10c4:ea60) and CH9102 (1a86:55d4) are what FusionBrick benches report. |
