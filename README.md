# Kettler-Garmin-Bridge

ESP32-S3 im Cockpit eines **Kettler Axos Cross P** (Crosstrainer, Computer UM6786/UM6787).

- Meldet sich per **BLE** an einer **Garmin Fenix 6** als Leistungsmesser (Cycling Power) und Speed/Cadence-Sensor (CSC).
- Empfängt die **Herzfrequenz der Uhr** (HF-Übertragung) und gibt sie als Pulsimpulse an den Kettler-Pulseingang weiter.
- Liest Drehzahl (Reed, 1 Impuls/U) und Bremsstufe (Poti, ratiometrisch) direkt auf der Cockpit-Platine.

## Leistungsmodell
Aus dem kJ-Zähler des Kettler kalibriert (siehe `docs/kalibrierung/`):

    P_kettler ≈ 2,09 W × U/min × Stufe   (Stoffwechsel, wie der kJ-Zähler)
    P_mech    ≈ 0,50 W × U/min × Stufe   (an Garmin, ~24 % Wirkungsgrad)

## Struktur
- `docs/hardware/` – Schaltplan, Pinbelegung, Teileliste
- `docs/kalibrierung/` – Messdaten und Fit des Leistungsmodells
- `firmware/` – ESP-IDF-Projekt (folgt)

## Status
- [x] Signale am Kettler geklärt
- [x] Leistungsmodell
- [x] Schaltplan v1
- [ ] Firmware (ESP-IDF, NimBLE)
- [ ] Einbau und Praxistest
