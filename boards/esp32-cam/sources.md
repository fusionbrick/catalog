# ESP32-CAM (AI-Thinker) — sources

- AI-Thinker ESP32-CAM product page and datasheet: https://docs.ai-thinker.com/en/esp32-cam
- Espressif esp32-camera driver (AI_THINKER pin map, OV2640/OV3660): https://github.com/espressif/esp32-camera
- PlatformIO board `esp32cam`: https://docs.platformio.org/en/latest/boards/espressif32/esp32cam.html
- Bench: OV3660 module, ESP32-CAM-MB base with CH340 (1a86:7523). Flash LED on GPIO 4, red LED on GPIO 33 (active low). Flashing with a bare USB-serial adapter: hold IO0 to GND and reset.
- Pinout (header order, 5V/GND/3V3/VCC): AI-Thinker ESP32-CAM pin diagram in the module datasheet, https://docs.ai-thinker.com/en/esp32-cam — 5V side: 5V, GND, IO12, IO13, IO15, IO14, IO2, IO4; 3V3 side: 3V3, IO16, IO0, GND, VCC (output), U0R, U0T, GND.
- Supply: 5 V input, ≥1 A recommended for Wi-Fi + camera (AI-Thinker FAQ: brownout with weak USB/3.3 V supplies); 2 A with the flash LED. Bench: ESP32-CAM-MB powers it from USB 5 V.
