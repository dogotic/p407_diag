#!/usr/bin/env python3
"""PSA BSI preko ISO-TP: čitanje pravog i simulacija na stolu.

  bsi.py dump   pročitaj sve 21xx zone s pravog BSI-a u bsi.json (samo čita)
  bsi.py dtc    pročitaj greške (samo čita, ne briše)
  bsi.py params pročitaj i prevedi parametre BSI-a (treba bsi_params.json)
  bsi.py live   parametri motora i ABS-a iz redovnog prometa (samo sluša)
  bsi.py live --diag   isto + dijagnostičke zone (auto mora stajati!)
  bsi.py sim    glumi BSI, odgovara iz ugrađene tablice + bsi.json

Za drugi ECU: --req 6AD --resp 68D --session 81
dtc bez --session sam proba 81, 10c0 i 1003.
"""
import argparse
import json
import os
import re
import socket
import struct
import sys
import time

BASE = {
    "10c0": "50c0",            # KWP sesija
    "81": "c1",
    "82": "c2",
    "1003": "5003003201f4",    # UDS sesija
    "3e": "7e",                # tester present
    "3e00": "7e00",
    "3e80": None,              # bez odgovora
    "17ff00": "5700",          # nema grešaka (KWP)
    "190209": "5902ff",        # nema grešaka (UDS)
}


def open_sock(iface, rx, tx):
    s = socket.socket(socket.AF_CAN, socket.SOCK_DGRAM, socket.CAN_ISOTP)
    s.bind((iface, rx, tx))
    return s


def ask(s, req):
    """Pošalji zahtjev, vrati odgovor kao hex ili None na timeout."""
    sid = req[:2]
    ok = f"{int(sid, 16) + 0x40:02x}"
    if sid == "21":            # odgovor mora biti za istu zonu, ne zakašnjeli od prošle
        ok += req[2:4]
    s.send(bytes.fromhex(req))
    end = time.monotonic() + 5
    while time.monotonic() < end:
        try:
            a = s.recv(4095).hex()
        except OSError:        # timeout ili prekinut ISO-TP prijenos
            return None
        if a == f"7f{sid}78":  # response pending
            continue
        if a.startswith((ok, f"7f{sid}")):
            return a
    return None


def dump(a):
    s = open_sock(a.iface, a.resp, a.req)
    s.settimeout(3)   # BSI zna kasniti
    r = ask(s, a.session or "10c0")
    print("sesija:", r)
    if not r or r.startswith("7f"):
        raise SystemExit("Sesija nije otvorena: provjeri kontakt, bitrate, pinove.")
    out = {}
    try:
        for z in range(256):
            q = f"21{z:02x}"
            r = ask(s, q)
            if r and r.startswith("61"):
                out[q] = r
                print(q, "->", r)
            elif r is None:
                print(q, "-> timeout")
    except KeyboardInterrupt:
        print("\nprekinuto, spremam što imam")
    if not out:
        raise SystemExit("Nijedna zona nije pročitana, ništa nije spremljeno.")
    with open(a.file, "w") as f:
        json.dump(out, f, indent=1)
    print(f"{len(out)} zona -> {a.file}")


def dtc_name(hi, lo):
    return f"{'PCBU'[hi >> 6]}{(hi >> 4) & 3}{hi & 0xF:X}{lo:02X}"


def dtc(a):
    s = open_sock(a.iface, a.resp, a.req)
    s.settimeout(1)
    for ses in [a.session] if a.session else ["81", "10c0", "1003"]:
        r = ask(s, ses)
        print("sesija", ses, "->", r)
        if r and not r.startswith("7f"):
            break
    else:
        raise SystemExit("Sesija nije otvorena.")
    uds = ses == "1003"
    q = "190209" if uds else "17ff00"
    r = ask(s, q)
    print(q, "->", r)
    if not r or r.startswith("7f"):
        raise SystemExit("ECU nije vratio greške.")
    raw = bytes.fromhex(r)
    # KWP: 57 broj [hi lo status]...   UDS: 59 02 maska [hi lo tip status]...
    data, n = (raw[3:], 4) if uds else (raw[2:], 3)
    if not uds and len(raw) > 1 and len(data) != raw[1] * 3:
        print(f"!! ECU javlja {raw[1]} grešaka u {len(data)} bajtova; format nepoznat, ne dekodiram")
        if raw[1] and len(data) % raw[1] == 0:
            n = len(data) // raw[1]
            for i in range(0, len(data), n):
                print(f"  sirovo {data[i:i + n].hex(' ').upper()}")
        return
    if not data:
        print("Nema grešaka.")
    for i in range(0, len(data) - n + 1, n):
        e = data[i:i + n]
        extra = f"-{e[2]:02X}" if uds else ""
        print(f"  {dtc_name(e[0], e[1])}{extra}  (sirovo {e[:n - 1].hex().upper()}, status {e[-1]:02X})")


