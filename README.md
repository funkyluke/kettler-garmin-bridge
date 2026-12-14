# Kettler-Garmin-Bridge

ESP32-C3 (SuperMini) im Cockpit eines **Kettler Axos Cross P** (Crosstrainer, Computer UM6786/UM6787).

- Meldet sich per **BLE** an einer **Garmin Fenix 6** als Leistungsmesser (Cycling Power) und Speed/Cadence-Sensor (CSC).
- Empfängt die **Herzfrequenz der Uhr** (HF-Übertragung) über einen aufgesteckten **ESP32-H2** (`firmware-h2/`, per UART an C3 GPIO4) und gibt sie als Pulsimpulse an den Kettler-Pulseingang weiter. Ein einzelner Chip kann bei der Fenix nicht gleichzeitig Sensor sein und HF empfangen.
- Liest Drehzahl (Reed, 1 Impuls/U) und Bremsstufe (Poti-Schleiferspannung) direkt auf der Cockpit-Platine.

## Leistungsmodell
Aus dem kJ-Zähler des Kettler kalibriert (siehe `docs/kalibrierung/`):

    P_kettler ≈ 2,09 W × U/min × Stufe   (Stoffwechsel, wie der kJ-Zähler)
    P_mech    ≈ 0,50 W × U/min × Stufe   (an Garmin, ~24 % Wirkungsgrad)

## Struktur
- `docs/hardware/` – Schaltplan, Pinbelegung, Teileliste
- `docs/kalibrierung/` – Messdaten und Fit des Leistungsmodells
- `firmware/` – ESP-IDF-Projekt (v5.3, NimBLE)

## Status
- [x] Signale am Kettler geklärt
- [x] Leistungsmodell
- [x] Schaltplan v1
- [x] Firmware v0 (baut, noch nicht auf Hardware getestet)
- [ ] Einbau und Praxistest

## Firmware bauen und flashen
    cd firmware
    idf.py set-target esp32c3
    idf.py build
    idf.py -p COMx flash monitor

Pins und WLAN-Zugang über `idf.py menuconfig` → *Kettler Bridge* (Standard: Reed GPIO10, Schleifer GPIO0, HF-Ausgang GPIO7, LED GPIO8, HF vom H2 GPIO4; AP `KettlerBridge` / `kettler123`).

## Inbetriebnahme
1. Mit dem WLAN `KettlerBridge` verbinden und `http://192.168.4.1/` öffnen.
2. **Stufen lernen:** jede Stufe 1–16 am Kettler einstellen, Motor stehen lassen, Taste der Stufe drücken (2 s Messung). Solange nicht alle 16 gelernt sind, gilt die lineare Zuordnung 0,14…2,71 V.
3. **Uhr:** Sensoren → Sensor hinzufügen → *Leistung* und *Geschw./Trittfrequenz* („Kettler Bridge“). Radumfang 2096 mm manuell eintragen (wie in der Weboberfläche).
4. **HF-Übertragung** an der Uhr einschalten (Steuerungsmenü → HF übertragen). Der H2 verbindet sich mit der ersten HF-Quelle (Namensfilter `HRR_NAME_PREFIX` in `firmware-h2`), die Statusseite zeigt unter „HF-Suche“, was der H2 meldet.

H2 bauen/flashen: `cd firmware-h2 && idf.py set-target esp32h2 && idf.py build flash` (13-V-Netzteil dabei abziehen). Verdrahtung: nur rechte Reihe Pos. 2–4 (GND, 3V3, GPIO14 → C3 G, 3.3, GPIO4), siehe `docs/hardware/schaltplan_v1.md`.
5. Aktivität **Rad Indoor** starten; Aktivitätstyp hinterher in Garmin Connect ändern.

Status-LED: kurzes Blitzen alle 2 s = wartet, 1 Hz = nur HF verbunden, Dauerlicht = Uhr als Sensor verbunden (kurz aus alle 2 s: zusätzlich HF).

**Standby:** Nach 5 min ohne Kurbelsignal schaltet die Bridge WLAN und Bluetooth ab (LED aus), der nächste Tritt weckt sie. Nicht während HF-Test, Firmware-Update oder solange ein Gerät im Bridge-WLAN ist. Zeit über `menuconfig` → `KB_STANDBY_S` (0 = aus).

Firmware-Updates gehen danach per Weboberfläche (`build/kettler_garmin_bridge.bin` hochladen).
