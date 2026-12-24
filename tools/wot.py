"""W3C WoT export (platform spec 011): catalog entities → Thing Model / Thing Description.

The YAML stays the source. `models()` gives one Thing Model per package plus
`fbserial-base` (standard metrics), which the others extend. `description()`
resolves a model for one connected board; it is the reference for the API.
"""
import json
import pathlib

ROOT = pathlib.Path(__file__).resolve().parent.parent
OUT = ROOT / "wot"
BASE = "fbserial-base"
EXT = ".tm.jsonld"

CONTEXT = ["https://www.w3.org/2022/wot/td/v1.1",
           {"saref": "https://saref.etsi.org/core/", "fb": "https://github.com/fusionbrick/catalog/ns#"}]
# SAREF core 3.2.1. Version 4 dropped these property classes; the rest has no class.
SAREF = {"temperature": "saref:Temperature", "humidity": "saref:Humidity", "pressure": "saref:Pressure",
         "power": "saref:Power", "energy": "saref:Energy", "motion": "saref:Motion",
         "occupancy": "saref:Occupancy", "smoke": "saref:Smoke", "illuminance": "saref:Light"}
SETTING_TYPE = {"bool": "boolean", "int": "integer", "gpio": "integer", "float": "number",
                "enum": "string", "string": "string", "secret": "string"}
BOOT = {"title": "Placa iniciou", "description": "Publicado a cada boot, com o motivo do reinício anterior.",
        "data": {"type": "object", "properties": {
            "reset_reason": {"type": "string"}, "boot_count": {"type": "integer"},
            "unstable_boots": {"type": "integer"}, "safe_mode": {"type": "boolean"}}}}


def _common(e: dict) -> dict:
    """What every affordance shares: human text, semantics, unit and fb:* for what WoT has no term."""
    out = {"title": e["label"]}
    if e.get("help"):
        out["description"] = e["help"]
    if e.get("deviceClass") in SAREF:
        out["@type"] = SAREF[e["deviceClass"]]
    if e.get("unit") and e["unit"] != "1":
        out["unit"] = e["unit"]
    for k in ("deviceClass", "stateClass", "category", "group"):
        if k in e:
            out[f"fb:{k}"] = e[k]
    return out


def _limits(e: dict) -> dict:
    names = {"min": "minimum", "max": "maximum", "step": "multipleOf"}
    return {w: e[k] for k, w in names.items() if k in e}


def _output(e: dict) -> dict:
    out = _common(e)
    kind = e["kind"]
    if kind == "camera":
        out |= {"type": "string", "contentMediaType": "image/jpeg"}
    elif kind == "binary":
        out["type"] = "boolean"
    elif kind == "text":
        out["type"] = "string"
    elif kind == "sensor":
        out["type"] = "integer" if e.get("instrument") == "counter" else "number"
    if kind in ("sensor", "binary"):
        out["fb:metric"] = e.get("name", f"fb.{e['key']}")
    if e.get("history"):
        out["fb:history"] = True
    return out | {"readOnly": True}


def _control(e: dict) -> dict:
    out = _common(e)
    if e["kind"] == "switch":
        return out | {"@type": "saref:OnOffState", "type": "boolean"}
    return out | {"type": "number"} | _limits(e)


def _setting(e: dict) -> dict:
    out = _common({**e, "category": "config"}) | {"type": SETTING_TYPE[e["type"]]} | _limits(e)
    out["fb:apply"] = e.get("apply", "reflash")
    if e["type"] == "enum":
        out["enum"] = e["options"]
    if e["type"] == "secret":
        out["writeOnly"] = True
    elif "default" in e:
        out["default"] = e["default"]
    if e["type"] == "gpio":
        out["fb:gpio"] = True
    return out


def _model(name: str, title: str, description: str, version: str) -> dict:
    return {"@context": CONTEXT, "@type": "tm:ThingModel", "id": "urn:fusionbrick:{{EDGE}}:{{PORT}}",
            "title": title, "description": description, "version": {"model": version},
            "base": "{{API}}/api/v1/edges/{{EDGE}}/devices/{{PORT}}/",
            "securityDefinitions": {"bearer": {"scheme": "bearer", "in": "header", "format": "jwt"}},
            "security": "bearer"}


def base_model(metrics: dict) -> dict:
    m = _model(BASE, "FbSerial", "Métricas que toda placa com FusionBrickTelemetry pode publicar.",
               f"{metrics['schema']}.0.0")
    m["properties"] = {e["key"]: _output(e) for e in metrics["metrics"]}
    m["events"] = {"boot": BOOT}
    # each chip publishes only what it knows about itself
    m["tm:optional"] = [f"/properties/{k}" for k in m["properties"]]
    return m


