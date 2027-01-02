# VR-Deluge

Spielt den Deluge-Emulator [delugemu](https://github.com/SynthstromAudible/delugemu) auf einer Meta Quest 2, mit den Händen. Die Oberfläche ist eine WebXR-Seite im Quest-Browser. Emulator und Ton laufen auf dem Mac.

Liegt ein echtes, ausgeschaltetes Deluge auf dem Tisch, lässt sich das virtuelle genau darüberlegen. Dann spürst du beim Spielen echte Pads.

```
Quest-Browser ⇄ USB (adb reverse) ⇄ Bridge (Node) ⇄ QMP-Socket ⇄ DelugEmu → Ton am Mac
```

## Einrichten (einmalig)

1. **DelugEmu** von den [Releases](https://github.com/SynthstromAudible/delugemu/releases) laden, in Programme ziehen und einmal starten. Beim ersten Start bietet es an, Firmware und Werks-SD-Karte zu laden.
2. **Node** (ab Version 20) und **adb** installieren:

   ```bash
   brew install node android-platform-tools
   ```
3. **Entwicklermodus der Quest** in der Meta-Horizon-App auf dem Handy einschalten. Danach das USB-Kabel anstecken und in der Brille „USB-Debugging zulassen“ bestätigen.
4. **Handtracking** in den Einstellungen der Quest einschalten.
5. In diesem Ordner:

   ```bash
   npm install
   ```

## Starten

Emulator mit offenem Steuer-Socket:

```bash
/Applications/DelugEmu.app/Contents/MacOS/DelugEmu -- -qmp unix:/tmp/dz_qmp.sock,server,nowait
```

Bridge, in einem zweiten Terminal in diesem Ordner:

```bash
npm start
```

Port zur Brille durchreichen (nach jedem Anstecken erneut):

```bash
adb reverse tcp:8080 tcp:8080
```

Dann im Quest-Browser `http://localhost:8080` öffnen und „Brille starten“ antippen. Dieselbe Adresse geht auch am Mac, dort mit der Maus: klicken, über Encodern scrollen, Rechtsklick hält gedrückt (z. B. SHIFT).

Ohne Emulator zum Ausprobieren: `npm run mock`.

## Über das echte Deluge legen

1. Im Menü hinter dem Panel mit dem Zeigefinger **Einmessen** antippen. Das virtuelle Panel verschwindet.
2. Mit **demselben Zeigefinger** nacheinander die Mitte der vier Eck-Pads berühren und je eine Sekunde ruhig halten: hinten links, hinten rechts (Audition-Spalte), vorne rechts, vorne links. Der Balken über dem Finger zeigt den Fortschritt.
3. Mit ← → ↑ ↓, höher/tiefer, ↺ ↻ und − + fein nachstellen.

Die Quest merkt sich die Position, wenn ihr Browser dauerhafte Anker unterstützt. Verschiebst du das Gerät, musst du neu einmessen: Der Quest-Browser gibt keine Kamerabilder heraus, deshalb kann die Seite das Gerät nicht selbst verfolgen.

## Spielen

| Was | Wie |
| --- | --- |
| Pad, Button | mit dem Zeigefinger antippen, beide Hände gleichzeitig |
| SHIFT + Pad | mit einer Hand halten, mit der anderen tippen |
| Encoder drehen | mit Daumen und Zeigefinger greifen und drehen |
| Encoder drücken | von oben antippen |
| Encoder gedrückt drehen | Mittelfinger mit an den Knopf legen |
| Controller statt Hände | Spitze vor dem Controller tippt, Stick links/rechts dreht den Encoder darunter |

„Nur Zeigefinger“ im Menü schaltet auf alle zehn Finger um. Dann lösen Nachbarfinger leichter versehentlich aus. „Panel: Glas“ lässt das echte Gerät durchscheinen.

Die Lautstärke regelst du am Mac. Der OUTPUT-LEVEL-Knopf ist nur Zierde, weil der Emulator dafür keinen Steuerbefehl hat.

## Feinabstimmung

Als Anhang an die Adresse, in Millimetern, z. B. `http://localhost:8080/?press=5&release=12`:

- `press` (4): Höhe über dem Pad, ab der es auslöst
- `release` (10): Höhe, ab der es loslässt
- `knob` (14): Höhe der Encoder-Knöpfe. Geschätzt, am besten am Gerät nachmessen.

Optionen der Bridge, z. B. `npm start -- --hz 20`:

- `--hz` (30): Wie oft der Zustand gelesen wird. Bei Aussetzern im Ton senken.
- `--port` (8080), `--qmp` (`/tmp/dz_qmp.sock`)

Setzt der Ton trotzdem aus, ist meist der Rechner zu langsam für den Song. Dann DelugEmu mit `--audio-buffer 50` starten (vor dem `--`). Das kostet Latenz.

## Tests

```bash
npm test
```

Zusätzlich gegen einen laufenden Emulator, ohne dass die Bridge läuft (drückt PLAY, ein Pad und dreht das Tempo):

```bash
DELUGEMU_QMP=/tmp/dz_qmp.sock npm test
```

## 3D-Modelle

Das Gerät baut `tools/build_panel.py` mit Blender, aus den Maßen in `shared/layout.js`. Nötig ist das nur, wenn du das Modell ändern willst (Python 3.13):

```bash
pip install bpy==5.3.1 pillow
```

```bash
python tools/build_panel.py --preview vorschau.png
```

Die Oberkanten von Pads (0 mm) und Knöpfen (14 mm) müssen so bleiben, sonst stimmen Auslösehöhe und Einmessung nicht mehr. `npm test` prüft das. Liegt das virtuelle Deluge über dem echten, wird das Gehäuse ausgeblendet und nur die Oberseite gezeigt.

## Herkunft

- Positionen in `shared/layout.js` und Frontgrafik `tools/panel.png` (Tastatur-Hinweise an den Gold-Knöpfen entfernt), aus der `web/assets/faceplate.webp` entsteht: delugemu, (c) 2026 delugemu contributors, GPL-2.0-or-later.
- Handmodelle `web/assets/hand-*.glb`: [`@webxr-input-profiles/assets`](https://github.com/immersive-web/webxr-input-profiles) 1.0.20, MIT, siehe `web/assets/hand-LICENSE.md`.
