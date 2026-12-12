# Session 12.12.2026: ORC Extensions, Stufe 2

Auftrag Frank: „weiter mit Stufe 2“. Plan `.local-docs/orc-extensions-plan.md` (privat), Stufen 0 und 1 siehe
`docs/session-2026-12-10-orc-extensions.md`. Weiterhin hinter `ORC_EXTENSIONS` (aus ab Werk): für Frank und Kunden
ändert sich nichts.

## Gebaut

- **UF8-Face einer Extension:** `orc.uf8.face{...}` und `face:show{strips, softKeys}` im Skript.
  - `orc/ExtFace.*` hält den Schnappschuss und die Eingaben zurück zum Skript. Fader und V-Pots werden gefaltet,
    solange das Skript beschäftigt ist.
  - `orc/ExtUf8Face.cpp` malt den Schnappschuss als `Uf8Face`. Der Motor fährt nie gegen die Hand.
- **`Uf8Surface`:** die Faces sind eine Liste.
  - Je Extension mit Face kommt ein Modus `kExtBase + i` dazu.
  - Stoppt die Extension, fällt die Fläche auf das zurück, was LAYER 1 zeigt.
  - Die LAYER-Tasten bleiben fest.
- **Aktionen:** `orc.actions.add{id, name, label, kind, run, state}` wird zu Builtins `ext:<id>:<action>` in der
  Kategorie „Extensions“ (`orc/ExtActions.cpp`).
  - Dazu kommt „Show <Name>“ (`ext_show:<id>`) für die Fläche der Taste.
  - „… on all surfaces“ gibt es nur bei Faces auf mehr als einer Fläche.
  - Kurzlabel über das neue `bnd::setBuiltinShortLabel`.
- **Einstellungsseite:** Gruppe „Extensions“ mit einer Liste und einer Seite pro Extension (Felder und Log).
  - `orc.settings.schema/get/status/propose`. Die Werte liegen in `data/settings.json` und gehören dem Nutzer, das
    Skript liest sie nur.
  - Feldtypen: text, number, toggle, choice, address, secret, button, status, note.
- **`surfacesLost` / `surfacesBack`** gehen bei der Übergabe an REAPER und zurück an die Extensions.
- **`tools/ext_sim`:** Eine Extension läuft ohne ORC und ohne Gerät auf einer UF8 in Software.
  - Befehle und `expect`-Zeilen machen eine Befehlsdatei zum Test.
  - Beispiel-Extension in `orc/examples/ch.stoersender.example` (acht Pegel, ohne Netz).
- **Tests:**
  - `test_ext_face`
  - `ext_example`: ext_sim mit `tests/ext_example.sim`
  - `test_orc_settings`: Builtins, Kategorie, Label, Druck, Seite und Bearbeiten
  - Alle laufen in Mac-CI und ORC-Windows-CI.

## Entscheide beim Bauen

- **Face, Aktionen und Schema gibt es nur, während das Skript lädt.** ORCs Builtin-Tabelle hat keinen Lock. Die
  Extensions laden deshalb, bevor die Flächen starten, und ORC trägt ihre Aktionen auf dem Hauptthread ein.
- **Zwei Show-Aktionen statt eines neuen Binding-Felds** (LP11). ORCs Seite hat kein Feld für einen Parameter, und
  ein neues Feld in `Binding` wäre die Stack-Falle unter Windows.
- **Die Liste mit Zeilen** im Schema (für Hue) fehlt noch und kommt mit Stufe 4.
- **Das Beispiel hat `minOrc` 1.8.3**, damit ein Dev-Build es lädt. Bei 2.0 setze ich es auf 2.0.0.

## Gemessen

- Ein volles `face:show` (8 Strips) kostet 3,2 µs. Luau läuft nie im Mal-Takt, das Face liest nur den Schnappschuss.

## Offen

- Am Gerät gesehen hat das noch niemand. Zum Ausprobieren braucht es einen Build mit `-DORC_EXTENSIONS=ON` und den
  Beispielordner in `~/Library/Application Support/ORC/extensions/`. Danach „Show Example“ auf eine Taste legen.
- Stufe 2b (UF1 und UC1) oder Stufe 3 (Netz und Rechte), auf Franks Wort.

# Stufe 2b: UF1, UC1 und „immer alles“ (12.12.2026, später)

Auftrag Frank: „Kannst mir 2 weiter bauen“, Rückfrage ergab Stufe 2b.

## Entscheide Frank

- **Immer alles:** Eine Extension, deren Ansicht aktiv ist, bekommt jedes Bedienelement, auch den CHANNEL-Encoder der
  UF8 und den Jog der UF1. „Main gehört ja zur RME Extension und wird mit dieser aktiv.“
- **ORC behält:** 360, auf der UF8 LAYER 1-3, und jede Taste mit einer „Show …“-Aktion. Auf der UC1 zusätzlich
  PRESETS.
- **Hue und DynaMount** behalten CHANNEL = Main bis zu ihrem Umzug (Stufe 4).
- **Umschalten** über „Show <Name>“ auf einer Taste und über das ORC-Menü, pro Fläche ein Untermenü.

## Gebaut

- `db86c5cb` **UF8:** CHANNEL-Encoder, jede Taste mit Namen (`onButton`) und ihre Lampen (`show{ keys }`). Eine
  User-Taste mit Show-Aktion bleibt in jeder Ansicht bei ORC.
- `7a8e32cf` **UF1:** `orc.uf1.face` (Fader, Pots, Jog, Channel, Soft-Keys, Tasten).
  - `ExtUf1Face` malt mit den Teilen von TotalMix in Layout 1: V-Pot-Reihe, Soft-Key-Reihe, Pacer, kleine Anzeige
    und SOLO/CUT/SEL.
  - Die letzten zwei sind jetzt in `RmeFace` öffentlich, TotalMix ist unverändert (61/61 ctest).
  - Beim Wechsel malt die Fläche alles neu.
- `5d0295c9` **UC1 und Menü:**
  - `orc.uc1.face` (Regler und Tasten nach Namen, Anzeige, Ringe, Lampen, Meter). PRESETS malt über das Face.
  - Menü: „Show on UF8/UF1/UC1 ▸ TotalMix / Example“ auf Mac und Windows.
- Beispiel auf allen drei Flächen, `ext_sim` für UF1 und UC1 als Text, `test_ext_surfaces`.

## Offen

- Am Gerät gesehen hat das noch niemand. Besonders zu prüfen:
  - ob die UF1 in Layout 1 alle Felder der Extension malt;
  - die UF1-Rückkehr zu TotalMix (alles neu gemalt?);
  - die UC1-Lampen.
- Zum Ausprobieren: ORC mit `-DORC_EXTENSIONS=ON` bauen und `orc/examples/ch.stoersender.example` nach
  `~/Library/Application Support/ORC/extensions/` kopieren.
- Nächste Stufe: 3 (Netz und Rechte), auf Franks Wort.
