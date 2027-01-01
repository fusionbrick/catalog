# Contributing a package

1. Copy `packages/blink` to `packages/<your-id>` and set `id` to the folder name.
2. Describe it in `fusionbrick.yaml` (see `schema/package.schema.json`):
   - `boards`: every board profile you tested.
   - `settings`: every value a user may change. Each one needs a `default`
     (or `defaults` per board) or `required: true`.
   - `wiring`: what to connect, pointing at `gpio` settings.
   - `controls` / `outputs`: only with `telemetry: fbserial` (except `camera`),
     using the same keys your code passes to `fb.onoff`, `fb.level` and
     `fb.gauge`. Gauges are described as `outputs` entities (see below).
   - `libs`: PlatformIO libraries pinned to a version (`owner/name@1.2.3`).
   - `operation`: `[usb]` (default) or `[usb, network]` when the firmware keeps
     working away from the Pi (Wi-Fi). `network` lets the Studio guide the user
     to disconnect and power the board; its boards should declare `power`.
3. Write `README.md` for the person using the package: what it does, what to
   wire, what each setting means.
4. Check it builds on every board:
   ```bash
   python3 tools/fb.py wot        # regenerate wot/ after any manifest change
   python3 tools/fb.py validate
   python3 tools/fb.py build <your-id> --board <profile>
   ```
5. Open a pull request. CI validates the manifest and builds every board.

Rules:

- No secrets or personal data in the repo. Use `type: secret` settings.
- No network calls at build time beyond PlatformIO libraries.
- Changing a released package: bump `version` (semver).
- English for code and README. Brazilian Portuguese for the text people read in
  the Studio: `name`, `summary`, `label`, `help` and `notes` in packages and
  components.

# Adding a board

1. Create `boards/<id>/board.yaml` (see `schema/board.schema.json`). The id
   names the board by its headers (e.g. `esp32-devkitc`), not by its USB chip.
2. List every header pin in order with its silkscreen name, GPIO and
   capabilities. If no source states the physical order, leave out
   `headers`/`position`.
3. If the board can run on its own, declare `power.inputs` (pin, volts,
   `minCurrentMa`, optional `recommendedCurrentMa`), `power.never` (pins that
   must never receive external power, shown as a strong warning) and
   `programmer` (`usb-native`, `base` or `usb-serial`, and whether it is
   `detachable`). Power pins must also be listed in `pins` with a `power-*`
   or `ground` cap. The Studio builds the "disconnect and power" steps from
   this data, so no board-specific text lives in the app.
4. Write `boards/<id>/sources.md` with an official link for each section (pins,
   USB, electrical limits). Mark anything that only comes from a bench test.
5. Bump `version` in `hardware.yaml`.

# Adding a component

Create `components/<id>/component.yaml` (see `schema/component.schema.json`),
add `variants` when a specific part changes pins or limits, and bump
`hardware.yaml`.

### `health` (package)

Board health on the Kubernetes probe model, with ESPHome's keepalive and `reboot_timeout`. States shown by the Studio: `Starting` (inside `startupSeconds`), `Ready`, `Degraded` (alive, readiness failing), `Offline` (liveness failing).

| Field | Meaning |
|---|---|
| `liveness.source` | `serial` (FbSerial health frames via the Pi), `announce` (board calls the API), `snapshot`, `none` |
| `readiness.source` | what proves the board does its job (`snapshot` for cameras; `serial` for most) |
| `periodSeconds`, `timeoutSeconds`, `failureThreshold`, `successThreshold` | as in Kubernetes; the state changes only after the threshold |
| `startupSeconds` | grace after flash/boot before Offline |
| `rebootTimeoutSeconds` | firmware restarts itself when it cannot report liveness this long; 0 off |

Defaults when omitted (every `telemetry: fbserial` package): liveness `serial`, period 5 s (FbSerial health interval), timeout 5 s, 3 failures; readiness = liveness; startup 60 s; no reboot timeout. `operation: [network]` packages must declare a network liveness and should set `rebootTimeoutSeconds` (fb.py warns).

### `outputs` (package)

What the board produces, rendered automatically by the Studio (inspired by ESPHome entities and Home Assistant auto dashboards). The package declares; the firmware publishes each value under the same `key` (FbSerial metric/state; `camera` uses `cam_url`); the Studio picks the widget by `kind`.

