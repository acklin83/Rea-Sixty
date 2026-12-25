// Rea-Sixty settings: the FX Learn pane's own kinds of control, registered in
// Kinds (app.js). The extension describes each in the state (src/webui/
// Model_FxLearn*.cpp); this draws it and reports clicks. It computes nothing.
'use strict';

// A button that can be off, lit (it waits for something) and that says more
// while the pointer rests on it.
Kinds.fxlbtn = (it, line, ctx) => {
  const b = btn('', '', () => ctx.act(''));
  line.appendChild(b);
  return d => { b.textContent = d.label; b.title = d.hover || ''; b.disabled = !!d.off; b.classList.toggle('lit', !!d.lit); };
};

// Marks the table row it stands in (a row of the AutoLearn preview whose
// parameter another accepted row has too).
Kinds.fxlrow = (it, line) => {
  line.classList.add('fxl-mark');
  return d => { const tr = line.closest('tr'); if (tr) tr.classList.toggle('fxl-clash', !!d.on); };
};

// A text of several lines, sent as it is typed.
Kinds.fxltext = (it, line, ctx) => {
  const t = el('textarea', 'inp fxl-ta'); t.spellcheck = false;
  t.oninput = () => ctx.set(it.id, t.value);
  line.classList.add('fxl-blk'); line.appendChild(t);
  return d => { t.style.height = (d.h || 64) + 'px'; if (document.activeElement !== t && t.value !== d.v) t.value = d.v; };
};

// The installed plug-ins by vendor, in a box that scrolls. Which vendors are
// folded out is the page's own, as a fold's; while a filter is on the
// extension says all of them are (d.open). A vendor's lines are made when it
// is first folded out: there may be thousands.
Kinds.fxlpicker = (it, line, ctx) => {
  const box = el('div', 'fxl-pick'), open = new Map();
  line.classList.add('fxl-blk'); line.appendChild(box);
  let key = '';
  return d => {
    const k = JSON.stringify([d.open, d.vendors]);
    if (k === key) return;
    key = k;
    const top = box.scrollTop;
    box.textContent = '';
    for (const v of d.vendors) {
      const det = el('details', 'fold'), body = el('div', 'fbody');
      det.append(el('summary', '', v.n), body);
      const fill = () => {
        if (!det.open || body.childElementCount) return;
        for (const p of v.p) { const b = el('button', 'mi' + (p.on ? ' on' : ''), p.t); b.onclick = () => ctx.act(p.i); body.appendChild(b); }
      };
      det.open = !!d.open || !!open.get(v.n);
      det.addEventListener('toggle', () => { if (!d.open) open.set(v.n, det.open); fill(); });
      fill();
      box.appendChild(det);
    }
    box.scrollTop = top;
  };
};

// ── A parameter dragged from the list onto a control of the drawing ──────────
// One drag at a time, kept here and not in the list: the list is built anew
// when its rows change. What is under the pointer is the drawing's to say
// (Surface.learnAt, devices.js); a control that takes a parameter is marked,
// and the drop is reported through the drawing.
let paramDrag = null;
const paramTip = el('div', 'sfc-drag');
function paramMark(at) {
  document.querySelectorAll('.sfc.learn .drop').forEach(n => n.classList.remove('drop'));
  if (at) at.root.querySelectorAll('[data-slot="' + at.slot + '"]').forEach(n => n.classList.add('drop'));
}
function paramMove(e) {
  const d = paramDrag, dx = e.clientX - d.x, dy = e.clientY - d.y;
  if (!d.moving && dx * dx + dy * dy > 36) { d.moving = true; paramTip.textContent = d.text; document.body.appendChild(paramTip); document.body.classList.add('fxl-dragging'); }
  if (!d.moving) return;
  e.preventDefault();
  const at = Surface.learnAt(e.clientX, e.clientY);
  d.over = at && at.tile && at.tile.pd && at.tile.st !== 4 ? at : null;
  paramMark(d.over);
  paramTip.style.left = (e.clientX + 14) + 'px'; paramTip.style.top = (e.clientY + 16) + 'px';
}
function paramUp() {
  const d = paramDrag;
  paramDrag = null;
  document.removeEventListener('mousemove', paramMove, true);
  document.removeEventListener('mouseup', paramUp, true);
  paramTip.remove(); paramMark(null); document.body.classList.remove('fxl-dragging');
  if (!d.moving) return;
  // The click that ends a drag binds nothing by itself.
  const eat = c => { c.stopPropagation(); c.preventDefault(); };
  document.addEventListener('click', eat, true);
  setTimeout(() => document.removeEventListener('click', eat, true), 0);
  if (d.over && d.over.root._learn.handlers.param) d.over.root._learn.handlers.param(d.p, d.over.slot);
}
function paramGrab(e, p, text) {
  if (e.button !== 0) return;
  paramDrag = { p, text, x: e.clientX, y: e.clientY, moving: false, over: null };
  document.addEventListener('mousemove', paramMove, true);
  document.addEventListener('mouseup', paramUp, true);
}

