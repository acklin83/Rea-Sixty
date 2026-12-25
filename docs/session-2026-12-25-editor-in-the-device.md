# 25.12.2026: accent colour, the editor in the device, FX Learn cropped

Asked for and approved by Frank on pictures (`.local-docs/gui-facelift/platz-2026-12-25/`).

- **Accent colour** (Appearance, Theme): ExtState `accent`, six hex digits, empty = yellow.
  `webui/Accent.h` derives the writing on it and the accent as writing (4.5 : 1, both
  themes, held by `test_webui_panes`). Warnings have their own `--warn` and stay yellow.
- **Bindings**: sections between `Form::wellBegin()` / `wellEnd()` stand in the drawing's
  `well` (`devices.js`). UF8: over V-Pots and faders, SEL (one binding, drawn eight times)
  as a tile beside the foot switches. UF1: beside the drawing, the bank matrix included.
  Narrower than 640 / 600 px of the pane they go under the drawing. The UF8's Soft-Key
  Sets matrix stays under the device.
- Lists folded out in the well are `position:fixed` (`placeOver` in `app.js`): the well
  scrolls and would cut them off.
- **FX Learn**: UF8 draws only the eight strips, UF1 only soft-keys, display and V-Pots;
  the parameter list is on the right. The UF8's BANK keys looked bindable but
  `uf8EditFieldPtrs_` has no field for them, so nothing is lost.
- Manual text and pictures done.

- **Learn-HUD**: UF8 and UF1 cropped the same way (Frank's yes to mockups 6 and 7). Its
  BANK keys only ever showed, nothing had to move.

Not tested: in REAPER, with surfaces connected, on Windows and Linux.

Follow-up the same day (Frank's four points): parameter names on the UF1 drawing smaller and narrower; a "?" text loses the line breaks made by hand (`flowing` in app.js); the editor's place is there with nothing picked too (`Form::wellEmpty`); in the focused-track panel CS and BC stand on the lists' text line.
