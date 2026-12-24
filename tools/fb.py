#!/usr/bin/env python3
"""FusionBrick catalog tool.

    python3 tools/fb.py validate                     # boards, components, packages
    python3 tools/fb.py generate <pkg> --board <profile> [--set KEY=VALUE ...]
    python3 tools/fb.py build <pkg> --board <profile> [--set KEY=VALUE ...]
    python3 tools/fb.py build-all                    # every package x board, defaults
    python3 tools/fb.py wot                          # regenerate wot/ (W3C Thing Models)
    python3 tools/fb.py td <pkg>                     # example Thing Description

`generate` writes the same platformio.ini and include/fusionbrick_config.h the
FusionBrick API generates before a build, so a package builds locally exactly
as it builds on the Pi.

Needs: pyyaml, jsonschema (pip install pyyaml jsonschema) and platformio for builds.
"""
import argparse
import json
import pathlib
import subprocess
import sys

import yaml

import wot

ROOT = pathlib.Path(__file__).resolve().parent.parent
PKGS = ROOT / "packages"

BOARDS_DIR = ROOT / "boards"
COMPONENTS_DIR = ROOT / "components"


def _yaml_dir(d: pathlib.Path, name: str) -> dict:
    return {p.parent.name: yaml.safe_load(p.read_text()) for p in sorted(d.glob(f"*/{name}"))}


def boards() -> dict:
    return _yaml_dir(BOARDS_DIR, "board.yaml")


def components() -> dict:
    return _yaml_dir(COMPONENTS_DIR, "component.yaml")


def pio(board: str) -> tuple[str, str, str]:
    b = boards()[board].get("platformio")
    if not b:
        raise SystemExit(f"{board} does not build (no platformio section)")
    return b["platform"], b["board"], b["env"]


def load(pkg: str) -> dict:
    return yaml.safe_load((PKGS / pkg / "fusionbrick.yaml").read_text())


def schema_errors(kind: str, doc: dict, where: str) -> list[str]:
    import jsonschema

    schema = json.loads((ROOT / "schema" / f"{kind}.schema.json").read_text())
    return [f"{where}: {e.message} at {'/'.join(map(str, e.path))}"
            for e in jsonschema.Draft202012Validator(schema).iter_errors(doc)]


# UCUM codes the Studio formatter knows (platform spec 011). {annotation} is always fine.
KNOWN_UNITS = {"s", "ms", "us", "min", "h", "By", "kBy", "Cel", "Hz", "kHz", "MHz", "%", "1", "/s", "dB[mW]", "dB",
               "V", "mV", "A", "mA", "W", "mW", "m", "cm", "mm", "lx", "hPa", "Pa", "deg", "rad"}


def entity_problems(where: str, ents: list[dict]) -> tuple[list[str], list[str]]:
    """Rules of platform spec 011 the JSON schema cannot express."""
    errs, warns = [], []
    keys = [e["key"] for e in ents]
    errs += [f"{where}: duplicated key {k}" for k in sorted(set(keys)) if keys.count(k) > 1]
    names = [e.get("name", f"fb.{e['key']}") + str(sorted(e.get("attributes", {}).items())) for e in ents]
    errs += [f"{where}: duplicated name {n}" for n in sorted(set(names)) if names.count(n) > 1]
    for e in ents:
        k, d = e["key"], e.get("display", {})
        if "min" in d and "max" in d and d["min"] >= d["max"]:
            errs.append(f"{where}: {k} display.min must be below display.max")
        steps = d.get("thresholds", [])
        if steps and steps[0]["value"] is not None:
            errs.append(f"{where}: {k} first threshold step is the base: value null")
        vals = [t["value"] for t in steps[1:]]
        if any(v is None for v in vals) or vals != sorted(vals):
            errs.append(f"{where}: {k} thresholds must ascend after the base step")
        counter = e.get("instrument") == "counter"
        if counter != (e.get("stateClass") == "total_increasing") and (counter or "stateClass" in e):
            errs.append(f"{where}: {k} instrument counter goes with stateClass total_increasing")
        u = e.get("unit")
        if u and u not in KNOWN_UNITS and not (u.startswith("{") and u.endswith("}")):
            warns.append(f"{where}: {k} unit {u} is not a UCUM code the Studio knows (see KNOWN_UNITS)")
        if e["kind"] not in ("camera", "sensor", "binary", "text", "event", "value"):
            warns.append(f"{where}: {k} kind {e['kind']} is not known yet: the Studio shows it as a value card")
    return errs, warns


