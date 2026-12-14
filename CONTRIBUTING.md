# Contributing a package

1. Copy `packages/blink` to `packages/<your-id>` and set `id` to the folder name.
2. Describe it in `fusionbrick.yaml` (see `schema/package.schema.json`):
   - `boards`: every board profile you tested.
   - `fields`: every value a user may change. Each one needs a `default`
     (or `defaults` per board) or `required: true`.
   - `wiring`: what to connect, pointing at `gpio` fields.
   - `controls` / `metrics`: only with `telemetry: fbserial`, using the same
     ids your code passes to `fb.onoff`, `fb.level` and `fb.gauge`.
   - `libs`: PlatformIO libraries pinned to a version (`owner/name@1.2.3`).
   - `operation`: `[usb]` (default) or `[usb, network]` when the firmware keeps
     working away from the Pi (Wi-Fi). `network` lets the Studio guide the user
     to disconnect and power the board; its boards should declare `power`.
3. Write `README.md` for the person using the package: what it does, what to
   wire, what each setting means.
4. Check it builds on every board:
   ```bash
   python3 tools/fb.py validate
   python3 tools/fb.py build <your-id> --board <profile>
   ```
5. Open a pull request. CI validates the manifest and builds every board.

Rules:

- No secrets or personal data in the repo. Use `type: secret` fields.
- No network calls at build time beyond PlatformIO libraries.
- Changing a released package: bump `version` (semver).
- English for code, manifest text and README.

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
