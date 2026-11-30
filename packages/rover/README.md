# Two-motor rover

Two DC motors on an H-bridge (TB6612 or L298N), driven from the Live panel
with **Left motor** and **Right motor** sliders (-100 to 100 %).

Default wiring (ESP32): PWM on GPIO 25/26, direction on GPIO 27/14, status
LED on GPIO 2. Power the motors from their own supply and share GND with the
board.
