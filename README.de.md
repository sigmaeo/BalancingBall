# Balancing Ball

Ein Neigungsspiel für die M5Stack StopWatch C152 mit 466 × 466 Pixeln. Der gestreifte Ball rollt über einen lederbezogenen Balken. Das ins Leder gebrannte Kreuz markiert das Ziel.

## Bedienung

| Aktion | Eingabe |
| --- | --- |
| Startbild verlassen | Blau, Gelb oder Touch |
| Zeitmessung und Lauf starten oder neu starten | Blau |
| Level wechseln | Links oder rechts wischen |
| Bestenliste öffnen | Im Spiel einmal Gelb drücken |
| Bestenliste schließen | Blau |
| Einstellungen öffnen | In der Bestenliste erneut Gelb drücken |
| Einstellungen verlassen | Gelb oder Blau |

Die 15 Level führen von der Geraden über Bögen, scharfe Knicke und ein fast bildschirmfüllendes Labyrinth bis zu mehrstöckigen Brücken. Die Bestenliste speichert je Level die fünf schnellsten Läufe mit Datum, Uhrzeit und gewählter Schwierigkeit. Die Menüs pausieren einen laufenden Versuch.

Im Setup lässt sich zwischen **Deutsch** und **English** wechseln. Englisch ist voreingestellt. Sprache, Schwierigkeit und Vogel-Aufmerksamkeit werden gespeichert. Je höher die Schwierigkeit, desto flacher ist die Quermulde des Balkens. Dieser Regler wirkt ab dem nächsten Lauf.

### Vogel-Aufmerksamkeit

Der Vogel ist in den Leveln 11 bis 15 unterwegs. Die Stufe legt fest, bei welcher Ballbewegung er anfliegt. Wenn der Ball wieder schneller rollt, dreht der Vogel ab.

| Stufe | Der Vogel fliegt an |
| --- | --- |
| 1 (Standard) | Wenn der Ball stillsteht |
| 2 | Bei weniger als einem Ballradius in zwei Sekunden. Ab einem Radius pro Sekunde dreht er ab. |
| 3 | Bei weniger als einem Balldurchmesser pro Sekunde |
| 4 | Bei weniger als zwei Balldurchmessern pro Sekunde |
| 5 | Bei weniger als drei Balldurchmessern pro Sekunde |

## Bauen und flashen

In einer aktivierten ESP-IDF-6.1.1-PowerShell im Projektordner ausführen.

```powershell
idf.py build
idf.py -p COM5 flash
```

Auf diesem PC lässt sich die installierte Entwicklungsumgebung mit `. 'C:/Espressif/tools/Microsoft.v6.1.1.PowerShell_profile.ps1'` aktivieren. Wenn die StopWatch noch im Downloadmodus ist, die Einschalttaste kurz drücken. Für den Downloadmodus die StopWatch über USB anschließen und Rot gedrückt halten, bis die grüne LED blinkt.

Der RX8130 übernimmt beim ersten Start bei Bedarf die lokale Build-Uhrzeit. In einer Python-Umgebung mit PySerial kann die lokale PC-Zeit jederzeit auf die StopWatch übertragen werden.

```powershell
python tools/stopwatch.py --port COM5 time
python tools/stopwatch.py --port COM5 status
```

`python tools/stopwatch.py --port COM5 capture bild.png` speichert mit Pillow den aktuellen Displayinhalt. Das Startbild und die gepackten Displaydaten liegen in [assets](assets). `tools/assets.py` baut sie mit Pillow und NumPy neu. Die Datei `assets/font.bin` entsteht aus den mitgelieferten Schriften Noto Sans Regular und Bold unter der [SIL Open Font License 1.1](LICENSES/NotoSans-OFL-1.1.txt). Beim Bauen wird der Lizenztext zur Weitergabe neben die Firmware kopiert. `python tools/sounds.py --preview build/toene` erzeugt die drei Soundeffekte neu und speichert zusätzlich WAV-Hörproben.

## Hardwaregrundlagen

Die Board-Anbindung und die zugehörigen Lizenztexte stammen aus dem lokalen StopWatch-Effektprojekt. Sie orientiert sich an der [M5Stack StopWatch-Dokumentation](https://docs.m5stack.com/en/core/StopWatch), [M5GFX](https://github.com/m5stack/M5GFX) und [Bosch BMI270 SensorAPI](https://github.com/boschsensortec/BMI270_SensorAPI). Die ES8311-Konfiguration folgt dem [Espressif-Referenztreiber](https://github.com/espressif/esp-bsp/tree/master/components/es8311). Die RX8130-Register sind im [Epson Application Manual](https://download.epsondevice.com/td/pdf/app/RX8130CE_en.pdf) dokumentiert.

## Startbild

[startbild.png](assets/startbild.png) wurde mit dem integrierten ImageGen erstellt. Die Firmware zeichnet die Bedienung und die Versionsnummer über das Bild.

> Square 1:1 original videogame splash art designed for a tiny round 466x466 AMOLED, the corners are physically cropped by the circular screen. A beautiful lush green close-trimmed grassy meadow seen at eye level, a single gymnastic balance beam with a rich caramel-brown leather top and pale blond wooden splayed legs, receding diagonally into the meadow, a small glossy striped ball in sunny coral, gold and turquoise sitting on the beam. A few daisies close in the foreground. Painterly 3D game key art with realistic materials, expressive soft late-afternoon light, tasteful deep emerald vignette and hazy green trees under a clear soft mint sky. Put the exact title “BALANCING BALL” on a single strongly upward semicircular arc in the upper third, generous heavy modern off-white sans serif lettering with compact dark green outline. Keep the whole title well INSIDE a circle inscribed in the square, with plenty of margin, letter endpoints around x=20% and x=80%. Keep the central beam and its legs clear in center, and leave the lower 18% as plain shaded green grass so the game can add version and controls in code. No other letters, brand, frame, black corners, UI, people, or watermark. A coherent, polished modern indie game identity.
