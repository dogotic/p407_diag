#!/usr/bin/env python3
"""Izvezi tablice BCAST i DIAG iz reader.py u data/live_params.json.

Pokretanje: python3 export_live_params.py <put do reader.py> <izlazni json>
"""
import importlib.util
import json
import sys

spec = importlib.util.spec_from_file_location("reader", sys.argv[1])
reader = importlib.util.module_from_spec(spec)
spec.loader.exec_module(reader)


def param(name, bits, signed, factor, offset, unit, invalid):
    p = {"n": name, "b": bits, "t": "sint" if signed else "uint", "f": factor, "o": offset}
    p["v" if isinstance(unit, dict) else "u"] = unit
    if invalid is not None:
        p["x"] = invalid
    return p


out = {
    "_source": "github.com/prototux/PSA-RE (Apache-2.0), AEE2004.full, preko reader.py",
    "broadcast": [{"group": g, "params": [{"id": r[0], **param(*r[1:])} for r in rows]}
                  for g, rows in reader.BCAST.items()],
    "diag": [{"title": t, "req": req, "resp": resp, "ident": ident,
              "zones": {z: [param(*r) for r in rows] for z, rows in zones.items()}}
             for t, req, resp, ident, zones in reader.DIAG],
}
with open(sys.argv[2], "w") as f:
    json.dump(out, f, ensure_ascii=False, indent=1)