// The parameter list's rows: the parameter, and where it is bound already. A
// click is reported; what it does is the extension's (it binds only while a
// control listens). Every row can be dragged onto a control of the drawing;
// it carries what the drag shows (data-drag).
Kinds.fxlparams = (it, line, ctx) => {
  const list = el('div', 'fxl-params'), more = el('p', 'note');
  line.classList.add('fxl-blk'); line.append(list, more);
  let key = '';
  return d => {
    more.textContent = d.more || ''; more.style.display = d.more ? '' : 'none';
    const k = JSON.stringify(d.rows);
    if (k === key) return;
    key = k;
    const top = list.scrollTop;
    list.textContent = '';
    for (const r of d.rows) {
      const b = el('button', 'fxl-pr' + (r.w ? ' bound' : ''));
      b.append(el('span', 'n', r.t), el('span', 'w', r.w));
      b.dataset.param = r.p; b.dataset.drag = r.d;
      b.onclick = () => ctx.act(r.p);
      b.onmousedown = e => paramGrab(e, r.p, r.d);
      list.appendChild(b);
    }
    list.scrollTop = top;
  };
};

// ── The surface views ────────────────────────────────────────────────────────
// A device's drawing in learn mode (devices.js). A click arms a control, a right
// click asks for its menu; a parameter of the list or another control can be
// dropped on it. What any of it does is the extension's.
Kinds.fxlsurface = (it, line, ctx) => {
  const s = Surface.make(it.dev, {
    // Where the click was: a colour bar's colours open there.
    pick: (slot, e) => { if (e) ctxAt = { x: e.clientX, y: e.clientY }; ctx.act(slot); },
    menu: slot => ctx.act('ctx:' + slot),
    grab: slot => ctx.act('grab:' + slot),
    drop: (to, mods) => ctx.act('drop:' + to + ':' + mods),
    dwell: key => ctx.act('dwell:' + key),
    param: (p, slot) => ctx.act('param:' + p + ':' + slot),
  }, { mode: 'learn', crop: VIEW !== 'hud' });
  line.classList.add('surf'); line.appendChild(s.root);
  return d => s.update(d);
};

// One of a few, side by side: the UC1's layers, the UF8's fader banks, the UF1's
// pages. Each may say more while the pointer rests on it, and a control dragged
// over it and held opens it (data-dwell, read by the drawing's drag).
Kinds.fxlseg = (it, line, ctx) => {
  const seg = el('span', 'seg'); line.appendChild(seg);
  let key = '';
  return d => {
    const k = JSON.stringify(d.options);
    if (k !== key) {
      key = k; seg.textContent = '';
      d.options.forEach((o, i) => {
        const b = el('button', '', o.t);
        b.title = o.tip || '';
        if (o.dw) b.dataset.dwell = o.dw;
        b.onclick = () => ctx.set(it.id, i);
        seg.appendChild(b);
      });
    }
    [...seg.children].forEach((b, i) => b.classList.toggle('on', i === d.v));
  };
};

