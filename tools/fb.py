#!/usr/bin/env python3
"""FusionBrick catalog tool.

    python3 tools/fb.py validate                     # boards, components, packages
    python3 tools/fb.py generate <pkg> --board <profile> [--set KEY=VALUE ...]
    python3 tools/fb.py build <pkg> --board <profile> [--set KEY=VALUE ...]
    python3 tools/fb.py build-all                    # every package x board, defaults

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
    return errs, warns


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
    fields = {f["key"]: f for f in m.get("fields", [])}
    for bid in m["boards"]:
        if bid not in all_boards:
            errs.append(f"{pkg}: board {bid} does not exist in boards/ (use the board id, not an alias)")
        elif not all_boards[bid].get("platformio"):
            errs.append(f"{pkg}: board {bid} does not build")
        elif "network" in m.get("operation", []) and not all_boards[bid].get("power"):
            warns.append(f"{pkg}: runs over the network but board {bid} has no power.inputs: the Studio cannot guide powering it away from the Pi")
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
                errs.append(f"{pkg}: wiring {w['id']}.{pin} points to {key}, which is not a gpio field")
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


def values(m: dict, board: str, overrides: dict[str, str]) -> dict:
    out = {}
    for f in m.get("fields", []):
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
    return json.dumps(str(v))  # string, enum, secret: C string literal


def header(m: dict, vals: dict) -> str:
    lines = ["// Generated by FusionBrick from fusionbrick.yaml. Do not edit.", "#pragma once", "",
             f"#define FB_PACKAGE_ID {json.dumps(m['id'])}",
             f"#define FB_PACKAGE_VERSION {json.dumps(m['version'])}"]
    for f in m.get("fields", []):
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
    ap.add_argument("cmd", choices=["validate", "generate", "build", "build-all"])
    ap.add_argument("pkg", nargs="?")
    ap.add_argument("--board")
    ap.add_argument("--set", action="append", default=[], metavar="KEY=VALUE")
    a = ap.parse_args()
    overrides = dict(s.split("=", 1) for s in a.set)
    pkgs = sorted(p.name for p in PKGS.iterdir() if (p / "fusionbrick.yaml").exists())

    if a.cmd == "validate":
        errs, warns = validate_hardware()
        for p in pkgs:
            e, w = validate(p)
            errs, warns = errs + e, warns + w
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