def package_model(p: dict) -> dict:
    m = _model(p["id"], p["name"], p["summary"], p["version"])
    if p.get("telemetry") == "fbserial":
        m["links"] = [{"rel": "tm:extends", "href": f"./{BASE}{EXT}", "type": "application/tm+json"}]
    props, events = {}, {}
    for e in p.get("outputs", []):
        if e.get("affordance") == "event" or e["kind"] == "event":
            events[e["key"]] = _common(e) | {"data": {"type": "string"}}
        else:
            props[e["key"]] = _output(e)
    for e in p.get("controls", []):
        c = _control(e)
        if e["key"] in props:  # the board confirms what it applied: one property, read and write
            c = {**props[e["key"]], **c, "title": props[e["key"]]["title"]}
            c.pop("readOnly")
        props[e["key"]] = c
    for e in p.get("settings", []):
        props[e["key"]] = _setting(e)
    if props:
        m["properties"] = props
    if events:
        m["events"] = events
    return m


def models(metrics: dict, pkgs: list[dict]) -> dict[str, dict]:
    out = {BASE: base_model(metrics)}
    out |= {p["id"]: package_model(p) for p in pkgs}
    return {f"{k}{EXT}": v for k, v in out.items()}


def text(m: dict) -> str:
    return json.dumps(m, indent=2, ensure_ascii=False) + "\n"


def description(metrics: dict, p: dict, *, api: str, edge: str, port: str, title: str,
                published: set[str] | None = None, values: dict | None = None) -> dict:
    """Thing Description of one connected board.

    published: metric keys the board sends (None: all). values: current settings.
    A running board cannot change what was compiled in: reflash settings are
    read-only here and secrets are left out. Events stay in the model until the
    API has a route to subscribe to them.
    """
    base, m = base_model(metrics), package_model(p)
    props = {}
    if "links" in m:
        props |= {k: v for k, v in base["properties"].items() if published is None or k in published}
    props |= m.get("properties", {})
    out = {}
    for k, v in props.items():
        v = dict(v)
        if v.get("fb:apply") == "reflash":
            if v.pop("writeOnly", False):
                continue
            v["readOnly"] = True
            if values and k in values:
                v["const"] = values[k]
        ops = [] if v.get("writeOnly") else ["readproperty"]
        if not v.get("readOnly"):
            ops.append("writeproperty")
        form = {"href": f"properties/{k}", "op": ops}
        if v.get("contentMediaType"):
            form["contentType"] = v["contentMediaType"]
        out[k] = v | {"forms": [form]}

    def fill(x):
        if isinstance(x, str):
            for a, b in (("{{API}}", api), ("{{EDGE}}", edge), ("{{PORT}}", port)):
                x = x.replace(a, b)
            return x
        return x

    td = {k: fill(v) for k, v in m.items() if k not in ("@type", "links", "version", "properties", "events", "tm:optional")}
    td |= {"title": title, "version": {"instance": p["version"], "model": p["version"]},
           "links": [{"rel": "type", "href": f"{api}/api/v1/tm/{p['id']}?version={p['version']}", "type": "application/tm+json"}],
           "properties": out}
    return td


def problems(metrics: dict, pkgs: list[dict]) -> list[str]:
    """wot/ up to date with the YAML, and valid against the W3C schemas."""
    import jsonschema

    def check(kind: str, doc: dict, where: str) -> list[str]:
        s = json.loads((ROOT / "schema" / "w3c" / f"{kind}-json-schema-validation.json").read_text())
        return [f"{where}: {e.message[:200]} at {'/'.join(map(str, e.path))}"
                for e in jsonschema.Draft7Validator(s).iter_errors(doc)]

    errs, want = [], models(metrics, pkgs)
    for name, m in want.items():
        errs += check("tm", m, f"wot/{name}")
        f = OUT / name
        if not f.is_file() or f.read_text() != text(m):
            errs.append(f"wot/{name}: out of date, run python3 tools/fb.py wot")
    errs += [f"wot/{f.name}: no such package" for f in OUT.glob(f"*{EXT}") if f.name not in want]
    for p in pkgs:
        td = description(metrics, p, api="https://api.example.com", edge="edge", port="port", title=p["name"])
        errs += check("td", td, f"{p['id']}: Thing Description")
    return errs


def write(metrics: dict, pkgs: list[dict]) -> list[str]:
    OUT.mkdir(exist_ok=True)
    want = models(metrics, pkgs)
    for f in OUT.glob(f"*{EXT}"):
        if f.name not in want:
            f.unlink()
    for name, m in want.items():
        (OUT / name).write_text(text(m))
    return sorted(want)