def entity_schema() -> dict:
    defs = json.loads((ROOT / "schema" / "package.schema.json").read_text())["$defs"]
    return {"$defs": defs, "$ref": "#/$defs/entity"}


def validate_metrics() -> tuple[list[str], list[str]]:
    """telemetry/metrics.yaml: standard FbSerial metrics as entities (platform spec 011)."""
    import jsonschema

    where = "telemetry/metrics.yaml"
    doc = yaml.safe_load((ROOT / "telemetry" / "metrics.yaml").read_text())
    errs = [] if doc.get("schema") == 2 else [f"{where}: schema must be 2 (entity format, platform spec 011)"]
    if not doc.get("semconv"):
        errs.append(f"{where}: semconv (OpenTelemetry semantic conventions version) is required")
    ents = doc.get("metrics", [])
    v = jsonschema.Draft202012Validator(entity_schema())
    errs += [f"{where}: {e.message} at {i}/{'/'.join(map(str, e.path))}" for i, m in enumerate(ents) for e in v.iter_errors(m)]
    if errs:
        return errs, []
    e2, warns = entity_problems(where, ents)
    return errs + e2, warns


def writable_problems(pkg: str, m: dict) -> tuple[list[str], list[str]]:
    """settings and controls: same rules for both (platform spec 011)."""
    errs, warns = [], []
    controls = {c["key"] for c in m.get("controls", [])}
    for what in ("settings", "controls"):
        ents = m.get(what, [])
        keys = [e["key"] for e in ents]
        errs += [f"{pkg}: duplicated {what} key {k}" for k in sorted(set(keys)) if keys.count(k) > 1]
        for e in ents:
            k, u = e["key"], e.get("unit")
            if "min" in e and "max" in e and e["min"] >= e["max"]:
                errs.append(f"{pkg}: {k} min must be below max")
            if u and u not in KNOWN_UNITS and not (u.startswith("{") and u.endswith("}")):
                warns.append(f"{pkg}: {k} unit {u} is not a UCUM code the Studio knows (see KNOWN_UNITS)")
    taken = controls | {o["key"] for o in m.get("outputs", [])}
    for f in m.get("settings", []):
        if f["key"] in taken:
            errs.append(f"{pkg}: setting {f['key']} is also an output or a control")
        if f.get("apply") == "live" and m.get("telemetry") != "fbserial":
            errs.append(f"{pkg}: live setting {f['key']} needs telemetry: fbserial")
        if f.get("apply") == "live" and f["type"] not in ("bool", "int", "float"):
            errs.append(f"{pkg}: live setting {f['key']} must be bool, int or float, the serial command only takes numbers")
        dflts = [f["default"]] if "default" in f else []
        for v in dflts + list(f.get("defaults", {}).values()):
            if f["type"] == "enum" and v not in f.get("options", []):
                errs.append(f"{pkg}: {f['key']} default {v} is not in options")
            if f["type"] in ("int", "float") and not f.get("min", v) <= v <= f.get("max", v):
                errs.append(f"{pkg}: {f['key']} default {v} is outside min/max")
        for raw in f.get("display", {}).get("mappings", {}):
            if f["type"] == "enum" and raw not in f.get("options", []):
                errs.append(f"{pkg}: {f['key']} display.mappings {raw} is not in options")
    for o in m.get("outputs", []):
        if "control" in o and o["control"] not in controls:
            errs.append(f"{pkg}: output {o['key']} points to control {o['control']}, which does not exist")
    return errs, warns


