// Rea-Sixty settings: the Bindings pane's soft-key parts (the "Soft-Key Sets"
// matrix of the UF8, the "Soft-Key Banks" matrix of the UF1). Each is a kind of
// control of its own, registered in Kinds (app.js): the extension describes it
// in the state, this draws it and reports clicks. It computes nothing.
'use strict';
(() => {
  // ── Dragging, by hand ──────────────────────────────────────────────────────
  // A cell that can be dragged carries what rides with the pointer (data-move,
  // data-copy: the extension's texts); a cell that takes a drop carries
  // data-drop. Both name their kind (data-kind: a bank drops on a bank, a set
  // on a set) and what they are (data-key). The extension decides what a drop
  // does; the page says what was dropped where and which keys were held.
  // One drag at a time, for every matrix on the page.
  let drag = null, dragged = false;
  const tip = el('div', 'dragtip');
  const mods = e => (e.altKey ? 'a' : '') + (e.metaKey ? 'm' : '');
  const targetAt = (x, y) => {
    const n = document.elementFromPoint(x, y);
    const t = n && n.closest('[data-drop="1"]');
    return t && drag && t.dataset.kind === drag.kind && t.dataset.key !== drag.key && drag.root.contains(t) ? t : null;
  };
  const showTip = e => {
    // Which key makes it a copy is the extension's to say (Cmd, or Alt).
    tip.textContent = e[drag.copyKey + 'Key'] ? drag.src.dataset.copy : drag.src.dataset.move;
    tip.style.left = (e.clientX + 14) + 'px'; tip.style.top = (e.clientY + 12) + 'px';
  };
  const mark = t => {
    if (drag.over === t) return;
    if (drag.over) drag.over.classList.remove('dropon');
    drag.over = t;
    if (t) t.classList.add('dropon');
  };
  const endDrag = () => {
    if (!drag) return;
    mark(null);
    drag.src.classList.remove('dragging');
    tip.remove();
    drag = null;
  };
  document.addEventListener('mousemove', e => {
    if (!drag) return;
    // The button came up somewhere the page did not see (outside the window).
    if (!(e.buttons & 1)) { endDrag(); return; }
    if (!drag.on) {
      if (Math.abs(e.clientX - drag.x) + Math.abs(e.clientY - drag.y) < 5) return;
      drag.on = true;
      drag.src.classList.add('dragging');
      document.body.appendChild(tip);
    }
    showTip(e);
    mark(targetAt(e.clientX, e.clientY));
  });
  for (const ev of ['keydown', 'keyup']) document.addEventListener(ev, e => { if (drag && drag.on) { if (e.key === 'Escape') endDrag(); else tip.textContent = e[drag.copyKey + 'Key'] ? drag.src.dataset.copy : drag.src.dataset.move; } });
  document.addEventListener('mouseup', e => {
    if (!drag) return;
    const d = drag, t = d.on ? targetAt(e.clientX, e.clientY) : null;
    // The click that ends a drag is not a click on the cell.
    if (d.on) { dragged = true; setTimeout(() => { dragged = false; }, 0); }
    endDrag();
    if (t) d.drop(d.kind, d.key, t.dataset.key, mods(e));
  });
  window.addEventListener('blur', endDrag);
  // Makes `n` the start of a drag while it carries a text to ride along.
  const dragSource = (n, root, getCopyKey, drop) => n.addEventListener('mousedown', e => {
    endDrag();
    if (e.button !== 0 || !n.dataset.move || e.target.closest('input')) return;
    drag = { src: n, root, kind: n.dataset.kind, key: n.dataset.key, x: e.clientX, y: e.clientY, on: false, over: null, copyKey: getCopyKey(), drop };
  });
  const setDrag = (n, d) => { n.dataset.move = d.move || ''; n.dataset.copy = d.copy || ''; n.classList.toggle('grab', !!d.move); };

  // "Plain" / "Shift": which of the two sets the matrix shows.
  const setsSeg = act => {
    const seg = el('span', 'seg');
    let names = '';
    seg.update = d => {
      if (names !== d.sets.join('\n')) {
        names = d.sets.join('\n'); seg.textContent = '';
        d.sets.forEach((s, i) => { const b = el('button', '', s); b.onclick = () => act('mod:' + i); seg.appendChild(b); });
      }
      [...seg.children].forEach((b, i) => b.classList.toggle('on', i === d.set));
    };
    return seg;
  };

  // A bank's name typed where it stands: Enter and leaving the field keep it,
  // Escape does not. `typed`: told about every keystroke (the UF1 shows it).
  const renameField = (act, r, typed) => {
    const n = el('input', 'inp ren'); n.type = 'text'; n.spellcheck = false;
    n.value = r.text; n.placeholder = r.hint || '';
    let over = false;
    const end = keep => { if (over) return; over = true; act(keep ? 'renok:' + n.value : 'renesc'); };
    n.onkeydown = e => { e.stopPropagation(); if (e.key === 'Enter') end(true); else if (e.key === 'Escape') end(false); };
    n.onblur = () => end(true);
    if (typed) n.oninput = () => act('rentype:' + n.value);
    for (const ev of ['mousedown', 'click', 'dblclick', 'contextmenu']) n.addEventListener(ev, e => e.stopPropagation());
    setTimeout(() => { n.focus(); n.select(); }, 0);
    return n;
  };
  // Puts the field into the cell that is renamed and the text back into every
  // other. `cells`: each { node, text() }, `which`: the one renamed or null.
  const showRename = (st, cells, which, make) => {
    if (st.cell !== which) {
      if (st.cell) { st.cell.node.classList.remove('edit'); st.field.remove(); }
      st.cell = which; st.field = null;
      if (which) { st.field = make(); which.node.textContent = ''; which.node.classList.add('edit'); which.node.appendChild(st.field); }
    }
    for (const c of cells) if (c !== which) { const t = c.text(); if (c.node.textContent !== t) c.node.textContent = t; }
  };

  // ── The UF8's "Soft-Key Sets": nine sets by six banks ──────────────────────
  Kinds.skmatrix = (it, line, api) => {
    const wrap = el('div', 'mxw'), table = el('table', 'tbl skm');
    wrap.appendChild(table); line.appendChild(wrap); line.classList.add('mx');
    let cur = it, shape = '', rows = [], seg = null;
    const ren = { cell: null, field: null };
    const drop = (kind, from, to, held) => api.act((kind === 'set' ? 'dropset:' : 'dropbank:') + from + ':' + to + ':' + held);
    const copyKey = () => cur.copyKey;
    const build = d => {
      table.textContent = ''; rows = []; ren.cell = ren.field = null;
      const head = el('tr');
      for (const h of d.head) head.appendChild(el('th', '', h));
      const last = el('th'); seg = setsSeg(api.act); last.appendChild(seg); head.appendChild(last);
      table.appendChild(head);
      d.rows.forEach(r => {
        const tr = el('tr'), first = el('td'), box = el('span', 'row nw');
        // The set's number, which is its handle where the set can be moved, and its name.
        const num = el(r.move ? 'button' : 'span', r.move ? 'bt sm' : 'num', String(r.n)), name = el('input', 'inp');
        name.type = 'text'; name.spellcheck = false; name.dataset.fid = 'skm:set' + r.n;
        name.oninput = () => api.act('set:' + r.n + ':' + name.value);
        name.onkeydown = e => { if (e.key === 'Enter') name.blur(); };
        num.dataset.kind = 'set'; num.dataset.key = String(r.n);
        dragSource(num, table, copyKey, drop);
        // A set is dropped on another set's number or on its name.
        first.dataset.kind = 'set'; first.dataset.key = String(r.n);
        box.append(num, name); first.appendChild(box); tr.appendChild(first);
        const cells = r.cells.map((c, i) => {
          const td = el('td', 'bc'), key = r.n + ':' + i;
          td.dataset.kind = 'bank'; td.dataset.key = key;
          td.onclick = () => { if (!dragged) api.act('pick:' + key); };
          td.ondblclick = () => api.act('ren:' + key);
          td.oncontextmenu = e => { e.preventDefault(); api.act('ctx:' + key); };
          dragSource(td, table, copyKey, drop);
          tr.appendChild(td);
          return { node: td, text: () => cur.rows[rows.indexOf(row)].cells[i].t };
        });
        tr.appendChild(el('td'));
        const row = { n: r.n, num, name, first, cells };
        rows.push(row); table.appendChild(tr);
      });
    };
    return d => {
      cur = d;
      const now = d.head.join('|') + '#' + d.rows.map(r => r.n + (r.move ? 'm' : '') + r.cells.length).join(',');
      if (now !== shape) { shape = now; build(d); }
      seg.update(d);
      let renamed = null;
      const all = [];
      d.rows.forEach((r, k) => {
        const row = rows[k];
        setDrag(row.num, r);
        row.first.dataset.drop = r.move ? '1' : '';
        row.name.placeholder = r.hint;
        if (document.activeElement !== row.name && row.name.value !== r.name) row.name.value = r.name;
        r.cells.forEach((c, i) => {
          const cell = row.cells[i];
          cell.node.classList.toggle('on', !!c.here);
          cell.node.dataset.drop = c.drop ? '1' : '';
          setDrag(cell.node, c);
          if (d.ren.on && d.ren.set === r.n && d.ren.bank === i) renamed = cell;
          all.push(cell);
        });
      });
      showRename(ren, all, renamed, () => renameField(api.act, d.ren, false));
    };
  };

  // ── The UF1's "Soft-Key Banks": ten banks by four keys ─────────────────────
  Kinds.u1matrix = (it, line, api) => {
    const wrap = el('div', 'mxw'), table = el('table', 'tbl skm u1m');
    wrap.appendChild(table); line.appendChild(wrap); line.classList.add('mx');
    let cur = it, shape = '', heads = [], rows = [], seg = null;
    const ren = { cell: null, field: null };
    const drop = (kind, from, to, held) => api.act((kind === 'u1bank' ? 'dropbank:' : 'dropkey:') + from + ':' + to + ':' + held);
    const copyKey = () => cur.copyKey;
    const build = d => {
      table.textContent = ''; heads = []; rows = []; ren.cell = ren.field = null;
      const head = el('tr'), first = el('th');
      seg = setsSeg(api.act); first.appendChild(seg); head.appendChild(first);
      d.banks.forEach((b, i) => {
        // The head of a column is the bank: its name is typed here, and it is what is dragged.
        const th = el('th', 'bh');
        th.dataset.kind = 'u1bank'; th.dataset.key = String(i); th.dataset.drop = '1';
        th.ondblclick = () => api.act('ren:' + i);
        th.oncontextmenu = e => { e.preventDefault(); api.act('ctx:' + i + ':-1'); };
        dragSource(th, table, copyKey, drop);
        head.appendChild(th);
        heads.push({ node: th, text: () => cur.banks[i].t });
      });
      table.appendChild(head);
      d.rows.forEach((r, s) => {
        const tr = el('tr'), name = el('td');
        tr.appendChild(name);
        const cells = r.cells.map((c, i) => {
          const td = el('td', 'bc'), key = i + ':' + s;
          td.dataset.kind = 'u1key'; td.dataset.key = key;
          td.onclick = () => { if (!dragged) api.act('pick:' + key); };
          td.oncontextmenu = e => { e.preventDefault(); api.act('ctx:' + key); };
          dragSource(td, table, copyKey, drop);
          tr.appendChild(td);
          return { node: td };
        });
        rows.push({ name, cells }); table.appendChild(tr);
      });
    };
    return d => {
      cur = d;
      const now = d.banks.length + '#' + d.rows.map(r => r.cells.length).join(',');
      if (now !== shape) { shape = now; build(d); }
      seg.update(d);
      d.banks.forEach((b, i) => setDrag(heads[i].node, b));
      showRename(ren, heads, d.ren.on ? heads[d.ren.bank] || null : null, () => renameField(api.act, d.ren, true));
      d.rows.forEach((r, s) => {
        const row = rows[s];
        row.name.textContent = r.name;
        r.cells.forEach((c, i) => {
          const n = row.cells[i].node;
          if (n.textContent !== c.t) n.textContent = c.t;
          n.classList.toggle('on', !!c.here);
          n.dataset.drop = c.drop ? '1' : '';
          setDrag(n, c);
        });
      });
    };
  };

  // ── What the UF1's time field makes of a name: ten seven-segment cells ─────
  // A cell as the extension encodes it for the panel: bit 0 the dot after it,
  // bits 1 to 7 the segments a to g.
  Kinds.seg7 = (it, line) => {
    const box = el('div', 'seg7'); line.appendChild(box);
    let cells = [];
    return d => {
      if (cells.length !== d.cells.length) {
        box.textContent = '';
        cells = d.cells.map(() => {
          const c = el('span', 'c7'), segs = 'abcdefg'.split('').map(s => el('i', 's' + s)), dot = el('i', 'dot7');
          c.append(...segs, dot); box.appendChild(c);
          return { segs, dot };
        });
      }
      d.cells.forEach((v, i) => {
        cells[i].segs.forEach((s, k) => s.classList.toggle('on', !!(v & (2 << k))));
        cells[i].dot.classList.toggle('on', !!(v & 1));
      });
    };
  };
})();
