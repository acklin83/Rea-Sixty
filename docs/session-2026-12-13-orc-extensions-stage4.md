# Session 13.12.2026: ORC Extensions, Stufe 4 (Umzüge)

Auftrag Frank: „Ok kannst los legen“ (Stufe 4). Plan: `.local-docs/orc-extensions-plan.md`, Abschnitt 15.

## Entscheid Frank

- **Keine Aliase der alten Aktionsnamen** (`hue_scene_recall`, `obs_record_toggle` …). ORC bot sie nie an
  (`orc/OrcActions.h` kennt nur RME, Brightness, Media, DAW, Extensions), Franks `orc.json` enthält keine. OBS läuft
  in ORC über die Bankart „OBS Scenes“, und die bleibt.

## Gebaut

- `34f86894` **4.1 ORC-Bausteine:**
  - Einstellungsschema: Listen mit Zeilen (Zellen `<liste>.<zeile>.<feld>`), Auswahl mit Wert und Anzeige,
    `orc.settings.options`, Feld `colour` mit `orc.palette`, `orc.settings.set`.
  - Rechte: `user:<liste>.<feld>` (jede Zeile), `"ports": ["user:<feld>"]` (Port aus einem Zahlenfeld).
  - UF8-Face: Strip-Felder `type` und `number`, Wertzeile bis 19 Zeichen.
  - Mitgeliefert: `orc/extensions/<id>` im Paket, Installation beim Start, `removed.json`, neuere Version ersetzt
    ältere. Sonderrechte (`orc.modes`, `orc.bank`, keine Freigabe nötig) nur bei Byte-Gleichheit mit dem Paket.
  - Handover: ORC wartet bis 1 s auf die mitgelieferten, Positionen und Werte über die modes-Dateien.
  - Mit `ORC_EXTENSIONS`: C++-Manager aus, LAYER 2/3 = Hue-/DynaMount-Extension, alte Studio-Seiten weg.
- `5d9e02e2` **4.2 OBS:** obs-websocket über `orc.ws`, Aktionen Aufnahme/Pause/Kapitel, Bankart OBS Scenes,
  `ext_sim --test`, `test_ext_moved`, Testserver-Helfer in `tests/TestNetServer.h`.
- `2a6ad3db` **4.3 DynaMount:** Face auf LAYER 3, Gen1 über `orc.tcp` mit den Bytes des Mitschnitts, Presets,
  Positionen beim Handover.
- `9f476854` **4.4 Hue:** Face auf LAYER 2, Bridge über `orc.http` (selbst signiert), Koppeln, Abfrage im Takt,
  Farbmathematik, Szenen.
- Autorenanleitung: Rechte, Einstellungsseite (Listen), UF8-Strip-Felder, `ext_sim --test`.

## Was ein Test fand

- OBS: Schliesst OBS mit 4009, bevor das Skript seine Antwort aufs Hello gesendet hat, schlug das Senden fehl, und
  das Skript meldete „could not answer the hello“ statt der Passwort-Meldung. Jetzt meldet `onClose` den Grund.

## Offen

- Alles am Gerät: LAYER 2/3 mit den Extensions, echte Bridge, echte Ständer, echtes OBS, Handover mit REAPER.
  Frank braucht dafür einen ORC-Build mit `-DORC_EXTENSIONS=ON`.
- Kein HTTPS-Test gegen eine Bridge (443 braucht Root, die Adresse hat keinen Port).
- Die C++-Fassungen fliegen aus ORC, wenn Frank jede am Gerät abgenommen hat (spätestens Stufe 7).
- Nächste Stufe 5 (Marketplace) auf Franks Wort.
