# FusionBrick catalog

Ready-to-run firmware packages for [FusionBrick](https://github.com/fusionbrick).
Pick a package in the Studio, fill in its settings (pins, intervals, Wi-Fi…)
and deploy it to a board plugged into your Raspberry Pi. No repository of
your own needed.

## Packages

| Package | Boards | What it does |
|---|---|---|
| [blink](packages/blink) | ESP32, Arduino Uno/Mega | Blinks an LED at a configurable interval |
| [led-control](packages/led-control) | ESP32, Arduino Uno/Mega | LED switch on the Live panel |
| [rover](packages/rover) | ESP32 | Two-motor rover driven from the Live panel |

## Layout

```
packages/<id>/
├── fusionbrick.yaml   # manifest: boards, settings, wiring, controls
├── README.md          # shown in the Studio
└── src/               # Arduino code; include "fusionbrick_config.h"
lib/FusionBrickTelemetry/   # FbSerial: health, metrics and controls over USB
schema/package.schema.json  # manifest schema
tools/fb.py                 # validate, generate config, build locally
```

There is no `platformio.ini` in a package: it is generated from the board
profile, the same way the FusionBrick build does it.

## How settings reach the code

Each entry in `fields` becomes a `#define` in `include/fusionbrick_config.h`,
generated before every build with the values chosen in the Studio:

```yaml
fields:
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

`FB_PACKAGE_ID` and `FB_PACKAGE_VERSION` are always defined. Fields of type
`secret` never show up in logs or releases.

## Build locally

```bash
pip install pyyaml jsonschema platformio
python3 tools/fb.py validate
python3 tools/fb.py build blink --board esp32-devkit-ch340 --set BLINK_MS=200
```

## Versions

Each package has its own `version`. When a change lands on `main`, CI tags it
as `<id>@<version>` (for example `blink@1.0.0`). The Studio deploys a tag, so
a deploy is always reproducible. Bump `version` to release a change.

## Contributing

See [CONTRIBUTING.md](CONTRIBUTING.md). Licensed under [MIT](LICENSE).
