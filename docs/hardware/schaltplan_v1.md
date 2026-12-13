# Kettler-Garmin-Bridge – Schaltplan & Teileliste v1 (Einbau im Cockpit)

Stand 13.12.2026. Ersetzt v0 (externe Box mit Display).

## Entscheidungen
- Einbau **im Cockpit-Gehäuse**, Abgriff direkt auf der Cockpit-Platine.
- **Kein Display.** Board: ESP32-S3 SuperMini (oder Seeed XIAO ESP32-S3). Status per Onboard-LED.
- **Versorgung:** 13 V vor dem 7806, eigener Buck auf 3,3 V. Der 7806 wird nicht zusätzlich belastet.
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
13 V (7806 IN) ──F1 250 mA PTC──┬── C3 10 µF/25 V ── GND
                                └── Buck IN   Buck OUT 3,3 V ──► ESP32 3V3
GND (7806 Mitte) ─────────────────── Buck GND ─────────────────► ESP32 GND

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
| 2 | Pololu D24V5F3 (3,3 V/500 mA) oder MP1584-Modul | Buck 13 V → 3,3 V | 2–6 € |
| 3 | PTC-Sicherung 250 mA, C3 10 µF/25 V | Absicherung, Eingangspuffer | – |
| 4 | R1–R3 10 kΩ, R4 1 kΩ | Schutz/Filter | – |
| 5 | C1 10 nF, C2/C4 100 nF | Filter | – |
| 6 | D1 BAT54 | Klemmung Reed | – |
| 7 | Litze, Schrumpfschlauch, doppelseitiges Klebepad/Halter | Montage | – |
