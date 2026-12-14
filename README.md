# Kettler-Garmin-Bridge

Macht einen **Kettler Axos Cross P** (Crosstrainer, Computer UM6786/UM6787) zum Sensor für eine **Garmin-Uhr** (getestet mit Fenix 6X Pro) und gibt den **Puls der Uhr an den Kettler** zurück.

| Richtung | Was | Wie |
|---|---|---|
| Kettler → Uhr | Leistung (W), Trittfrequenz, Geschwindigkeit | ESP32-C3 als BLE-Sensor (Cycling Power + Speed/Cadence) |
| Uhr → Kettler | Herzfrequenz | ESP32-H2 empfängt die HF-Übertragung der Uhr, C3 erzeugt daraus Pulsimpulse am Kettler-Pulseingang |

Zwei Chips, weil eine Uhr mit einem Gerät nur **eine** BLE-Verbindung haben kann: Ist der C3 schon als Sensor mit der Uhr verbunden, kann er sich nicht zusätzlich als HF-Empfänger mit ihr verbinden, und über die bestehende Verbindung schickt die Fenix keine HF (siehe [Hintergrund](#hintergrund-warum-zwei-chips)).

```
                    BLE: Leistung, TF, Geschw.
   ┌───────────┐  ─────────────────────────────►  ┌─────────────┐
   │ ESP32-C3  │                                   │ Garmin-Uhr  │
   │ (Bridge)  │  ◄──── UART (HR <bpm>) ────┐      │             │
   └─────┬─────┘        EN (Reset)  ───►    │      └──────┬──────┘
         │                          ┌───────┴───┐         │ BLE: HF-Übertragung
 Reed, Poti, Puls                   │ ESP32-H2  │ ◄───────┘
         │                          │ (HF-Empf.)│
   ┌─────┴─────┐                    └───────────┘
   │  Kettler  │
   └───────────┘
```

## Inhalt

- [Hardware](#hardware)
- [Firmware bauen und flashen](#firmware-bauen-und-flashen)
- [Inbetriebnahme](#inbetriebnahme)
- [Betrieb](#betrieb)
- [Weboberfläche und API](#weboberfläche-und-api)
- [Fehlersuche](#fehlersuche)
- [Hintergrund: warum zwei Chips](#hintergrund-warum-zwei-chips)
- [Repo-Struktur und Status](#repo-struktur-und-status)

## Hardware

Details, Schaltplan und Teileliste: [`docs/hardware/schaltplan_v1.md`](docs/hardware/schaltplan_v1.md).

- **ESP32-C3 SuperMini**: die eigentliche Bridge (WLAN-Konfiguration, BLE-Sensor, Messung, Pulsausgabe)
- **ESP32-H2 SuperMini**: nur HF-Empfang, seitlich an den C3 geklappt
- **TI TPSM84203EAB**: 13 V (vor dem 7806 des Kettler) → 3,3 V für beide Boards

### Anschlüsse am C3

| Funktion | C3-GPIO | Anschluss |
|---|---|---|
| Drehzahl (Reed, 1 Impuls/U) | 10 | über R1 10 k + D1 SS34 + C1 10 nF |
| Bremsstufe (Poti-Schleifer, ADC) | 0 | über R2 10 k + C2 100 nF |
| Pulsausgang zum Kettler (E-PULSE) | 7 | über R4 1 k, 10 ms/Schlag, 3,3 V |
| Status-LED | 8 | auf dem Board |
| HF vom H2 (UART RX) | 4 | H2-GPIO14 |
| Reset/Enable des H2 | 3 | Draht an das RST-Pad des H2 (Seite mit 3,3 V, nicht GND) |
| 3,3 V / GND | 3.3 / G | vom TPSM, 5V-Pin frei lassen |

### H2 an den C3 klappen

Beide SuperMinis haben in der **rechten Reihe** oben 5V, GND, 3V3 in derselben Reihenfolge. Der H2 wird nur mit der rechten Reihe an die rechte Reihe des C3 gesetzt und zur Seite geklappt. Ansicht jeweils von oben, USB-C oben:

| Pos. rechts | C3 | H2 | verbinden |
|---|---|---|---|
| 1 | 5V | 5V | **nein** |
| 2 | G | GND | ja |
| 3 | 3.3 | 3V3 | ja (H2 läuft vom TPSM mit, ~20–30 mA) |
| 4 | GPIO4 | GPIO14 | ja (Daten H2 → C3) |
| 5 | GPIO3 | GPIO13 (LED) | **nein**, GPIO3 geht per Draht an RST des H2 |
| 6–8 | GPIO2, 1, 0 | GPIO12, 11, 10 | **nein** (GPIO0 ist der Poti-Eingang) |

Also eine 3-polige Stiftleiste an Pos. 2–4 plus ein Draht C3-GPIO3 → RST-Pad des H2. Der Draht ist nötig: Ohne ihn startet der H2 beim Einschalten über den TPSM nicht zuverlässig, weil die 3,3 V zu langsam ansteigen. Der C3 hält den H2 deshalb beim Start kurz im Reset, schaltet ihn im Standby ab und startet ihn neu, wenn er sich nicht meldet.

> Nie gleichzeitig USB und 13 V anschließen, sonst arbeiten Board-Regler und TPSM gegeneinander. Zum Flashen per USB das Netzteil abziehen, oder den C3 per WLAN updaten.

## Firmware bauen und flashen

Getestet mit **ESP-IDF v6.1** (v5.3 geht auch; ab v6 lädt der Component Manager `espressif/cjson` automatisch).

### C3 (Bridge), `firmware/`

```
cd firmware
idf.py set-target esp32c3
idf.py build
idf.py -p COMx -b 115200 flash monitor
```

Am C3 SuperMini ist **115200 Baud** beim Flashen zuverlässiger als 460800. Pins, WLAN-Name und Standby-Zeit über `idf.py menuconfig` → *Kettler Bridge*.

**Update per WLAN (OTA)**, ohne USB: mit dem WLAN `KettlerBridge` verbinden, dann in der Weboberfläche unter *Firmware-Update* `build/kettler_garmin_bridge.bin` hochladen, oder:

```
curl -X POST -H "Content-Type: application/octet-stream" --data-binary @build/kettler_garmin_bridge.bin http://192.168.4.1/api/ota
```

### H2 (HF-Empfänger), `firmware-h2/`

```
cd firmware-h2
idf.py set-target esp32h2
idf.py build
idf.py -p COMx -b 115200 flash monitor
```

Nur per USB (der H2 hat kein WLAN). Namensfilter für die HF-Quelle über `menuconfig` → *Kettler HR Receiver* → `HRR_NAME_PREFIX` (leer = erste Quelle mit HF-Service).

## Inbetriebnahme

1. Mit dem WLAN **`KettlerBridge`** (Passwort `kettler123`) verbinden und **http://192.168.4.1/** öffnen. In **Brave** die Shields für diese Seite ausschalten, sonst wird das Skript blockiert und die Seite bleibt leer.
2. **Einstellungen** prüfen (Defaults):

   | Feld | Wert |
   |---|---|
   | Leistungsfaktor W/(U/min·Stufe) | 0.5 |
   | km/h pro U/min | 0.158 (60 U/min ≈ 9,5 km/h) |
   | Radumfang mm | 2096 (an der Uhr genauso eintragen) |
   | HF-Ausgabe max. bpm | 195 |

3. **Stufen lernen:** jede Stufe 1–16 am Kettler einstellen, Motor zur Ruhe kommen lassen, Taste der Stufe drücken (2 s Messung). Solange nicht alle 16 gelernt sind, gilt eine lineare Zuordnung.
4. **Uhr koppeln:** Sensoren → Sensor hinzufügen → *Leistung* und *Geschw./Trittfrequenz* („Kettler Bridge“). Radumfang 2096 mm manuell eintragen.
5. **HF-Übertragung** an der Uhr einschalten (Fenix: Handgelenk-HF → *HF übertragen*, plus *Während Aktivität übertragen*). Der H2 verbindet sich nach ~5 s, die Statusseite zeigt „H2: HF aktiv: …“.
6. Aktivität **Rad Indoor** starten, den Aktivitätstyp hinterher ggf. in Garmin Connect ändern.

## Betrieb

**Leistungsmodell**, aus dem kJ-Zähler des Kettler kalibriert ([`docs/kalibrierung/`](docs/kalibrierung/auswertung.md)):

    P_kettler ≈ 2,09 W × U/min × Stufe   (Stoffwechsel, wie der kJ-Zähler)
    P_mech    ≈ 0,50 W × U/min × Stufe   (an Garmin, ~24 % Wirkungsgrad)

**Pulsausgang:** ein 10-ms-Rechteckimpuls (3,3 V über 1 kΩ) pro Herzschlag an E-PULSE, Periode 60000/bpm ms, gedeckelt auf *HF max*. Ohne HF-Wert seit 5 s bleibt der Ausgang aus.

**Standby:** Nach **5 min ohne Kurbelsignal** schaltet der C3 WLAN und Bluetooth ab und hält den H2 im Reset. Der nächste Tritt weckt alles, nach ~5–10 s sind Sensor und HF wieder da. **Kein Standby**, solange ein Gerät im Bridge-WLAN ist, während eines Updates oder während des HF-Tests. Zeit: `menuconfig` → `KB_STANDBY_S` (0 = aus).

**HF-Test:** In der Weboberfläche eine feste Pulsfrequenz an den Kettler ausgeben, unabhängig von der Uhr. Gut zum Prüfen der Verdrahtung.

**LEDs**

| LED | Muster | Bedeutung |
|---|---|---|
| C3 (blau, GPIO8) | kurzes Blitzen alle 2 s | wartet, Uhr nicht verbunden |
| | 1 Hz | nur HF verbunden |
| | Dauerlicht | Uhr als Sensor verbunden |
| | Dauerlicht, kurz aus alle 2 s | Sensor + HF |
| | aus | Standby |
| H2 (blau, GPIO13) | kurzes Blitzen alle 2 s | sucht HF-Quelle |
| | schnelles Blinken | verbindet |
| | Blitz bei jedem Pulswert | HF aktiv |

Die rote LED des H2 hängt an seiner USB-Seite und bleibt im Betrieb über 3,3 V aus. Das ist normal.

## Weboberfläche und API

Alles unter `http://192.168.4.1/`:

| Methode | Pfad | Zweck |
|---|---|---|
| GET | `/` | Bedienseite (Status, Stufen lernen, HF-Test, Einstellungen, Update) |
| GET | `/api/status` | Live-Werte als JSON (rpm, level, power_w, hr_bpm, hr_status, sensor_conn, fw …) |
| POST | `/api/learn?level=N` | Poti 2 s mitteln und als Stufe N speichern |
| POST | `/api/learn_reset` | gelernte Stufen löschen |
| POST | `/api/hrtest?bpm=N` | HF-Test mit N bpm (30–240), `0` = aus |
| GET/POST | `/api/config` | Einstellungen lesen / setzen (JSON) |
| POST | `/api/ota` | Firmware-Image hochladen (Rohdaten), danach Neustart |
| GET | `/api/log?since=N` | Log-Mitschnitt; Header `X-Log-Next` = Wert für den nächsten Abruf |
| POST | `/api/wifi` | optional Heim-WLAN als Station: `{"ssid":"…","pass":"…"}` |

Debuggen ohne USB:

```
curl http://192.168.4.1/api/status
curl -i "http://192.168.4.1/api/log?since=0"
```

## Fehlersuche

| Symptom | Ursache / Abhilfe |
|---|---|
| WLAN `KettlerBridge` nicht sichtbar | Bridge im Standby (einmal treten) oder stromlos. Die Sendeleistung ist bewusst auf 8,5 dBm begrenzt (Antennen-Problem des C3 SuperMini), Windows zeigt neue Netze manchmal verzögert. |
| Weboberfläche leer, keine Tasten 1–16 | Browser blockiert das Skript (Brave Shields), anderen Browser nehmen oder Shields aus. |
| Geht nicht in den Standby | Ein Gerät (PC, Handy) hängt im Bridge-WLAN, trennen. |
| Status „H2 meldet sich nicht“ | H2 ohne Strom, Datenleitung GPIO14 → GPIO4 fehlt, oder EN-Draht fehlt (dann startet der H2 beim Einschalten nicht). |
| H2 „verbinde“, aber nie „HF aktiv“ | HF-Übertragung an der Uhr aus/an oder Uhr neu starten. Der C3 startet den H2 nach 90 s ohne Erfolg automatisch neu. |
| Flashen bricht ab („Lost connection“) | Mit `-b 115200` flashen. Das C3-USB ist bei höherer Rate empfindlich. |
| Build-Fehler „component 'json'“ (IDF 6) | Aktuellen Stand nehmen, cJSON kommt über `idf_component.yml`. |

## Hintergrund: warum zwei Chips

Getestet mit der Fenix 6X Pro:

- Über die bestehende Sensor-Verbindung (Uhr = Zentrale) lässt sich der HF-Service der Uhr zwar abonnieren, die Uhr schickt darüber aber **keine** Messwerte.
- Eine zweite Verbindung vom C3 zur Uhr lehnt der Bluetooth-Controller ab (`0x0B Connection Already Exists`), auch mit eigener Zufallsadresse.
- „Erst HF, dann Sensor“ klappt nur entweder-oder: Sobald sich die Uhr als Sensor-Empfänger verbindet, fällt die HF-Verbindung weg.
- Ein zweites Gerät mit eigener Adresse (PC-Test, dann der H2) bekommt die HF problemlos, auch während die Uhr mit dem C3 verbunden ist.

## Repo-Struktur und Status

```
firmware/        ESP-IDF-Projekt ESP32-C3 (Bridge)
firmware-h2/     ESP-IDF-Projekt ESP32-H2 (HF-Empfänger)
docs/hardware/   Schaltplan, Pinbelegung, Teileliste
docs/kalibrierung/  Messdaten und Fit des Leistungsmodells
```

- [x] Signale am Kettler geklärt
- [x] Leistungsmodell kalibriert
- [x] Schaltplan v1 (C3 + H2)
- [x] Firmware C3: Sensor, Stufen lernen, Weboberfläche, OTA, Log per WLAN, HF-Test, Standby
- [x] Firmware H2: HF-Empfang von der Uhr, UART an den C3, Reset/Standby über den C3
- [x] Praxistest am Kettler: Leistung, TF, Geschwindigkeit und HF gleichzeitig
- [ ] Standby im Dauerbetrieb bestätigen