def validate_hardware() -> tuple[list[str], list[str]]:
    errs, warns = [], []
    seen_ids = {}
    for bid, b in boards().items():
        errs += schema_errors("board", b, f"boards/{bid}")
        if b.get("id") != bid:
            errs.append(f"boards/{bid}: id must match the folder name")
        for alias in [bid] + b.get("aliases", []):
            if alias in seen_ids:
                errs.append(f"boards/{bid}: id/alias {alias} also used by {seen_ids[alias]}")
            seen_ids[alias] = bid
        headers = {h["id"]: h["pins"] for h in b.get("headers", [])}
        taken = set()
        for p in b.get("pins", []):
            if "header" in p:
                if p["header"] not in headers or not 1 <= p["position"] <= headers[p["header"]]:
                    errs.append(f"boards/{bid}: pin {p['name']} at {p['header']}:{p.get('position')} is outside the header")
                if (p["header"], p["position"]) in taken:
                    errs.append(f"boards/{bid}: two pins at {p['header']}:{p['position']}")
                taken.add((p["header"], p["position"]))
        caps_by_name: dict[str, set] = {}
        for p in b.get("pins", []):
            caps_by_name.setdefault(p["name"], set()).update(p["caps"])
        power = b.get("power", {})
        for i in power.get("inputs", []):
            if not any(c.startswith("power-") for c in caps_by_name.get(i["pin"], ())):
                errs.append(f"boards/{bid}: power input {i['pin']} is not a pin with a power-* cap")
            if "ground" in i and "ground" not in caps_by_name.get(i["ground"], ()):
                errs.append(f"boards/{bid}: power ground {i['ground']} is not a ground pin")
            if i.get("recommendedCurrentMa", i["minCurrentMa"]) < i["minCurrentMa"]:
                errs.append(f"boards/{bid}: power input {i['pin']} recommends less than its minimum")
        for n in power.get("never", []):
            if n not in caps_by_name:
                errs.append(f"boards/{bid}: power.never pin {n} is not in pins")
            if any(n == i["pin"] for i in power.get("inputs", [])):
                errs.append(f"boards/{bid}: pin {n} is both a power input and in power.never")
        if b.get("programmer", {}).get("detachable") and not power:
            warns.append(f"boards/{bid}: detachable programmer without power.inputs: the board cannot be guided to run on its own")
        src = BOARDS_DIR / bid / "sources.md"
        if not src.is_file() or "http" not in src.read_text():
            errs.append(f"boards/{bid}: sources.md with official links is required")
    for cid, c in components().items():
        errs += schema_errors("component", c, f"components/{cid}")
        if c.get("id") != cid:
            errs.append(f"components/{cid}: id must match the folder name")
        errs += motor_errors(cid, c)
    provided = {c["provides"]["capability"] for c in components().values() if "provides" in c}
    for cid, c in components().items():
        for req in c.get("requirements", []):
            if req not in provided:
                errs.append(f"components/{cid}: no component provides {req}")
    return errs, warns


# Motor capabilities: what the driver offers decides which control the motor gets.
MOTOR_CONTROL = {"dc-motor-driver": "bidirectional-velocity", "dc-motor-switch": "unidirectional-velocity"}


def motor_errors(cid: str, c: dict) -> list[str]:
    errs = []
    pins = {p["id"]: p["connects"] for p in c.get("pins", [])}
    for ch in c.get("provides", {}).get("channels", []):
        for i in ch["inputs"]:
            if pins.get(i) not in ("pwm", "gpio-out"):
                errs.append(f"components/{cid}: channel {ch['id']} input {i} is not a pwm/gpio-out pin")
    req, ctl = c.get("requirements", []), c.get("controls")
    if bool(req) != bool(ctl):
        errs.append(f"components/{cid}: requirements and controls go together")
    elif ctl and MOTOR_CONTROL.get(req[0]) != ctl["capability"]:
        errs.append(f"components/{cid}: {req[0]} needs controls.capability {MOTOR_CONTROL.get(req[0])}")
    return errs


def board_pin(board: dict, gpio) -> dict | None:
    for p in board.get("pins", []):
        if p.get("gpio") == gpio:
            return p
    return None