# ---- live ----
# Rasporedi: github.com/prototux/PSA-RE, AEE2004 (Peugeot 407).
# (naziv, "bajt.bit-bajt.bit", signed, faktor, offset, jedinica ili {vrijednost: tekst}, nevažeće)
NY = {0: "ne", 1: "DA"}
BCAST = {
    "MOTOR": [
        (0x208, "Okretaji", "1.7-2.0", 0, .125, 0, "rpm", 0xFFFF),
        (0x208, "Moment", "3.7-3.0", 0, 2, -100, "Nm", 0xFF),
        (0x208, "Papučica gasa", "4.7-4.0", 0, .5, 0, "%", 0xFF),
        (0x488, "Temp. rashladne", "1.7-1.0", 0, 1, -40, "°C", 0xFF),
        (0x412, "Temp. ulja", "6.7-6.0", 0, 1, -40, "°C", 0xFF),
        (0x488, "Zadani ler", "3.7-3.0", 0, 8, 0, "rpm", 0xFF),
        (0x588, "Opterećenje", "5.7-5.0", 0, .392, 0, "%", None),
        (0x348, "Ventilator", "8.5-8.0", 0, 2, 0, "%", 0x3F),
        (0x348, "Lampica motora", "7.2-7.2", 0, 1, 0, NY, None),
        (0x588, "Alarm tlaka ulja", "3.0-3.0", 0, 1, 0, NY, None),
    ],
    "ABS/ESP": [
        (0x38D, "Brzina", "1.7-2.0", 0, .01, 0, "km/h", 0xFFFF),
        (0x44D, "Prednji kotači (prosjek)", "1.7-2.0", 0, .01, 0, "km/h", 0xFFFF),
        (0x44D, "Stražnji lijevi", "3.7-4.0", 0, .01, 0, "km/h", 0xFFFF),
        (0x44D, "Stražnji desni", "5.7-6.0", 0, .01, 0, "km/h", 0xFFFF),
        (0x3CD, "Papučica kočnice", "5.6-5.6", 0, 1, 0, NY, None),
        (0x3CD, "Tlak kočnica", "6.7-7.4", 0, .1, -55, "bar", 0xFFF),
        (0x3CD, "Bočno ubrzanje", "1.7-2.0", 1, .05, 0, "m/s²", 0x7FFF),
        (0x3CD, "Zakretanje (yaw)", "3.7-4.0", 1, .1, 0, "°/s", 0x7FFF),
        (0x305, "Kut volana", "1.7-2.0", 1, .1, 0, "°", 0x7FFF),
        (0x50D, "Napon na ABS-u", "6.7-6.0", 0, .05, 7, "V", 0xFF),
        (0x50D, "Greška ABS-a", "1.6-1.6", 0, 1, 0, NY, None),
        (0x50D, "Istrošene pločice", "1.2-1.2", 0, 1, 0, NY, None),
        (0x50D, "Nizak nivo ulja kočnica", "1.1-1.1", 0, 1, 0, NY, None),
        (0x34D, "ESP regulira", "7.4-7.4", 0, 1, 0, NY, None),
    ],
    "OSTALO": [
        (0x612, "Gorivo u rezervoaru", "4.7-4.0", 0, .5, 0, "L", 0xFF),
        (0x412, "Ručna", "1.3-1.3", 0, 1, 0, NY, None),
    ],
}
# (naslov, zahtjev, odgovor, kraj 21FE, {zona: parametri}); raspored vrijedi samo za taj model
DIAG = [
    ("MOTOR DCM3.4 (dijagnostika)", 0x6A8, 0x688, "672056", {
        "c2": [
            ("Napon akumulatora", "19.7-19.0", 0, .100392, 0, "V", None),
            ("Temp. rashladne", "2.7-2.0", 0, 1, -50, "°C", None),
            ("Tlak klime", "18.7-18.0", 0, .156863, 0, "bar", None),
        ],
        "c3": [
            ("Tlak raila zadani", "3.7-4.0", 0, .0381476, 0, "bar", None),
            ("Tlak raila izmjereni", "5.7-6.0", 0, .0381476, 0, "bar", None),
            ("Ubrizgana količina", "9.7-10.0", 0, .00389105, 0, "mg/takt", None),
            ("Korekcija dizne 1", "11.7-11.0", 0, 3.92157, -500, "µs", None),
            ("Korekcija dizne 2", "14.7-14.0", 0, 3.92157, -500, "µs", None),
            ("Korekcija dizne 3", "12.7-12.0", 0, 3.92157, -500, "µs", None),
            ("Korekcija dizne 4", "13.7-13.0", 0, 3.92157, -500, "µs", None),
            ("Temp. goriva", "15.7-15.0", 0, 1, -50, "°C", None),
        ],
        "c5": [
            ("Atmosferski tlak", "3.7-3.0", 0, 11.7647, 0, "mbar", None),
            ("Tlak turbine zadani", "4.7-4.0", 0, 11.7647, 0, "mbar", None),
            ("Tlak turbine izmjereni", "5.7-5.0", 0, 11.7647, 0, "mbar", None),
        ],
        "c6": [
            ("FAP čađa", "42.7-42.0", 0, .392157, 0, "%", None),
            ("FAP razlika tlaka", "6.7-7.0", 0, .030518, -1000, "mbar", None),
            ("FAP temp. ispred", "4.7-5.0", 0, .0155642, -20, "°C", None),
            ("Od zadnje regeneracije", "15.7-16.0", 0, 1, 0, "km", None),
        ],
    }),
    ("ABS ESP 8.1 (dijagnostika)", 0x6AD, 0x68D, "645657", {
        "c0": [
            ("Prednji lijevi", "5.7-6.0", 0, .01, 0, "km/h", None),
            ("Prednji desni", "7.7-8.0", 0, .01, 0, "km/h", None),
            ("Stražnji lijevi", "1.7-2.0", 0, .01, 0, "km/h", None),
            ("Stražnji desni", "3.7-4.0", 0, .01, 0, "km/h", None),
            ("Napon", "10.7-10.0", 0, .1, 0, "V", None),
            ("Stop prekidač", "11.7-11.0", 0, 1, 0, NY, None),
        ],
    }),
]


