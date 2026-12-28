#!/usr/bin/env python3
"""Izvezi žive zone (servis 21) svih računala Peugeota 407 (D2) iz PSA-RE.

Pokretanje: python3 export_ecu_zones.py <PSA-RE> <data direktorij>
Treba ecus.json iz export_psa_re.py; stvara ecu_zones.json:

  {zahtjev: [{model, ident: [zona, prvi bajt, broj bajtova],
              zones: {zona: [{len, d2, p: [parametri]}]},
              sets: [{zona: indeks rasporeda}], parts: {broj: indeks skupa}}]}

Isti ECU ima više inačica softvera s različitim rasporedom. Broj dijela koji ECU sam javi
vodi do skupa, a skup kaže koji raspored vrijedi za koju zonu.
"""
import json
import re
import sys
from fnmatch import fnmatchcase
from pathlib import Path

import yaml

from export_psa_re import NODES, ONLY, SOURCE, english

root, out = Path(sys.argv[1]), Path(sys.argv[2])
load = lambda p: yaml.load(open(p), Loader=getattr(yaml, "CSafeLoader", yaml.SafeLoader))
# Podaci o proizvođaču, a ne mjerenja, iako nisu označeni kao identifikacija.
SKIP = {"80", "81", "82", "87", "8F", "FE"}
# Konfiguracija i neimenovana polja, te ono što ne smije u CSV snimku (VIN, položaj auta).
SKIP_PARAM = re.compile(r"^(Config |Octet\d|Libre|Mp[a-z]|Signature|Zapv|Site$|Number$|Block of data)|\bVIN\b"
                        r"|GPS (latitude|longitude)")


def part_key(part):
    """96 xxxxxx 80 -> xxxxxx: neka računala javljaju samo sredinu broja."""
    p = str(part)
    return p if len(p) == 6 else p[2:8] if len(p) >= 8 else None


def param(name, p):
    m = re.fullmatch(r"(\d+\.\d)(?:-(\d+\.\d))?", str(p.get("bits", "")))
    if not m or p.get("unused") or "mux" in p or "type" not in p or p.get("byte_order"):
        return None
    text = english(p.get("comment", "")) or name.replace("_", " ").capitalize()
    if SKIP_PARAM.search(text):
        return None
    r = {"n": text, "b": f"{m[1]}-{m[2] or m[1]}", "t": p["type"]}
    for src, dst in (("factor", "f"), ("offset", "o"), ("units", "u"), ("invalid", "x")):
        if src in p:
            r[dst] = english(p[src]) if src == "units" else p[src]
    if p.get("values"):
        r["v"] = {str(int(k)): english(v) for k, v in p["values"].items() if isinstance(k, int)}
    return r


def export(node, model):
    d = root / "diag/AEE2004.full" / node / model
    ecu = load(d / "ecu.yml")
    ident = ecu.get("identification", {})
    m = re.fullmatch(r"21 (\w\w)", ident.get("request", ""))
    b = re.fullmatch(r"(\d+)\.7-(\d+)\.0", ident.get("part_number", ""))
    if not m or not b:
        return None
    variants = {k: v for k, v in ecu.get("variants", {}).items() if v.get("parts")}
    d2 = {k for k, v in variants.items() if "D2" in v.get("cars", [])}
    zones, sets, parts = {}, [], {}
    chosen = {v: {} for v in variants}
    for f in sorted((d / "lids").glob("??.yml")):
        y = load(f)
        if f.stem in SKIP or y["kind"] not in ("live", "other"):
            continue
        layouts, taken = [], set()
        # Raspored koji izrijekom navodi inačicu ima prednost pred općim. Alternativa bez
        # inačica ne kaže na što se odnosi, pa se ne koristi.
        alternatives = [a for a in y.get("alternatives", []) if a.get("variants")]
        for lay in sorted([y] + alternatives, key=lambda a: not a.get("variants")):
            params = [r for r in (param(n, p) for n, p in (lay.get("params") or {}).items()) if r]
            pats = lay.get("variants")
            users = [v for v in variants if v not in taken
                     and (not pats or any(fnmatchcase(v, p) for p in pats))]
            if not params or not users:
                continue
            taken.update(users)
            for v in users:
                chosen[v][f.stem.lower()] = len(layouts)
            layouts.append({"len": lay.get("length") or 0, "d2": bool(d2.intersection(users)), "p": params})
        if layouts:
            zones[f.stem.lower()] = layouts
    # Isti broj dijela može biti na više auta: prednost ima 407.
    for v in sorted(variants, key=lambda v: v not in d2):
        if not chosen[v]:
            continue
        if chosen[v] not in sets:
            sets.append(chosen[v])
        for p in variants[v]["parts"]:
            if part_key(p):
                parts.setdefault(part_key(p), sets.index(chosen[v]))
    if not zones:
        return None
    return {"model": model, "ident": [m[1].lower(), int(b[1]), int(b[2]) - int(b[1]) + 1],
            "zones": zones, "sets": sets, "parts": parts}


models = load(root / "cars/D2.yml")["versions"]["all"]["ecu_models"]
reqs = {e["name"]: e["req"] for e in json.load(open(out / "ecus.json"))["ecus"]}
result = {}
for node, title in NODES.items():
    if node == "BSI" or title not in reqs:     # BSI ima vlastiti raspored
        continue
    for model in ONLY.get(node, models[node]):
        if (root / "diag/AEE2004.full" / node / model / "ecu.yml").exists():
            if e := export(node, model):
                result.setdefault(f"{reqs[title]:X}", []).append(e)
(out / "ecu_zones.json").write_text(
    json.dumps({"_source": SOURCE, "ecus": result}, ensure_ascii=False, separators=(",", ":")) + "\n")
for req, ms in result.items():
    print(req, ", ".join(f"{m['model']}: {len(m['zones'])} zona, {len(m['parts'])} softvera" for m in ms))
