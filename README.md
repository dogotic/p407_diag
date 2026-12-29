# p407: dijagnostika za Peugeot 407

Desktop aplikacija za Linux koja preko CAN sabirnice čita podatke iz Peugeota 407 (2.0 HDi, 2008.):
BSI, motor, ABS i ostala računala. Qt 6 (C++/QML) i SocketCAN.

**Na autu mijenja samo jedno: briše greške, i to tek kad to izričito potvrdiš.** Ne mijenja konfiguraciju
i ne pokreće aktuatore. Svaki drugi zahtjev mora biti na popisu dopuštenih za čitanje
(`KwpLink::isReadOnly`), sve ostalo se odbija prije slanja.

![Pregled s oba para spojena](docs/pregled.png)

## Mogućnosti

- oko 460 parametara BSI-a uživo: napajanje, vrata, svjetla, gorivo, temperature, servis, ključevi…
- promet s CAN IS: okretaji, brzina, kotači, kočnice i ostali signali, samo slušanjem
- SYSTEM SCAN odabranog para i popis računala spremljen po VIN-u, da se ne skenira svaki put
- brisanje grešaka po računalu, uz zapis prije brisanja i ponovno čitanje poslije
- skeniranje do 26 računala: broj dijela i greške, uz povijest (što je novo, a što nestalo)
- odabir računala s popisa: čitanje njegovih grešaka, vrijednosti uživo i graf (motor, ABS, klima, airbag…)
- zapis promjena s vlastitim oznakama, npr. „upalio kratka svjetla“
- graf zadnjih sat vremena i snimanje u CSV
- automatsko prepoznavanje na kojim si pinovima, s jednim ili dva CAN adaptera

![Računala i greške](docs/racunala.png)

*Slike su snimljene uz simulirana računala.*

## Status

| Što | Provjereno |
|---|---|
| BSI uživo i čitanje BSI grešaka | na autu |
| Slušanje CAN IS | na snimci iz auta |
| Automatsko prepoznavanje, skeniranje, dva adaptera | samo na virtualnom CAN-u |
| Dijagnostičke zone motora i ABS-a | samo na virtualnom CAN-u |
| Vrijednosti uživo ostalih računala | samo na virtualnom CAN-u |
| Brisanje grešaka | samo na virtualnom CAN-u |

Rađeno za jedan auto: BSI 9664058780, motor Delphi DCM3.4, ABS Bosch ESP 8.1. Na drugim PSA autima iz
tog doba (AEE2004) dio će možda raditi, ali nije isprobano. Raspored parametara čita se iz samog
BSI-a; ako se ne poklapa, prikazuje se sirovi zapis.

## Izgradnja

Treba Linux, CMake 3.21+, Ninja, C++20 prevoditelj i **Qt 6.10+** (Quick, Quick Controls, Test).

```bash
cmake -B build -G Ninja -DCMAKE_PREFIX_PATH=$HOME/Qt/6.12.0/gcc_64
cmake --build build
./build/p407
```

Ako je Qt instaliran iz paketa distribucije, `CMAKE_PREFIX_PATH` ne treba.

## Spajanje na auto

Adapter mora raditi sa SocketCAN-om (npr. PCAN-USB, ili CANable s firmwareom `candleLight`), bez
uključenog otpornika od 120 Ω.

| Par | CAN-H (DB9 pin 7) | CAN-L (DB9 pin 2) | Što je tamo |
|---|---|---|---|
| Dijagnostički CAN | OBD 3 | OBD 8 | BSI i kabinska računala |
| CAN IS | OBD 6 | OBD 14 | motor, ABS/ESP, servo |

Masa: OBD 4 ili 5 na DB9 pin 3. Raspored DB9 vrijedi za PCAN-USB.

Boje žica na korištenom kabelu („30CM Male to color bare wire OBD Cable“):

| OBD pin | Boja | Kamo |
|---|---|---|
| 3 | ljubičasta | CAN-H, prvi par |
| 8 | crno-bijela | CAN-L, prvi par |
| 6 | zelena | CAN-H, drugi par |
| 14 | zeleno-bijela | CAN-L, drugi par |
| 4 ili 5 | narančasta ili svijetloplava | masa |
| **16** | **crvena** | **stalnih 12 V: izoliraj, ne spajaj** |

Boje se razlikuju od proizvođača do proizvođača: prije spajanja multimetrom prozvoni svaki pin.

```bash
sudo modprobe can-isotp
sudo ip link set can0 up type can bitrate 500000
```

Uključi kontakt, pokreni aplikaciju i klikni **Spoji**. S jednim adapterom možeš prebaciti žice na
drugi par i aplikacija će ga sama naći; s dva rade oba para odjednom, svejedno koji je `can0`.

### Sigurnost

- **Dijagnostika samo dok auto stoji.** Kad je spojen CAN IS, aplikacija prati brzinu i sama zatvara
  sesije čim auto krene. **Sa samo 3/8 brzinu ne vidi**, pa na to paziš sam.
- Oba para rade na 500 kbit/s. Aplikacija to ne provjerava, a krivi bitrate na 6/14 može upaliti
  lampice i spremiti greške.