def validate(pkg: str) -> tuple[list[str], list[str]]:
    m = load(pkg)
    errs = schema_errors("package", m, pkg)
    warns: list[str] = []
    if errs:
        return errs, warns
    if m["id"] != pkg:
        errs.append(f"{pkg}: id {m['id']} must match the folder name")
    all_boards, all_comps = boards(), components()
    fields = {f["key"]: f for f in m.get("settings", [])}
    for bid in m["boards"]:
        if bid not in all_boards:
            errs.append(f"{pkg}: board {bid} does not exist in boards/ (use the board id, not an alias)")
        elif not all_boards[bid].get("platformio"):
            errs.append(f"{pkg}: board {bid} does not build")
        elif "network" in m.get("operation", []) and not all_boards[bid].get("power"):
            warns.append(f"{pkg}: runs over the network but board {bid} has no power.inputs: the Studio cannot guide powering it away from the Pi")
    for e2, w2 in (entity_problems(pkg, m.get("outputs", [])), writable_problems(pkg, m)):
        errs += e2
        warns += w2
    for o in m.get("outputs", []):
        if o["kind"] != "camera" and m.get("telemetry") != "fbserial":
            errs.append(f"{pkg}: output {o['key']} needs telemetry: fbserial to be published")
    health = m.get("health", {})
    net = "network" in m.get("operation", [])
    live = health.get("liveness", {}).get("source")
    if net and live not in ("announce", "snapshot"):
        warns.append(f"{pkg}: runs over the network without a network liveness probe (health.liveness.source announce|snapshot): away from the Pi it shows Offline")
    if live == "serial" and health.get("liveness", {}).get("periodSeconds", 5) != 5:
        errs.append(f"{pkg}: serial liveness period is the FbSerial health interval (5 s)")
    if live == "serial" and m.get("telemetry") != "fbserial":
        errs.append(f"{pkg}: serial liveness needs telemetry: fbserial")
    for kind in ("liveness", "readiness"):
        pr = health.get(kind, {})
        if pr.get("timeoutSeconds", 0) > pr.get("periodSeconds", 10**6):
            errs.append(f"{pkg}: health.{kind}.timeoutSeconds is longer than periodSeconds")
    if net and not health.get("rebootTimeoutSeconds"):
        warns.append(f"{pkg}: runs over the network without health.rebootTimeoutSeconds: a stuck board needs someone at the bench")
    for f in fields.values():
        has_default = "default" in f or f.get("defaults")
        if f.get("required") and has_default:
            errs.append(f"{pkg}: {f['key']} is required and has a default")
        if not f.get("required") and not has_default:
            errs.append(f"{pkg}: {f['key']} needs a default or required: true")
        if f["type"] == "enum" and not f.get("options"):
            errs.append(f"{pkg}: {f['key']} enum without options")
        for b in f.get("defaults", {}):
            if b not in m["boards"]:
                errs.append(f"{pkg}: {f['key']} default for unsupported board {b}")
    # what each gpio field drives, from the wiring
    drives: dict[str, set] = {}
    for w in m.get("wiring", []):
        comp = all_comps.get(w["component"])
        if not comp:
            errs.append(f"{pkg}: wiring {w['id']} uses unknown component {w['component']}")
            continue
        cpins = {p["id"]: p for p in comp["pins"]}
        if w.get("variant") and w["variant"] not in {v["id"] for v in comp.get("variants", [])}:
            errs.append(f"{pkg}: wiring {w['id']} uses unknown variant {w['variant']} of {w['component']}")
        for pin, key in w["pins"].items():
            if pin not in cpins:
                errs.append(f"{pkg}: wiring {w['id']}.{pin} is not a pin of {w['component']}")
                continue
            if cpins[pin]["connects"] in ("power", "ground"):
                errs.append(f"{pkg}: wiring {w['id']}.{pin} is {cpins[pin]['connects']}, not a GPIO")
            if fields.get(key, {}).get("type") != "gpio":
                errs.append(f"{pkg}: wiring {w['id']}.{pin} points to {key}, which is not a gpio setting")
            drives.setdefault(key, set()).add(cpins[pin]["connects"])
        logic = comp.get("electrical", {}).get("logic")
        for bid in m["boards"]:
            b = all_boards.get(bid)
            if b and logic and b["logic"] not in logic:
                warns.append(f"{pkg}: {w['component']} expects {'/'.join(logic)} logic; {bid} is {b['logic']}")
    # every gpio default must be a usable pin on every board
    for f in fields.values():
        if f["type"] != "gpio":
            continue
        for bid in m["boards"]:
            b = all_boards.get(bid)
            if not b:
                continue
            val = f.get("defaults", {}).get(bid, f.get("default"))
            if val is None:
                continue
            p = board_pin(b, int(val))
            need = drives.get(f["key"], set())
            if p is None:
                errs.append(f"{pkg}: {f['key']}={val} is not a pin of {bid}")
            elif "flash-reserved" in p["caps"]:
                errs.append(f"{pkg}: {f['key']}={val} is reserved for flash on {bid}")
            elif "input-only" in p["caps"] and need & {"gpio-out", "pwm"}:
                errs.append(f"{pkg}: {f['key']}={val} is input-only on {bid} but drives an output")
            elif "pwm" in need and "pwm" not in p["caps"]:
                errs.append(f"{pkg}: {f['key']}={val} has no PWM on {bid}")
            elif "adc" in need and "adc" not in p["caps"]:
                errs.append(f"{pkg}: {f['key']}={val} has no ADC on {bid}")
            elif "strapping" in p["caps"]:
                warns.append(f"{pkg}: {f['key']}={val} is a strapping pin on {bid}")
    if m.get("controls") and m.get("telemetry") != "fbserial":
        errs.append(f"{pkg}: controls need telemetry: fbserial")
    if not (PKGS / pkg / "src").is_dir():
        errs.append(f"{pkg}: missing src/")
    if not (PKGS / pkg / "README.md").is_file():
        errs.append(f"{pkg}: missing README.md")
    return errs, warns


