# N.I.C.E. 2 Community Patch (N2CDA)

Inoffizieller Patch für **N.I.C.E. 2** (Synetic, 1998/2000; englisch **BreakNeck**) für aktuelle
Windows-Systeme und Breitbild-Monitore – deutsche und englische GOG-Version.

> **Voraussetzung:** eine eigene, installierte **GOG-Version** von N.I.C.E. 2, deutsch oder
> englisch ([GOG.com](https://www.gog.com/de/game/nice_2), Offline-Installer 1.1.0).
> Andere Versionen (z. B. Steam) sind nicht getestet; der Installer lehnt abweichende Dateien ab.
> Dieses Repository enthält **keine Dateien des Originalspiels** – keine Exes, Daten, Musik und
> keine dgVoodoo-Binaries. Der Installer verändert nur deine eigene Installation und legt vorher
> eine Sicherung an.
>
> Für Musik im Spiel: den [N.I.C.E. 2 Soundtrack auf Steam](https://store.steampowered.com/app/1286440/NICE_2_Soundtrack/)
> (auf GOG nicht erhältlich).

*English summary below.*

## Vorher / Nachher

3440×1440, gleiche Strecke. Original: 4:3 mit Balken, kein Texturfilter, winziges HUD und
Spiegel:

![Original](docs/vorher.jpg)

Mit Patch: Hor+ Breitbild, mitskaliertes HUD und Spiegel, 16× Texturfilter, 8× MSAA, mehr
Landschaft und Sichtweite:

![Mit Patch](docs/nachher.jpg)

## Auf einen Blick

**Enthalten**

| Datei | Zweck |
|---|---|
| `N2CDA.dll` | der Patch (eigener Code, Quelltext in `src\`) |
| `N2CDA.ini` | Einstellungen mit Erklärungen |
| `install.ps1` | prüft und patcht deine Installation, legt eine Sicherung an |
| `uninstall.ps1` | stellt den Originalzustand wieder her |
| `src\` | Quellcode und Build-Skript (Visual Studio) |

**Nicht enthalten** – das bringst du selbst mit bzw. lädt der Installer aus der Originalquelle:

| Was | Woher |
|---|---|
| Das Spiel (Exes, Strecken, Autos, Texturen, Sounds) | deine GOG-Installation, deutsch oder englisch |
| Musik | dein [N.I.C.E. 2 Soundtrack auf Steam](https://store.steampowered.com/app/1286440/NICE_2_Soundtrack/) |
| dgVoodoo 2 | lädt der Installer aus dem [offiziellen Release](https://github.com/dege-diosg/dgVoodoo2/releases) (optional) |

## Was der Patch macht

| Bereich | Original | Mit Patch |
|---|---|---|
| Boden/Wände verschwinden bei hoher Detailstufe | Strecken-Mesh über 6000 Vertices wird komplett übersprungen | Limit angehoben |
| Landschafts-Details | Polygon-Puffer 4000 pro Bild | 16000, Budget einstellbar |
| Breitbild | 4:3 gestreckt bzw. Zoom | Hor+ (mehr Sicht zur Seite), Objekte am Bildrand werden mitgezeichnet |
| HUD | fest für 800×600, bei hohen Auflösungen winzig | skaliert mit (automatisch oder fest) |
| Rückspiegel | klein, Gegner ab 600 Einheiten ausgeblendet | skaliert mit, größere Reichweite |
| Gegner-Sichtweite | Autos ab 1000 Einheiten ausgeblendet | einstellbar bis 6000 |
| Sichtweite-Regler | max. 100 % | bis 300 % |
| CD-Musik | braucht die Original-CD (Red Book Audio) | spielt `Music\Track01..NN.wav` |
| Einstellungen | `HKLM` → braucht Adminrechte bzw. landet in der UAC-Virtualisierung | eigener Zweig unter `HKCU` |
| `N2_Setup.exe` / `BN_Setup.exe` | Admin-/Kompatibilitätswarnung beim Start | eingebettetes Manifest, keine Warnung |
| Setup-Dialog | – | neue Gruppe „Mod-Einstellungen (N2CDA)“ (englisch „Mod settings“) |
| Grafik-Wrapper | dgVoodoo 2.8.2 (stürzt gelegentlich im Menü ab) | optional dgVoodoo 2.87.6 aus dem offiziellen Release |

Technisch: Die Spiel-Exes importieren `ADVAPI32.dll`/`WINMM.dll` nach der Installation aus
`N2CDA.dll` (nur der DLL-Name in der Importtabelle wird geändert). `N2CDA.dll` leitet alles
weiter, fängt die Registry-Zugriffe und die CD-Audio-Befehle ab und patcht beim Start einige
Stellen im Speicher – an den Dateien auf der Platte ändert sich sonst nichts.

## Installation

1. N.I.C.E. 2 über GOG installieren (deutsch oder englisch).
2. Optional: den [Soundtrack auf Steam](https://store.steampowered.com/app/1286440/NICE_2_Soundtrack/)
   kaufen und installieren (landet in `steamapps\music\NICE2_Soundtrack`).
3. Das Release-Zip `NICE2-CommunityPatch-<version>.zip` von der
   [Releases-Seite](../../releases) entpacken.
4. Im entpackten Ordner eine PowerShell öffnen und starten:

   ```powershell
   powershell -ExecutionPolicy Bypass -File .\install.ps1
   ```

   Spiel und Soundtrack werden automatisch gefunden (GOG-Registry bzw. alle Steam-Bibliotheken),
   die Sprachversion erkennt der Installer selbst. Liegen sie woanders, Pfade angeben – beide unabhängig voneinander:

   ```powershell
   powershell -ExecutionPolicy Bypass -File .\install.ps1 -GamePath "D:\Spiele\NICE 2" -SoundtrackPath "E:\Musik\NICE2_Soundtrack"
   ```

   | Parameter | Bedeutung |
   |---|---|
   | `-GamePath` | Spielordner (der mit `n2_std.exe`) |
   | `-SoundtrackPath` | Soundtrack-Ordner (enthält `wav\01 Track01.wav` …) |
   | `-NoDgVoodoo` | dgVoodoo 2.8.2 von GOG behalten, nichts herunterladen |
   | `-NoMusic` | keine Musik kopieren |

5. `N2_Setup.exe` (englisch `BN_Setup.exe`) starten, Auflösung wählen (z. B. `3440x1440x16`) und die Mod-Einstellungen
   prüfen, dann spielen.

Der Installer prüft alle Exes per SHA-256 und bricht ab, ohne etwas zu ändern, wenn eine davon
nicht der GOG-Version entspricht. Originale liegen danach in `_N2CDA_backup\`. Die deutsche
Version speichert ihre Einstellungen unter `HKCU\Software\SYNETIC_DE`, die englische unter
`HKCU\Software\SYNETIC` – beide können parallel installiert sein.

### Deinstallation

```powershell
powershell -ExecutionPolicy Bypass -File .\uninstall.ps1
```

stellt Exes und dgVoodoo wieder her und entfernt `N2CDA.dll`. Mit `-All` werden auch
`N2CDA.ini`, Logs und `Music\` gelöscht.

## Musik

Das Spiel spielte seine Musik als Audio-Tracks von CD. Der Patch spielt stattdessen
`Music\Track01.wav` … `Track04.wav` (Ordner per `MusicDir` in `N2CDA.ini` änderbar). Der
Installer kopiert sie aus dem Steam-Soundtrack (`wav\01 Track01.wav` → `Music\Track01.wav`).
Andere Quellen funktionieren genauso, solange die Dateien so benannt sind.

## Einstellungen

Alles Wichtige ist im Setup unter „Mod-Einstellungen (N2CDA)“ wählbar; alle Schlüssel mit
Erklärung stehen in [`N2CDA.ini`](N2CDA.ini). Mit `Log=1` schreibt jede Exe ein
`N2CDA_<exe>.log` in den Spielordner – bei Problemen bitte mit in ein Issue packen.

## Einschränkungen

- Unterstützt werden die deutsche und die englische GOG-Version (Offline-Installer 1.1.0,
  Build 66034). Andere Versionen lehnt der Installer ab.
  Andere Versionen lehnt der Installer ab.
- Die Speicher-Patches sind für `n2_std` (Simulation) und `n2_arc` (Arcade) ausgelegt und
  getestet. `n2_lite` und die Netzwerk-Exes (nur deutsche Version) bekommen sicher Musik und
  Registry; welche Speicher-Patches dort greifen, steht im Log.
- Namensschilder der Gegner können vereinzelt durch Wände sichtbar sein.

## Selbst bauen

Visual Studio 2019/2022 mit C++-Desktop-Workload, dann `src\build.cmd` → `dist\N2CDA.dll`.

## Danksagung

- Synetic für das Spiel.
- [dgVoodoo 2](https://github.com/dege-diosg/dgVoodoo2) von Dege – wird vom Installer aus dem
  offiziellen Release geladen und nicht hier verbreitet.

## Lizenz

Eigener Code: MIT, siehe [LICENSE](LICENSE). N.I.C.E. 2 und alle Spielinhalte gehören ihren
Rechteinhabern; dieses Projekt steht in keiner Verbindung zu Synetic, UniqueGames oder GOG.

---

## English summary

Unofficial patch for **N.I.C.E. 2 / BreakNeck**, English or German GOG version (offline installer 1.1.0;
other versions such as Steam are untested and rejected by the installer). You need your own copy
([GOG.com](https://www.gog.com/en/game/nice_2)); music from the
[N.I.C.E. 2 Soundtrack on Steam](https://store.steampowered.com/app/1286440/NICE_2_Soundtrack/)).
No original game files are included. It fixes the vanishing track/walls at higher detail,
raises the polygon budget, adds Hor+ widescreen, HUD and mirror scaling, longer opponent and
mirror draw distance, CD music from WAV files, per-user registry settings, a manifest for
`BN_Setup.exe`/`N2_Setup.exe` and a "Mod settings" group in the setup dialog. Install with
`powershell -ExecutionPolicy Bypass -File .\install.ps1` (options `-GamePath`,
`-SoundtrackPath`, `-NoDgVoodoo`, `-NoMusic`; game and soundtrack paths are independent, the
language is detected automatically); undo with `uninstall.ps1`. Then start `BN_Setup.exe`, pick the resolution and check the mod settings.