def field(data, bits, signed, factor, offset, unit, invalid):
    """Izvuci polje; bajtovi broje od 1, bit 7 je najviši."""
    b1, h, b2, l = map(int, re.match(r"(\d+)\.(\d)-(\d+)\.(\d)$", bits).groups())
    end = b2 * 8 - l
    width = end - ((b1 - 1) * 8 + 7 - h)
    if end > len(data) * 8:
        return "-"
    v = int.from_bytes(data, "big") >> (len(data) * 8 - end) & ((1 << width) - 1)
    if v == invalid:
        return "nema podatka"
    if signed and v >> (width - 1):
        v -= 1 << width
    if isinstance(unit, dict):
        return unit.get(v, f"0x{v:X}")
    v = v * factor + offset
    dec = 0 if factor in (1, 2, 8) or factor > 1 else 1 if factor >= .05 else 2
    return f"{v:.{dec}f} {unit}"


def diag_open(iface):
    ecus = []
    for title, req, resp, ident, zones in DIAG:
        s = open_sock(iface, resp, req)
        s.settimeout(.5)
        r = ask(s, "81")
        if not r or r.startswith("7f"):
            ecus.append([title, None, {}, {}, f"sesija 81 -> {r}"])
            continue
        fe = ask(s, "21fe") or ""
        if not fe.endswith(ident):
            ask(s, "82")
            ecus.append([title, None, {}, {}, f"drugi model ({fe[-6:] or 'bez ident.'}), ne dekodiram"])
            continue
        # neke zone traže i transmissionMode 01 (KWP: pošalji jednom)
        use, bad = {}, []
        for z in zones:
            tries = [(q, ask(s, q)) for q in (f"21{z}", f"21{z}01")]
            good = [q for q, a in tries if a and a.startswith(f"61{z}")]
            if good:
                use[z] = good[0]
            else:
                bad.append(", ".join(f"{q} -> {a}" for q, a in tries))
        ecus.append([title, s, use, zones, "; ".join(bad)])
    return ecus


