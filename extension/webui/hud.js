// Rea-Sixty: the Learn-HUD's own kinds of control, registered in Kinds (app.js).
// The extension describes each in the state (src/webui/Model_Hud*.cpp); this
// draws it and reports clicks. It computes nothing. The devices are the
// drawings of devices.js, the step lists, the colours and the curve's canvas
// are fxlearn.js's.
'use strict';

const hudHex = c => '#' + (c & 0xFFFFFF).toString(16).padStart(6, '0');
// The card a line stands in gets a class, once the line is in it.
const hudCard = (line, cls) => { const c = line.closest('.card'); if (c) c.classList.add(cls); };
// What takes a click or a right click of its own: everything else in the tab's
// body is "beside the controls".
const HUD_HIT = 'button,input,select,textarea,a,[data-hud],.menu,.modal';
const hudBeside = e => {
  if (e.target.closest(HUD_HIT)) return false;
  // A part of a device's drawing that can be learned onto takes it itself.
  const slot = e.target.closest('[data-slot]');
  return !(slot && !slot.classList.contains('fx') && !slot.classList.contains('deco'));
};

// The colours and the text size of the HUD's lists: the tab's colour (or white,
// "Text colour"), and "Text size (list)".
Kinds.hudlook = (it, line) => {
  line.style.display = 'none';
  return d => {
    const s = document.body.style;
    s.setProperty('--hud-fs', d.fs);
    s.setProperty('--hud-tab', hudHex(d.tab));
    document.body.classList.toggle('hud-white', !!d.white);
  };
};

// A part of the window: the tab's body, the drawer, the EXT FUNCS strip, what
// floats. The body reports a click beside its controls; a right click beside
// the controls, anywhere in the window, is reported through it too.
let hudMenuAsk = null;
Kinds.hudpart = (it, line, ctx) => {
  line.style.display = 'none';
  let wired = false;
  return d => {
    hudCard(line, 'hud-' + d.part);
    if (d.part !== 'body' || wired) return;
    const card = line.closest('.card'), main = $('main');
    if (!card) return;
    wired = true;
    card.addEventListener('click', e => { if (hudBeside(e)) ctx.act('bg'); });
    // One listener on the window's page, whichever body is the current one.
    if (hudMenuAsk) main.removeEventListener('contextmenu', hudMenuAsk);
    hudMenuAsk = e => { e.preventDefault(); if (line.isConnected && hudBeside(e)) ctx.act('ctx'); };
    main.addEventListener('contextmenu', hudMenuAsk);
  };
};

// The tabs: each with a stripe in its colour, pale while its plug-in is not there.
Kinds.hudtabs = (it, line, ctx) => {
  const row = el('span', 'hud-tabs'); line.appendChild(row);
  let key = '';
  return d => {
    hudCard(line, 'hud-bar');
    const k = JSON.stringify(d.tabs);
    if (k !== key) {
      key = k; row.textContent = '';
      d.tabs.forEach((t, i) => {
        const b = el('button', t.p ? '' : 'gone', t.t);
        b.style.setProperty('--c', hudHex(t.c));
        b.onclick = () => ctx.set(it.id, i);
        row.appendChild(b);
      });
    }
    [...row.children].forEach((b, i) => b.classList.toggle('on', i === d.v));
  };
};

// The modifier layer held: it shows, it is not pressed.
Kinds.hudbadge = (it, line) => {
  const b = el('span', 'hud-badge'); line.appendChild(b);
  return d => { b.textContent = d.t; b.dataset.layer = d.layer; };
};

// A field that is clicked to be set (the plug-in's short name).
Kinds.hudfield = (it, line, ctx) => {
  const b = el('button', 'hud-field'); b.onclick = () => ctx.act('');
  line.appendChild(b);
  return d => { hudCard(line, 'hud-bar'); b.textContent = d.t; b.classList.toggle('empty', !!d.empty); };
};

// One line over or under a tab's body that says what the next click does.
Kinds.hudbanner = (it, line) => {
  const p = el('p', 'hud-banner'); line.classList.add('fxl-blk'); line.appendChild(p);
  return d => { p.textContent = d.text; p.dataset.tone = d.tone; };
};

// The Channel Strip's or the Bus Comp's controls as a list: sections in
// columns, per row the slot and what it drives.
Kinds.hudlist = (it, line, ctx) => {
  const box = el('div', 'hud-list'); line.classList.add('fxl-blk'); line.appendChild(box);
  let key = '';
  return d => {
    const k = JSON.stringify(d.cols);
    box.classList.toggle('gone', !d.present);
    if (k === key) return;
    key = k; box.textContent = '';
    for (const col of d.cols) {
      const c = el('div', 'hud-col');
      for (const sec of col) {
        c.appendChild(el('h4', '', sec.h));
        for (const r of sec.rows) {
          const b = el('button', 'hud-row' + (r.st === 3 ? ' lis' : r.st === 1 ? ' b' : ''));
          b.append(el('span', '', r.n), el('span', '', r.p));
          b.onclick = () => ctx.act(String(r.i));
          b.oncontextmenu = e => { e.preventDefault(); ctx.act('ctx:' + r.i); };
          c.appendChild(b);
        }
      }
      box.appendChild(c);
    }
  };
};

