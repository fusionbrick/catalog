# FusionBrick catalog

Ready-to-run firmware packages for [FusionBrick](https://github.com/fusionbrick).
Pick a package in the Studio, fill in its settings (pins, intervals, Wi-Fi…)
and deploy it to a board plugged into your Raspberry Pi. No repository of
your own needed.

## Packages

| Package | Boards | What it does |
|---|---|---|
| [blink](packages/blink) | ESP32 DevKitC/DOIT, Arduino Uno/Mega | Blinks an LED at a configurable interval |
| [led-control](packages/led-control) | ESP32 DevKitC/DOIT, Arduino Uno/Mega | LED switch on the Live panel |
| [gpio-bridge](packages/gpio-bridge) | ESP32 DevKitC/DOIT, Arduino Uno/Mega | Drives any safe pin from the Live panel, no code |
| [esp32-cam](packages/esp32-cam) | ESP32-CAM | Live video over Wi-Fi, viewed in the Studio through the Pi |
| [rover](packages/rover) | ESP32 DevKitC/DOIT | Two-motor rover driven from the Live panel |

## Boards and components

`boards/` and `components/` describe the hardware FusionBrick supports, in one
schema, so the Studio, the API, the Pi and the build all read the same data.

| Board | Id | Builds |
|---|---|---|
| ESP32-DevKitC V4 (38 pins) | `esp32-devkitc` | yes |
| DOIT ESP32 DevKit V1 (30 pins) | `esp32-doit` | yes |
| ESP32-C3-DevKitM-1 | `esp32-c3-devkitm-1` | yes |
| ESP32-S3-DevKitC-1 v1.1 | `esp32-s3-devkitc-1` | yes |
| ESP32-CAM (AI-Thinker) | `esp32-cam` | yes |
| Seeed Studio XIAO ESP32S3 | `seeed-xiao-esp32s3` | yes |
| Arduino Uno R3 | `arduino-uno-r3` | yes |
| Arduino Mega 2560 R3 | `arduino-mega-2560-r3` | yes |
| USB-serial adapter (FT232R) | `usb-serial-ftdi` | no (serial only) |

A board is defined by its headers, not its USB chip: each board lists the USB
identities it can show up as. Every pin carries its capabilities (`pwm`, `adc`,
`input-only`, `flash-reserved`, `strapping`…), so a package's GPIO settings
are checked against the real pin. Each board has a `sources.md` linking the
official documents its data came from.

Components describe their pins and electrical needs; packages wire them to
GPIO settings:

| Kind | Ids |
|---|---|
| Outputs | `led`, `relay`, `buzzer`, `servo` |
| Inputs and sensors | `button`, `sensor`, `ads1115`, `bme280`, `ds18b20`, `hcsr04`, `mpu6050`, `pir` |
| Motors and drivers | `motor-dc`, `motor-coreless-8520`, `motor-driver`, `l9110s`, `mosfet-ao3400` |
| Power | `lipo-1s` |

`boards/` and `components/` are versioned together as `hardware@<version>`
(`hardware.yaml`).

## Layout

```
packages/<id>/
├── fusionbrick.yaml   # manifest: boards, settings, wiring, controls
├── README.md          # shown in the Studio
└── src/               # Arduino code; include "fusionbrick_config.h"
boards/<id>/board.yaml      # headers, pins + capabilities, USB, flashing, PlatformIO
boards/<id>/sources.md      # official sources for each section
components/<id>/component.yaml
lib/FusionBrickTelemetry/   # FbSerial: health, metrics and controls over USB
schema/                     # package, board and component schemas
wot/                        # generated W3C Thing Models (tools/fb.py wot)
tools/fb.py                 # validate, generate config, build locally
```

There is no `platformio.ini` in a package: it is generated from the board's
`platformio` section, the same way the FusionBrick build does it.

## How settings reach the code

Each entry in `settings` becomes a `#define` in `include/fusionbrick_config.h`
(except `apply: live`, sent to the board as a command),
generated before every build with the values chosen in the Studio:

```yaml
settings:
  - key: LED_PIN
    label: LED pin
    type: gpio          # gpio | int | float | string | bool | enum | secret
    default: 2
    defaults: { arduino-uno: 13 }
```

```cpp
#include "fusionbrick_config.h"
pinMode(LED_PIN, OUTPUT);
```

`FB_PACKAGE_ID` and `FB_PACKAGE_VERSION` are always defined. Settings of type
`secret` never show up in logs or releases.

## Build locally

```bash
pip install pyyaml jsonschema platformio
python3 tools/fb.py validate
python3 tools/fb.py build blink --board esp32-doit --set BLINK_MS=200
```

## Versions

Each package has its own `version`; boards and components share `hardware.yaml`'s. When a change lands on `main`, CI tags it
as `<id>@<version>` (for example `blink@1.0.0`). The Studio deploys a tag, so
a deploy is always reproducible. Bump `version` to release a change.

## Contributing

See [CONTRIBUTING.md](CONTRIBUTING.md). Licensed under [MIT](LICENSE).

## Motor channels

A motor's `requirements` is resolved against a driver's `provides.capability`,
and the capability decides the motor's control:

| Driver capability | Inputs per channel | Motor `controls.capability` | Example |
|---|---|---|---|
| `dc-motor-driver` | 2 (both directions) | `bidirectional-velocity` | L9110S + motor-dc |
| `dc-motor-switch` | 1 (one direction, low side) | `unidirectional-velocity` | AO3400 + coreless 8520 |

`fb.py validate` checks that every requirement has a provider, that inputs are
pwm/gpio-out pins and that requirement and control match.
The L9110S exposes two exclusive channels. Inputs reference PWM pin IDs in
order. Outputs label motor terminals. The Studio consumes the validated
profiles through its sync-components target. Existing PWM/DIR packages keep
the separate motor-driver definition.
