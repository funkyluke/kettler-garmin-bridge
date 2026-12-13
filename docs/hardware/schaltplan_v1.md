# Kettler-Garmin-Bridge – Schaltplan & Teileliste v1 (Einbau im Cockpit)

Stand 13.12.2026. Ersetzt v0 (externe Box mit Display).

## Entscheidungen
- Einbau **im Cockpit-Gehäuse**, Abgriff direkt auf der Cockpit-Platine.
- **Kein Display.** Board: **ESP32-C3 SuperMini** (Luke hat ihn vorrätig; der ESP32-H2 scheidet aus, weil er kein WLAN hat). Status per Onboard-LED (GPIO8, aktiv low).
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

![Schaltplan v1](schaltplan_v1.svg)

Als PDF: [schaltplan_v1.pdf](schaltplan_v1.pdf). Quelle: `schaltplan_v1.py` (schemdraw), neu erzeugen mit `python schaltplan_v1.py`.

Textfassung:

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
weiß (Reed) ──── R1 10 k ──┬──────────────► GPIO10 (Interrupt, fallende Flanke, kein Pull-up)
                           ├── D1 SS34 (Anode GPIO-Seite, Ring/Kathode ──► 3V3)   (klemmt die 3,9 V)
                           └── C1 10 nF ── GND

blau (Schleifer) ─ R2 22 k ─┬─────────────► GPIO0  (ADC1_CH0, 12 dB)
                            ├── R5 33 k ── GND        (Teiler 0,6: 2,71 V → 1,63 V)
                            └── C2 100 nF ── GND

grün (Pot+) ────── R3 22 k ─┬─────────────► GPIO1  (ADC1_CH1, 12 dB)  → ratiometrisch
                            ├── R6 33 k ── GND        (Teiler 0,6: 3,0 V → 1,8 V)
                            └── C4 100 nF ── GND

GPIO7 (HR_OUT) ─── R4 1 k ────────────────► E-PULSE-Signalpin (parallel zur Klinke)

GPIO8 ─── Onboard-LED (Status, schon auf dem SuperMini)
```

Hinweise:
- Nur ADC1-Pins verwenden (GPIO0–4). ADC2 (GPIO5) kollidiert mit WLAN.
- **Teiler R2/R5 und R3/R6 sind beim C3 Pflicht:** sein ADC misst nur bis ca. 2,5 V genau, Pot+ (3,0 V) und Schleifer (2,71 V) liegen darüber. Beide Kanäle bekommen denselben Teiler, das Verhältnis Schleifer/Pot+ bleibt also gleich. Die Firmware rechnet die mV-Anzeige zurück (`KB_ADC_DIV_X1000` = 1667). 55 k Last am 5-k-Poti verfälscht die Kennlinie um < 1 %, die Lernfunktion gleicht den Rest aus.
- Nicht verwenden: GPIO2, 8, 9 (Strapping-Pins; 8 = LED, 9 = BOOT-Taste) für Eingänge, GPIO18/19 (USB), GPIO20/21 (UART-Log).
- R1/C1: τ = 0,1 ms; die eigentliche Entprellung macht die Firmware (Totzeit ~50 ms → bis 1200 U/min unkritisch).
- D1 + R1 begrenzen den Strom in den GPIO auf < 50 µA, die Kettler-Drehzahlerkennung bleibt unbeeinflusst.
- D1 = **SS34** (Schottky 40 V/3 A, statt BAT54). Passt: Bei den wenigen µA hier liegt Vf bei ca. 0,2–0,3 V, der GPIO sieht also höchstens ~3,6 V und R1 begrenzt den Strom. Leckstrom (bei 3 V Sperrspannung im µA-Bereich) und ~200 pF Sperrschichtkapazität sind neben R1 10 k und C1 10 nF unkritisch. Eine 1N4007 wäre mit Vf ≈ 0,5–0,6 V zu schwach als Klemme gewesen.
- ESP32 mit etwas Abstand zu den Empfängermodulen unten und zum Summer montieren; Antenne nicht hinter das Metall des Summers.

## Anschlüsse am ESP32-C3 SuperMini

Ansicht von oben (Bauteilseite), USB-C zeigt nach oben. Die Beschriftung auf der Platine ist nur die GPIO-Nummer bzw. „5V“, „G“, „3.3“. L1–L8 = linke Reihe, R1–R8 = rechte Reihe, jeweils von USB aus gezählt. Anordnung nach Lukes Board: 5V oben rechts.

```
                 ┌──[USB-C]──┐
   (frei)    5 ──┤           ├── 5V    R1   (frei lassen)
   (frei)    6 ──┤           ├── G     R2   ◄ GND
