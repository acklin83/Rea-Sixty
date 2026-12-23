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

// The parameter list's rows: the parameter, and where it is bound already. A
// click is reported; what it does is the extension's (it binds only while a
// control listens). Each row carries what a drag of it shows (data-drag), for
// the surface views to start a drag from.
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
      list.appendChild(b);
    }
    list.scrollTop = top;
  };
};
