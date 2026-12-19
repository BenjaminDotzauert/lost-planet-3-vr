# Lost Planet 3 VR – Einstellungen (Version 0.9)

Die Mod läuft fest im Zwei-Augen-Modus in 3D: Das Spiel zeichnet für jeden Moment beide Augen. Drei Werte lassen sich mit kleinen Textdateien ändern. Jede Datei kommt in den Spielordner:

`...\steamapps\common\Lost Planet 3\Binaries\Win32\`

In die Datei kommt nur eine Zahl. Die Änderung wirkt beim nächsten Spielstart. Löschst du die Datei, gilt wieder der Standardwert.

| Datei | Bedeutung | Standard | Erlaubt |
|---|---|---|---|
| `lp3vr-resolution.txt` | Spielauflösung in Prozent von 1440 Zeilen (120 = 1728 Zeilen) | 120 | 80 bis 200 oder `auto` (Regler im Installer: 100 bis 200, Knopf „Auto“) |
| `lp3vr-texturepool.txt` | Texturspeicher des Spiels in MB | 2000 | 256 bis 6000 |
| `lp3vr-sharpen.txt` | Schärfe des 3D-Bildes (Kommazahl mit Punkt, z. B. 1.15) | 1.0 | 0 (aus) bis 1.25 |
| `lp3vr-hands.txt` | Linkshänder: `weapon=left` (Waffe in der linken Hand) und/oder `sticks=swap` (Sticks und Tasten getauscht). Wirkt nach 2 Sekunden, auch im Spiel. | rechtshändig | Schalter unten im Installer |

Eine weitere Datei liegt nicht im Spielordner, sondern unter `%LOCALAPPDATA%\LP3VR\`:

| Datei | Bedeutung | Standard | Erlaubt |
|---|---|---|---|
| `eye-distance.txt` | Augenabstand des 3D-Bildes in Prozent des echten. Weniger = flachere Tiefe, die Welt wirkt größer. Hilft, wenn alles wie eine Miniatur aussieht. | 80 | 20 bis 100 |

## Empfehlungen je Brille

| Brille | Bildrate | Spielauflösung | VR-Software |
|---|---|---|---|
| Meta Quest 3 (Virtual Desktop), **getestet** | 72 Hz, SSW aus | 125 % | Qualität Medium, Sichtfeld 75 % / 75 % |
| Pimax Crystal Super (Pimax Play), nicht getestet | kleinste angebotene (72 Hz, sonst 90 Hz) | 135 bis 150 % mit starker Grafikkarte | Renderqualität 100 %, Bewegungsglättung aus, parallele Projektion an |
| Pimax Dream Air / Dream Air SE (Pimax Play), nicht getestet | 72 Hz | 150 bis 200 % oder Auto, mit starker Grafikkarte | Renderqualität 100 %, Bewegungsglättung aus, Foveated Rendering aus, parallele Projektion an |

## Hinweise
- **Auflösung:** Mehr Prozent macht das Bild schärfer, kostet aber Grafikleistung. Fehlen Bilder (Ruckeln beim Seitwärtsgehen), eine Stufe zurück, etwa 5 Prozentpunkte. Erfahrungswert bei 72 Hz: 120 % und 125 % schaffen fast überall alle Bilder, 135 % nicht in schweren Szenen.
- **Die Spielauflösung hängt nicht von der VR-Software ab.** Dort darf man die Qualitätsstufe senken (z. B. Medium oder High statt Godlike). Das spart Arbeit beim Kodieren, und das Spielbild bleibt gleich groß.
- **Grafik-Einstellungen des Spiels** (MSAA, Schatten, Bloom) zu senken bringt im Zwei-Augen-Modus fast nichts. Nur Schatten ganz aus bringt etwa 15 %, sieht aber deutlich schlechter aus.
- **Schärfe:** Mehr Schärfe gleicht eine etwas kleinere Spielauflösung teilweise aus. Zu viel lässt Kanten flimmern; in kleinen Schritten von 0.05 bis 0.1 probieren.
- **Texturspeicher:** Grafikkarten mit 6 GB eher 1200, mit 4 GB eher 700.
- **Steam-Startoptionen** leer lassen. `-onethread` würde das Spiel auf einen Prozessorkern begrenzen.
- Deine eigenen Spieleinstellungen bleiben unberührt. Die Mod setzt ihre VR-Werte nur, während sie läuft, und stellt beim Beenden deine Werte wieder her.
