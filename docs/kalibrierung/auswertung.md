# Kalibriervideo 1 (20261213_170131.mp4) – Auswertung kJ-Zähler

Abgelesen alle 10 s (Video gedreht), Drehzahl während aller Abschnitte ca. 52–54 U/min (8,2–8,7 km/h).

| Abschnitt | Zeit im Video | Stufe (vermutet) | kJ-Stand | kJ-Rate | "Kettler-Watt" | W pro Stufe |
|---|---|---|---|---|---|---|
| 1 | 0:20–3:50 | 1 | 1 → 24 | 0,11 kJ/s | ~110 W | 110 |
| 2 | 4:10–6:50 | 4 | 30 → 101 | 0,44 kJ/s | ~445 W | 111 |
| 3 | 7:10–8:50 | 8 | 114 → 202 | 0,88 kJ/s | ~880 W | 110 |
| 4 | 9:10–10:10 | 12 | 225 → 304 | 1,32 kJ/s | ~1320 W | 110 |
| 5 | 10:30–10:50 | 2? | 329 → 333 | ~0,2 kJ/s | ~200 W | (kurz, unsicher) |
| 6 | 11:10–12:00 | 16 | 355 → 444 | 1,78 kJ/s | ~1780 W | 111 |

**Befund:** Kettler-Leistung ≈ 110 W × Stufe bei ~53 U/min, also linear in der Stufe.
Bei ~53 U/min entspricht das ≈ 2,08 W pro (U/min · Stufe), falls die Drehzahl linear eingeht (noch zu prüfen).

Die Größenordnung passt zu Stoffwechsel-Energie, nicht zu mechanischer Arbeit.
Mechanische Leistung bei ~24 % Wirkungsgrad: ≈ 26 W × Stufe (Stufe 16 ≈ 425 W).

Offen: Drehzahlabhängigkeit (Messungen bei ~40 und ~80 U/min), Bestätigung der Stufen.

# Kalibriervideo 2 (20261213_173026.mp4) – Drehzahlabhängigkeit, Stufe 8

| Abschnitt | Zeit | Drehzahl | kJ-Stand | kJ-Rate | W / (U/min · Stufe) |
|---|---|---|---|---|---|
| langsam | 0:00–1:10 | ~42 U/min (6,6 km/h) | 17 → 67 | 0,71 kJ/s | 2,12 |
| (Video 1) | – | ~53 U/min | – | 0,88 kJ/s | 2,08 |
| schnell | 1:15–2:20 | ~65 U/min (10,4 km/h) | 72 → 142 | 1,08 kJ/s | 2,07 |

**Ergebnis:** Die Kettler-Leistung ist proportional zu Drehzahl × Stufe.

    P_kettler [W] ≈ 2,08 × U/min × Stufe     (Stoffwechsel, so zählt der kJ-Zähler)
    P_mech    [W] ≈ 0,50 × U/min × Stufe     (bei ~24 % Wirkungsgrad, für Garmin)

Beispiele P_mech: Stufe 1 / 60 U/min ≈ 30 W, Stufe 8 / 60 U/min ≈ 240 W, Stufe 16 / 60 U/min ≈ 480 W.

Nebeneffekt: Garmin rechnet beim Rad kcal ≈ mechanische kJ. Damit landen die Garmin-Kalorien
nahe an der kcal-Anzeige des Kettler (kcal = kJ_kettler / 4,184 ≈ kJ_mech).
