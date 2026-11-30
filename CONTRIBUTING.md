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
