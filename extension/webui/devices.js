// Rea-Sixty's web settings: the three surfaces as drawings, ONE per device, for
// the Bindings pane and for FX Learn (its learn mode, at the end of this comment).
// Every control sits at the coordinate measured from the device's photo (UF8
// 1600 x 962, UF1 1100 x 1421, UC1 1300 x 1155; the Bindings pane shows the
// UC1's central panel only, 640 x 292 cut out at 325, 795) and scales with the
// drawing's width (devices.css, --u).
// ⛔ The coordinates are the approved drawing: do not move anything by eye.
// ⛔ LED colour only on keys. V-Pots, encoders, faders and the jog wheel have no
//    LED: bound is bright, empty is pale, never a coloured ring.
// ⛔ The page computes nothing: update(data) only shows what the extension sent.
//
//   window.Surface.make(dev, handlers) -> { root, foot, well, settle(), update(data) }
//     dev:      'uf8' | 'uc1' | 'uf1'
//     handlers: { pick(slot), menu(slot, kind), drop(from, to, mods) }
//               left click; right click (kind 'key' or 'knob': a dial has its
//               own answer); a control dragged onto another (mods: a letter per
//               modifier held at the drop, m meta, a alt)
//     root:     the element to put in the page; as wide as its container
//     foot:     UF8 and UF1 only (null for the UC1): the line "FOOT SWITCHES" with
//               its two tiles. It sits in root, under the drawing; the page may
//               move it elsewhere (it keeps its look and its tiles keep working).
//     well:     UF8 and UF1 only: where the page puts the editor of the picked
//               control, so it is in sight with the device (Frank 25.12.2026). On
//               the UF8 it covers the V-Pots and faders, which cannot be bound
//               here; SEL, which can, is then a tile beside the foot switches.
//               On the UF1 it stands to the right. Empty: the whole drawing.
//     settle(): after the well was filled, emptied or the width changed
//     update:   applies the state; touches only what changed
//
// A slot is the name of the control's BASE ButtonId, as uf8::bindings::toName
// spells it (src/Bindings.cpp, kNames). The extension resolves encoder mode,
// view and jog mode itself. A slot that data.tiles does not carry, or carries
// with locked, is drawn as not bindable and takes no click.
//
// Dragging: data.drag.tiles names the controls that take part, each with its
// family (fam), whether it can be picked up (from) and the two hints (move,
// copy); data.drag.copyMod is the modifier that copies ('meta' or 'alt'). A
// control dragged over one of its family marks it; the drop is reported and
// the extension decides what it does. A UF8 soft-key is also grabbed by the
// display under it, where its name is.
//
// ── Slots ───────────────────────────────────────────────────────────────────
// UF8
//   layer_1 layer_2 layer_3            LAYER 1, 2, 3
//   quick_1 quick_2 quick_3            QUICK 1, 2, 3
//   btn_360                            360°
//   send_plugin_1 .. send_plugin_8     SEND / PLUGIN 1 to 8
//   plugin_btn  channel                PLUGIN, CHANNEL
//   page_left  page_right              PAGE < >
//   flip                               FLIP
//   auto_off auto_read auto_write      AUTOMATION OFF, READ, WRITE
//   auto_trim auto_latch auto_touch    AUTOMATION TRIM, LATCH, TOUCH
//   top_soft_1 .. top_soft_8           soft-key above each strip (carries tint)
//   uf8_select                         SEL, ONE slot drawn on all eight strips
//   vpot_bank                          soft-key bank key V-POT
//   softkey_bank_1 .. softkey_bank_5   soft-key bank keys 1 to 5
//   pan  fine                          PAN, FINE
//   selection_norm selection_rec selection_auto   SELECTION MODE NORM, REC, AUTO
//   channel_push                       channel encoder: the dial and the key PUSH
//   channel_encoder                    channel encoder: the key ROTATE
//   nav  nudge  focus                  NAV, NUDGE, FOCUS
//   bank_left  bank_right              BANK < >
//   zoom_up zoom_left zoom_center zoom_right zoom_down   the cursor pad
//   foot_1  foot_2                     FOOT 1, FOOT 2 (tiles, not in the photo)
//   fixed, no slot: SOLO and CUT of the eight strips
//   decoration:     the eight V-Pots, the eight faders, the eight displays
// UC1
//   uc1_encoder_1                      encoder 1 (CHANNEL): the dial and the tile ROTATE
//   uc1_encoder_2                      encoder 2 (BUS COMP): the dial and the tile ROTATE
//   uc1_encoder_2_push                 encoder 2: the tile PUSH
//   uc1_btn_360                        360°
//   uc1_magnifier                      ZOOM (the magnifier key)
//   fixed, no slot: Back, CONFIRM, ROUTING, PRESETS
//   decoration:     the channel number, the display
// UF1
//   uf1_channel_softkey                soft-key above the small display
//   uf1_vpot_above_push                V-Pot above the fader (push)
//   uf1_sel                            SEL
//   uf1_flip  uf1_master               FLIP, MASTER
//   uf1_display_soft_1 .. _4           the four soft-keys above the large display
//   uf1_vpot_1_push .. uf1_vpot_4_push the four V-Pots under the large display (push)
//   uf1_channel_push                   channel encoder: the dial (push)
//   uf1_channel_encoder                channel encoder: the key ROTATE
//   uf1_mode_fixed                     MODE. Never bindable (no ButtonId): only its tip is shown
//   uf1_5_to_8                         5-8
//   uf1_arrow_left  uf1_arrow_right    the page arrows beside 5-8
//   uf1_bank_left  uf1_bank_right      BANK < >
//   uf1_btn_360                        360° (LAYER)
//   uf1_scrub                          SCRUB. Never bindable: only its tip is shown
//   uf1_nav_up uf1_nav_left uf1_nav_centre uf1_nav_right uf1_nav_down   the cursor keys
//   uf1_jog                            the jog wheel: can be selected, is never "bound", has no menu
//   uf1_sec_left uf1_sec_right uf1_cycle uf1_click uf1_sec_key_1 uf1_sec_key_2
//                                      the six keys OFF, READ, WRT, TRIM, LTCH, TCH
//   uf1_shift                          SHIFT
//   uf1_rwd uf1_ffw uf1_stop uf1_play uf1_rec   transport
//   uf1_foot_1  uf1_foot_2             FOOT 1, FOOT 2 (tiles, not in the photo)
//   fixed, no slot: SOLO, CUT
//   decoration:     the fader, both displays
//
// ── Learn mode (FX Learn) ────────────────────────────────────────────────────
//   window.Surface.make(dev, handlers, { mode: 'learn' })
// The same drawings, with the controls a plug-in's parameters are learned onto
// taking the clicks and everything else drawn as not bindable. The UC1 is the
// whole device here. Slots (src/webui/FxLearnBackend_Surface.h):
//   UC1   cs_<link index>  bc_<link index>   the Channel Strip's and the Bus Compressor's knobs and keys
//   UF8   tsk_1 .. tsk_8      the soft-key above a strip (it shows its V-Pot bank)
//         bar_1 .. bar_8      the strip's colour bar, in its display
//         vpot_N solo_N cut_N sel_N fader_N   the strip's controls
//         bank_left bank_right                BANK < >
//   UF1   sk_1 .. sk_4, vp_1 .. vp_4   the soft-keys over and the V-Pots under the large display
// data.tiles[slot]: st (0 unbound, 1 bound, 2 inherited, 3 listening, 4 no such
// slot), tip, t (a soft-key's label, a UF1 cell's text), inv (the letter "i"),
// tr / lo / hi / cv (a knob's own travel: marks at lo and hi, a curve), tint
// (a key's LED colour, a bar's colour), act (the soft-key whose bank is shown),
// pd (takes a parameter of the list), dw (a control dragged over it and held
// opens it). data.part ('cs' / 'bc'): the part of the UC1 that is lit.
//   handlers: { pick(slot, event), menu(slot, kind), grab(slot), drop(to, mods), dwell(key) }
// A control is dragged onto another of its family (data.drag, as above);
// resting on an element that carries data-dwell, anywhere on the page, for
// data.drag.dwell ms reports that key. The drag lives outside the drawing, so
// the page may be built anew under it (a layer or a page that opens).
//   window.Surface.learnAt(x, y) -> { root, slot, tile } | null   what of a learn drawing is there
//   root._learn.handlers                                          the drawing's handlers
'use strict';
(function () {
  const SLOTS = {
    uf8: ['layer_1', 'layer_2', 'layer_3', 'quick_1', 'quick_2', 'quick_3', 'btn_360',
      'send_plugin_1', 'send_plugin_2', 'send_plugin_3', 'send_plugin_4',
      'send_plugin_5', 'send_plugin_6', 'send_plugin_7', 'send_plugin_8',
      'plugin_btn', 'channel', 'page_left', 'page_right', 'flip',
      'auto_off', 'auto_read', 'auto_write', 'auto_trim', 'auto_latch', 'auto_touch',
      'top_soft_1', 'top_soft_2', 'top_soft_3', 'top_soft_4',
      'top_soft_5', 'top_soft_6', 'top_soft_7', 'top_soft_8',
      'uf8_select',
      'vpot_bank', 'softkey_bank_1', 'softkey_bank_2', 'softkey_bank_3', 'softkey_bank_4', 'softkey_bank_5',
      'pan', 'fine', 'selection_norm', 'selection_rec', 'selection_auto',
      'channel_push', 'channel_encoder', 'nav', 'nudge', 'focus', 'bank_left', 'bank_right',
      'zoom_up', 'zoom_left', 'zoom_center', 'zoom_right', 'zoom_down',
      'foot_1', 'foot_2'],
    uc1: ['uc1_encoder_1', 'uc1_encoder_2', 'uc1_encoder_2_push', 'uc1_btn_360', 'uc1_magnifier'],
    uf1: ['uf1_channel_softkey', 'uf1_vpot_above_push', 'uf1_sel', 'uf1_flip', 'uf1_master',
      'uf1_display_soft_1', 'uf1_display_soft_2', 'uf1_display_soft_3', 'uf1_display_soft_4',
      'uf1_vpot_1_push', 'uf1_vpot_2_push', 'uf1_vpot_3_push', 'uf1_vpot_4_push',
      'uf1_channel_push', 'uf1_channel_encoder',
      'uf1_mode_fixed', 'uf1_5_to_8', 'uf1_arrow_left', 'uf1_arrow_right',
      'uf1_bank_left', 'uf1_bank_right', 'uf1_btn_360', 'uf1_scrub',
      'uf1_nav_up', 'uf1_nav_left', 'uf1_nav_centre', 'uf1_nav_right', 'uf1_nav_down',
      'uf1_jog',
      'uf1_sec_left', 'uf1_sec_right', 'uf1_cycle', 'uf1_click', 'uf1_sec_key_1', 'uf1_sec_key_2', 'uf1_shift',
      'uf1_rwd', 'uf1_ffw', 'uf1_stop', 'uf1_play', 'uf1_rec',
      'uf1_foot_1', 'uf1_foot_2']
  };

  const el = (tag, cls, text) => {
    const e = document.createElement(tag);
    if (cls) e.className = cls;
    if (text != null) e.textContent = text;
    return e;
  };
  // Arrows as text, never as emoji.
  const L = '\u25C0\uFE0E', R = '\u25B6\uFE0E', UP = '\u25B2', DOWN = '\u25BC', MID = '\u25CF';
  // The fader scale printed on the UF8 and the UF1.
  const SCL = ['12', '6', '0', '5', '10', '20', '30', '40', '60', '\u221E'];

  // ── What a drawing is made of. All numbers are photo pixels. ────────────────
  // reg(node, kind, slot, o) is told about every key and dial.
  // crop: the part of the photo that is drawn ({ x, y, w, h }); what is placed
  // outside of it is left out.
  function drawer(W, H, reg, crop) {
    const X0 = crop ? crop.x : 0, Y0 = crop ? crop.y : 0;
    if (crop) { W = crop.w; H = crop.h; }
    const pc = (v, t) => (v / t * 100).toFixed(3) + '%';
    const u = n => 'calc(' + n + '*var(--u))';
    // A type size of s photo pixels, not smaller than min CSS pixels (devices.css, --m).
    const fs = (min, s) => 'max(min(' + min + 'px,calc(' + min + '*var(--m))),' + u(s) + ')';
    const items = [];
    const put = (node, x, y, w, h) => {
      if (crop && (x < X0 || y < Y0 || x > X0 + W || y > Y0 + H)) return node;
      node.style.left = pc(x - X0, W); node.style.top = pc(y - Y0, H);
      node._x = x; node._y = y;
      if (w != null) node.style.width = pc(w, W);
      if (h != null) node.style.height = pc(h, H);
      items.push(node);
      return node;
    };
    // Centred on x, y. dom: the part of the UC1 it belongs to ('cs' / 'bc').
    const at = (x, y, inner, dom) => { const d = el('div', 'at'); d.appendChild(inner); if (dom) d.dataset.dom = dom; return put(d, x, y); };
    return {
      items,
      // o: face (text on the key), fs (its size), rd (round), fixed (never bindable)
      key(x, y, w, h, slot, o) {
        o = o || {};
        const b = el('button', 'kb pk' + (o.rd ? ' rd' : ''), o.face != null ? String(o.face) : null);
        b.type = 'button';
        b.style.width = u(w); b.style.height = u(h);
        if (o.fs) b.style.fontSize = fs(7.5, o.fs);
        at(x, y, b, o.dom);
        reg(b, 'key', slot, o);
      },
      // o: cls ('arc' = scale ring printed around it, 'jog', a cap colour), deco (drawn only)
      knob(x, y, d, slot, o) {
        o = o || {};
        const k = el('i', 'vp' + (o.cls ? ' ' + o.cls : ''));
        k.style.setProperty('--d', u(d));
        at(x, y, k, o.dom);
        reg(k, o.cls === 'jog' ? 'jog' : 'knob', slot, o);
      },
      // A printed legend. o: s (size), min (smallest size), cls ('cap', 'f')
      lab(x, y, text, o) {
        o = o || {};
        const e = el('em', 'pl' + (o.cls ? ' ' + o.cls : ''), String(text));
        e.style.fontSize = fs(o.min || 8.5, o.s || 15);
        at(x, y, e, o.dom);
      },
      rc(x, y, w, h, cls) { put(el('div', 'rc' + (cls ? ' ' + cls : '')), x, y, w, h); },
      // A meter's lamp.
      dot(x, y, dom) { const d = put(el('i', 'md'), x, y); if (dom) d.dataset.dom = dom; },
      ring(x, y, d) { const r = put(el('div', 'rg'), x, y); r.style.width = u(d); r.style.height = u(d); },
      ln(x1, y1, x2, y2) {
        const l = put(el('div', 'ln'), x1, y1);
        if (x1 === x2) { l.style.width = '1px'; l.style.height = pc(y2 - y1, H); }
        else { l.style.height = '1px'; l.style.width = pc(x2 - x1, W); }
      },
      // Slot from y1 down to y2, the cap at y = cap. o.learn: its slot in learn mode.
      fader(x, y1, y2, cap, o) {
        const f = put(el('i', 'pf'), x, y1, null, y2 - y1);
        const c = el('i');
        c.style.top = ((cap - y1) / (y2 - y1) * 100).toFixed(1) + '%';
        f.appendChild(c);
        if (o && o.learn && this.learn) reg(f, 'fader', null, o);
      },
      disp(x, y, w, h, cls) { return put(el('div', 'pd' + (cls ? ' ' + cls : '')), x, y, w, h); },
      // Anything else, centred on x, y.
      at
    };
  }

  // ── UF8, 1600 x 962 ─────────────────────────────────────────────────────────
  function uf8(D, lcd) {
    D.rc(205, 5, 1195, 865);
    // LAYER, QUICK, 360
    D.lab(72, 33, 'LAYER', { cls: 'cap' }); D.lab(139, 33, 'QUICK', { cls: 'cap' });
    [72, 122, 172].forEach((y, i) => {
      D.key(72, y, 36, 36, 'layer_' + (i + 1), { face: i + 1 });
      D.key(139, y, 36, 36, 'quick_' + (i + 1), { face: i + 1 });
    });
    D.key(108, 227, 36, 36, 'btn_360'); D.lab(108, 258, '360\u00B0'); D.ln(12, 293, 198, 293);
    // SEND / PLUGIN 1-8, PLUGIN, CHANNEL, PAGE, FLIP
    D.lab(106, 323, 'SEND / PLUGIN', { cls: 'cap' });
    [368, 418, 468, 518].forEach((y, r) => [72, 139].forEach((x, c) => {
      const n = r * 2 + c + 1;
      D.key(x, y, 36, 36, 'send_plugin_' + n, { face: n });
    }));
    D.key(72, 572, 36, 36, 'plugin_btn'); D.lab(72, 600, 'PLUGIN');
    D.key(139, 572, 36, 36, 'channel'); D.lab(139, 600, 'CHANNEL');
    D.key(72, 640, 36, 36, 'page_left', { face: L }); D.key(139, 640, 36, 36, 'page_right', { face: R }); D.lab(106, 668, 'PAGE');
    D.key(108, 707, 36, 36, 'flip'); D.lab(108, 735, 'FLIP'); D.ln(12, 765, 198, 765);
    // AUTOMATION
    D.lab(108, 792, 'AUTOMATION', { cls: 'cap' });
    [['OFF', 'auto_off'], ['READ', 'auto_read'], ['WRITE', 'auto_write'],
      ['TRIM', 'auto_trim'], ['LATCH', 'auto_latch'], ['TOUCH', 'auto_touch']].forEach((a, i) => {
      const x = [57, 110, 163][i % 3], y = i < 3 ? 833 : 895;
      D.key(x, y, 34, 34, a[1]); D.lab(x, y + 27, a[0]);
    });
    // The eight strips: soft-key, display, V-Pot, SOLO CUT SEL, fader
    [300, 444, 587, 730, 874, 1018, 1161, 1304].forEach((x, i) => {
      const n = i + 1;
      D.key(x, 40, 46, 26, 'top_soft_' + n, { face: n, fs: 13, learn: 'tsk_' + n });
      D.ln(x, 54, x, 100);
      const sc = D.disp(x - 56, 100, 112, 135, 'sc');
      if (D.grabs) D.grabs(sc, 'top_soft_' + n);
      lcd.uf8.push(sc.appendChild(el('span')));
      // Learn mode: the strip's colour bar, at the bottom of its display.
      if (D.learn) D.part(sc.appendChild(el('i', 'cb')), 'bar', { learn: 'bar_' + n });
      D.ln(x, 236, x, 280);
      D.knob(x, 312, 60, null, { cls: 'arc', deco: 1, learn: 'vpot_' + n }); D.lab(x, 357, n);
      if (i < 7) D.ln(x + 72, 285, x + 72, 815);
      D.key(x - 48, 418, 32, 32, null, { fixed: 1, learn: 'solo_' + n }); D.lab(x - 48, 447, 'SOLO');
      D.key(x - 48, 480, 32, 32, null, { fixed: 1, learn: 'cut_' + n }); D.lab(x - 48, 509, 'CUT');
      D.key(x - 48, 542, 32, 32, 'uf8_select', { learn: 'sel_' + n }); D.lab(x - 48, 571, 'SEL');
      D.fader(x + 15, 420, 832, [516, 516, 516, 516, 516, 590, 524, 600][i], { learn: 'fader_' + n });
      [441, 478, 516, 553, 590, 642, 683, 723, 761, 793].forEach((y, j) => D.lab(x + 50, y, SCL[j], { s: 12, min: 7, cls: 'f' }));
    });
    D.lab(803, 912, 'Rea-Sixty', { s: 26, cls: 'f' });
    // SOFT KEYS (the bank keys), PAN, FINE, SELECTION MODE
    D.lab(1498, 35, 'SOFT KEYS', { cls: 'cap' });
    [['V-POT', 'vpot_bank'], ['1', 'softkey_bank_1'], ['2', 'softkey_bank_2'],
      ['3', 'softkey_bank_3'], ['4', 'softkey_bank_4'], ['5', 'softkey_bank_5']].forEach((k, i) => {
      const x = [1445, 1499, 1552][i % 3], y = i < 3 ? 86 : 163;
      D.key(x, y, 36, 36, k[1]); D.lab(x, y + 28, k[0]);
    });
    D.key(1461, 290, 36, 36, 'pan'); D.lab(1461, 318, 'PAN'); D.key(1538, 290, 36, 36, 'fine'); D.lab(1538, 318, 'FINE');
    D.lab(1498, 372, 'SELECTION MODE', { cls: 'cap' });
    [['NORM', 'CLEAR', 'selection_norm'], ['REC', 'ALL', 'selection_rec'], ['AUTO', 'ZERO', 'selection_auto']].forEach((k, i) => {
      const x = [1445, 1499, 1552][i];
      D.key(x, 412, 36, 36, k[2]); D.lab(x, 440, k[0]); D.lab(x, 456, k[1], { s: 12, min: 7, cls: 'f' });
    });
    // CHANNEL encoder with its two targets ROTATE and PUSH, NAV NUDGE FOCUS, BANK, cursor pad
    D.knob(1500, 548, 104, 'channel_push', { cls: 'arc' }); D.lab(1500, 616, 'CHANNEL');
    D.key(1432, 617, 60, 22, 'channel_encoder', { face: 'ROTATE', fs: 10 }); D.key(1568, 617, 60, 22, 'channel_push', { face: 'PUSH', fs: 10 });
    [['NAV', 'nav'], ['NUDGE', 'nudge'], ['FOCUS', 'focus']].forEach((k, i) => {
      const x = [1445, 1499, 1552][i];
      D.key(x, 650, 36, 36, k[1]); D.lab(x, 678, k[0]);
    });
    D.key(1473, 716, 36, 30, 'bank_left', { face: L, learn: 'bank_left' }); D.key(1527, 716, 36, 30, 'bank_right', { face: R, learn: 'bank_right' }); D.lab(1500, 742, 'BANK');
    D.key(1499, 808, 38, 38, 'zoom_up', { face: UP });
    D.key(1445, 862, 38, 38, 'zoom_left', { face: L }); D.key(1499, 862, 38, 38, 'zoom_center', { face: MID }); D.key(1552, 862, 38, 38, 'zoom_right', { face: R });
    D.key(1499, 915, 38, 38, 'zoom_down', { face: DOWN });
  }

  // ── UF1, 1100 x 1421 ────────────────────────────────────────────────────────
  function uf1(D, lcd) {
    D.rc(80, 5, 265, 1330);
    // Soft-key, small display, V-Pot, SOLO CUT SEL, fader, FLIP, MASTER
    D.key(218, 62, 62, 38, 'uf1_channel_softkey'); D.ln(218, 82, 218, 150);
    lcd.small = D.disp(143, 150, 150, 190, 'tr1').appendChild(el('span'));
    D.ln(218, 340, 218, 405);
    D.knob(205, 445, 72, 'uf1_vpot_above_push', { cls: 'arc' });
    D.key(137, 603, 46, 46, null, { fixed: 1 }); D.lab(137, 643, 'SOLO', { s: 18 });
    D.key(137, 693, 46, 46, null, { fixed: 1 }); D.lab(137, 733, 'CUT', { s: 18 });
    D.key(137, 783, 46, 46, 'uf1_sel'); D.lab(137, 823, 'SEL', { s: 18 });
    D.fader(228, 612, 1222, 757);
    [650, 704, 757, 811, 865, 940, 999, 1059, 1113, 1157].forEach((y, j) => D.lab(287, y, SCL[j], { s: 15, min: 7, cls: 'f' }));
    D.key(132, 1087, 46, 46, 'uf1_flip'); D.lab(132, 1128, 'FLIP', { s: 18 });
    D.key(132, 1178, 46, 46, 'uf1_master'); D.lab(132, 1219, 'MASTER', { s: 18 });
    // Four soft-keys, large display, four V-Pots
    [475, 626, 777, 928].forEach((x, i) => {
      D.key(x, 65, 62, 36, 'uf1_display_soft_' + (i + 1), { learn: 'sk_' + (i + 1) });
      D.knob([467, 622, 783, 938][i], 520, 64, 'uf1_vpot_' + (i + 1) + '_push', { learn: 'vp_' + (i + 1) });
    });
    const big = D.disp(442, 142, 518, 293, 'big'), r4 = big.appendChild(el('div', 'r4'));
    for (let i = 0; i < 4; i++) lcd.soft.push(r4.appendChild(el('span')));
    big.appendChild(el('span'));
    if (D.learn) {
      // Learn mode: what the four V-Pots are, along the display's bottom edge.
      const pots = big.appendChild(el('div', 'r4 pots'));
      for (let i = 0; i < 4; i++) lcd.pots.push(pots.appendChild(el('span')));
    } else lcd.bank = big.appendChild(el('div', 'bk'));
    // CHANNEL encoder and ROTATE, MODE 5-8 < >, BANK, 360 (LAYER), SCRUB
    D.knob(510, 695, 116, 'uf1_channel_push', { cls: 'arc' }); D.lab(510, 784, 'CHANNEL', { s: 18 });
    D.key(618, 772, 84, 28, 'uf1_channel_encoder', { face: 'ROTATE', fs: 13 });
    D.key(692, 636, 46, 46, 'uf1_mode_fixed', { face: 'MODE', fs: 13, fixed: 1 });
    D.key(781, 636, 46, 46, 'uf1_5_to_8', { face: '5-8', fs: 16 });
    D.key(872, 636, 46, 46, 'uf1_arrow_left', { face: L }); D.key(962, 636, 46, 46, 'uf1_arrow_right', { face: R });
    D.ln(668, 681, 985, 681);
    D.key(691, 727, 46, 46, 'uf1_bank_left', { face: L }); D.key(782, 727, 46, 46, 'uf1_bank_right', { face: R });
    D.key(872, 727, 46, 46, 'uf1_btn_360', { face: '360\u00B0', fs: 14 });
    D.key(961, 727, 46, 46, 'uf1_scrub', { fixed: 1 });
    D.lab(736, 767, 'BANK', { s: 18 }); D.lab(872, 767, 'LAYER', { s: 18 }); D.lab(961, 767, 'SCRUB', { s: 18 });
    // Cursor keys in their printed circle, jog wheel
    D.ring(509, 972, 250);
    D.key(509, 892, 46, 46, 'uf1_nav_up', { face: UP });
    D.key(430, 972, 46, 46, 'uf1_nav_left', { face: L }); D.key(509, 972, 46, 46, 'uf1_nav_centre', { face: MID }); D.key(589, 972, 46, 46, 'uf1_nav_right', { face: R });
    D.key(509, 1052, 46, 46, 'uf1_nav_down', { face: DOWN });
    D.knob(868, 975, 286, 'uf1_jog', { cls: 'jog', nomenu: 1 });
    // The six keys over the transport, SHIFT, the five transport keys
    [[L, 'OFF', 'uf1_sec_left'], [R, 'READ', 'uf1_sec_right'], ['\u27F2', 'WRT', 'uf1_cycle'], ['\u25ED', 'TRIM', 'uf1_click'],
      ['1', 'LTCH', 'uf1_sec_key_1'], ['2', 'TCH', 'uf1_sec_key_2'], ['\u21E7', '', 'uf1_shift']].forEach((k, i) => {
      const x = [417, 507, 598, 689, 780, 871, 961][i];
      D.key(x, 1182, 46, 46, k[2], { face: k[0] });
      if (k[1]) D.lab(x, 1223, k[1], { s: 17 });
    });
    [[L + L, 'uf1_rwd'], [R + R, 'uf1_ffw'], ['\u25A0', 'uf1_stop'], [R, 'uf1_play'], [MID, 'uf1_rec']].forEach((k, i) =>
      D.key([433, 561, 690, 818, 946][i], 1300, 80, 80, k[1], { face: k[0], fs: 30 }));
    D.lab(545, 1392, 'Rea-Sixty', { s: 30, cls: 'f' });
  }

  // ── UC1, 1300 x 1155 ────────────────────────────────────────────────────────
  // The central control panel. ox, oy: where the photo's 0, 0 lies when only
  // the panel is drawn.
  function uc1Mid(D, lcd, ox, oy) {
    const x = v => v - ox, y = v => v - oy;
    lcd.seg = el('span', 'seven'); D.at(x(410), y(875), lcd.seg);
    D.ln(x(410), y(905), x(410), y(940));
    D.knob(x(407), y(990), 96, 'uc1_encoder_1', { cls: 'arc' }); D.lab(x(407), y(1056), 'CHANNEL', { s: 17 });
    const uc = D.disp(x(493), y(825), 160, 128, 'ucd').appendChild(el('div', 'uc'));
    lcd.lines.push(uc.appendChild(el('small')), uc.appendChild(el('strong')), uc.appendChild(el('em')));
    D.knob(x(738), y(870), 62, 'uc1_encoder_2', { cls: 'arc' }); D.ln(x(738), y(912), x(738), y(972)); D.lab(x(738), y(1003), 'BUS COMP', { s: 15 });
    // Back, CONFIRM, ROUTING, PRESETS keep their own function: not bindable.
    [['\u2190', 527, ''], ['', 610, 'CONFIRM'], ['', 695, 'ROUTING'], ['', 780, 'PRESETS']].forEach(k => {
      D.key(x(k[1]), y(1017), 32, 32, null, { rd: 1, face: k[0], fixed: 1 });
      if (k[2]) D.lab(x(k[1]), y(1056), k[2], { s: 14, min: 7.5, cls: 'f' });
    });
    D.key(x(868), y(888), 32, 32, 'uc1_btn_360', { rd: 1 }); D.lab(x(916), y(888), '360\u00B0', { s: 17 });
    D.key(x(868), y(975), 32, 32, 'uc1_magnifier', { rd: 1 }); D.lab(x(916), y(975), 'ZOOM', { s: 14 });
  }
  // The central control panel alone, 640 x 292 (x - 325, y - 795 of the photo): the Bindings pane.
  function uc1(D, lcd) {
    D.rc(0, 0, 640, 292);
    uc1Mid(D, lcd, 325, 795);
  }
  // The whole UC1: FX Learn. Knobs and keys of the Channel Strip (cs) and of the
  // Bus Compressor (bc) carry their learn slot; the part the map is not is dimmed.
  function uc1Full(D, lcd) {
    // name: the learn slot. col: the knob's cap (g grey, r red, n green, b blue, k black).
    const kn = (x, y, slot, col, dom, o) => D.knob(x, y, 62, null, Object.assign({ learn: slot, cls: 'c' + col, dom: dom || 'cs' }, o));
    const ky = (x, y, slot, dom, w) => D.key(x, y, w || 30, w || 30, null, { learn: slot, dom: dom || 'cs' });
    const lb = (x, y, t, dom, o) => D.lab(x, y, t, Object.assign({ dom: dom || 'cs' }, o));
    D.rc(330, 2, 162, 793); D.rc(492, 2, 305, 793, 'lt'); D.rc(797, 2, 168, 793); D.rc(325, 795, 640, 292);
    // Filters and EQ (left)
    kn(118, 68, 'cs_6', 'g'); lb(118, 113, 'LO-PASS'); kn(238, 143, 'cs_7', 'g'); lb(238, 188, 'HI-PASS'); lb(82, 203, 'FILTERS', 'cs', { cls: 'cap' }); D.ln(50, 232, 300, 232);
    lb(48, 268, 'HF', 'cs', { cls: 'cap' }); ky(268, 272, 'cs_8'); kn(117, 305, 'cs_9', 'r'); lb(117, 365, 'GAIN'); kn(238, 378, 'cs_10', 'r'); lb(238, 433, 'FREQ');
    lb(52, 545, 'HMF', 'cs', { cls: 'cap' }); kn(117, 478, 'cs_11', 'n'); lb(117, 529, 'GAIN'); kn(238, 548, 'cs_12', 'n'); lb(238, 598, 'FREQ'); kn(117, 615, 'cs_13', 'n'); lb(117, 664, 'Q');
    lb(48, 692, 'EQ', 'cs', { cls: 'cap' }); D.ln(75, 692, 222, 692); lb(238, 667, 'E'); ky(267, 667, 'cs_14'); lb(238, 722, 'IN'); ky(267, 722, 'cs_15');
    lb(52, 842, 'LMF', 'cs', { cls: 'cap' }); kn(117, 783, 'cs_16', 'b'); lb(117, 827, 'GAIN'); kn(238, 853, 'cs_17', 'b'); lb(238, 896, 'FREQ'); kn(117, 920, 'cs_18', 'b'); lb(117, 963, 'Q');
    lb(48, 1017, 'LF', 'cs', { cls: 'cap' }); kn(238, 1020, 'cs_19', 'k'); lb(238, 1057, 'FREQ'); kn(117, 1085, 'cs_20', 'k'); lb(117, 1122, 'GAIN'); ky(265, 1095, 'cs_21');
    // INPUT and OUTPUT with their meters, BUS COMPRESSOR (centre top). The two
    // GAIN knobs are the Channel Strip's and stay bright on a Bus Comp map.
    const MT = ['0', '1', '2', '3', '6', '9', '12', '15', '18', '21', '24', '27', '30', '40', '50', '60'];
    [[410, 'INPUT'], [877, 'OUTPUT']].forEach(m => {
      lb(m[0], 38, m[1], 'cs', { cls: 'cap' });
      MT.forEach((t, j) => { const y = 77 + j * 37; lb(m[0], y, t, 'cs', { s: 13, min: 7, cls: 'f' }); D.dot(m[0] - 27, y, 'cs'); D.dot(m[0] + 27, y, 'cs'); });
    });
    kn(405, 735, 'cs_4', 'g', 'io', { keep: 1 }); lb(405, 779, 'GAIN', 'io'); kn(873, 737, 'cs_1', 'g', 'io', { keep: 1 }); lb(873, 783, 'GAIN', 'io');
    lb(644, 38, 'BUS COMPRESSOR', 'bc', { cls: 'cap' });
    const vu = D.disp(548, 60, 194, 95, 'vud'); vu.dataset.dom = 'bc';
    const vuu = vu.appendChild(el('div', 'vuu')); vuu.appendChild(el('span', '', '0 4 8 12 16 20')); vuu.appendChild(el('b', '', 'dB COMPRESSION'));
    kn(570, 310, 'bc_1', 'b', 'bc'); lb(570, 367, 'THRESHOLD', 'bc'); kn(708, 310, 'bc_2', 'b', 'bc'); lb(708, 367, 'MAKE UP', 'bc');
    kn(570, 450, 'bc_3', 'b', 'bc'); lb(570, 506, 'ATTACK', 'bc'); kn(708, 450, 'bc_4', 'b', 'bc'); lb(708, 506, 'RELEASE', 'bc');
    kn(570, 592, 'bc_5', 'b', 'bc'); lb(570, 643, 'RATIO', 'bc'); ky(708, 592, 'bc_0', 'bc', 48); lb(708, 644, 'IN', 'bc');
    kn(568, 735, 'bc_6', 'b', 'bc'); lb(568, 781, 'S/C HPF', 'bc'); kn(706, 735, 'bc_7', 'b', 'bc'); lb(706, 781, 'MIX', 'bc');
    // The central control panel: not learned onto.
    uc1Mid(D, lcd, 0, 0);
    // Compressor, Gate / Expander, Channel, SOLO CUT FINE (right)
    lb(1185, 38, 'COMPRESSOR', 'cs', { cls: 'cap' }); lb(1118, 88, 'FAST ATTACK'); ky(1190, 88, 'cs_24'); lb(1145, 143, 'PEAK'); ky(1190, 143, 'cs_25');
    kn(1050, 175, 'cs_26', 'g'); lb(1045, 227, 'RATIO'); kn(1175, 242, 'cs_27', 'g'); lb(1165, 297, 'THRESHOLD'); kn(1048, 318, 'cs_28', 'g'); lb(1043, 368, 'RELEASE');
    ky(1020, 410, 'cs_22'); lb(1052, 410, 'IN');
    ['20', '14', '10', '6', '3'].forEach((t, j) => { const y = 374 + j * 18; lb(1208, y, t, 'cs', { s: 13, min: 7, cls: 'f' }); D.dot(1188, y, 'cs'); D.dot(1230, y, 'cs'); });
    kn(1048, 505, 'cs_29', 'k'); lb(1041, 557, 'RANGE'); kn(1168, 577, 'cs_30', 'k'); lb(1160, 627, 'THRESHOLD'); kn(1045, 643, 'cs_31', 'k'); lb(1039, 694, 'RELEASE'); kn(1167, 715, 'cs_32', 'k'); lb(1157, 763, 'HOLD');
    ky(1015, 760, 'cs_33'); lb(1064, 760, 'EXPAND'); ky(1013, 815, 'cs_34'); lb(1076, 815, 'FAST ATTACK'); lb(1195, 806, 'GATE /', 'cs', { cls: 'cap' }); lb(1195, 826, 'EXPANDER', 'cs', { cls: 'cap' }); D.ln(983, 853, 1232, 853);
    lb(1193, 884, 'CHANNEL', 'cs', { cls: 'cap' }); ky(1013, 887, 'cs_5'); lb(1042, 887, '\u00D8'); ky(1013, 942, 'cs_36'); lb(1072, 942, 'S/C LISTEN'); ky(1197, 945, 'cs_0', 'cs', 50); lb(1197, 983, 'IN');
    // SOLO CLEAR, SOLO, CUT, FINE keep their own function.
    ky(1010, 1013, null); lb(1074, 1013, 'SOLO CLEAR'); ky(1010, 1075, null, 'cs', 48); lb(1010, 1113, 'SOLO'); ky(1093, 1077, null, 'cs', 48); lb(1093, 1113, 'CUT'); ky(1195, 1077, null, 'cs', 48); lb(1195, 1114, 'FINE');
  }

  // learn: the part of the device a plug-in can be learned onto. FX Learn draws
  // only that: the UF8's eight strips (what is beside them takes no parameter,
  // and the fader banks are buttons over the drawing), the UF1's soft-keys,
  // display and four V-Pots. The Learn-HUD the same (Frank 25.12.2026).
  const DEV = {
    uf8: { W: 1600, H: 962, cls: 'uf8d', draw: uf8, learn: { x: 205, y: 5, w: 1195, h: 865 } },
    uf1: { W: 1100, H: 1421, cls: 'uf1d', draw: uf1, learn: { x: 412, y: 25, w: 580, h: 550 } },
    uc1: { W: 640, H: 292, cls: 'uc1c', draw: uc1 }
  };
  // Learn mode draws the same UF8 and UF1, and the whole UC1.
  const UC1_FULL = { W: 1300, H: 1155, cls: 'uc1d', draw: uc1Full };

  // ── Learn mode: one control dragged onto another, or held over a switch ─────
  // One drag at a time. It lives here and not in a drawing: a layer, a bank or a
  // page that opens under it may build the page anew, drawing included.
  let ld = null;
  const ltip = el('div', 'sfc-drag');
  const learnRoot = dev => document.querySelector('.sfc.learn[data-dev="' + dev + '"]');
  function learnAt(x, y) {
    const n = document.elementFromPoint(x, y);
    const hit = n && n.closest && n.closest('[data-slot]');
    const root = hit && hit.closest('.sfc.learn');
    return root && root._learn ? { root, slot: hit.dataset.slot, tile: root._learn.tiles[hit.dataset.slot] } : null;
  }
  // The control a drop would land on is marked, in whatever drawing it is.
  function learnMark(root, slot) {
    document.querySelectorAll('.sfc.learn .drop').forEach(n => n.classList.remove('drop'));
    if (root && slot) root.querySelectorAll('[data-slot="' + slot + '"]').forEach(n => n.classList.add('drop'));
  }
  function learnGrab(e, dev, slot) {
    const root = learnRoot(dev), t = root && root._learn.drag[slot];
    if (e.button !== 0 || !t || !t.from) return;
    ld = { dev, from: slot, fam: t.fam, move: t.move, copy: t.copy, x: e.clientX, y: e.clientY, moving: false, over: null, last: e, rest: null, timer: 0 };
    document.addEventListener('mousemove', ldMove, true);
    document.addEventListener('mouseup', ldUp, true);
    document.addEventListener('keydown', ldKey, true);
    document.addEventListener('keyup', ldKey, true);
  }
  function ldHint(e) {
    const root = learnRoot(ld.dev), mod = root && root._learn.copyMod === 'alt' ? 'altKey' : 'metaKey';
    ltip.textContent = (e[mod] ? ld.copy : ld.move) || '';
    ltip.style.left = (e.clientX + 14) + 'px'; ltip.style.top = (e.clientY + 16) + 'px';
  }
  function ldMove(e) {
    const dx = e.clientX - ld.x, dy = e.clientY - ld.y;
    if (!ld.moving && dx * dx + dy * dy > 36) {
      ld.moving = true; document.body.appendChild(ltip);
      const root = learnRoot(ld.dev);
      if (root) { root.classList.add('dragging'); if (root._learn.handlers.grab) root._learn.handlers.grab(ld.from); }
    }
    if (!ld.moving) return;
    e.preventDefault();
    ld.last = e;
    const at = learnAt(e.clientX, e.clientY);
    const t = at && at.root.dataset.dev === ld.dev && at.root._learn.drag[at.slot];
    ld.over = t && t.fam === ld.fam ? at.slot : null;
    learnMark(at && at.root, ld.over);
    // Resting on a switch (a layer, a bank, a page) opens it, once per rest.
    const n = document.elementFromPoint(e.clientX, e.clientY);
    const sw = n && n.closest && n.closest('[data-dwell]');
    const key = sw ? sw.dataset.dwell : null;
    if (key !== ld.rest) {
      ld.rest = key;
      clearTimeout(ld.timer);
      const root = learnRoot(ld.dev);
      if (key && root) ld.timer = setTimeout(() => {
        const r = ld && learnRoot(ld.dev);
        if (r && r._learn.handlers.dwell) r._learn.handlers.dwell(key);
      }, root._learn.dwell);
    }
    ldHint(e);
  }
  // The modifier that copies goes down or up while the pointer rests: the hint follows.
  function ldKey(e) {
    if (ld.moving) ldHint({ clientX: ld.last.clientX, clientY: ld.last.clientY, metaKey: e.metaKey, altKey: e.altKey });
  }
  function ldUp(e) {
    const d = ld;
    ld = null;
    clearTimeout(d.timer);
    document.removeEventListener('mousemove', ldMove, true);
    document.removeEventListener('mouseup', ldUp, true);
    document.removeEventListener('keydown', ldKey, true);
    document.removeEventListener('keyup', ldKey, true);
    ltip.remove(); learnMark(null);
    const root = learnRoot(d.dev);
    if (root) root.classList.remove('dragging');
    if (!d.moving) return;
    // The click that ends a drag arms nothing.
    const eat = c => { c.stopPropagation(); c.preventDefault(); };
    document.addEventListener('click', eat, true);
    setTimeout(() => document.removeEventListener('click', eat, true), 0);
    if (d.over && root && root._learn.handlers.drop) root._learn.handlers.drop(d.over, (e.metaKey ? 'm' : '') + (e.altKey ? 'a' : ''));
  }

  function make(dev, handlers, opts) {
    const learn = !!(opts && opts.mode === 'learn');
    const spec = learn && dev === 'uc1' ? UC1_FULL : DEV[dev];
    if (!spec) throw new Error('Surface.make: unknown device ' + dev);
    handlers = handlers || {};
    // Every element that shows a slot. One slot may be drawn several times
    // (SEL on eight strips, a dial and its tile).
    const parts = [];
    function reg(node, kind, slot, o) {
      // Learn mode: only what carries a learn slot takes part.
      if (learn) slot = o.learn || null;
      if (!slot) { node.className += o.deco && !learn ? ' deco' : ' fx'; return; }
      const p = { node, kind, slot, base: node.className, fixed: !!o.fixed && !learn, keep: !!o.keep, open: false, cls: null, tip: '', led: 0, marks: '' };
      node.dataset.slot = slot;
      node.addEventListener('click', e => { if (p.open && handlers.pick) handlers.pick(slot, e); });
      node.addEventListener('contextmenu', e => {
        e.preventDefault();
        if (p.open && !o.nomenu && handlers.menu) handlers.menu(slot, kind);
      });
      // Keys drag and take drops; a dial is no part of it. In learn mode a
      // dial and a fader are.
      if (learn) node.addEventListener('mousedown', e => learnGrab(e, dev, slot));
      else if (kind === 'key') node.addEventListener('mousedown', e => grab(e, slot));
      parts.push(p);
    }

    // ── Dragging one control onto another ──
    // What the extension said takes part (update), and the drag under way.
    let dragTiles = {}, copyMod = 'meta', drag = null;
    const tip = el('div', 'sfc-drag');
    const slotAt = e => {
      const n = document.elementFromPoint(e.clientX, e.clientY);
      const hit = n && n.closest && n.closest('[data-slot],[data-grab]');
      return hit && root.contains(hit) && !hit.classList.contains('vp') ? (hit.dataset.slot || hit.dataset.grab) : null;
    };
    const mark = slot => {
      if (drag.over === slot) return;
      drag.over = slot;
      for (const p of parts) if (p.kind === 'key') p.node.classList.toggle('drop', !!slot && p.slot === slot);
    };
    const hint = e => {
      const t = dragTiles[drag.from];
      tip.textContent = (e[copyMod + 'Key'] ? t.copy : t.move) || '';
      tip.style.left = (e.clientX + 14) + 'px'; tip.style.top = (e.clientY + 16) + 'px';
    };
    function grab(e, slot) {
      const t = dragTiles[slot];
      if (e.button !== 0 || !t || !t.from) return;
      drag = { from: slot, x: e.clientX, y: e.clientY, moving: false, over: null, last: e };
      document.addEventListener('mousemove', onMove, true);
      document.addEventListener('mouseup', onUp, true);
      document.addEventListener('keydown', onKey, true);
      document.addEventListener('keyup', onKey, true);
    }
    function onMove(e) {
      const dx = e.clientX - drag.x, dy = e.clientY - drag.y;
      if (!drag.moving && dx * dx + dy * dy > 36) { drag.moving = true; document.body.appendChild(tip); root.classList.add('dragging'); }
      if (!drag.moving) return;
      e.preventDefault();
      drag.last = e;
      const over = slotAt(e), a = dragTiles[drag.from], b = over && dragTiles[over];
      mark(b && over !== drag.from && b.fam === a.fam ? over : null);
      hint(e);
    }
    // The modifier that copies goes down or up while the pointer rests: the hint follows.
    function onKey(e) {
      if (!drag.moving) return;
      hint({ clientX: drag.last.clientX, clientY: drag.last.clientY, metaKey: e.metaKey, altKey: e.altKey });
    }
    function onUp(e) {
      const d = drag, over = drag.over;
      mark(null); drag = null;
      document.removeEventListener('mousemove', onMove, true);
      document.removeEventListener('mouseup', onUp, true);
      document.removeEventListener('keydown', onKey, true);
      document.removeEventListener('keyup', onKey, true);
      tip.remove(); root.classList.remove('dragging');
      if (!d.moving) return;
      // The click that ends a drag picks nothing.
      const eat = c => { c.stopPropagation(); c.preventDefault(); };
      root.addEventListener('click', eat, true);
      setTimeout(() => root.removeEventListener('click', eat, true), 0);
      if (over && handlers.drop) handlers.drop(d.from, over, (e.metaKey ? 'm' : '') + (e.altKey ? 'a' : ''));
    }
    // An element that grabs for a slot without being its key (a display).
    function grabs(node, slot) {
      node.dataset.grab = slot;
      node.addEventListener('mousedown', e => grab(e, slot));
    }
    const tile = (label, slot) => { const b = el('button', 'kb big', label); b.type = 'button'; reg(b, 'key', slot, {}); return b; };

    const lcd = { uf8: [], soft: [], pots: [], bank: null, small: null, seg: null, lines: [] };
    const crop = learn && spec.learn || null;
    const D = drawer(spec.W, spec.H, reg, crop);
    if (learn) { D.learn = true; D.part = (node, kind, o) => reg(node, kind, null, o); }
    else D.grabs = grabs;
    spec.draw(D, lcd);
    const root = el('div', 'sfc dvx' + (learn ? ' learn' : '')), dv = el('div', 'dv ' + spec.cls + (crop ? ' crop' : ''));
    if (learn) { root.dataset.dev = dev; root._learn = { handlers, tiles: {}, drag: {}, copyMod: 'meta', dwell: 450 }; }
    dv.style.setProperty('--w', crop ? crop.w : spec.W);
    dv.style.aspectRatio = crop ? crop.w + ' / ' + crop.h : spec.W + ' / ' + spec.H;
    D.items.forEach(n => dv.appendChild(n));
    // The drawing and what is laid over it. The well is beside the drawing in the
    // page's tree, not in it: the drawing is a size container, and a list folded
    // out inside one could not leave it.
    const box = el('div', 'dvb');
    box.appendChild(dv); root.appendChild(box);

    // Controls the photo does not show. Learn mode has none of them.
    let foot = null, well = null;
    if (learn) {
      // Nothing under the drawing.
    } else if (dev === 'uc1') {
      // Encoder 1 has no push on the hardware.
      const enc = el('div', 'dve');
      [['ENCODER 1', [['ROTATE', 'uc1_encoder_1']]],
        ['ENCODER 2', [['ROTATE', 'uc1_encoder_2'], ['PUSH', 'uc1_encoder_2_push']]]].forEach(g => {
        const box = el('div'), line = el('div', 'dvr');
        box.appendChild(el('div', 'kt', g[0]));
        g[1].forEach(t => line.appendChild(tile(t[0], t[1])));
        box.appendChild(line); enc.appendChild(box);
      });
      root.appendChild(enc);
    } else {
      foot = el('div', 'sfc dvt');
      // SEL while the well covers the eight on the strips.
      if (dev === 'uf8') { const t = tile('SEL', 'uf8_select'), w = el('span', 'selt'); w.appendChild(t); foot.appendChild(w); }
      foot.appendChild(el('span', 'dvl', 'FOOT SWITCHES'));
      foot.appendChild(tile('FOOT 1', dev === 'uf8' ? 'foot_1' : 'uf1_foot_1'));
      foot.appendChild(tile('FOOT 2', dev === 'uf8' ? 'foot_2' : 'uf1_foot_2'));
      box.appendChild(foot);
      root.classList.add('has-' + dev);
      well = el('div', 'well');
      (dev === 'uf8' ? box : root).appendChild(well);
      // What the well covers: the strips under their displays.
      if (dev === 'uf8') for (const n of D.items) if (n._x > 205 && n._x < 1400 && n._y >= 236) n.classList.add('lo');
    }
    // Too narrow to share the drawing's room: the editor goes under it.
    const settle = () => {
      if (!well) return;
      root.classList.toggle('filled', well.childElementCount > 0);
      root.classList.toggle('narrow', root.clientWidth < (dev === 'uf8' ? 640 : 600));
    };

    // One element's look from its tile's state. Class names are the drawing's:
    // cur = the editor is on it, e / un = empty (key / dial), act = live,
    // edit = the editor's Quick, dyn = dynamic bank, led = LED colour, fx = not bindable.
    function show(p, t) {
      let c = p.base, led = 0;
      const open = !!t && !t.locked && !p.fixed;
      if (!open) c += ' fx';
      else {
        if (p.kind === 'key') {
          if (t.live) c += ' act'; else if (!t.bound) c += ' e';
          if (t.edit) c += ' edit';
          if (t.dyn) c += ' dyn';
          if (t.tint) { c += ' led'; led = t.tint & 0xFFFFFF; }
        } else if (p.kind === 'knob' && !t.bound) c += ' un';
        if (t.sel) c += ' cur';
      }
      const tip = (t && t.tip) || '';
      p.open = open;
      if (c !== p.cls) { p.node.className = c; p.cls = c; }
      if (tip !== p.tip) { p.node.title = tip; p.tip = tip; }
      if (led !== p.led) {
        if (led) p.node.style.setProperty('--led', '#' + ('00000' + led.toString(16)).slice(-6));
        else p.node.style.removeProperty('--led');
        p.led = led;
      }
    }
    const text = (node, s) => { s = s == null ? '' : String(s); if (node && node.textContent !== s) node.textContent = s; };

    // ── Learn mode ──
    // One element's look from its tile: e / un = not bound (key / dial, fader),
    // inh = it takes its parameter from elsewhere, lis = it listens, act = the
    // soft-key whose bank is shown, led = a key's LED colour, fx = takes nothing.
    // A knob's own travel is two marks at lo and hi (and a dot for a curve), the
    // letter "i" stands for inverted: marks in the drawing's ink, never a ring.
    const hex = c => '#' + ('00000' + (c & 0xFFFFFF).toString(16)).slice(-6);
    function showLearn(p, t) {
      let c = p.base, led = 0;
      const open = !!t && t.st !== 4;
      if (!open) c += p.keep ? ' deco' : ' fx';
      else {
        if (t.st === 0) c += p.kind === 'key' ? ' e' : ' un';
        else if (t.st === 2) c += ' inh';
        else if (t.st === 3) c += ' lis';
        if (t.act) c += ' act';
        if (p.kind === 'key' && t.tint >= 0) { c += ' led'; led = t.tint; }
      }
      const tip = (t && t.tip) || '';
      p.open = open;
      if (c !== p.cls) { p.node.className = c; p.cls = c; }
      if (tip !== p.tip) { p.node.title = tip; p.tip = tip; }
      if (p.kind === 'bar') {
        // A colour bar is its colour; without one it is a dim mark.
        const bg = t && t.tint >= 0 ? hex(t.tint) : '';
        if (p.bg !== bg) { p.node.style.background = bg; p.bg = bg; }
      } else if (led !== p.led) {
        if (led) p.node.style.setProperty('--led', hex(led)); else p.node.style.removeProperty('--led');
        p.led = led;
      }
      if (open && t.dw) p.node.dataset.dwell = p.slot.replace('_', ':'); else delete p.node.dataset.dwell;
      // The marks: built anew only when they change.
      const marks = open ? (t.inv ? 'i' : '') + (t.tr ? ':' + t.lo + ':' + t.hi + ':' + (t.cv ? 1 : 0) : '') : '';
      if (marks === p.marks) return;
      p.marks = marks;
      p.node.querySelectorAll('.lm,.tk,.cd').forEach(n => n.remove());
      if (!open) return;
      if (t.inv) p.node.appendChild(el('b', 'lm', 'i'));
      if (t.tr && p.kind === 'knob') {
        // A dial turns 300 degrees, from 7 o'clock to 5 o'clock.
        [t.lo, t.hi].forEach(v => { const k = el('s', 'tk'); k.style.transform = 'rotate(' + (-150 + 300 * v).toFixed(1) + 'deg)'; p.node.appendChild(k); });
        if (t.cv) p.node.appendChild(el('s', 'cd'));
      }
    }
    // A text of a display with the state of the control it belongs to.
    function cellText(node, t) {
      text(node, t ? t.t : '');
      const c = !t ? '' : t.st === 3 ? 'lis' : t.st === 2 ? 'inh' : t.st === 0 ? 'un' : '';
      if (node.className !== c) node.className = c;
      const col = t && t.tint >= 0 && t.st !== 3 ? hex(t.tint) : '';
      if (node.style.color !== col) node.style.color = col;
    }
    function updateLearn(data) {
      const tiles = (data && data.tiles) || {};
      for (const p of parts) showLearn(p, tiles[p.slot]);
      const L = root._learn;
      L.tiles = tiles;
      L.drag = (data && data.drag && data.drag.tiles) || {};
      L.copyMod = data && data.drag && data.drag.copyMod === 'alt' ? 'alt' : 'meta';
      L.dwell = (data && data.drag && data.drag.dwell) || 450;
      const part = (data && data.part) || '';
      if (root.dataset.part !== part) root.dataset.part = part;
      if (dev === 'uf8') lcd.uf8.forEach((n, i) => text(n, tiles['tsk_' + (i + 1)] && tiles['tsk_' + (i + 1)].t));
      else if (dev === 'uf1') {
        lcd.soft.forEach((n, i) => cellText(n, tiles['sk_' + (i + 1)]));
        lcd.pots.forEach((n, i) => cellText(n, tiles['vp_' + (i + 1)]));
      } else {
        const l = data && data.lcd && data.lcd.uc1;
        text(lcd.seg, l && l.seg);
        lcd.lines.forEach((n, i) => text(n, l && l.lines && l.lines[i]));
      }
    }

    function update(data) {
      if (learn) { updateLearn(data); return; }
      const tiles = (data && data.tiles) || {};
      for (const p of parts) show(p, tiles[p.slot]);
      dragTiles = (data && data.drag && data.drag.tiles) || {};
      copyMod = data && data.drag && data.drag.copyMod === 'alt' ? 'alt' : 'meta';
      const l = data && data.lcd && data.lcd[dev];
      if (!l) return;
      if (dev === 'uf8') lcd.uf8.forEach((n, i) => text(n, l[i]));
      else if (dev === 'uf1') {
        lcd.soft.forEach((n, i) => text(n, l.soft && l.soft[i]));
        text(lcd.bank, l.bank); text(lcd.small, l.small);
      } else {
        text(lcd.seg, l.seg);
        lcd.lines.forEach((n, i) => text(n, l.lines && l.lines[i]));
      }
    }
    update(null);
    return { root, foot, well, settle, update };
  }

  window.Surface = { make, slots: SLOTS, learnAt };
})();
