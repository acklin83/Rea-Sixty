# Web-Fenster für Settings, Stufe 0, 23.12.2026

Ziel: das Settings-Fenster und der Learn-HUD sollen für v1.0 als Web-Fenster kommen, wie ORCs Settings (WKWebView am Mac, WebView2 unter Windows, Browser unter Linux). Bevor eine Seite umzieht, misst ein Testfenster, was niemand gemessen hatte: läuft eine Web-Ansicht in REAPERs Prozess, und landen getippte Tasten im Feld oder bei REAPERs Kürzeln.

## Gebaut
- `extension/src/webui/WebSpike.{h,cpp}`: Seite, Log, Tastatur-Haken, Transport-Beobachtung.
- `WebSpike_mac.mm` (NSWindow + WKWebView), `WebSpike_win.cpp` (WebView2, Loader statisch wie bei ORC), `WebSpike_linux.cpp` (Sonde + Seite im Browser).
- Aktion „Rea-Sixty: Debug: web window test (stage 0)“, nur registriert mit ExtState `rea_sixty/web_stage0`. Kein Kunde sieht sie. Das Settings-Fenster ist nicht angefasst.
- Log: `rea_sixty_web_stage0.log` über `logPath()` (`/tmp`, unter Windows `%TEMP%`).
- `CMakeLists.txt`: WebKit-Framework am Mac; unter Windows das WebView2-Paket auch für die Extension (gleicher Name, gleiche Version und Prüfsumme wie bei ORC).

## Gemessen am Mac (REAPER 7.86, macOS 27.2)
- Die Web-Ansicht kommt in REAPERs Prozess hoch, die Seite lädt, das Fenster schliesst und entlädt sauber.
- Buchstaben und Einfügen (Cmd+V) erreichen das Feld ohne Zutun.
- ⛔ Die Leertaste nicht: REAPER spielt und stoppt, und ein Haken über `accelerator` wird nach ihr gar nicht gefragt. Das gilt auch, wenn er als `<accelerator` vorne in der Kette steht (wird registriert, hilft nicht), bei Antwort -1 wie bei -10, und auch ein `performKeyEquivalent` am Fenster wird für sie nie aufgerufen.
- ✅ Es geht mit `hwnd_info`: beantwortet die Extension Typ 0 („ist das ein Textfeld“) mit 1, fragt REAPER den Haken auch nach der Leertaste, und mit Antwort -1 landet sie im Feld. Zehn Leertasten, kein Transportwechsel. Typ 1 wurde nie gefragt.

## Folgerung für den Bau
Die Seite meldet, ob gerade ein Eingabefeld den Fokus hat. Nur dann sagt `hwnd_info` „Textfeld“ und der Haken reicht die Taste ans Fenster. Sonst bleiben REAPERs Kürzel wirksam, auch wenn das Settings-Fenster vorne ist.

## Offen
- Windows und Linux am Testrechner messen (WebView2 in REAPERs Prozess; unter Linux, welche Wege zu einer Web-Ansicht es gibt). Gebaut ist beides, CI grün.
- Linux: REAPER zeichnet über GDK 3 mit eigenem Ereignis-Handler (`swell-generic-gdk.cpp`). Ein GTK-Fenster im selben Prozess würde ihn ersetzen, darum dort voraussichtlich Browser oder eigener Prozess.
- Entschieden: Focused-Track-Panel und Mode-Banner bleiben ReaImGui und bekommen nur die neuen Farben.

Commits: `09f096bd`, `fc251a0a`, `fc27d65d`.