// The ten colours of a key, each a button.
Kinds.fxlswatches = (it, line, ctx) => {
  const g = el('div', 'fxl-sw'); line.classList.add('fxl-blk'); line.appendChild(g);
  let key = '';
  return d => {
    const k = d.colors.join(',');
    if (k !== key) {
      key = k; g.textContent = '';
      d.colors.forEach((c, i) => { const b = el('button', 'sw'); b.style.background = '#' + c.toString(16).padStart(6, '0'); b.onclick = () => ctx.act(i); g.appendChild(b); });
    }
    [...g.children].forEach((b, i) => b.classList.toggle('on', i === d.v));
  };
};

// A push / step cycle's list: per line a handle to drag it by, a tick that
// takes it in or out, and for a step that can go an x.
Kinds.fxlsteps = (it, line, ctx) => {
  const list = el('div', 'fxl-steps'); line.classList.add('fxl-blk'); line.appendChild(list);
  let key = '';
  const grab = (e, from) => {
    if (e.button !== 0) return;
    e.preventDefault();
    const rowAt = ev => { const n = document.elementFromPoint(ev.clientX, ev.clientY), r = n && n.closest && n.closest('.fxl-step'); return r && list.contains(r) ? r : null; };
    const mark = r => [...list.children].forEach(c => c.classList.toggle('drop', c === r && +c.dataset.i !== from));
    const move = ev => mark(rowAt(ev));
    const up = ev => {
      document.removeEventListener('mousemove', move, true);
      document.removeEventListener('mouseup', up, true);
      const r = rowAt(ev);
      mark(null);
      if (r && +r.dataset.i !== from) ctx.act('m:' + from + ':' + r.dataset.i);
    };
    document.addEventListener('mousemove', move, true);
    document.addEventListener('mouseup', up, true);
  };
  return d => {
    const k = JSON.stringify(d.rows);
    if (k === key) return;
    key = k; list.textContent = '';
    d.rows.forEach((r, i) => {
      const row = el('div', 'fxl-step'), grip = el('button', 'grip', '\u2261'), t = toggle(r.t, on => ctx.act('t:' + i + ':' + (on ? 1 : 0)));
      grip.type = 'button'; grip.onmousedown = e => grab(e, i);
      t.set(r.on); row.dataset.i = i; row.append(grip, t);
      if (r.x) row.appendChild(btn('x', '', () => ctx.act('x:' + i)));
      list.appendChild(row);
    });
  };
};

