# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

Linux desktop app (Qt 6.10+, C++20/QML, SocketCAN) that reads live data and faults from one specific Peugeot 407 over CAN. UI text, comments, README and commit messages are in Croatian; identifiers are in English.

## Commands

```bash
cmake -B build -G Ninja -DCMAKE_PREFIX_PATH=$HOME/Qt/6.12.0/gcc_64
cmake --build build
ctest --test-dir build -j9 --output-on-failure

ctest --test-dir build -R vcan.scansEcus --output-on-failure   # one vcan scenario
./build/tst_core bsiMatchesReference                           # one core test
tests/with_vcan.sh ./build/tst_vcan scansEcus                  # vcan scenario directly
```

Run the app without a car, against a simulated BSI (add `--screenshot out.png` to save the window and exit; `--page 0-4` picks the tab):

```bash
tests/with_vcan.sh sh -c '
  python3 tools/reader.py sim -i vcan0 -f tests/fixtures/bsi_sim.json &
  ./build/p407 -c; kill $!'
```

`with_vcan.sh` creates `vcan0`/`vcan1` in an isolated network namespace: no sudo, and the real `can0` is not visible. It exits 77 if vcan or user namespaces are unavailable, and ctest then reports the test as **skipped**, so check for skips. Missing modules: `sudo modprobe -a vcan can-raw can-isotp`.

A new `tst_vcan` scenario must also be added to the `foreach(scenario ...)` list in `CMakeLists.txt`, or ctest will not run it. The QML has no automated tests.

## Safety invariants

This talks to a real car; these are constraints, not style:

- **Read only.** Every diagnostic request goes through `KwpLink::ask`, which rejects anything not whitelisted in `KwpLink::isReadOnly`. Do not add services that clear faults, write or actuate, and do not send around it.
- **Diagnostics on pins 6/14 only while stationary.** `SpeedGuard` holds the speed from broadcast frame 0x38D. Engine/ABS sessions and scans require `stationary()` (fresh and exactly 0); unknown speed means not allowed. BSI sessions (3/8) close on `moving()`, but with only 3/8 connected the speed is unknown and the app cannot check it.
- **Listen before sending.** `Detector` identifies CAN IS purely by its traffic and only sends a BSI request on an interface that is silent.

## Architecture

The car has two pin pairs, and most of the code is organised around them:

| Pair | Bus | In code |
|---|---|---|
| OBD 3/8 | diagnostic CAN: BSI, cabin ECUs | `DiagWorker` mode `Bsi`, `Backend::m_bsi` |
| OBD 6/14 | CAN IS: engine, ABS | `DiagWorker` mode `Engine`, `Backend::m_is`, plus `BroadcastListener` |

`p407core` (static library, QtCore only, what the tests link) holds the decoder, ISO-TP link, workers, detector and fault history. The `p407` executable adds `Backend`, models, chart and QML.

**Threads.** `Backend` (QML singleton, GUI thread) owns one `DiagWorker` thread per pair, one for `BroadcastListener` and one for `Detector`. Call workers through `QMetaObject::invokeMethod`; results return as signals. `KwpLink::ask` blocks, so `DiagWorker` is a timer-driven state machine: each `step()` makes only a few requests and returns the delay to the next step (-1 stops). `abort()` is an atomic flag callable from another thread to interrupt a pending wait.

**BSI flow.** Open → Ident → Map → Static → Poll. The parameter layout is not hard-coded: it is read from the BSI itself (service 0x35) and cached per part number as `bsi_map_<part>.json` in `~/.local/share/p407/p407/`. `Decoder::setLayout` combines it with the definitions in `data/bsi_params.json`; zones that do not match are shown raw. Engine/ABS zones are decoded only if the ECU's `21FE` reply ends with the expected `ident`.

**Values.** Everything decoded is a `Value` with a stable `key` (`BSI/c9/30`, `IS/208/1.7-2.0`, `DIAG/...`). Keys are persisted in QSettings for pinned/charted parameters and hard-coded in the defaults in `backend.cpp`, so changing the key format breaks both. `Value::name` stays in the original language; `Translation` applies `data/prijevod_hr.json` for display, falling back to the original.

## Data and tools

- `data/*.json` is compiled into the executable as Qt resources; rebuild after changing it. `prijevod_hr.json` is edited by hand; the rest is generated from [PSA-RE](https://github.com/prototux/PSA-RE) by the exporters, so do not edit it directly.
- `data/live_params.json` comes from the `BCAST` and `DIAG` tables in `tools/reader.py`: edit those, then run `python3 tools/export_live_params.py tools/reader.py data/live_params.json`.
- `tools/reader.py` is also the reference decoder: `bsiMatchesReference` compares the C++ output line by line with `tests/fixtures/ocekivano_bsi_params.txt`.
- Car captures can contain the VIN. Only commit ones cleaned with `tools/sanitize_fixture.py`, under `tests/fixtures/`.
- README's status table separates what was verified on the car from what only ran on virtual CAN; keep that distinction honest when changing features.
