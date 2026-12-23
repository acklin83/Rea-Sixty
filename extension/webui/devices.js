// Rea-Sixty's web settings: the three surfaces as drawings, for the Bindings pane.
// Every control sits at the coordinate measured from the device's photo (UF8
// 1600 x 962, UF1 1100 x 1421, UC1 central panel 640 x 292 cut out of 1300 x 1155
// at 325, 795) and scales with the drawing's width (devices.css, --u).
// ⛔ The coordinates are the approved drawing: do not move anything by eye.
// ⛔ LED colour only on keys. V-Pots, encoders, faders and the jog wheel have no
//    LED: bound is bright, empty is pale, never a coloured ring.
// ⛔ The page computes nothing: update(data) only shows what the extension sent.
//
//   window.Surface.make(dev, handlers) -> { root, foot, update(data) }
//     dev:      'uf8' | 'uc1' | 'uf1'
//     handlers: { pick(slot), menu(slot, kind), drop(from, to, mods) }
//               left click; right click (kind 'key' or 'knob': a dial has its
//               own answer); a control dragged onto another (mods: a letter per
//               modifier held at the drop, m meta, a alt)
//     root:     the element to put in the page; as wide as its container
//     foot:     UF8 and UF1 only (null for the UC1): the line "FOOT SWITCHES" with
//               its two tiles. It sits in root, under the drawing; the page may
//               move it elsewhere (it keeps its look and its tiles keep working).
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
  function drawer(W, H, reg) {
    const pc = (v, t) => (v / t * 100).toFixed(3) + '%';
    const u = n => 'calc(' + n + '*var(--u))';
    // A type size of s photo pixels, not smaller than min CSS pixels (devices.css, --m).
    const fs = (min, s) => 'max(min(' + min + 'px,calc(' + min + '*var(--m))),' + u(s) + ')';
    const items = [];
    const put = (node, x, y, w, h) => {
      node.style.left = pc(x, W); node.style.top = pc(y, H);
      if (w != null) node.style.width = pc(w, W);
      if (h != null) node.style.height = pc(h, H);
      items.push(node);
      return node;
    };
    // Centred on x, y.
    const at = (x, y, inner) => { const d = el('div', 'at'); d.appendChild(inner); return put(d, x, y); };
    return {
      items,
      // o: face (text on the key), fs (its size), rd (round), fixed (never bindable)
      key(x, y, w, h, slot, o) {
        o = o || {};
        const b = el('button', 'kb pk' + (o.rd ? ' rd' : ''), o.face != null ? String(o.face) : null);
        b.type = 'button';
        b.style.width = u(w); b.style.height = u(h);
        if (o.fs) b.style.fontSize = fs(7.5, o.fs);
        at(x, y, b);
        reg(b, 'key', slot, o);
      },
      // o: cls ('arc' = scale ring printed around it, 'jog'), deco (drawn only)
      knob(x, y, d, slot, o) {
        o = o || {};
        const k = el('i', 'vp' + (o.cls ? ' ' + o.cls : ''));
        k.style.setProperty('--d', u(d));
        at(x, y, k);
        reg(k, o.cls === 'jog' ? 'jog' : 'knob', slot, o);
      },
      // A printed legend. o: s (size), min (smallest size), cls ('cap', 'f')
      lab(x, y, text, o) {
        o = o || {};
        const e = el('em', 'pl' + (o.cls ? ' ' + o.cls : ''), String(text));
        e.style.fontSize = fs(o.min || 8.5, o.s || 15);
        at(x, y, e);
      },
      rc(x, y, w, h) { put(el('div', 'rc'), x, y, w, h); },
      ring(x, y, d) { const r = put(el('div', 'rg'), x, y); r.style.width = u(d); r.style.height = u(d); },
      ln(x1, y1, x2, y2) {
        const l = put(el('div', 'ln'), x1, y1);
        if (x1 === x2) { l.style.width = '1px'; l.style.height = pc(y2 - y1, H); }
        else { l.style.height = '1px'; l.style.width = pc(x2 - x1, W); }
      },
      // Slot from y1 down to y2, the cap at y = cap.
      fader(x, y1, y2, cap) {
        const f = put(el('i', 'pf'), x, y1, null, y2 - y1);
        const c = el('i');
        c.style.top = ((cap - y1) / (y2 - y1) * 100).toFixed(1) + '%';
        f.appendChild(c);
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
      D.key(x, 40, 46, 26, 'top_soft_' + n, { face: n, fs: 13 });
      D.ln(x, 54, x, 100);
      const sc = D.disp(x - 56, 100, 112, 135, 'sc');
      if (D.grabs) D.grabs(sc, 'top_soft_' + n);
      lcd.uf8.push(sc.appendChild(el('span')));
      D.ln(x, 236, x, 280);
      D.knob(x, 312, 60, null, { cls: 'arc', deco: 1 }); D.lab(x, 357, n);
      if (i < 7) D.ln(x + 72, 285, x + 72, 815);
      D.key(x - 48, 418, 32, 32, null, { fixed: 1 }); D.lab(x - 48, 447, 'SOLO');
      D.key(x - 48, 480, 32, 32, null, { fixed: 1 }); D.lab(x - 48, 509, 'CUT');
      D.key(x - 48, 542, 32, 32, 'uf8_select'); D.lab(x - 48, 571, 'SEL');
      D.fader(x + 15, 420, 832, [516, 516, 516, 516, 516, 590, 524, 600][i]);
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
    D.key(1473, 716, 36, 30, 'bank_left', { face: L }); D.key(1527, 716, 36, 30, 'bank_right', { face: R }); D.lab(1500, 742, 'BANK');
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
      D.key(x, 65, 62, 36, 'uf1_display_soft_' + (i + 1));
      D.knob([467, 622, 783, 938][i], 520, 64, 'uf1_vpot_' + (i + 1) + '_push');
    });
    const big = D.disp(442, 142, 518, 293, 'big'), r4 = big.appendChild(el('div', 'r4'));
    for (let i = 0; i < 4; i++) lcd.soft.push(r4.appendChild(el('span')));
    big.appendChild(el('span'));
    lcd.bank = big.appendChild(el('div', 'bk'));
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

  // ── UC1: the central control panel, 640 x 292 (x - 325, y - 795 of the photo) ─
  function uc1(D, lcd) {
    const x = v => v - 325, y = v => v - 795;
    D.rc(0, 0, 640, 292);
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

  const DEV = {
    uf8: { W: 1600, H: 962, cls: 'uf8d', draw: uf8 },
    uf1: { W: 1100, H: 1421, cls: 'uf1d', draw: uf1 },
    uc1: { W: 640, H: 292, cls: 'uc1c', draw: uc1 }
  };

  function make(dev, handlers) {
    const spec = DEV[dev];
    if (!spec) throw new Error('Surface.make: unknown device ' + dev);
    handlers = handlers || {};
    // Every element that shows a slot. One slot may be drawn several times
    // (SEL on eight strips, a dial and its tile).
    const parts = [];
    function reg(node, kind, slot, o) {
      if (!slot) { node.className += o.deco ? ' deco' : ' fx'; return; }
      const p = { node, kind, slot, base: node.className, fixed: !!o.fixed, open: false, cls: null, tip: '', led: 0 };
      node.dataset.slot = slot;
      node.addEventListener('click', () => { if (p.open && handlers.pick) handlers.pick(slot); });
      node.addEventListener('contextmenu', e => {
        e.preventDefault();
        if (p.open && !o.nomenu && handlers.menu) handlers.menu(slot, kind);
      });
      // Keys drag and take drops; a dial is no part of it.
      if (kind === 'key') node.addEventListener('mousedown', e => grab(e, slot));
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

    const lcd = { uf8: [], soft: [], bank: null, small: null, seg: null, lines: [] };
    const D = drawer(spec.W, spec.H, reg);
    D.grabs = grabs;
    spec.draw(D, lcd);
    const root = el('div', 'sfc dvx'), dv = el('div', 'dv ' + spec.cls);
    dv.style.setProperty('--w', spec.W);
    dv.style.aspectRatio = spec.W + ' / ' + spec.H;
    D.items.forEach(n => dv.appendChild(n));
    root.appendChild(dv);

    // Controls the photo does not show.
    let foot = null;
    if (dev === 'uc1') {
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
      foot.appendChild(el('span', 'dvl', 'FOOT SWITCHES'));
      foot.appendChild(tile('FOOT 1', dev === 'uf8' ? 'foot_1' : 'uf1_foot_1'));
      foot.appendChild(tile('FOOT 2', dev === 'uf8' ? 'foot_2' : 'uf1_foot_2'));
      root.appendChild(foot);
    }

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

    function update(data) {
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
    return { root, foot, update };
  }

  window.Surface = { make, slots: SLOTS };
})();
