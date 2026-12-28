#!/usr/bin/env python3
"""Očisti snimku BSI-a za objavu: izmišljen VIN i samo zone koje aplikacija dekodira.

Pokretanje: python3 sanitize_fixture.py <bsi.json> <izlaz.json>
"""
import json
import re
import sys

FAKE_VIN = b"VF3XXXXXXXXXXXXXX"
KEEP = re.compile(r"2180|21fe|21[bcd].|35.*|10.*|17ff00")
src = json.load(open(sys.argv[1]))
out = {k: v for k, v in src.items() if KEEP.fullmatch(k)}
out["21b0"] = "61b0" + FAKE_VIN.hex()
json.dump(out, open(sys.argv[2], "w"), indent=1)
print(f"{len(out)} od {len(src)} zapisa")