// The UF8's eight V-Pot banks, the one shown lit.
Kinds.hudbanks = (it, line, ctx) => {
  const row = el('span', 'hud-banks'); line.appendChild(row);
  let key = '';
  return d => {
    const k = d.banks.join('\n');
    if (k !== key) {
      key = k; row.textContent = '';
      d.banks.forEach((t, i) => {
        const b = el('button', '', t);
        b.onclick = () => ctx.act(String(i));
        b.oncontextmenu = e => { e.preventDefault(); ctx.act('ctx:' + i); };
        row.appendChild(b);
      });
    }
    [...row.children].forEach((b, i) => b.classList.toggle('on', i === d.v));
  };
};

// The UF8's strips as a grid: a row per kind of control, a column per strip.
Kinds.hudgrid = (it, line, ctx) => {
  const t = el('table', 'hud-grid'); line.classList.add('fxl-blk'); line.appendChild(t);
  let key = '';
  return d => {
    const k = JSON.stringify(d.rows);
    if (k === key) return;
    key = k; t.textContent = '';
    const head = el('tr'); head.appendChild(el('th'));
    for (let s = 1; s <= 8; s++) head.appendChild(el('th', '', String(s)));
    t.appendChild(head);
    d.rows.forEach((r, kind) => {
      const tr = el('tr'); tr.appendChild(el('td', 'n', r.n));
      r.cells.forEach((c, s) => {
        const td = el('td', c.st === 3 ? 'lis' : c.st === 1 ? 'b' : ''), b = el('button');
        b.appendChild(el('span', '', c.t));
        if (c.inv) b.appendChild(el('i', '', 'i'));
        b.onclick = () => ctx.act(kind + ':' + s);
        b.oncontextmenu = e => { e.preventDefault(); ctx.act('ctx:' + kind + ':' + s); };
        td.appendChild(b); tr.appendChild(td);
      });
      t.appendChild(tr);
    });
  };
};

// The drawer's parameters: the name, and where it is bound already. A click
// picks one.
Kinds.hudparams = (it, line, ctx) => {
  const list = el('div', 'hud-params'); line.classList.add('fxl-blk'); line.appendChild(list);
  let key = '';
  return d => {
    const k = JSON.stringify(d.rows);
    if (k !== key) {
      key = k;
      const top = list.scrollTop;
      list.textContent = '';
      for (const r of d.rows) {
        const b = el('button', 'hud-pr' + (r.w ? ' b' : ''));
        b.append(el('span', 'n', r.t), el('span', 'w', r.w));
        b.dataset.p = r.p;
        b.onclick = () => ctx.act(String(r.p));
        list.appendChild(b);
      }
      list.scrollTop = top;
    }
    [...list.children].forEach(b => b.classList.toggle('pick', +b.dataset.p === d.pick));
  };
};

// AutoLearn's proposals: a tick, the parameter, where it would go and how sure
// the match is; then what matched nothing, under its own line.
Kinds.hudal = (it, line, ctx) => {
  const list = el('div', 'hud-al'); line.classList.add('fxl-blk'); line.appendChild(list);
  let key = '';
  return d => {
    const k = JSON.stringify(d.rows);
    if (k === key) return;
    key = k;
    const top = list.scrollTop;
    list.textContent = '';
    let missed = false;
    d.rows.forEach((r, i) => {
      if (r.u) {
        if (!missed) { missed = true; list.appendChild(el('p', 'miss', d.miss)); }
        list.appendChild(el('div', 'hud-ar u', r.t));
        return;
      }
      const b = el('button', 'hud-ar' + (r.on ? ' on' : ''));
      b.append(el('i'), el('span', 'n', r.t), el('span', 'g', r.g), el('span', 'c lv' + r.lv, r.c));
      b.onclick = () => ctx.act(String(i));
      list.appendChild(b);
    });
    list.scrollTop = top;
  };
};

// The ten EXT FUNCS slots, five to a row: the slot's name and its parameter.
Kinds.hudext = (it, line, ctx) => {
  const grid = el('div', 'hud-xf'); line.classList.add('fxl-blk'); line.appendChild(grid);
  let key = '';
  return d => {
    const k = JSON.stringify(d.cells);
    if (k === key) return;
    key = k; grid.textContent = '';
    for (const c of d.cells) {
      const b = el('button', (c.b ? 'b' : '') + (c.a ? ' lis' : ''));
      b.append(el('b', '', c.n), el('span', '', c.p));
      b.onclick = () => ctx.act(String(c.s));
      b.oncontextmenu = e => { e.preventDefault(); ctx.act('ctx:' + c.s); };
      grid.appendChild(b);
    }
  };
};
