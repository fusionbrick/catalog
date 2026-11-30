# Arduino Mega 2560 R3: sources

| Section | Source |
|---|---|
| UART pins (Serial1–3), 20 mA per I/O pin, ATmega16U2 | [Mega 2560 R3 full pinout (A000067)](https://docs.arduino.cc/resources/pinouts/A000067-full-pinout.pdf) |
| PWM (2–13, 44–46), LED_BUILTIN 13, I2C 20/21, SPI 50–53 | [ArduinoCore-avr variants/mega/pins_arduino.h](https://github.com/arduino/ArduinoCore-avr/blob/master/variants/mega/pins_arduino.h) |
| USB VID:PID | [ArduinoCore-avr boards.txt](https://github.com/arduino/ArduinoCore-avr/blob/master/boards.txt) (mega.vid/pid) |
| Physical header order | Not encoded yet (pins have no position). |
| CH340 clone identity | FusionBrick benches (not an Arduino identity) |