def live(a):
    c = socket.socket(socket.AF_CAN, socket.SOCK_RAW, socket.CAN_RAW)
    ids = {p[0] for rows in BCAST.values() for p in rows}
    c.setsockopt(socket.SOL_CAN_RAW, socket.CAN_RAW_FILTER,
                 b"".join(struct.pack("=II", i, 0x7FF | 0xC0000000) for i in ids))
    c.bind((a.iface,))
    ecus = diag_open(a.iface) if a.diag else []
    last = {}
    try:
        while True:
            end = time.monotonic() + (1.5 if a.once else .5)
            while (left := end - time.monotonic()) > 0:
                c.settimeout(left)
                try:
                    f = c.recv(16)
                except TimeoutError:
                    break
                cid, n = struct.unpack("=IB", f[:5])
                last[cid & 0x7FF] = f[8:8 + n]
            out = []
            for title, rows in BCAST.items():
                out.append(f"--- {title}")
                for cid, name, *spec in rows:
                    v = field(last[cid], *spec) if cid in last else f"nema okvira {cid:03X}"
                    out.append(f"  {name:<26}{v}")
            for title, s, use, zones, err in ecus:
                out.append(f"--- {title}")
                for z, q in use.items():
                    r = ask(s, q)
                    d = bytes.fromhex(r)[2:] if r and r.startswith(f"61{z}") else b""
                    for name, *spec in zones[z]:
                        out.append(f"  {name:<26}{field(d, *spec)}")
                if err:
                    out.append(f"  !! {err}")
            if not a.once and sys.stdout.isatty():
                print("\033[H\033[2J", end="")
            print("\n".join(out), flush=True)
            if a.once:
                break
    finally:
        for _, s, *_ in ecus:
            if s:
                ask(s, "82")   # zatvori sesiju


# ---- params (BSI) ----
def read_map(s, path):
    """Tablica rasporeda iz BSI-a (servis 35, samo čitanje); sprema se jer se ne mijenja."""
    if os.path.exists(path):
        with open(path) as f:
            return json.load(f)
    raw = {}
    for root in ("b0", "c0", "d0"):
        raw[root] = []
        for n in range(1, 64):
            q = f"35{root}0000{n:02x}11"
            r = ask(s, q)
            print(q, "->", r)
            if r and r not in raw[root]:
                raw[root].append(r)
            else:
                break
            if r.startswith("7f") or r[4:6] == "ff":
                break
    if any(b.startswith("75") for v in raw.values() for b in v):
        with open(path, "w") as f:
            json.dump(raw, f, indent=1)
    return raw


def unpack(data, idx, defs):
    """Složi parametre po redu: <8 bita od najnižeg bita, veći od početka bajta. None = ne poklapa se."""
    pos, bit, out = 0, 0, []
    for i in idx:
        p = defs.get(str(i))
        if not p:
            return None
        if p["l"] < 8:
            if bit + p["l"] > 8:
                pos, bit = pos + 1, 0
            if pos >= len(data):
                return None
            out.append((p, data[pos] >> bit & ((1 << p["l"]) - 1)))
            bit += p["l"]
        else:
            if bit:
                pos, bit = pos + 1, 0
            n = p["l"] // 8
            if pos + n > len(data):
                return None
            out.append((p, int.from_bytes(data[pos:pos + n], "big")))
            pos += n
    return out if pos + (bit > 0) == len(data) else None


def pretty(p, v):
    n = p.get("l", 0)
    if v == p.get("x") or n >= 8 and p["t"] == "uint" and v == (1 << n) - 1:
        return "nema podatka"
    if str(v) in p.get("v", {}):
        return p["v"][str(v)]
    if p["t"] in ("uint", "sint"):
        return f"{round(v * p.get('f', 1) + p.get('o', 0), 3):.10g} {p.get('u', '')}".strip()
    return f"0x{v:X}"