HR_OUT ►     7 ──┤  ESP32-C3 ├── 3.3   R3   ◄ 3,3 V vom TPSM
(LED)        8 ──┤  SuperMini├── 4     R4
(BOOT)       9 ──┤           ├── 3     R5
Reed ►      10 ──┤           ├── 2     R6
(RX)        20 ──┤           ├── 1     R7   ◄ Pot+
(TX)        21 ──┤           ├── 0     R8   ◄ Schleifer
        L1..L8   └───────────┘
```

| Funktion | GPIO | Aufdruck | Position | Anschluss |
|---|---|---|---|---|
| Versorgung 3,3 V | – | 3.3 | R3 | U1 Pin 3 (VOUT) |
| Masse | – | G | R2 | U1 Pin 2, Kettler-GND |
| 5 V | – | 5V | R1 | **frei lassen** |
| Poti-Schleifer (ADC1_CH0) | 0 | 0 | R8 | Teiler R2/R5, C2 |
| Pot+ (ADC1_CH1) | 1 | 1 | R7 | Teiler R3/R6, C4 |
| HF-Ausgang | 7 | 7 | L3 | R4 1 k → E-PULSE |
| Reed (Drehzahl) | 10 | 10 | L6 | R1, D1, C1 |
| Status-LED | 8 | 8 | L4 | schon auf dem Board, nichts anschließen |

## Firmware-Eckdaten
- Drehzahl: 1 Impuls/Umdrehung, Zeitabstand → U/min; Geschwindigkeit = U/min × 9,5/60 km/h.
- Stufe: Schleifer/Pot+ → nächstgelegener gelernter Wert (16 Stützstellen, NVS), Hysterese.
- Leistung an Garmin: P = 0,50 W × U/min × Stufe (BLE Cycling Power), dazu CSC (Speed/Cadence).
- HF: BLE-HRS-Client zur Fenix (HF-Übertragung an), Ausgabe 10 ms/Schlag an E-PULSE, Deckel 195 bpm.

## Teileliste
| # | Teil | Zweck | ca. Preis |
|---|---|---|---|
| 1 | ESP32-C3 SuperMini | MCU, BLE, WLAN | vorhanden |
| 2 | U1 TI TPSM84203EAB (3,3 V/1,5 A, TO-220-Bauform) | Buck 13 V → 3,3 V | vorhanden |
| 3 | PTC-Sicherung 250 mA; C3 10 µF/50 V X7R (Keramik); C5, C6 je 47 µF/10 V X5R/X7R (Keramik, z. B. 1206/1210) | Absicherung, Ein-/Ausgangskondensatoren U1 (Pflicht laut Datenblatt) | 1–2 € |
| 4 | R1 10 kΩ, R2/R3 22 kΩ, R5/R6 33 kΩ, R4 1 kΩ | Schutz, ADC-Teiler | – |
| 5 | C1 10 nF, C2/C4 100 nF | Filter | – |
| 6 | D1 SS34 (SMA, Schottky 40 V/3 A) | Klemmung Reed | vorhanden |
| 7 | Litze, Schrumpfschlauch, doppelseitiges Klebepad/Halter | Montage | – |
