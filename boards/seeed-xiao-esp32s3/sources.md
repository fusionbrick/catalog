# Seeed Studio XIAO ESP32S3: sources

| Section | Source |
|---|---|
| Pad labels D0–D10 and their GPIO, I2C/SPI/UART defaults, user LED on GPIO21 (active low), 8 MB flash + 8 MB PSRAM, 21 × 17.8 mm | [Getting started with XIAO ESP32S3](https://wiki.seeedstudio.com/xiao_esp32s3_getting_started/), "Pin Map" table |
| Same GPIO numbers, cross-check | [arduino-esp32 `variants/XIAO_ESP32S3/pins_arduino.h`](https://github.com/espressif/arduino-esp32/blob/master/variants/XIAO_ESP32S3/pins_arduino.h) |
| PlatformIO board id, upload speed 460800 | [platform-espressif32 `boards/seeed_xiao_esp32s3.json`](https://github.com/platformio/platform-espressif32/blob/develop/boards/seeed_xiao_esp32s3.json) |
| Strapping pin GPIO3 (pad D2) | [ESP32-S3 datasheet](https://www.espressif.com/sites/default/files/documentation/esp32-s3_datasheet_en.pdf), "Strapping Pins" |
| USB identity 303a:1001 | ESP32-S3 native USB Serial/JTAG ([ESP-IDF USB Serial/JTAG](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-guides/usb-serial-jtag-console.html)) |

## Detection

303a:1001 is the ESP32-S3 chip's own USB, shared with `esp32-s3-devkitc-1` (alias `esp32-s3-usb-jtag`). The hub detects a XIAO as that board; the person picks the XIAO in the Studio.

## Open points

- **Pad side and order.** The wiki shows it only as an image. The order here (USB-C on top; left D0→D6, right 5V, GND, 3V3, D10, D9, D8, D7) was not read from text. Confirm against the image or the board in hand. Header ids `L`/`R` are ours: the board has no silk header names.
- **Second USB identity.** The PlatformIO file and `pins_arduino.h` list 2886:0056 (and 2886:8056). That is what the board reports when Arduino firmware runs the TinyUSB stack. With ESP-IDF firmware or in the ROM bootloader it reports 303a:1001. Left out on purpose: the hub firmware uses the native USB, so 303a:1001 is what gets detected. Add it if a TinyUSB firmware ever ships.
- **Not included.** Bottom pads (D11/GPIO42, D12/GPIO41, JTAG MTDO/MTCK, battery pads), weight and battery charge current: the wiki does not state them clearly for the plain board.
- **Monitor baud 115200** copied from the DevKitC-1 profile; over native USB the value is ignored.
