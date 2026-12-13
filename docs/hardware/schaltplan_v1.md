# Kettler-Garmin-Bridge – Schaltplan & Teileliste v1 (Einbau im Cockpit)

Stand 13.12.2026. Ersetzt v0 (externe Box mit Display).

## Entscheidungen
- Einbau **im Cockpit-Gehäuse**, Abgriff direkt auf der Cockpit-Platine.
- **Kein Display.** Board: ESP32-S3 SuperMini (oder Seeed XIAO ESP32-S3). Status per Onboard-LED.
- **Versorgung:** 13 V vor dem 7806, eigener Buck auf 3,3 V: **TI TPSM84203EAB** (Luke hat ihn vorrätig). Der 7806 wird nicht zusätzlich belastet.
- **Konfiguration + OTA:** Webserver im ESP32 (Lernfunktion für die Stufen, Firmware-Update).

## Messwerte (Luke, 13.12.)
| Signal | Ader (COM) | Wert |
|---|---|---|
| Motor | rot/schwarz | nicht anfassen |
| Pot− | gelb | GND |
| Pot+ | grün | ~3,0 V |
| Pot-Schleifer | blau | 0,14 V (Stufe 1) … 2,71 V (Stufe 16) |
| Reed | braun = GND, weiß = Signal | 3,9 V offen, 0 V geschlossen, 1 Impuls/Umdrehung |
| Trimmpoti | grau/orange | nicht anfassen |
| Versorgung | 7806 Eingang | 13 V (Steckernetzteil, semi-reguliert) |
| HF-Eingang | E-PULSE (Pin der Klinkenspitze) | Impuls > 1 V, 10 ms reichen, max. ~200 bpm |

## Schaltung

```
                                     U1 TPSM84203EAB
13 V (7806 IN) ──F1 250 mA PTC──┬──► Pin 1 VIN    Pin 3 VOUT ──┬──┬──► ESP32 3V3
                                │                              │  │
                         C3 10 µF/50 V X7R            C5 47 µF  C6 47 µF   (10 V X5R/X7R, Keramik)
                                │                              │  │
GND (7806 Mitte) ───────────────┴──── Pin 2 GND ───────────────┴──┴──► ESP32 GND
```

**U1 TPSM84203EAB** (Datenblatt TI SLUSCV7A):
- 3-Pin-TO-220-Bauform, Pinfolge 1 VIN, 2 GND, 3 VOUT, also dieselbe wie beim 7806. Er ersetzt den 7806 aber **nicht**, der Kettler braucht weiter seine 6 V.
- Eingang 4,5–28 V. 13 V aus dem semi-regulierten Netzteil passen, auch wenn es im Leerlauf höher liegt.
- Ausgang fest 3,3 V / max. 1,5 A, 400 kHz, kein Enable-Pin. Kein Kühlkörper nötig: der ESP zieht < 0,5 A, also ca. 0,15 A aus 13 V.
- **Pflicht laut Datenblatt:** ≥ 10 µF Keramik am Eingang (X5R/X7R, Spannung über max. VIN) und ≥ 94 µF Keramik am Ausgang (2 × 47 µF, zulässig 94–470 µF). Ohne die Ausgangskondensatoren kann der Regler instabil werden.
- C3 und C5/C6 direkt an die Pins setzen, mit kurzen Wegen nach Pin 2.
- 50 V für C3, weil Keramik-Kondensatoren bei DC-Vorspannung stark an Kapazität verlieren. 25 V ginge auch, dann besser 2 × 10 µF.
- 3,3 V gehen an den 3V3-Pin des Boards, nicht an 5V/VBUS. Beim Flashen über USB das 13-V-Netz abziehen (oder nur per OTA aktualisieren), damit Board-LDO und TPSM nicht gegeneinander arbeiten.

```
weiß (Reed) ──── R1 10 k ──┬──────────────► GPIO4  (Interrupt, fallende Flanke, kein Pull-up)
                           ├── D1 BAT54 (Anode GPIO-Seite) ──► 3V3   (klemmt die 3,9 V)
                           └── C1 10 nF ── GND

blau (Schleifer) ─ R2 10 k ─┬─────────────► GPIO1  (ADC1_CH0, 12 dB)
                            └── C2 100 nF ── GND

grün (Pot+) ────── R3 10 k ─┬─────────────► GPIO2  (ADC1_CH1, 12 dB)  → ratiometrisch
                            └── C4 100 nF ── GND

GPIO5 (HR_OUT) ─── R4 1 k ────────────────► E-PULSE-Signalpin (parallel zur Klinke)
```

Hinweise:
- Nur ADC1-Pins verwenden (ADC2 kollidiert mit WLAN).
- R1/C1: τ = 0,1 ms; die eigentliche Entprellung macht die Firmware (Totzeit ~50 ms → bis 1200 U/min unkritisch).
- D1 + R1 begrenzen den Strom in den GPIO auf < 50 µA, die Kettler-Drehzahlerkennung bleibt unbeeinflusst.
- ESP32 mit etwas Abstand zu den Empfängermodulen unten und zum Summer montieren; Antenne nicht hinter das Metall des Summers.

## Firmware-Eckdaten
- Drehzahl: 1 Impuls/Umdrehung, Zeitabstand → U/min; Geschwindigkeit = U/min × 9,5/60 km/h.
- Stufe: Schleifer/Pot+ → nächstgelegener gelernter Wert (16 Stützstellen, NVS), Hysterese.
- Leistung an Garmin: P = 0,50 W × U/min × Stufe (BLE Cycling Power), dazu CSC (Speed/Cadence).
- HF: BLE-HRS-Client zur Fenix (HF-Übertragung an), Ausgabe 10 ms/Schlag an E-PULSE, Deckel 195 bpm.

## Teileliste
| # | Teil | Zweck | ca. Preis |
|---|---|---|---|
| 1 | ESP32-S3 SuperMini (oder XIAO ESP32-S3) | MCU, BLE, WLAN | 5–8 € |
| 2 | U1 TI TPSM84203EAB (3,3 V/1,5 A, TO-220-Bauform) | Buck 13 V → 3,3 V | vorhanden |
| 3 | PTC-Sicherung 250 mA; C3 10 µF/50 V X7R (Keramik); C5, C6 je 47 µF/10 V X5R/X7R (Keramik, z. B. 1206/1210) | Absicherung, Ein-/Ausgangskondensatoren U1 (Pflicht laut Datenblatt) | 1–2 € |
| 4 | R1–R3 10 kΩ, R4 1 kΩ | Schutz/Filter | – |
| 5 | C1 10 nF, C2/C4 100 nF | Filter | – |
| 6 | D1 BAT54 | Klemmung Reed | – |
| 7 | Litze, Schrumpfschlauch, doppelseitiges Klebepad/Halter | Montage | – |