// The curve editor's canvas: the knob's travel as a line through its points.
// A click on empty canvas adds a point, a point is dragged, a right click on a
// point removes it. Across and up are 0..1 of the canvas; what they mean is the
// extension's.
Kinds.fxlcurve = (it, line, ctx) => {
  const NS = 'http://www.w3.org/2000/svg', W = 340, H = 180;
  const svg = document.createElementNS(NS, 'svg');
  svg.setAttribute('viewBox', '0 0 ' + W + ' ' + H); svg.setAttribute('class', 'fxl-curve');
  line.classList.add('fxl-blk'); line.appendChild(svg);
  const mk = (tag, attrs) => { const n = document.createElementNS(NS, tag); for (const a in attrs) n.setAttribute(a, attrs[a]); svg.appendChild(n); return n; };
  const X = t => (t * W).toFixed(1), Y = v => ((1 - v) * H).toFixed(1);
  const at = e => { const r = svg.getBoundingClientRect(); return [Math.min(0.99, Math.max(0.01, (e.clientX - r.left) / r.width)), Math.min(1, Math.max(0, 1 - (e.clientY - r.top) / r.height))]; };
  // The point being dragged: its place among the points, and where it was last sent to.
  let drag = null, key = '', pending = null, added = 0;
  const flush = () => { if (pending) { ctx.act(pending); pending = null; } };
  const move = e => {
    if (!drag) return;
    const [x, y] = at(e);
    drag.x = x; drag.y = y;
    if (!pending) requestAnimationFrame(flush);
    pending = 'm:' + drag.i + ':' + x.toFixed(4) + ':' + y.toFixed(4);
  };
  const up = () => { flush(); drag = null; document.removeEventListener('mousemove', move, true); document.removeEventListener('mouseup', up, true); };
  svg.addEventListener('mousedown', e => {
    if (e.button !== 0) return;
    e.preventDefault();
    const i = e.target.dataset ? e.target.dataset.i : undefined;
    if (i !== undefined) {
      drag = { i: +i, x: -1, y: -1 };
      document.addEventListener('mousemove', move, true);
      document.addEventListener('mouseup', up, true);
    } else {
      // The second click of a double click lands before the new point has
      // come back with the state: it would add the same point once more.
      if (performance.now() - added < 400) return;
      added = performance.now();
      const [x, y] = at(e);
      ctx.act('a:' + x.toFixed(4) + ':' + y.toFixed(4));
    }
  });
  svg.addEventListener('contextmenu', e => {
    e.preventDefault();
    const i = e.target.dataset ? e.target.dataset.i : undefined;
    if (i !== undefined) ctx.act('r:' + i);
  });
  return d => {
    // The points are kept in order across: the one being dragged may have changed its place.
    if (drag && drag.x >= 0) {
      const j = d.pts.findIndex(p => Math.abs(p[0] - drag.x) < 0.0005 && Math.abs(p[1] - drag.y) < 0.0005);
      if (j >= 0) drag.i = j;
    }
    const k = JSON.stringify([d.pts, d.lo, d.hi]);
    if (k === key) return;
    key = k; svg.textContent = '';
    mk('rect', { x: 0, y: 0, width: W, height: H, rx: 4, class: 'bg' });
    mk('line', { x1: 0, y1: H, x2: W, y2: 0, class: 'ref' });
    const all = [[0, d.lo], ...d.pts, [1, d.hi]];
    mk('polyline', { points: all.map(p => X(p[0]) + ',' + Y(p[1])).join(' '), class: 'cv' });
    mk('circle', { cx: X(0), cy: Y(d.lo), r: 5, class: 'end' });
    mk('circle', { cx: X(1), cy: Y(d.hi), r: 5, class: 'end' });
    d.pts.forEach((p, i) => { mk('circle', { cx: X(p[0]), cy: Y(p[1]), r: 5, class: 'pt' }).dataset.i = i; });
  };
};

// The keys the surface views take: ESC (it ends a listen), and Enter where the
// item asks for it (it shuts a menu, it saves a name). While a control listens,
// and while a menu that takes Enter is open, the page holds the keyboard, so the
// key reaches it. It also says whether a field has the keyboard: a modifier
// typed there does not change the layer.
const fxlKeysLive = new Set();
let fxlKeysWrap = null;
Kinds.fxlkeys = (it, line, ctx) => {
  line.style.display = 'none';
  const me = { line, cur: it };
  let busy = null;
  const live = () => line.isConnected;
  const onKey = e => {
    if (!live()) { document.removeEventListener('keydown', onKey, true); fxlKeysLive.delete(me); return; }
    if (me.cur.enter) { if (e.key === 'Enter') ctx.act('enter'); }
    else if (e.key === 'Escape') ctx.act('esc');
  };
  document.addEventListener('keydown', onKey, true);
  if (!it.enter) {
    const onFocus = () => setTimeout(() => {
      if (!live()) { document.removeEventListener('focusin', onFocus); document.removeEventListener('focusout', onFocus); return; }
      const now = !!isField(document.activeElement);
      if (now !== busy) { busy = now; ctx.act(now ? 'busy:1' : 'busy:0'); }
    }, 0);
    document.addEventListener('focusin', onFocus);
    document.addEventListener('focusout', onFocus);
    onFocus();   // as it stands now: the extension may remember a page that is gone
  }
  // The page keeps the keyboard while one of these wants a key (app.js asks `capturing`).
  fxlKeysLive.add(me);
  if (capturing !== fxlKeysWrap) {
    const was = capturing;
    fxlKeysWrap = () => was() || [...fxlKeysLive].some(k => k.line.isConnected && (k.cur.listen || k.cur.enter));
    capturing = fxlKeysWrap;
  }
  return d => { me.cur = d; };
};
