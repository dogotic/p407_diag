#!/usr/bin/env python3
"""Izvezi računala, greške i signale CAN IS za Peugeot 407 (D2) iz PSA-RE.

Pokretanje: python3 export_psa_re.py <PSA-RE> <data direktorij>
Stvara ecus.json, dtc_names.json i can_is.json.
"""
import json
import re
import sys
from pathlib import Path

import yaml

load = lambda p: yaml.load(open(p), Loader=getattr(yaml, "CSafeLoader", yaml.SafeLoader))
SOURCE = "github.com/prototux/PSA-RE (Apache-2.0), AEE2004.full, D2"

# Čvor -> naziv. Redoslijed je redoslijed skeniranja. Za motor i ABS samo modeli iz ovog auta.
NODES = {
    "BSI": "BSI", "RBG": "Airbag", "CLIM_AV": "Klima", "AAS": "Parking senzori", "ALARM": "Alarm",
    "RAD": "Radio", "CDPL": "Senzor kiše i svjetla", "EMF": "Višenamjenski zaslon",
    "EDP_C": "Vrata vozača", "EDP_P": "Vrata suvozača", "BRHF": "Prijemnik daljinskog",
    "KML": "Telefon / hands-free", "BTA": "Telematika", "CDC": "CD izmjenjivač",
    "ADDGO": "Aditiv za FAP", "TO1": "Krovni prozor", "BDM_C": "Sjedalo vozača",
    "BDM_P": "Sjedalo suvozača", "ESV": "Motorizirani gepek",
    "CMM": "Motor", "ABS": "ABS / ESP", "DAE": "Servo upravljača", "BVA": "Automatski mjenjač",
    "DSG": "Tlak u gumama", "AFS": "Prednja svjetla (zakretna)", "AMVAR": "Amortizeri",
}
# Pošiljatelji okvira koji nisu među računalima iznad: signal se prikazuje kod računala kojem je najbliži.
NEAREST = {
    "ACCEL_SENSOR": "ABS", "CAV": "ABS", "FSE": "ABS", "ASR": "ABS",
    "PIU": "CMM", "AR2S": "CMM", "SCDT": "CMM", "CGPL": "CMM", "GAS": "CMM", "BEBA": "CMM",
    "ARTIV": "CMM", "ACC": "CMM", "BSM": "CMM", "SBW": "BVA", "BCP": "AFS",
    "BHI": "AMVAR", "CSS": "AMVAR", "CAAR": "AMVAR",
}
ONLY = {"CMM": ["DCM34"], "ABS": ["ESP81"], "BSI": ["BSI"]}


def english(v):
    return re.sub(r"\s+", " ", str(v.get("en", "") if isinstance(v, dict) else v)).strip()


def sender(frame, req):
    """Adresa računala kod kojeg se okvir prikazuje."""
    nodes = frame.get("senders") or ["CMM"]
    # Računala na 3/8 osim BSI-a ne šalju na CAN IS.
    own = [n for n in nodes if n in req and (n == "BSI" or 0x680 <= req[n] < 0x6C0)]
    return req[own[0]] if own else req[NEAREST.get(nodes[0], "BSI")]


def main():
    root, out = Path(sys.argv[1]), Path(sys.argv[2])
    models = load(root / "cars/D2.yml")["versions"]["all"]["ecu_models"]
    ecus, names, req = [], {}, {}
    for node, title in NODES.items():
        entry = None
        for model in ONLY.get(node, models[node]):
            d = root / "diag/AEE2004.full" / node / model
            if not (d / "ecu.yml").exists():
                continue
            ecu = load(d / "ecu.yml")
            addr = next((a for a in ecu.get("addressing", []) if a.get("request_id", 0xFFFF) < 0x800), None)
            if addr:
                if entry is None:
                    entry = {"name": title, "req": addr["request_id"], "resp": addr["response_id"], "uds": False}
                    ecus.append(entry)
                    req[node] = entry["req"]
                entry["uds"] |= "UDS" in ecu["protocols"]
            if entry and (d / "dtcs.yml").exists():
                known = names.setdefault(f"{entry['req']:X}", {})
                for code, v in load(d / "dtcs.yml").items():
                    if code == "failure_types":
                        continue
                    text = english(v.get("display_name", ""))
                    # Više mogućih modela na istoj adresi: pokaži oba opisa.
                    if text and text not in known.get(code, ""):
                        known[code] = f"{known[code]} / {text}" if code in known else text
    for e in ecus:
        e["powertrain"] = 0x680 <= e["req"] < 0x6C0     # CAN IS, pinovi 6/14
        e["sessions"] = ["81"] if e["powertrain"] else ["10c0"]
        if e.pop("uds") and e["req"] not in (0x6A8, 0x6AD):
            e["sessions"].append("1003")

    frames, skipped = [], 0
    for f in sorted((root / "buses/AEE2004.full/HS.IS").glob("*.yml")):
        y = load(f)
        if not re.fullmatch(r"[0-9A-F]{3}", f.stem):    # isti ID, više mogućih okvira
            skipped += 1
            continue
        params = []
        for name, s in (y.get("signals") or {}).items():
            m = re.fullmatch(r"(\d+\.\d)(?:-(\d+\.\d))?", str(s.get("bits", "")))
            if s.get("unused") or "mux" in s or "type" not in s or not m:
                skipped += 1
                continue
            p = {"n": name.replace("_", " ").capitalize(), "d": english(s.get("comment", "")),
                 "b": f"{m[1]}-{m[2] or m[1]}", "t": s["type"]}
            for src, dst in (("factor", "f"), ("offset", "o"), ("units", "u"), ("invalid", "x")):
                if src in s:
                    p[dst] = english(s[src]) if src == "units" else s[src]
            if s.get("values"):
                p["v"] = {str(int(k)): english(v) for k, v in s["values"].items() if isinstance(k, int)}
            params.append(p)
        if params:
            frames.append({"id": y["id"], "ecu": sender(y, req), "name": y["name"].replace("_", " ").lower(), "params": params})


    def save(name, data):
        (out / name).write_text(json.dumps(data, ensure_ascii=False, separators=(",", ":")) + "\n")


    save("ecus.json", {"_source": SOURCE, "ecus": ecus})
    save("dtc_names.json", {"_source": SOURCE, **names})
    save("can_is.json", {"_source": SOURCE, "frames": frames})
    print(len(ecus), "računala,", sum(map(len, names.values())), "opisa grešaka,", len(frames), "okvira,",
          sum(len(f["params"]) for f in frames), "signala, preskočeno", skipped)


if __name__ == "__main__":
    main()