def params(a):
    here = os.path.dirname(os.path.abspath(__file__))
    with open(os.path.join(here, "..", "data", "bsi_params.json")) as f:
        defs = json.load(f)
    s = open_sock(a.iface, a.resp, a.req)
    s.settimeout(3)   # BSI zna kasniti
    r = ask(s, a.session or "10c0")
    print("sesija:", r)
    if not r or r.startswith("7f"):
        raise SystemExit("Sesija nije otvorena: provjeri kontakt i da si na 3/8.")
    raw = read_map(s, "bsi_map.json")
    zones = {}
    for z in [*defs["fixed"], *defs["mapped"]]:
        r = ask(s, f"21{z}")
        if r and r.startswith("61"):
            zones[z] = bytes.fromhex(r)[2:]
    # 75 <root> <80/FF zadnji> 00 00 <n> <duljina> podaci... <crc16>; zapisi: zona, parametri..., FF
    best = {}
    for root, blocks in raw.items():
        body = b""
        for b in map(bytes.fromhex, blocks):
            if b[0] == 0x75 and len(b) > 7:
                body += b[7:7 + b[6]]
        for rec in body.split(b"\xff"):
            z = f"{root[0]}{rec[0]:x}" if rec and rec[0] < 16 else ""
            if z in zones and z in defs["mapped"]:
                vals = unpack(zones[z], rec[1:], defs["mapped"][z])
                if vals:
                    best[z] = vals
    out = []
    for z in sorted(zones):
        out.append(f"--- 21{z.upper()}")
        d = zones[z]
        if z == "b0":
            out.append(f"  VIN = {d.decode('ascii', 'replace')}")
        elif z in defs["fixed"]:
            for p in defs["fixed"][z]:
                b1, h, b2, l = map(int, re.split(r"[.-]", p["b"]))
                end = b2 * 8 - l
                if end <= len(d) * 8:
                    w = end - ((b1 - 1) * 8 + 7 - h)
                    v = int.from_bytes(d, "big") >> (len(d) * 8 - end) & ((1 << w) - 1)
                    out.append(f"  {p['n']} = {pretty(p, v)}")
        elif z in best:
            out += [f"  {p['n']} = {pretty(p, v)}" for p, v in best[z]]
        else:
            out.append(f"  raspored nepoznat, sirovo: {d.hex(' ')}")
    out.append("--- tablica (servis 35)")
    out += [f"  {root}: {b}" for root, blocks in raw.items() for b in blocks]
    n = sum(z in defs["mapped"] for z in zones)
    out.append(f"\nRaspored pogođen za {len(best)} od {n} promjenjivih zona.")
    print("\n".join(out))
    with open("bsi_params.txt", "w") as f:
        f.write("\n".join(out) + "\n")
    print("Spremljeno u bsi_params.txt")


def load(path):
    """Ugrađena tablica + JSON; čita se svaki put pa se može mijenjati u letu."""
    t = dict(BASE)
    if os.path.exists(path):
        try:
            with open(path) as f:
                t.update({k.replace(" ", "").lower(): v for k, v in json.load(f).items()})
        except ValueError as e:
            print("!! loš JSON:", e)
    return t


def sim(a):
    s = open_sock(a.iface, a.req, a.resp)
    if not os.path.exists(a.file):
        print(f"{a.file} ne postoji, koristim samo ugrađenu tablicu")
    print(f"slušam {a.req:03X}, odgovaram na {a.resp:03X}")
    while True:
        try:
            raw = s.recv(4095)
        except OSError as e:
            print("!! ISO-TP:", e)
            continue
        if not raw:
            continue
        q = raw.hex()
        t = load(a.file)
        known = q in t
        r = t[q] if known else f"7f{raw[0]:02x}11"
        if a.verbose or raw[0] != 0x3E:
            print(time.strftime("%H:%M:%S"), q, "->", r, "" if known else "  <-- NEPOZNATO")
        if r:
            try:
                s.send(bytes.fromhex(r))
            except (OSError, ValueError) as e:
                print("!! slanje:", e)


def main():
    p = argparse.ArgumentParser(description=__doc__,
                                formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("mode", choices=["dump", "dtc", "live", "params", "sim"])
    p.add_argument("-i", "--iface", default="can0")
    p.add_argument("-f", "--file", default="bsi.json")
    p.add_argument("--req", type=lambda x: int(x, 16), default=0x752)
    p.add_argument("--resp", type=lambda x: int(x, 16), default=0x652)
    p.add_argument("--session", help="zahtjev za sesiju (dump: 10c0 ako nije zadan)")
    p.add_argument("-v", "--verbose", action="store_true", help="prikaži i 3E")
    p.add_argument("--diag", action="store_true", help="live: čitaj i dijagnostičke zone")
    p.add_argument("--once", action="store_true", help="live: ispiši jednom i izađi")
    a = p.parse_args()
    try:
        {"dump": dump, "dtc": dtc, "live": live, "params": params, "sim": sim}[a.mode](a)
    except KeyboardInterrupt:
        print()


if __name__ == "__main__":
    main()
