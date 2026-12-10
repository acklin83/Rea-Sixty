# Session 10.12.2026: ORC Extensions, Plan und Stufen 0 + 1

Auslöser: Frank, ORC 2.0 soll „Extensions“ bekommen (RME, MoreMe, Hue, DynaMount als Beispiele) und einen
Marketplace in ORC, alles gratis und open source. Plan, Anleitung für Autoren und Logikprüfung liegen privat in
`.local-docs/orc-extensions-plan.md` und `.local-docs/orc-extensions-guide-draft.md`.

## Entschieden

- Eine Extension hat zwei Hälften: ORC-Hälfte als Luau-Skript (immer), App-Hälfte nur wo die andere App es
  verlangt (REAPER-Skript, Resolve-Python …), über den Protokoll-Socket. Apps mit nur MIDI bedient die Bridge.
- Hue, DynaMount, OBS werden Extensions, vorinstalliert, mit Sonderrechten nur für den Umzug (Abgleich mit
  Rea-Sixty, alte Aktionsnamen). RME und MoreMe bleiben eingebaut, abschaltbar.
- Marketplace: Index `acklin83/orc-extensions`, Frank liest neue Extensions und Updates mit mehr Rechten, den Rest
  nimmt die CI an. Fremde Index-Adressen möglich, als ungeprüft markiert. Paket `.orcext`.
- Rechte angemeldet und bei jedem Aufruf geprüft. Einstellungsseiten nur aus ORCs Bausteinen.
- LAYER 1-3 bleiben fest, weitere Extensions über die Aktion „Extension zeigen“ (pro Taste: diese Fläche oder alle).
- UF1 und UC1 schon in ORC 2.0. Extensions zuerst, die offenen Bridge-Stufen danach.

## Gebaut (`c1e03e7d`)

- Luau 0.749 per FetchContent (URL + SHA-256), nur Compiler und VM als `orc_luau`, universal, /MT unter Windows.
- Option `ORC_EXTENSIONS` (aus ab Werk, `tools/orc-release.sh` erzwingt aus). Code und Tests werden immer gebaut.
- `orc/ExtManifest.*` (extension.json prüfen), `orc/ExtJson.*` (Luau und JSON), `orc/ExtRuntime.*` (ein Luau-Zustand,
  Thread, Warteschlange pro Extension; Grenzen 50 ms pro Aufruf, 500 ms fürs Laden, 64 MB; sandboxed; `require` nur im
  eigenen Ordner; `orc.log/on/timer/now/store/json/base64/sha256`), `orc/ExtHost.*` (Ordner `<supportDir>/extensions`,
  Ordnername = id).
- `orc/main.cpp` startet den Host nur mit `kShipped`.
- `tests/test_ext_host.cpp`: Manifest, Ablauf, Grenzen (auch gegen pcall im Skript), Sandbox, require, Store, Host.
- Luau in ORCs THIRD-PARTY-NOTICES.

## Gefunden beim Bauen

- WDLs JSON-Leser nimmt oben nur Objekt oder Liste. Ein gespeicherter Einzelwert („1“) war „Unexpected EOF“: Werte
  werden jetzt als Liste mit einem Eintrag gelesen.
- Eine Zeitgrenze, die nur einmal auslöst, fängt ein `pcall` im Skript ab. Die Grenzen bleiben deshalb gesetzt, bis
  der Aufruf zu ORC zurück ist.

## Zwischenfall

- Ein Recherche-Agent hat die DaVinci-Resolve-Werkzeuge der Sitzung benutzt und einen Resolve-Hintergrundprozess auf
  Franks Mac gestartet. Regel seither: nie eine App öffnen ohne zu fragen, Recherche nur mit Agenten, die nur
  Webseiten lesen.

## Offen

- Stufe 2 (UF8-Face, Aktion „Extension zeigen“, Aktionen, Einstellungsschema, `ext_sim`, Beispiel) auf Franks Wort.