| `kind` | Widget |
|---|---|
| `camera` | live video + photo (+ `control`, e.g. flash) |
| `sensor` | value with unit and decimals, short history, color by `display.thresholds` |
| `binary` | on/off badge with `display.mappings` labels |
| `text` | text value (`display.mappings` maps raw → label) |
| `event` | timeline of recent events |
| `value` / unknown | simple value card (future kinds work before they get a widget) |

Each output is an **entity** (`schema/package.schema.json` `$defs/entity`), the same shape used by the standard metrics below. Standards and reasons: `platform/specs/011-padroes-de-observabilidade`.

| Field | Standard | Meaning |
|---|---|---|
| `key`, `kind`, `label` | — | required; `key` is what the firmware publishes and never changes |
| `name` | OpenTelemetry semconv (version in `telemetry/metrics.yaml`) | `hw.temperature`, `system.uptime`…; `fb.*` when OTel has none; default `fb.<key>`. Exported to Prometheus as `hw_temperature_celsius` |
| `attributes` | OTel attributes | fixed labels for this key, e.g. `{system.memory.state: free}` → `system_memory_state="free"` |
| `instrument` | OTel / Prometheus | `gauge` (default), `counter` (only goes up), `updowncounter` |
| `deviceClass`, `stateClass`, `category` | Home Assistant | what the value is; `measurement` / `total_increasing`…; `diagnostic` goes to "Mais métricas", `config` |
| `affordance` | W3C WoT | `property` (default), `action`, `event` (default for `kind: event`) |
| `unit` | UCUM | `s`, `ms`, `By`, `Cel`, `MHz`, `%`, `1`, `/s`, `dB[mW]`, `{frame}`; the Studio prints °C, dBm, KB |
| `display` | Grafana field config | `decimals`, `min`, `max`, `thresholds` (steps ascending, first `value: null`, colors `ok`/`info`/`warn`/`bad`), `mappings` (raw → label), `of` (key of the total, draws a bar) |
| `help`, `group`, `order`, `visible`, `history`, `control` | — | text, Status section, order, shown by default, kept in history + sparkline, FbSerial serve id acting on it |

`fb.py validate` also checks: unique `key` and `name`; `display.min < max`; thresholds order; `counter` ⇔ `total_increasing`; unit is a UCUM code the Studio knows (warning). Shown on the board Status tab automatically; the user may hide, reorder or pin to Live (saved per board, survives reflash).

### `settings` and `controls` (package)

Both are writable entities and share `label`, `help`, `group`, `order`, `visible`, `deviceClass`, `unit` (UCUM) and `display` with `outputs`, plus `min`, `max` and `step`.

| | `settings` | `controls` |
|---|---|---|
| What | a value the user configures; saved per board | a command the board obeys now |
| `key` | `UPPER_CASE` (`#define`) or, with `apply: live`, the `lower_case` id the firmware serves | the id passed to `fb.onoff` / `fb.level` |
| Widget | from `type`: `bool`, `enum`, `int`, `float`, `string`, `secret`, `gpio` | from `kind`: `switch` (`fb.onoff`) or `number` (`fb.level`, needs `min` and `max`) |
| Only here | `apply` (`reflash` default, or `live` for `bool`, `int` and `float`), `default`, `defaults` per board, `required`, `options` | — |

Labels for `enum` options go in `display.mappings` (`{VGA: Média}`). An output with `control: <key>` is acted on by that control; when both have the same key they are one value, read and written.

### W3C Web of Things (`wot/`)

`python3 tools/fb.py wot` turns every manifest into a WoT 1.1 Thing Model, and `telemetry/metrics.yaml` into `fbserial-base`, which the others extend. Generated: do not edit; `validate` fails when they are out of date. `python3 tools/fb.py td <pkg>` prints an example Thing Description, the reference for what the API serves for a connected board.

### Standard metrics (`telemetry/metrics.yaml`)

Metrics every FbSerial board publishes (uptime, memory, temperature, loop, Wi-Fi…), described once as entities (`schema: 2`, `semconv` pins the OpenTelemetry version). The Studio Status tab shows, for each board, only the keys that board actually publishes, grouped and ordered from this file; package `outputs` add the package-specific ones (camera, motors). A key the firmware publishes with no description anywhere shows as a simple value card. Add a metric to FbSerial → describe it here in the same change.
