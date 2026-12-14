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
| Pot+ | grün | ~3,0 V (wird nicht angeschlossen) |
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

blau (Schleifer) ─ R2 10 k ─┬─────────────► GPIO0  (ADC1_CH0, 12 dB, absolute Spannung)
                            └── C2 100 nF ── GND

grün (Pot+) ─── nicht anschließen

GPIO7 (HR_OUT) ─── R4 1 k ────────────────► E-PULSE-Signalpin (parallel zur Klinke)

GPIO8 ─── Onboard-LED (Status, schon auf dem SuperMini)
```

Hinweise:
- Nur ADC1-Pins verwenden (GPIO0–4). ADC2 (GPIO5) kollidiert mit WLAN.
- **Schleifer ohne Teiler und ohne Referenz** (Entscheidung Luke): Der Poti-Kreis des Kettler darf nicht belastet werden. R2 + C2 sind nur Schutz/Filter, der ADC-Eingang zieht praktisch keinen Strom. Gemessen wird die absolute Spannung.
- Der C3-ADC ist nur bis ca. 2,5 V spezifiziert, Stufe 16 liegt bei 2,71 V. Dort wird der Wert ungenauer, bleibt aber monoton. Weil die Lernfunktion jede Stufe einzeln speichert, wird auch Stufe 16 erkannt.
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
(LED)        8 ──┤  SuperMini├── 4     R4   ◄ HR_UART vom H2 (GPIO14)
(BOOT)       9 ──┤           ├── 3     R5   ► H2_EN (Draht an RST-Pad des H2)
Reed ►      10 ──┤           ├── 2     R6
(RX)        20 ──┤           ├── 1     R7
(TX)        21 ──┤           ├── 0     R8   ◄ Schleifer
        L1..L8   └───────────┘
```

| Funktion | GPIO | Aufdruck | Position | Anschluss |
|---|---|---|---|---|
| Versorgung 3,3 V | – | 3.3 | R3 | U1 Pin 3 (VOUT) |
| Masse | – | G | R2 | U1 Pin 2, Kettler-GND |
| 5 V | – | 5V | R1 | **frei lassen** |
| Poti-Schleifer (ADC1_CH0) | 0 | 0 | R8 | R2 10 k, C2 100 nF |
| HF-Ausgang | 7 | 7 | L3 | R4 1 k → E-PULSE |
| Reed (Drehzahl) | 10 | 10 | L6 | R1, D1, C1 |
| Status-LED | 8 | 8 | L4 | schon auf dem Board, nichts anschließen |
| HF vom H2 (UART1 RX) | 4 | 4 | R4 | H2 GPIO14 (H2 rechts Pos. 4) |
| H2 EN steuern (Open-Drain) | 3 | 3 | R5 | separater Draht an RST-Tasterpad des H2 (Seite, die beim Drücken auf GND geht) |

## ESP32-H2 SuperMini (HF-Empfänger, seitlich angeklappt)

Ein Chip kann bei der Fenix nicht gleichzeitig Sensor sein und ihre HF empfangen. Der H2 (Firmware `firmware-h2/`) verbindet sich mit der HF-Übertragung der Uhr und schickt sie per UART an den C3 (115200 8N1, Zeilen `HR <bpm>` und `ST <code> <text>`). Pulsausgabe, Begrenzung, Testmodus und Weboberfläche bleiben auf dem C3.

Alle Verbindungen liegen in der **rechten** Reihe. Beide Boards haben dort oben 5V/GND/3V3 in derselben Reihenfolge, der H2 wird nur mit der rechten Reihe auf die rechte Reihe des C3 gesteckt und zur Seite geklappt.

| Pos. rechts (von USB) | C3 | H2 | verbinden |
|---|---|---|---|
| 1 | 5V | 5V | **nein** (Stift weglassen) |
| 2 | G | GND | ja |
| 3 | 3.3 | 3V3 | ja (H2 läuft vom TPSM mit, ~20–30 mA) |
| 4 | GPIO4 | GPIO14 | ja, Daten H2 → C3 |
| 5 | GPIO3 | GPIO13 (blaue LED) | **nicht stecken**; C3-GPIO3 geht per Draht an EN (RST-Pad) des H2 |
| 6 | GPIO2 | GPIO12 | nein |
| 7 | GPIO1 | GPIO11 | nein |
| 8 | GPIO0 (Schleifer!) | GPIO10 | **nein** |
| 9 | – | GPIO9 (BOOT) | – |

Der C3 steuert über GPIO3 den EN des H2: Er gibt ihn erst nach dem eigenen Start frei (sonst bleibt der H2 beim langsamen Anstieg der 3,3 V hängen), hält ihn im Standby aus und startet ihn neu, wenn er sich 10 s nicht meldet oder 90 s beim Verbinden hängt. Das richtige Pad hat im Ruhezustand 3,3 V und beim Drücken 0 V.

Also nur Pos. 2–4 bestücken (3-polige Stiftleiste), linke Reihe des H2 frei. Beim Flashen per USB das 13-V-Netzteil abziehen (wie beim C3). Wird der H2 beim Klappen so gedreht, dass seine Reihe gespiegelt liegt, vor dem Löten die Positionen nachmessen: GND auf G, 3V3 auf 3.3.

## Firmware-Eckdaten
- Drehzahl: 1 Impuls/Umdrehung, Zeitabstand → U/min; Geschwindigkeit = U/min × 9,5/60 km/h.
- Stufe: Schleiferspannung (mV) → nächstgelegener gelernter Wert (16 Stützstellen, NVS), Hysterese.
- Leistung an Garmin: P = 0,50 W × U/min × Stufe (BLE Cycling Power), dazu CSC (Speed/Cadence).
- HF: ESP32-H2 empfängt die HF-Übertragung der Fenix (BLE HRS) und schickt sie per UART an den C3 (GPIO4); Ausgabe 10 ms/Schlag an E-PULSE, Deckel 195 bpm.

## Teileliste
| # | Teil | Zweck | ca. Preis |
|---|---|---|---|
| 1 | ESP32-C3 SuperMini | MCU, BLE, WLAN | vorhanden |
| 1b | ESP32-H2 SuperMini + 3-pol. Stiftleiste | HF-Empfänger | vorhanden |
| 2 | U1 TI TPSM84203EAB (3,3 V/1,5 A, TO-220-Bauform) | Buck 13 V → 3,3 V | vorhanden |
| 3 | PTC-Sicherung 250 mA; C3 10 µF/50 V X7R (Keramik); C5, C6 je 47 µF/10 V X5R/X7R (Keramik, z. B. 1206/1210) | Absicherung, Ein-/Ausgangskondensatoren U1 (Pflicht laut Datenblatt) | 1–2 € |
| 4 | R1/R2 10 kΩ, R4 1 kΩ | Schutz/Filter | – |
| 5 | C1 10 nF, C2 100 nF | Filter | – |
| 6 | D1 SS34 (SMA, Schottky 40 V/3 A) | Klemmung Reed | vorhanden |
| 7 | Litze, Schrumpfschlauch, doppelseitiges Klebepad/Halter | Montage | – |