def compiled(m: dict) -> list[dict]:
    """Settings that become #define (apply: reflash). Live ones go as commands."""
    return [f for f in m.get("settings", []) if f.get("apply", "reflash") == "reflash"]


def values(m: dict, board: str, overrides: dict[str, str]) -> dict:
    out = {}
    for f in compiled(m):
        k = f["key"]
        if k in overrides:
            out[k] = overrides[k]
        elif board in f.get("defaults", {}):
            out[k] = f["defaults"][board]
        elif "default" in f:
            out[k] = f["default"]
        else:
            raise SystemExit(f"{k} is required: pass --set {k}=...")
    return out


def c_value(f: dict, v) -> str:
    t = f["type"]
    if t in ("gpio", "int"):
        return str(int(v))
    if t == "float":
        return repr(float(v))
    if t == "bool":
        return "1" if str(v).lower() in ("1", "true", "yes", "on") else "0"
    return json.dumps(str(v), ensure_ascii=False)  # string, enum, secret: C string literal


def effective_health(m: dict) -> dict:
    """Package health with defaults filled in (same rules as the Studio API)."""
    h = m.get("health", {})
    default = {"source": "serial" if m.get("telemetry") == "fbserial" else "none",
               "periodSeconds": 5, "timeoutSeconds": 5, "failureThreshold": 3, "successThreshold": 1}
    live = {**default, **h.get("liveness", {})}
    ready = {**live, **h.get("readiness", {})}
    return {"liveness": live, "readiness": ready, "startupSeconds": h.get("startupSeconds", 60),
            "rebootTimeoutSeconds": h.get("rebootTimeoutSeconds", 0)}


def health_defines(h: dict) -> list[str]:
    live = h["liveness"]
    out = [f"#define FB_HEALTH_LIVENESS_SOURCE {json.dumps(live['source'])}",
           f"#define FB_HEALTH_LIVENESS_PERIOD_MS {live['periodSeconds'] * 1000}",
           f"#define FB_HEALTH_LIVENESS_TIMEOUT_MS {live['timeoutSeconds'] * 1000}",
           f"#define FB_HEALTH_REBOOT_TIMEOUT_MS {h['rebootTimeoutSeconds'] * 1000}UL"]
    return out


