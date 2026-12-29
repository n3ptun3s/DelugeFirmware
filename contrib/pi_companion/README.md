# Pi Companion

Ein Raspberry Pi 4 als Effekt- und Klangerzeuger-Box für das Deluge, über ein einziges USB-Kabel. Der Pi ist USB-Host,
das Deluge ist Audio-Interface und Taktgeber: 8 Kanäle zum Pi, 4 zurück, dazu USB-MIDI.

Stand: **Phase 1, Machbarkeit.** Die Skripte bereiten den Pi vor und messen Latenz und Aussetzer. Effekte, Pianoteq,
iPad-Oberfläche und Pisound folgen, wenn die Messwerte stimmen. Die Firmware wird nicht verändert.

**Noch nicht auf echter Hardware getestet.** Geprüft sind bisher nur die Skripte an einem JACK-Dummy und das Kompilieren
des Kernel-Moduls (x86, Linux 6.12).

## Voraussetzungen

- Raspberry Pi 4 mit Raspberry Pi OS **Lite, 64-bit**, und eigenem Netzteil
- Deluge mit Community-Firmware **c1.4** (Nightly). Vorher die SD-Karte sichern.
- USB-Kabel vom Pi (USB-A) zum Deluge (USB-B)

Ein aufgesteckter Pisound stört nicht, wird in Phase 1 aber nicht benutzt.

## Einrichten

Am Deluge `SETTINGS > USB AUDIO > MODE` auf `MULTITRACK` stellen und das Deluge neu starten.

Auf dem Pi zeigt `--dry-run` vorab, was passieren würde:

```bash
./setup.sh --dry-run
```

```bash
./setup.sh && sudo reboot
```

```bash
./kernel/build.sh && sudo reboot
```

```bash
./measure.sh info
```

### Warum ein eigenes Kernel-Modul?

Das Deluge bietet Linux die Wiedergabe in zwei Varianten an: eine folgt dem Takt des Deluge, die andere dem des Pi.
Linux nimmt immer die zweite, auch mit `implicit_fb=1`. Aufnahme und Wiedergabe laufen dann auf zwei Takten
auseinander, und JACK setzt regelmäßig aus. Der [Patch](kernel/prefer-implicit-feedback.patch) ändert nur diese Auswahl.

**Nach jedem Kernel-Update `kernel/build.sh` erneut ausführen**, sonst gilt wieder das Original-Modul.

## Messen

### Latenz

Der Messton geht vom Pi ins Deluge und zurück. Dafür am Deluge:

1. Einen Audio-Clip anlegen, `AUDIO SOURCE` auf `USB INPUT`, Modus `LOOPER` oder `SAMPLER`, damit er den Eingang abhört.
2. Im selben Menü `USB BUS` auf `USB 3/4` stellen.
3. **Lautstärke herunterdrehen.** Stimmt die Einstellung noch nicht, kommt der Messton aus den Boxen.

```bash
./measure.sh latency -p 128 -n 3
```

```bash
./measure.sh latency -p 64 -n 3
```

Das Ergebnis enthält alle Puffer, die auch ein Track auf dem Weg durch die Effekte und zurück durchläuft. Erwartet sind
grob 12–19 ms bei 64 Frames, Ziel ist unter 20 ms.

### Aussetzer

Einen möglichst vollen Song abspielen, einen Track auf `USB 5/6` legen, dann 30 Minuten laufen lassen. Der Track kommt
über den Pi zurück und ist am Deluge zu hören.

```bash
./measure.sh soak -p 128 -n 3
```

Ziel sind 0 Xruns. Danach mit `-p 64` wiederholen. Mit `-t 60` dauert ein Vorabtest eine Minute.

| Beobachtung | Wahrscheinliche Ursache |
| --- | --- |
| Xruns in gleichmäßigem Abstand | Der Takt folgt nicht dem Deluge, siehe Zeile `Clock:` |
| Xruns nur bei `-p 64` | Puffer zu klein: bei 128 bleiben oder einen Realtime-Kernel testen |
| `Power and temperature: PROBLEM` | Netzteil zu schwach oder Kühlung fehlt |
| Brummen | Masseschleife: anderes Netzteil oder USB-Isolator |

## Rückgängig machen

```bash
./kernel/build.sh --remove
```

```bash
./setup.sh --remove && sudo reboot
```
