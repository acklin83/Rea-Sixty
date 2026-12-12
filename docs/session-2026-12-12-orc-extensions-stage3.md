# Session 12.12.2026: ORC Extensions, Stufe 3 (Netz und Rechte)

Auftrag Frank: „Ok kannst anfangen“ (Stufe 3). Plan: `.local-docs/orc-extensions-plan.md`, Abschnitt 14.

## Entscheide Frank

- **E1 Freigabe auf der Seite der Extension:** wer `net`, `files` oder `peer` anmeldet, startet erst nach „Allow“.
  Ändert sich die Rechteliste, wartet sie wieder.
- **E2 Weglassen, bis eine Extension es braucht:** Ereignisstrom (`orc.http.stream`), `wss://`, TLS über TCP.
- **E3 HTTPS: davor und danach prüfen.** Das System löst den Namen selbst auf. ORC prüft mit eigener Auflösung
  davor und mit der Adresse, mit der das System verbunden hat, danach. Weiterleitungen gehen ans Skript.

## Gebaut

- `3548b5a5` **3.1/3.2:**
  - `orc/ExtPermit`: die reine Rechteprüfung, die Rechte in Worten, ein Schlüssel für die Freigabe.
  - `orc/ExtNet`: HTTP, HTTPS, TCP, UDP, WebSocket ohne Luau.
  - `reasixty::http::beginWith`: macOS, Windows, Linux. Rea-Sixtys `begin()` ist unverändert.
  - `WsClient::adopt`.
- `16743fe7` **3.3-3.7:**
  - Luau-API `orc.http.request`, `orc.tcp.connect`, `orc.udp.open`, `orc.ws.connect`, `orc.osc`, `orc.files`,
    `orc.hmac`.
  - Freigabe: `start` erst nach „Allow“, gespeichert in `extensions/consent.json`. Die Seite zeigt die Rechte in
    Worten.
- `b3f53fb2` **3.8 peer:**
  - Die App-Hälfte meldet sich auf dem Socket der Bridge mit `"ext"` an und nimmt keinen DAW-Platz.
  - Der Socket läuft auch ohne DAW-Bridge und während REAPER die Flächen hat; DAW-Anmeldungen werden dann
    abgelehnt.
  - Luau-API `orc.peer.on/send/connected`.
- Autorenanleitung Abschnitte 5, 6, 10, 11, 13 nach dem Gebauten.

## Abweichungen vom Plan

- **100.64/10 zählt als LAN.** Dort liegen alle Geräte eines Tailscale-Netzes, sonst käme ein Name von dort als
  „öffentlich“ durch.
- **`lan` umfasst den eigenen Rechner nicht.** Sonst käme eine Extension an ORCs Einstellungs-Socket und an MoreMe.
  127.0.0.1 erreicht sie nur, wenn der Nutzer die Adresse selbst einträgt.
- **Kein Broadcast, kein Multicast.** UDP hört nur Antworten von Adressen, an die es gesendet hat.
- **Kein zweites Beispiel als Ordner, kein Netz in ext_sim-Skripten.** Das Netz aus Luau testet `test_ext_host`
  gegen lokale Server. ext_sim gibt die Rechte frei und listet sie.

## Offen

- Die Freigabe-Seite im Fenster hat noch niemand gesehen (nur die Syntax geprüft, die Wörter im Test).
- HTTPS ist nicht gegen eine echte Hue-Bridge geprüft, nur gegen einen selbst signierten Server auf 127.0.0.1, in
  der CI auf Mac und Windows.
- Eine App-Hälfte aus einer echten App gibt es noch nicht.
- Nächste Stufe: 4 (Umzüge OBS, DynaMount, Hue), auf Franks Wort. Davor braucht Hue die Liste mit Zeilen im
  Einstellungsschema.