def header(m: dict, vals: dict) -> str:
    lines = ["// Generated by FusionBrick from fusionbrick.yaml. Do not edit.", "#pragma once", "",
             f"#define FB_PACKAGE_ID {json.dumps(m['id'])}",
             f"#define FB_PACKAGE_VERSION {json.dumps(m['version'])}"]
    lines += health_defines(effective_health(m))
    for f in compiled(m):
        secret = "  // secret" if f["type"] == "secret" else ""
        lines.append(f"#define {f['key']} {c_value(f, vals[f['key']])}{secret}")
    return "\n".join(lines) + "\n"


def ini(m: dict, board: str) -> str:
    platform, pio_board, env = pio(board)
    out = ["; Generated by FusionBrick from the board profile. Do not edit.",
           f"[env:{env}]", f"platform = {platform}", f"board = {pio_board}",
           "framework = arduino", "monitor_speed = 115200"]
    if m.get("telemetry") == "fbserial":
        out.append("lib_extra_dirs = ../../lib")
    if m.get("libs"):
        out.append("lib_deps =\n" + "\n".join(f"    {l}" for l in m["libs"]))
    if m.get("buildFlags"):
        out.append("build_flags = " + " ".join(m["buildFlags"]))
    return "\n".join(out) + "\n"


def generate(pkg: str, board: str, overrides: dict[str, str]) -> str:
    m = load(pkg)
    if board not in m["boards"]:
        raise SystemExit(f"{pkg} does not support {board} (supports: {', '.join(m['boards'])})")
    d = PKGS / pkg
    (d / "include").mkdir(exist_ok=True)
    (d / "include" / "fusionbrick_config.h").write_text(header(m, values(m, board, overrides)))
    (d / "platformio.ini").write_text(ini(m, board))
    return pio(board)[2]


def build(pkg: str, board: str, overrides: dict[str, str]) -> int:
    env = generate(pkg, board, overrides)
    print(f"── {pkg} on {board} (env {env})", flush=True)
    return subprocess.call(["pio", "run", "-e", env], cwd=PKGS / pkg)


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("cmd", choices=["validate", "generate", "build", "build-all", "wot", "td"])
    ap.add_argument("pkg", nargs="?")
    ap.add_argument("--board")
    ap.add_argument("--set", action="append", default=[], metavar="KEY=VALUE")
    a = ap.parse_args()
    overrides = dict(s.split("=", 1) for s in a.set)
    pkgs = sorted(p.name for p in PKGS.iterdir() if (p / "fusionbrick.yaml").exists())

    metrics = yaml.safe_load((ROOT / "telemetry" / "metrics.yaml").read_text())
    if a.cmd == "wot":
        print("\n".join(f"wot/{n}" for n in wot.write(metrics, [load(p) for p in pkgs])))
        return 0
    if a.cmd == "td":
        if a.pkg not in pkgs:
            ap.error("pkg is required")
        print(wot.text(wot.description(metrics, load(a.pkg), api="https://api.example.com", edge="my-pi",
                                       port="my-board", title=load(a.pkg)["name"])), end="")
        return 0
    if a.cmd == "validate":
        errs, warns = validate_hardware()
        me, mw = validate_metrics()
        errs, warns = errs + me, warns + mw
        for p in pkgs:
            e, w = validate(p)
            errs, warns = errs + e, warns + w
        if not errs:  # models are built from valid YAML only
            errs += wot.problems(metrics, [load(p) for p in pkgs])
        for w in warns:
            print(f"! {w}")
        print("\n".join(f"✗ {e}" for e in errs) or
              f"✓ {len(boards())} boards, {len(components())} components, {len(pkgs)} packages valid")
        return 1 if errs else 0
    if a.cmd == "build-all":
        failed = [f"{p}/{b}" for p in pkgs for b in load(p)["boards"] if build(p, b, {}) != 0]
        print("✗ " + ", ".join(failed) if failed else "✓ all builds ok")
        return 1 if failed else 0
    if not a.pkg or not a.board:
        ap.error("pkg and --board are required")
    if a.cmd == "generate":
        generate(a.pkg, a.board, overrides)
        print((PKGS / a.pkg / "include" / "fusionbrick_config.h").read_text())
        return 0
    return build(a.pkg, a.board, overrides)


if __name__ == "__main__":
    sys.exit(main())