- Žice prebacuj s ugašenim kontaktom. Na OBD pinu 16 je stalnih 12 V: izoliraj ga.
- Koristiš na vlastitu odgovornost.

## Korištenje

| Stranica | Sadržaj |
|---|---|
| Računala | skeniranje; za odabrano računalo čitanje i brisanje grešaka, njegovi parametri i graf |
| Pregled | odabrani parametri; dodaješ ih znakom ☆ u parametrima računala |
| Promjene | što se kada promijenilo, uz vlastite oznake |

**Parametri i graf** pripadaju računalu: odaberi ga na popisu, a mjerenja na njegov graf dodaj znakom ∿.
Na 6/14 se uz dijagnostičke vrijednosti vidi i sve što računalo samo šalje po CAN-u, bez skeniranja i bez
klika na „Čitaj uživo“; računalo koje se čuje pojavi se na popisu s oznakom „nije skenirano“. Signali senzora i
računala kojih nema na popisu prikazani su kod najbližeg, npr. kut volana kod ABS-a. Kod BSI-a „Čitaj samo
ovu grupu“ ubrzava osvježavanje odabrane grupe.

**SYSTEM SCAN.** Odaberi CAN_1 (6/14) ili CAN_2 (3/8). Aplikacija se po potrebi sama spoji, pričeka taj par
i skenira ga. Završeno skeniranje zamijeni spremljeni popis samo za taj par; prekinuto ga ne zamjenjuje.
VIN se na 3/8 pročita sam iz BSI-a, a na 6/14 ga upiši. Ako skeniraš prije nego se VIN zna, popis se
spremi čim ga upišeš. Sljedeći put učitaj auto po VIN-u i klikni **Spoji**, bez skeniranja.

**Brisanje grešaka.** Kontakt uključen, motor ugašen, auto stoji. Greške se prvo pročitaju i zapišu; ako se
ne mogu pročitati, ne brišu se. Greška koja se odmah vrati znači da je kvar i dalje prisutan.

**Vrijednosti uživo.** Raspored podataka ovisi o softveru računala. Ako je broj softvera na popisu,
vrijednosti se čitaju po njegovu rasporedu. Ako nije, raspored se bira po duljini odgovora, a aplikacija
upozori da vrijednosti nisu potvrđene; što se ni tako ne poklapa, prikazuje se sirovo. Uživo se čita
jedno po jedno računalo. Dok se čita računalo na 3/8, podaci BSI-a miruju.

Opcije naredbenog retka: `./build/p407 --help`.

Gdje se što sprema:

- `~/.local/share/p407/p407/`: raspored parametara BSI-a
- `~/.p407diag/auti/`: `<VIN>.json` (popis računala) i `<VIN>_greske.jsonl` (povijest grešaka)
- `Dokumenti/p407/`: CSV snimke (početno stanje pa promjene; bez VIN-a i konfiguracije)

## Rad bez auta i testovi

```bash
ctest --test-dir build -j9 --output-on-failure
```

Aplikacija protiv simuliranog BSI-a:

```bash
tests/with_vcan.sh sh -c '
  python3 tools/reader.py sim -i vcan0 -f tests/fixtures/bsi_sim.json &
  ./build/p407 -c; kill $!'
```

Oboje radi bez `sudo`-a i ne dira pravi `can0`: `with_vcan.sh` stvara virtualna sučelja u izoliranom
mrežnom prostoru. Ako moduli nisu učitani: `sudo modprobe -a vcan can-raw can-isotp`.

## Struktura

| Direktorij | Sadržaj |
|---|---|
| `src/` | jezgra (dekoder, ISO-TP, radne niti) i veza prema QML-u |
| `qml/` | sučelje |
| `data/` | definicije parametara, signala, računala i grešaka; hrvatski prijevod |
| `tests/` | testovi i očišćene snimke |
| `tools/` | izvoz podataka i `reader.py`, čitač i simulator za naredbeni redak |

Prijevodi su u `data/prijevod_hr.json`; što nije prevedeno, prikazuje se na engleskom. Vlastite
snimke prije objave očisti: `tools/sanitize_fixture.py` zamijeni VIN i izbaci nepoznate zone.

## Izvor podataka i licenca

Definicije u `data/` i tablice u `tools/reader.py` izvedene su iz projekta
[PSA-RE](https://github.com/prototux/PSA-RE) (Apache-2.0): izdvojen je samo dio za Peugeot 407 i
prebačen u JSON. Tekst licence je u [`licenses/PSA-RE-Apache-2.0.txt`](licenses/PSA-RE-Apache-2.0.txt).

PSA-RE nije dio ovog repozitorija i ne treba za izgradnju. Potreban je samo za ponovno stvaranje
podataka (uz Python paket PyYAML):

```bash
git clone https://github.com/prototux/PSA-RE
python3 tools/export_psa_re.py PSA-RE data
python3 tools/export_ecu_zones.py PSA-RE data
python3 tools/export_live_params.py tools/reader.py data/live_params.json
```

Projekt nije povezan s Peugeotom ni Stellantisom.
