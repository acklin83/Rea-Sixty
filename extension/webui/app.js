// Rea-Sixty's web settings: the page. ⛔ It computes nothing. The extension sends
// the state (lists and, per field, the value), and the page sends what the user
// changed. Every rule is in the extension (src/webui).
'use strict';
const $ = id => document.getElementById(id);
const el = (tag, cls, text) => { const e = document.createElement(tag); if (cls) e.className = cls; if (text != null) e.textContent = text; return e; };

// ── The line to the extension ────────────────────────────────────────────────
let ws = null, state = null;
const send = o => { if (ws && ws.readyState === 1) ws.send(JSON.stringify(o)); };
// Whose window this page is in: the settings window, or the Learn-HUD's ("hud").
// The extension sends one state to every page; each takes its part.
const VIEW = new URLSearchParams(location.search).get('view') === 'hud' ? 'hud' : 'settings';
// In a browser (Linux) the page's title is the window's: the script's own title.
if (VIEW === 'hud') { document.body.classList.add('hudview'); document.title = 'Rea-Sixty Learn-HUD'; }
function connect() {
  ws = new WebSocket(location.origin.replace(/^http/, 'ws') + location.pathname + 'ws');
  ws.onopen = () => { send({ t: 'hello' }); send({ t: 'alive', view: VIEW }); fieldHasKeys = null; syncFocus(); };
  ws.onmessage = e => { const m = JSON.parse(e.data); if (m.t === 'state') { state = m; render(); } };
  ws.onclose = () => setTimeout(connect, 500);
}

// The extension lets REAPER's shortcuts through unless a field has the keyboard.
const isField = e => e && (e.tagName === 'TEXTAREA' || (e.tagName === 'INPUT' && !/^(checkbox|radio|range|button)$/.test(e.type)) || e.isContentEditable);
// Sent when it changes, and asked again after anything that can move the focus.
let fieldHasKeys = null;
// Set by the pane that is shown: whether it records a key combination right now.
let capturing = () => false;
function syncFocus() {
  // Whether the window itself has the keyboard is the extension's to know.
  const on = !!isField(document.activeElement) || capturing();
  if (on === fieldHasKeys) return;
  fieldHasKeys = on;
  send({ t: 'focus', v: on });
}
for (const ev of ['focusin', 'focusout', 'mousedown', 'keyup']) document.addEventListener(ev, () => setTimeout(syncFocus, 0));
for (const ev of ['focus', 'blur']) window.addEventListener(ev, () => setTimeout(syncFocus, 0));

// ── Shell: rail and search ───────────────────────────────────────────────────
$('search').addEventListener('input', e => send({ t: 'search', v: e.target.value }));
let railKey = '';
function renderRail(sh) {
  const key = JSON.stringify([sh.rail, sh.hits, sh.page, sh.query.trim() !== '']);
  if (key === railKey) return;
  railKey = key;
  const list = $('raillist');
  list.textContent = '';
  if (sh.query.trim() === '') {
    for (const r of sh.rail) {
      if (r.sep) list.appendChild(el('hr'));
      const a = el('a', (r.id === sh.page ? 'on' : '') + (r.built ? '' : ' off'), r.label);
      if (r.built) a.onclick = () => send({ t: 'page', id: r.id });
      list.appendChild(a);
    }
    return;
  }
  // Two lines per hit: the setting, then where it lives.
  for (const h of sh.hits) {
    const a = el('a', 'hit' + (h.built ? '' : ' off'));
    a.title = h.crumb;
    a.appendChild(el('div', '', h.label));
    a.appendChild(el('div', '', h.second));
    if (h.built) a.onclick = () => { wantCard = { pane: h.pane, title: h.group }; send({ t: 'page', id: h.pane }); showWantedCard(); };
    list.appendChild(a);
  }
  if (!sh.hits.length) list.appendChild(el('p', 'none', 'No matches'));
}

// ── Pages ────────────────────────────────────────────────────────────────────
// A page builds its elements once and then only updates them, so a field keeps
// its cursor while the state comes in.
const PAGES = {};
let built = '', page = null;
const card = (title, ...kids) => { const c = el('div', 'card'); if (title) c.appendChild(el('h3', '', title)); kids.forEach(k => k && c.appendChild(k)); return c; };
const row = (...kids) => { const r = el('div', 'row'); kids.forEach(k => k && r.appendChild(k)); return r; };
const btn = (label, cls, onclick) => { const b = el('button', 'bt sm' + (cls ? ' ' + cls : ''), label); b.onclick = onclick; return b; };
const toggle = (label, onchange) => {
  const b = el('button', 't'); b.appendChild(el('i')); b.appendChild(el('span', '', label));
  b.onclick = () => onchange(!b.classList.contains('on'));
  b.set = on => b.classList.toggle('on', !!on);
  return b;
};
// Cards in columns: each card goes into the column that is shortest so far, in
// the page's order. A card marked `wide` takes the page's whole width, and the
// cards after it start a new band of columns. Dealt again when the width, the
// set of visible cards or the font changes; never by CSS columns (app.css says why).
//
// ⇨ A CARD KEEPS ITS COLUMN. Once a pane's cards are dealt into n columns, that
// deal holds for as long as the window is open: a switch that brings out a
// slider makes its card taller, and dealing by height again would send the
// cards after it into other columns ("V-Pot and Metering change places when
// Sleep is switched", Frank 24.12.2026). `fresh`: deal by height anew (the font
// has arrived, the heights measured before were another font's).
const dealt = new Map();
function flow(root, cards, fresh) {
  const visible = cards.filter(c => c.style.display !== 'none');
  // Up to three columns, or as many as the pane asks for (root.dataset.most). A
  // pane that asks for fewer has wide content (tables): its columns need more room.
  const most = +root.dataset.most || 3;
  const need = +root.dataset.need || (most < 3 ? 452 : 312);
  const n = Math.max(1, Math.min(most, Math.floor((root.clientWidth + 12) / need)));
  const key = n + ':' + visible.map(c => cards.indexOf(c)).join(',');
  if (root.dataset.flow === key && !fresh) return;
  root.dataset.flow = key;
  // The pane and its tab (root.dataset.deal), the columns and the cards: one deal.
  const memo = (root.dataset.deal || '') + '|' + key;
  const kept = fresh ? null : dealt.get(memo), where = [];
  root.replaceChildren();
  let cols = null, band = null;
  for (const c of visible) {
    where.push(-1);
    if (c.classList.contains('wide')) { root.appendChild(c); cols = band = null; continue; }
    // Cards with a weight stand side by side, each as wide as its weight says;
    // one under the other where the page has room for one column only.
    if (c.dataset.w) {
      cols = null;
      if (n < 2) { root.appendChild(c); continue; }
      if (!band) { band = el('div', 'cols'); root.appendChild(band); }
      // More of them than there is room for: the last column takes the rest.
      if (band.childElementCount >= n) { band.lastChild.appendChild(c); continue; }
      const col = el('div', 'col'); col.style.flex = c.dataset.w + ' 1 0'; col.appendChild(c); band.appendChild(col);
      continue;
    }
    band = null;
    if (!cols) {
      const row = el('div', 'cols'); cols = [];
      for (let i = 0; i < n; i++) { const col = el('div', 'col'); cols.push(col); row.appendChild(col); }
      root.appendChild(row);
    }
    const was = kept ? kept[where.length - 1] : -1;
    let best = cols[0];
    if (was >= 0 && was < cols.length) best = cols[was];
    else for (const col of cols) if (col.offsetHeight < best.offsetHeight) best = col;
    best.appendChild(c);
    where[where.length - 1] = cols.indexOf(best);
  }
  dealt.set(memo, where);
}

function confirmBox(title, text, ok, onOk) {
  const m = $('modal'); m.textContent = '';
  const c = card(title, el('p', '', text));
  const close = () => m.classList.remove('on');
  c.appendChild(row(btn(ok, 'dng', () => { close(); onOk(); }), btn('Cancel', '', close)));
  m.appendChild(c); m.classList.add('on');
}
document.addEventListener('keydown', e => { if (e.key === 'Escape') $('modal').classList.remove('on'); });
$('modal').addEventListener('click', e => { if (e.target === $('modal')) $('modal').classList.remove('on'); });

PAGES.about = () => {
  const act = id => () => send({ t: 'act', page: 'about', id });
  const cols = { list: [], appendChild(c) { this.list.push(c); } }, u = {};
  const root = el('div', 'pg');
  const p = (text, cls) => el('p', cls || '', text);

  u.commits = p('');
  cols.appendChild(card('Rea-Sixty',
    p('Open-source SSL 360 replacement for UF8 / UC1 / UF1'),
    p('Made by Frank Acklin @ Stoersender Studio, Switzerland'),
    row(btn('stoersender-studio.ch', '', act('site'))),
    Object.assign(u.commits, { style: 'margin:8px 0 6px' }),
    row(el('span', '', 'You can buy me a beer:'), btn('paypal.me/FrankAcklin', '', act('beer')))));

  const kv = el('div', 'kv');
  const line = (k, key) => { const a = el('span', '', k), b = el('span', 'sel-ok'); kv.appendChild(a); kv.appendChild(b); u[key] = b; u[key + 'K'] = a; };
  line('Version:', 'version'); line('Codename:', 'codename'); line('Build:', 'build'); line('REAPER:', 'reaper');
  cols.appendChild(card('Versions', kv));

  u.repo = p('', 'sel-ok path');
  cols.appendChild(card('Project', u.repo, row(btn('Open repository in browser', '', act('repo')))));

  u.setupMsg = p('', 'path'); u.setupMsg.style.marginTop = '8px';
  cols.appendChild(card('Setup',
    p('Export bundles bindings, plug-in maps and every Settings preference into one file. Parameter Groups and project-scoped Selection Sets stay per-project and travel with the .RPP. A Selection Set ticked Global lives in the workspace and is exported.'),
    row(btn('Export setup…', '', act('export')), btn('Import setup…', '', act('import')),
        btn('Reset to factory defaults', 'dng', () => confirmBox('Reset to factory defaults?',
          'Replaces bindings, learned FX, parameter-group slot meta and every Settings preference with the baked-in factory configuration. Per-project Selection Sets and Parameter Group track memberships are not touched.',
          'Reset', act('factory')))),
    u.setupMsg));

  // Windows only: the state carries `win`.
  u.winCard = card('Windows USB driver',
    p('Binds UF8, UC1 and UF1 to WinUSB. One-time setup, requires admin. Plug the devices in before pressing. SSL 360° stops seeing them after install; reinstall SSL 360° to revert.'),
    p('Current driver binding:'));
  u.winStatus = p('', 'note pre'); u.winStatus.style.margin = '0 0 8px';
  u.winButtons = row(btn('Install UF8/UC1/UF1 WinUSB driver', '', act('winusb_install')), btn('Uninstall', '', act('winusb_uninstall')));
  u.winButtons.style.marginTop = '8px';
  u.winMsg = p(''); u.winMsg.style.marginTop = '8px';
  u.winCard.append(u.winStatus, row(btn('Refresh', '', act('winusb_refresh'))), u.winButtons, u.winMsg);
  cols.appendChild(u.winCard);

  // Linux only: the state carries `udev`.
  u.udevMsg = p(''); u.udevMsg.style.marginTop = '8px';
  u.udevCard = card('Linux udev rule',
    p('Grants non-root USB access to UF8, UC1 and UF1 by installing /etc/udev/rules.d/99-rea-sixty.rules. One-time setup, requires sudo (graphical password prompt).'),
    row(btn('Install Linux udev rule', '', act('udev_install')), btn('Uninstall', '', act('udev_uninstall'))),
    u.udevMsg);
  cols.appendChild(u.udevCard);

  u.console = toggle('Console output', on => send({ t: 'set', page: 'about', id: 'console', v: on }));
  u.logFrames = p('', 'sel-ok path'); u.logFrames.style.margin = '6px 0 2px';
  u.logColors = p('', 'sel-ok path');
  u.reveal = btn('', '', act('reveal'));
  cols.appendChild(card('Logs', u.console, u.logFrames, u.logColors, row(u.reveal)));

  cols.appendChild(card('Acknowledgements',
    Object.assign(p('Built without affiliation with Solid State Logic.'), { style: 'margin:0 0 3px' }),
    Object.assign(p('ReaImGui (cfillion) draws the focused-track panel and the mode banner.'), { style: 'margin:0 0 3px' }),
    p('libusb drives the UF8 / UC1 / UF1 vendor-USB endpoints.')));

  const show = (e, on) => { e.style.display = on ? '' : 'none'; };
  return {
    root,
    cards: cols.list,
    reflow() { flow(root, cols.list, true); },
    update(d) {
      u.commits.textContent = 'This project took ' + d.commits + ' commits so far.';
      u.version.textContent = d.version;
      u.codename.textContent = d.codename; show(u.codename, !!d.codename); show(u.codenameK, !!d.codename);
      u.build.textContent = d.build;
      u.reaper.textContent = d.reaper;
      u.repo.textContent = 'Repository:  ' + d.repo;
      u.setupMsg.textContent = d.setupMsg; show(u.setupMsg, !!d.setupMsg);
      u.console.set(d.console);
      u.logFrames.textContent = d.logFrames + '   (frame trace, when enabled)';
      u.logColors.textContent = d.logColors + '   (ColorSync push log)';
      u.reveal.textContent = d.reveal;
      show(u.winCard, !!d.win);
      if (d.win) { u.winStatus.textContent = d.win.status; show(u.winButtons, !d.win.busy); u.winMsg.textContent = d.win.msg; show(u.winMsg, !!d.win.msg); }
      show(u.udevCard, !!d.udev);
      if (d.udev) { u.udevMsg.textContent = d.udev.msg; show(u.udevMsg, !!d.udev.msg); }
      flow(root, cols.list);
    },
  };
};

// ── The manual ───────────────────────────────────────────────────────────────
// The extension sends the chapters (or, while a search is on, the ones that
// match) and the chosen chapter as blocks of runs; a run is words of one style.
PAGES.manual = () => {
  const act = (id, v) => send({ t: 'act', page: 'manual', id, v });
  const root = el('div', 'man');
  const toc = el('div', 'card toc'), body = el('div', 'card mbody sel-ok');
  const version = el('p', 'note'), search = el('input', 'inp'), list = el('div', 'tlist');
  search.type = 'text'; search.placeholder = 'Search the manual…'; search.spellcheck = false;
  search.oninput = () => send({ t: 'set', page: 'manual', id: 'search', v: search.value });
  toc.append(version, search, list); root.append(toc, body);
  let tocKey = '', bodyKey = null, scrollGen = null;
  const runs = (host, list) => {
    for (const r of list || []) {
      if (r.sp) host.appendChild(document.createTextNode(' '));
      let e;
      if (r.s === 3) { e = el('a', '', r.t); e.onclick = () => act('link', r.href); }
      else e = el(r.s === 1 ? 'b' : r.s === 2 ? 'code' : 'span', '', r.t);
      if (r.h) e.classList.add('hit');
      host.appendChild(e);
    }
  };
  return {
    root,
    update(d) {
      if (d.unavailable) { root.textContent = 'Manual unavailable.'; return; }
      version.textContent = d.version; version.style.display = d.version ? '' : 'none';
      if (document.activeElement !== search && search.value !== d.query) search.value = d.query;
      const key = JSON.stringify([d.toc, d.searching]);
      if (key !== tocKey) {
        tocKey = key; list.textContent = '';
        for (const c of d.toc) {
          const a = el('a', c.on ? 'on' : '', c.title); a.onclick = () => act('chapter', c.chapter); list.appendChild(a);
          for (const s of c.sections || []) { const b = el('a', 'i2', s.title); b.onclick = () => act('section', s.block); list.appendChild(b); }
        }
        if (d.searching && !d.toc.length) list.appendChild(el('p', 'note', 'No matches.'));
      }
      if (d.bodyKey !== bodyKey) {
        bodyKey = d.bodyKey; body.textContent = '';
        for (const b of d.body) {
          let e;
          if (b.k === 'hr') e = el('hr');
          else if (b.k === 'gap') e = el('div', 'gap');
          else if (b.k === 'table') {
            e = el('table', 'tbl mt');
            b.rows.forEach((row, ri) => { const tr = el('tr'); for (const col of row) { const td = el(ri === 0 ? 'th' : 'td'); runs(td, col); tr.appendChild(td); } e.appendChild(tr); });
          } else if (b.k === 'li') {
            e = el('div', 'li'); e.style.marginLeft = b.level * 18 + 'px';
            e.appendChild(el('span', 'mk', b.marker)); const t = el('span'); runs(t, b.runs); e.appendChild(t);
          } else { e = el(b.k === 'p' ? 'p' : b.k); runs(e, b.runs); }
          e.dataset.block = b.i; body.appendChild(e);
        }
      }
      if (d.scrollGen !== scrollGen) {
        // The first state says where the pane stands; only a request after it scrolls.
        const first = scrollGen === null; scrollGen = d.scrollGen;
        const to = [...body.children].find(e => +e.dataset.block === d.scrollBlock);
        if (!first && to) body.scrollTop = to.offsetTop - body.offsetTop;
        else if (!first) body.scrollTop = 0;
      }
    },
  };
};

// ── A pane that is a list of controls ────────────────────────────────────────
// The extension describes the pane (src/webui/WebUiForm.h): sections, and in
// each the controls in order. A section is a card. The elements are built when
// the LIST changes (a control appears or goes) and only updated otherwise, so a
// field keeps its cursor while values come in.
// A "?" beside a control: what it explains shows in a bubble while the pointer
// is on the mark, and a click keeps it there until the next click or Esc. (The
// browser's own tooltip for a title comes late, and in the window not at all on
// a click: "die Fragezeichen machen noch nichts bei Klick", Frank 24.12.2026.)
// Its text is set as `title`, as before, and kept out of the title attribute.
const tipMark = text => {
  const t = el('i', 'tip', '?');
  Object.defineProperty(t, 'title', { get: () => t.dataset.tip || '', set: v => { t.dataset.tip = v || ''; if (tipShown === t) showTip(t); } });
  t.title = text;
  return t;
};
let tipShown = null, tipPinned = false;
const tipBox = el('div', 'tipbox');
// The help texts are written with their lines broken by hand, for a window of
// another width. A break inside a sentence goes, so the bubble breaks where its
// own width ends; one after a sentence, before a list's entry or an empty line stays.
const flowing = text => text.split('\n').reduce((out, line) => {
  const last = out.length ? out[out.length - 1] : '';
  const inside = last.trim() && line.trim() && !/[.:!?]["')]*\s*$/.test(last) && !/^\s*([-+\u2022]\s|\d+[.)]\s)/.test(line)
    && (/^\s*[a-z(\u2014]/.test(line) || last.length >= 45);
  if (inside) out[out.length - 1] = last.trimEnd() + ' ' + line.trimStart(); else out.push(line);
  return out;
}, []).join('\n');
function showTip(t) {
  // A mark made elsewhere may carry a plain title: taken over, so the browser shows none of its own.
  if (t.hasAttribute('title')) { t.dataset.tip = t.getAttribute('title'); t.removeAttribute('title'); }
  if (!t.dataset.tip) { hideTip(); return; }
  tipShown = t;
  // What a drawing's control says is a list, one line per binding: only a "?" is prose.
  tipBox.textContent = t.classList.contains('tip') ? flowing(t.dataset.tip) : t.dataset.tip;
  if (!tipBox.isConnected) document.body.appendChild(tipBox);
  tipBox.style.display = 'block';
  // Measured at the window's left edge, where nothing narrows it; then under the
  // mark, moved left where the window ends on the right, and above the mark
  // where it ends below.
  tipBox.style.left = '0px'; tipBox.style.top = '0px';
  const r = t.getBoundingClientRect(), b = tipBox.getBoundingClientRect();
  const w = document.documentElement.clientWidth, h = document.documentElement.clientHeight;
  tipBox.style.left = Math.max(6, Math.min(r.left, w - 8 - b.width)) + 'px';
  tipBox.style.top = (r.bottom + 6 + b.height <= h - 6 ? r.bottom + 6 : Math.max(6, r.top - 6 - b.height)) + 'px';
}
function hideTip() { tipShown = null; tipPinned = false; tipBox.style.display = 'none'; }
// A control of a device's drawing says what it is and what is bound to it the
// same way, at once: the browser's own tooltip comes after a second or not at
// all, and in FX Learn that text is the only place on the drawing that names
// the parameter ("wo sehe ich, was auf der Control zugeordnet ist?", Frank
// 24.12.2026). The ImGui pane's tooltips came at once too.
const tipOf = e => e.target.closest && e.target.closest('.tip, .sfc [title], .sfc [data-tip]');
document.addEventListener('mouseover', e => { const t = tipOf(e); if (t && !tipPinned && t !== tipShown) showTip(t); });
document.addEventListener('mouseout', e => { const t = tipOf(e); if (t && t === tipShown && !tipPinned && !(e.relatedTarget && t.contains(e.relatedTarget))) hideTip(); });
document.addEventListener('mousedown', () => { if (tipShown && !tipPinned && !tipShown.classList.contains('tip')) hideTip(); }, true);
document.addEventListener('click', e => {
  const t = e.target.closest && e.target.closest('.tip');
  if (!t) { if (tipPinned) hideTip(); return; }
  e.preventDefault(); e.stopPropagation();
  if (tipPinned && tipShown === t) { hideTip(); return; }
  showTip(t); tipPinned = tipShown === t;
}, true);
document.addEventListener('keydown', e => { if (e.key === 'Escape' && tipShown) hideTip(); });
// The mark went with a new state: its bubble goes too. A control whose text
// changed while the pointer was on it (it was bound just now) shows the new one.
setInterval(() => {
  if (!tipShown) return;
  if (!tipShown.isConnected) hideTip();
  else if (tipShown.hasAttribute('title')) showTip(tipShown);
}, 300);
// The lists folded out on the shown pane: a click beside one folds it up.
let popups = [];
// Kinds of control drawn by a file of its own (softkeys.js): Kinds[kind] =
// (item, line, { page, set(id, v), act(v) }) => update(item). It puts its
// elements into `line` and hands back what brings them up to date with a new
// state. act(v) sends a text to the control's own handler (Form::custom).
const Kinds = {};
document.addEventListener('mousedown', e => { for (const p of popups) if (p.open && !p.wrap.contains(e.target)) p.close(); });
document.addEventListener('keydown', e => { if (e.key === 'Escape') for (const p of popups) if (p.open && p.esc) p.close(); });
// Where the last right click was: the menu the extension then opens goes there.
let ctxAt = { x: 0, y: 0 };
document.addEventListener('contextmenu', e => { ctxAt = { x: e.clientX, y: e.clientY }; }, true);
// A list folded out under its button: above it where the window ends below
// ("dass Dropdowns nicht gegen unten aufgehen, wenn dort kein Platz ist", Frank
// 24.12.2026), from the button's right edge where it would leave the window on
// the right, and no taller than the room it has (`list`, if given, scrolls).
function placePop(menu, list) {
  menu.classList.remove('rt', 'up');
  if (list) list.style.maxHeight = '';
  if (menu.closest('.well')) { placeOver(menu, list); return; }
  const w = document.documentElement.clientWidth, h = document.documentElement.clientHeight;
  const r = menu.getBoundingClientRect();
  if (r.right > w - 8) menu.classList.add('rt');
  if (r.bottom <= h - 8) return;
  const b = menu.parentElement.getBoundingClientRect();
  const below = h - 8 - b.bottom - 4, above = b.top - 8 - 4;
  if (above > below) menu.classList.add('up');
  const room = Math.max(above, below);
  if (list && r.height > room) list.style.maxHeight = Math.max(96, list.clientHeight - (r.height - room)) + 'px';
}
// The same for a list in a device's well, which scrolls and would cut it off: it
// stands over the page instead, where its button is.
function placeOver(menu, list) {
  const w = document.documentElement.clientWidth, h = document.documentElement.clientHeight;
  const s = menu.style, b = menu.parentElement.getBoundingClientRect();
  s.position = 'fixed'; s.right = s.bottom = 'auto'; s.top = '0'; s.left = '100px';
  // What a pixel of the style is on the page: the Font Size zooms the page.
  const k = menu.getBoundingClientRect().left / 100 || 1;
  // Its least width is a share of what it stands in, which is the window now: the button's is meant.
  if (menu.parentElement.classList.contains('fld')) s.minWidth = b.width / k + 'px';
  const below = h - 8 - b.bottom - 4, above = b.top - 8 - 4;
  let r = menu.getBoundingClientRect();
  const up = r.height > below && above > below, room = up ? above : below;
  if (list && r.height > room) { list.style.maxHeight = Math.max(96, list.clientHeight - (r.height - room) / k) + 'px'; r = menu.getBoundingClientRect(); }
  s.left = Math.max(8, Math.min(b.left, w - 8 - r.width)) / k + 'px';
  s.top = (up ? b.top - 4 - r.height : b.bottom + 4) / k + 'px';
}
// Keeps what is fixed at (x, y) inside the window.
function placeAt(n, x, y) {
  n.style.left = x + 'px'; n.style.top = y + 'px';
  const r = n.getBoundingClientRect(), w = document.documentElement.clientWidth, h = document.documentElement.clientHeight;
  if (r.right > w - 6) n.style.left = Math.max(6, w - 6 - r.width) + 'px';
  if (r.bottom > h - 6) n.style.top = Math.max(6, h - 6 - r.height) + 'px';
}
function formPage(pageId) {
  const root = el('div', 'pg');
  const set = (id, v) => send({ t: 'set', page: pageId, id, v });
  let shape = '', cards = [], parts = [], focusNew = null;
  // The device's drawing of a pane that has an editor in it, and that editor's cards.
  let device = null, inside = [];
  let wellWas = null;
  const wellHead = list => list.map(c => { const h = c.querySelector('h3'); return h ? h.textContent : ''; }).join('|');
  const deal = fresh => {
    flow(root, cards, fresh);
    if (!device || !device.well) return;
    // Its width is only known once it says it is filled, so it is filled first.
    if (inside.length && !device.well.childElementCount) device.well.append(...inside);
    device.settle();
    Object.assign(device.well.dataset, { most: 2, need: 312, deal: root.dataset.deal + ':well' });
    flow(device.well, inside, fresh);
  };
  // Not null while the pane records a key (the form's keyCapture): its id.
  let capture = null;
  const onKey = e => {
    if (!capture || !root.isConnected) return;
    if (['Shift', 'Control', 'Alt', 'Meta'].includes(e.key)) return;   // a modifier alone is not the key
    e.preventDefault(); e.stopPropagation();
    send({ t: 'act', page: pageId, id: capture.id, v: e.key + '\n' + e.code + '\n' + (e.ctrlKey ? 'c' : '') + (e.altKey ? 'a' : '') + (e.shiftKey ? 's' : '') + (e.metaKey ? 'm' : '') });
  };
  document.addEventListener('keydown', onKey, true);
  capturing = () => !!capture && root.isConnected;
  // Which folds are open, by their id: kept while the pane is shown, over every rebuild.
  const foldOpen = new Map();
  // The pane's tabs stand in the page's heading (render puts `head` there).
  const head = el('span', 'seg tabs');
  let tabsKey = '';
  const tabs = d => {
    const key = JSON.stringify(d.options);
    if (key !== tabsKey) {
      tabsKey = key; head.textContent = '';
      d.options.forEach((o, i) => { const b = el('button', o.off ? 'off' : '', o.t); if (!o.off) b.onclick = () => set(d.id, i); head.appendChild(b); });
    }
    [...head.children].forEach((b, i) => b.classList.toggle('on', i === d.v));
  };
  const make = it => {
    const line = el('div', 'fl'); line.style.paddingLeft = (it.indent || 0) * 32 + 'px';   // under the text of a switch
    let update = () => {};
    if (Kinds[it.k]) {
      // A kind of control drawn by a file of its own (see Kinds above).
      update = Kinds[it.k](it, line, { page: pageId, set, act: v => send({ t: 'act', page: pageId, id: it.id, v }) }) || update;
    } else if (it.k === 'note' || it.k === 'text' || it.k === 'warn' || it.k === 'toned') {
      const p = el('p', it.k === 'note' ? 'note' : it.k === 'warn' ? 'txt warn' : it.k === 'toned' ? 'txt tone' + it.tone : 'txt'); line.appendChild(p); line.classList.add('tx');
      update = d => { p.textContent = d.text.trim(); p.style.minWidth = d.w ? d.w + 'px' : ''; };
    } else if (it.k === 'heading') {
      const h = el('h4'); line.appendChild(h); line.classList.add('hd');
      update = d => { h.textContent = d.text; };   // its tip, if any, is added below like any control's
    } else if (it.k === 'palette') {
      // The surfaces' key colours. Which swatch is folded out is the page's own, as a list's is.
      const wrap = el('span', 'pop'), b = el('button', 'sw pl'), menu = el('div', 'menu swg');
      const me = { wrap, open: false, close: () => { me.open = false; menu.style.display = 'none'; } };
      b.onclick = () => { me.open = !me.open; menu.style.display = me.open ? '' : 'none'; if (me.open) placePop(menu, null); };
      menu.style.display = 'none'; wrap.append(b, menu); line.appendChild(wrap); popups.push(me);
      let key = '';
      const hex = c => '#' + c.toString(16).padStart(6, '0');
      update = d => {
        const k = d.colors.join(',');
        if (k !== key) {
          key = k; menu.textContent = '';
          d.colors.forEach((c, i) => { const s = el('button', 'sw'); s.style.background = hex(c); s.onclick = () => { me.close(); set(it.id, i); }; menu.appendChild(s); });
        }
          // A colour that is none of the list's shows as it is stored, and none is marked.
        const n = d.colors.length, i = d.v >= 0 && d.v < n ? d.v : -1;
        b.style.background = i >= 0 ? hex(d.colors[i]) : (d.shown >= 0 ? hex(d.shown) : '#808080');
        [...menu.children].forEach((s, j) => s.classList.toggle('on', j === i));
      };
    } else if (it.k === 'bullet') {
      const p = el('p', 'txt bul'); line.appendChild(p); line.classList.add('tx');
      update = d => { p.textContent = d.text; };
    } else if (it.k === 'marked') {
      const dot = el('i', 'dot acc'), t = el('span'); line.append(dot, t);
      update = d => { dot.style.visibility = d.on ? '' : 'hidden'; t.textContent = d.text; line.classList.toggle('live', !!(d.live && d.on)); };
    } else if (it.k === 'status') {
      const dot = el('i', 'dot'), t = el('span'); line.append(dot, t);
      update = d => { dot.className = 'dot ' + ['off', 'try', '', 'bad'][d.level]; t.textContent = d.text; };
    } else if (it.k === 'input') {
      // Sent as it is typed, as the old window's field.
      const lab = el('span', 'lbl'), n = el('input', 'inp'); n.type = it.secret ? 'password' : 'text'; n.spellcheck = false;
      if (it.w) { n.style.width = it.w + 'px'; n.style.flex = 'none'; }
      if (it.max) n.maxLength = it.max;
      n.oninput = () => set(it.id, n.value);
      n.onkeydown = e => { if (e.key === 'Enter') n.blur(); };
      line.append(n, lab);
      if (it.focus) focusNew = n;
      // A password is not sent here: the field shows that one is set, and what is typed replaces it.
      update = d => { lab.textContent = d.label; lab.style.display = d.label ? '' : 'none'; n.placeholder = d.has ? '\u2022\u2022\u2022\u2022\u2022\u2022\u2022\u2022' : (d.hint || ''); if (document.activeElement !== n && n.value !== d.v) n.value = d.v; };
    } else if (it.k === 'confirm') {
      // A button that asks before it acts.
      const b = btn('', 'dng', () => confirmBox(cur.title, cur.text, cur.ok, () => send({ t: 'act', page: pageId, id: it.id })));
      let cur = it; line.appendChild(b);
      update = d => { cur = d; b.textContent = d.label; };
    } else if (it.k === 'surface') {
      // A device with its controls (devices.js). A click picks a control; what a
      // control looks like comes with the state.
      const s = Surface.make(it.dev, {
        pick: slot => send({ t: 'act', page: pageId, id: it.id, v: slot }),
        // A right click: the extension opens the menu for that control (a dial may have none where its key has).
        menu: (slot, kind) => send({ t: 'act', page: pageId, id: it.id, v: 'ctx:' + slot + (kind === 'knob' ? ':dial' : '') }),
        // A control dropped on another: the extension decides what that does.
        drop: (from, to, mods) => send({ t: 'act', page: pageId, id: it.id, v: 'drop:' + from + ':' + to + ':' + mods }),
      });
      line.classList.add('surf'); line.appendChild(s.root);
      device = s;
      // A list folded out in the well stays at its button.
      if (s.well) s.well.addEventListener('scroll', () => { for (const p of popups) if (p.open && p.place) p.place(); });
      update = d => s.update(d);
    } else if (it.k === 'cells') {
      // A row of cells one of which is picked (a CC page's controls, its colours).
      const row = el('span', 'cells'); line.appendChild(row);
      update = d => {
        if (row.children.length !== d.cells.length) {
          row.textContent = '';
          d.cells.forEach((c, i) => { const b = el('button', 'cell'); b.type = 'button'; b.onclick = () => send({ t: 'act', page: pageId, id: it.id, v: i }); row.appendChild(b); });
        }
        d.cells.forEach((c, i) => {
          const b = row.children[i];
          b.textContent = c.t; b.className = 'cell' + (c.sw ? ' sw' : '') + (c.on ? ' on' : '') + (c.tint >= 0 && !c.sw ? ' tint' : '');
          if (c.tint >= 0) b.style.setProperty('--c', '#' + c.tint.toString(16).padStart(6, '0')); else b.style.removeProperty('--c');
        });
      };
    } else if (it.k === 'link') {
      const b = el('button', 'lnk'); b.onclick = () => send({ t: 'act', page: pageId, id: it.id }); line.appendChild(b);
      update = d => { b.textContent = d.label; b.title = d.hover || ''; };
    } else if (it.k === 'choice') {
      const b = el('button', 'mi'); b.onclick = () => send({ t: 'act', page: pageId, id: it.id }); line.appendChild(b); line.classList.add('ch');
      update = d => { b.textContent = d.label; b.classList.toggle('on', !!d.v); b.title = d.hover || ''; b.disabled = !!d.off; };
    } else if (it.k === 'sep') {
      line.className = 'sep';
    } else if (it.k === 'ctx') {
      // A menu at the pointer: the extension says whether it is open and what is in it.
      const menu = el('div', 'menu ctx'), list = el('div', 'clist');
      const me = { wrap: menu, open: false, esc: true, close: () => set(it.id, false) };
      menu.appendChild(list); line.appendChild(menu); line.classList.add('float'); popups.push(me);
      line.menu = list;
      menu.addEventListener('contextmenu', e => e.preventDefault());
      update = d => { const was = me.open; me.open = !!d.v; menu.style.display = d.v ? '' : 'none'; if (d.v && !was) {
          placeAt(menu, ctxAt.x, ctxAt.y);
          // Its lines are filled after this one in the same pass: place it again
          // once it has its height, or a long menu runs out of the window.
          setTimeout(() => { if (me.open) placeAt(menu, ctxAt.x, ctxAt.y); }, 0);
        }
      };
    } else if (it.k === 'sub') {
      // A menu inside a menu: it opens beside its line while the pointer is on it.
      const b = el('div', 'mi sub'), lab = el('span'), menu = el('div', 'menu'), list = el('div', 'clist');
      menu.appendChild(list); b.append(lab, menu); line.appendChild(b); line.classList.add('ch');
      line.menu = list;
      b.addEventListener('mouseenter', () => {
        // To the right of its line, or to the left where it would leave the window; and not below the window.
        menu.classList.remove('lt'); menu.style.top = '';
        const r = menu.getBoundingClientRect();
        if (r.right > document.documentElement.clientWidth - 6) menu.classList.add('lt');
        const over = r.bottom - (document.documentElement.clientHeight - 6);
        if (over > 0) menu.style.top = (-4 - over) + 'px';
      });
      update = d => { lab.textContent = d.text; b.classList.toggle('off', !!d.off); };
    } else if (it.k === 'dialog') {
      // A dialog in front of the pane; only a button in it closes it.
      const bg = el('div', 'modal'), c = el('div', 'card'), h = el('h3'), body = el('div', 'dbody');
      c.append(h, body); bg.appendChild(c); line.appendChild(bg); line.classList.add('float');
      line.menu = body;
      update = d => { h.textContent = d.title; bg.classList.toggle('on', !!d.v); };
    } else if (it.k === 'keycapture') {
      // A row records a key combination: the next key that goes down is handed
      // to the extension as the browser names it, and does nothing else. The
      // listener goes when the item does (the pane is rebuilt without it).
      line.style.display = 'none';
      capture = { id: it.id };
    } else if (it.k === 'popup') {
      // The extension says whether the list is open and what is in it.
      const wrap = el('span', 'pop' + (it.field ? ' fld' : '')), b = el('button', it.field ? 'sel' : 'bt sm'), menu = el('div', 'menu'), head = el('h5'), list = el('div', 'mlist');
      const me = { wrap, open: false, close: () => set(it.id, false), place: () => placePop(menu, list) };
      b.onclick = () => set(it.id, !me.open);
      if (it.w) { wrap.style.width = it.w + 'px'; wrap.style.flex = 'none'; }
      menu.append(head, list); wrap.append(b, menu); line.appendChild(wrap); popups.push(me);
      line.menu = list;
      update = d => { me.open = !!d.v; b.textContent = d.label; b.title = d.tip || ''; head.textContent = d.title || ''; head.style.display = d.title ? '' : 'none'; menu.style.display = d.v ? '' : 'none';
        // Under its button, and from the button's right edge where it would leave the window.
        // Where it opens is settled once what is in it has its texts: me.place, after every part's update.
      };
    } else if (it.k === 'device') {
      const dot = el('i', 'dot'), name = el('b'), st = el('span', 'st'), a = el('span'), sn = el('span', 'sel-ok');
      st.append(a, sn); line.classList.add('dev'); line.append(dot, name, st);
      update = d => { dot.classList.toggle('off', !d.on); name.textContent = d.name; a.textContent = d.text; sn.textContent = d.serial || ''; };
    } else if (it.k === 'stepper') {
      // The field and a step down and up. The step is taken from the value the
      // extension last sent, so what is typed and not yet entered is not lost.
      const lab = el('span', 'lbl'), box = el('span', 'step'), n = el('input'), dn = el('button', '', '\u2212'), up = el('button', '', '+'), unit = el('span', 'unit');
      n.type = 'text'; n.inputMode = 'decimal';
      let cur = 0, step = 1, dec = 0, sign = false;
      const show = v => (sign && v >= 0 ? '+' : '') + v.toFixed(dec);
      n.onchange = () => { const v = parseFloat(n.value.replace(',', '.')); if (!isNaN(v)) set(it.id, v); };
      n.onkeydown = e => { if (e.key === 'Enter') n.blur(); };
      dn.onclick = () => set(it.id, +(cur - step).toFixed(6));
      up.onclick = () => set(it.id, +(cur + step).toFixed(6));
      box.append(n, dn, up); line.classList.add('stp'); line.append(lab, box, unit);
      update = d => {
        cur = d.v; step = d.step; dec = d.dec; sign = d.sign;
        lab.textContent = d.label; lab.style.display = d.label ? '' : 'none';
        unit.textContent = d.unit || ''; unit.style.display = d.unit ? '' : 'none';
        if (document.activeElement !== n) n.value = show(d.v);
      };
    } else if (it.k === 'toggle') {
      const b = toggle('', on => set(it.id, on)); line.appendChild(b);
      update = d => { b.lastChild.textContent = d.label; b.set(d.v); };
    } else if (it.k === 'button') {
      const b = btn('', '', () => send({ t: 'act', page: pageId, id: it.id })); line.appendChild(b);
      update = d => { b.textContent = d.label; b.disabled = !!d.off; };
    } else if (it.k === 'color') {
      const lab = el('span', 'lbl'), c = el('input', 'sw'); c.type = 'color';
      c.oninput = () => set(it.id, parseInt(c.value.slice(1), 16));
      line.append(c, lab);
      update = d => { lab.textContent = d.label; const hex = '#' + d.v.toString(16).padStart(6, '0'); if (c.value !== hex) c.value = hex; };
    } else if (it.k === 'slider') {
      const lab = el('span', 'lbl'), r = el('input'), n = el('input'); r.type = 'range'; n.type = 'text'; n.inputMode = 'decimal';
      let dec = 0;
      r.oninput = () => { n.value = (+r.value).toFixed(dec); set(it.id, +r.value); };
      n.onchange = () => { const v = parseFloat(n.value.replace(',', '.')); if (!isNaN(v)) set(it.id, v); };
      n.onkeydown = e => { if (e.key === 'Enter') n.blur(); };
      const box = el('span', 'nf'), unit = el('em');
      box.append(n, unit); line.classList.add('sl'); line.append(lab, r, box);
      update = d => {
        unit.textContent = d.unit || ''; unit.style.display = d.unit ? '' : 'none';
        dec = d.dec; lab.textContent = d.label; r.min = d.min; r.max = d.max; r.step = dec ? Math.pow(10, -dec) : 1;
        if (document.activeElement !== r) r.value = d.v;
        if (document.activeElement !== n) n.value = d.v.toFixed(dec);
      };
    } else if (it.k === 'number') {
      const lab = el('span', 'lbl'), n = el('input'); n.type = 'text'; n.inputMode = 'decimal';
      let dec = 0;
      n.onchange = () => { const v = parseFloat(n.value.replace(',', '.')); if (!isNaN(v)) set(it.id, v); };
      n.onkeydown = e => { if (e.key === 'Enter') n.blur(); };
      const box = el('span', 'nf'), unit = el('em');
      box.append(n, unit); line.append(box, lab);
      // dec < 0: as short as the number goes.
      update = d => { dec = d.dec; lab.textContent = d.label; lab.style.display = d.label ? '' : 'none'; unit.textContent = d.unit || ''; unit.style.display = d.unit ? '' : 'none'; if (document.activeElement !== n) n.value = dec < 0 ? String(+d.v.toPrecision(6)) : d.v.toFixed(dec); };
    } else if (it.k === 'radio') {
      const lab = el('span', 'lbl'), seg = el('span', 'seg'); line.append(lab, seg);
      let opts = '';
      update = d => {
        lab.textContent = d.label; lab.style.display = d.label ? '' : 'none';
        if (opts !== d.options.join('\n')) {
          opts = d.options.join('\n'); seg.textContent = '';
          d.options.forEach((o, i) => { const b = el('button', '', o); b.onclick = () => set(it.id, i); seg.appendChild(b); });
        }
        [...seg.children].forEach((b, i) => b.classList.toggle('on', i === d.v));
      };
    } else if (it.k === 'combo') {
      const lab = el('span', 'lbl'), sel = el('select', 'sel');
      sel.onchange = () => set(it.id, sel.selectedIndex);
      line.classList.add('cb'); line.append(lab, sel);
      let opts = '';
      update = d => {
        lab.textContent = d.label; lab.style.display = d.label ? '' : 'none';
        const key = JSON.stringify(d.options);
        if (opts !== key) {
          opts = key; sel.textContent = '';
          for (const o of d.options) { const e = el('option', '', o.t); e.disabled = !!o.off; sel.appendChild(e); }
        }
        if (document.activeElement !== sel) sel.selectedIndex = d.v;
      };
    }
    // A field that is rebuilt while it is typed in gets its text and cursor back (update below).
    const field = line.querySelector('input[type=text],input[type=password]'); if (field && it.id) field.dataset.fid = it.id;
    // `host`: the line the control sits in, which is the one before it for `same`.
    let tip = null;
    // `tail`: the control's own last element, once it is placed. Its tip goes after that, not after what shares the line behind it.
    const part = { line, host: line, tail: null, update: d => { update(d); if (it.k === 'popup') return; if (d.tip && !tip) { tip = tipMark(d.tip); if (part.tail && part.tail.parentNode === part.host) part.tail.after(tip); else part.host.appendChild(tip); } if (tip) tip.title = d.tip || ''; } };
    return part;
  };
  return {
    root,
    head,
    get cards() { return cards; },
    reflow() { deal(true); },
    resize() { deal(false); },
    update(d) {
      const form = d.form || [];
      const scroller = $('main'), scrolled = scroller ? scroller.scrollTop : 0;
      const t = form.find(it => it.k === 'tabs');
      head.style.display = t ? '' : 'none';
      if (t) tabs(t);
      // Whose cards these are, for flow(): a card keeps its column per pane and tab.
      root.dataset.deal = pageId + ':' + (t ? t.v : '');
      const most = String((form.find(it => it.k === 'cols') || {}).n || 3);
      if (root.dataset.most !== most) { root.dataset.most = most; delete root.dataset.flow; }
      // `sl`: the form's sameLine() before a control, the same as its own `same`.
      for (const it of form) if (it.sl) it.same = true;
      const now = form.map((it, i) => it.k + ':' + (it.id || (it.k === 'section' ? it.title : i)) + ':' + (it.same ? 1 : 0) + (it.dev || '') + (it.fid || '')).join('|');
      let keep = null;
      if (now !== shape) {
        // The list changed: every element is made anew. A field that has the
        // keyboard keeps what is in it, as typed, and its cursor.
        const ae = document.activeElement;
        if (ae && ae.dataset && ae.dataset.fid && root.contains(ae)) keep = { id: ae.dataset.fid, v: ae.value, a: ae.selectionStart, b: ae.selectionEnd };
        focusNew = null; capture = null;
        shape = now; cards = []; parts = []; popups = [];
        // The editor in the device keeps its place while it is the same control's.
        const was = device && device.well ? { h: wellHead(inside), top: device.well.scrollTop } : null;
        device = null; inside = [];
        wellWas = was;
        // `host`: where the next line goes, the card, a table's cell or a list
        // folded out. `last`: the line before, for a control that shares it.
        let card = null, host = null, last = null, table = null, tr = null, tableHost = null;
        const unders = [];
        const folds = [];
        for (const it of form) {
          if (it.k === 'section') {
            card = el('div', 'card' + (it.wide ? ' wide' : ''));
            if (it.weight) card.dataset.w = it.weight;
            if (it.title) { const h = el('h3', '', it.title); if (it.help) h.appendChild(tipMark(it.help)); card.appendChild(h); }
            (it.in && device && device.well ? inside : cards).push(card); parts.push(null); host = card; last = null; table = tr = null;
            continue;
          }
          if (it.k === 'tabs' || it.k === 'cols') { parts.push(null); continue; }
          if (!card) { card = el('div', 'card'); cards.push(card); host = card; }
          if (it.k === 'table') {
            table = el('table', 'tbl');
            if (it.head.length) { const r = el('tr'); for (const h of it.head) r.appendChild(el('th', '', h)); table.appendChild(r); }
            // Where the table stands is where its lines would: the card, or a dialog or a fold in it.
            tableHost = host; host.appendChild(table); parts.push(null); continue;
          }
          if (it.k === 'tr') { tr = el('tr'); tr.dataset.head = it.head ? 1 : ''; table.appendChild(tr); parts.push(null); continue; }
          if (it.k === 'td') { host = el(tr.dataset.head ? 'th' : 'td'); tr.appendChild(host); last = null; parts.push(null); continue; }
          if (it.k === 'endtable') { host = tableHost || card; last = null; table = tr = tableHost = null; parts.push(null); continue; }
          if (it.k === 'fold') {
            // A line that is clicked, and what is under it. Nested folds and a
            // fold inside a list work: the place to go back to is kept per fold.
            const d = el('details', 'fold'), sum = el('summary'), body = el('div', 'fbody');
            d.append(sum, body); host.appendChild(d);
            if (!foldOpen.has(it.fid)) foldOpen.set(it.fid, !!it.open);
            d.open = foldOpen.get(it.fid) || !!it.force;
            d.addEventListener('toggle', () => foldOpen.set(it.fid, d.open));
            folds.push({ host, last });
            parts.push({ line: d, host: d, update: x => { sum.textContent = x.text; if (x.force && !d.open) d.open = true; } });
            host = body; last = null;
            continue;
          }
          if (it.k === 'endfold') { const f = folds.pop(); if (f) { host = f.host; last = f.last; } parts.push(null); continue; }
          if (it.k === 'endpopup' || it.k === 'endctx' || it.k === 'endsub' || it.k === 'enddialog') {
            const u = unders.pop(); if (u) { host = u.host; last = u.last; } parts.push(null); continue;
          }
          const part = make(it);
          if (it.same && last) { last.classList.add('row'); while (part.line.firstChild) last.appendChild(part.line.firstChild); part.host = last; }
          else { host.appendChild(part.line); last = part.line; }
          part.tail = part.host.lastChild;
          parts.push(part);
          // What follows a list that folds out (a popup, a menu, a menu inside
          // it, a dialog), up to its end, is what is in it.
          if (it.k === 'popup' || it.k === 'ctx' || it.k === 'sub' || it.k === 'dialog') { unders.push({ host, last }); host = part.line.menu; last = null; }
        }
        delete root.dataset.flow;
      }
      form.forEach((it, i) => { if (parts[i]) parts[i].update(it); });
      deal(false);
      if (wellWas && device && device.well && wellHead(inside) === wellWas.h) device.well.scrollTop = wellWas.top;
      wellWas = null;
      // The pane stays where it was scrolled to: making the elements anew
      // empties it for a moment, and the browser would let go of the place.
      if (scroller && scroller.scrollTop !== scrolled) scroller.scrollTop = scrolled;
      syncFocus();
      // A field gets the keyboard without the pane being scrolled to it: a list
      // that has just opened is placed by where its button stands (below).
      if (keep) {
        const n = [...root.querySelectorAll('input')].find(e => e.dataset.fid === keep.id);
        if (n) { n.value = keep.v; n.focus({ preventScroll: true }); try { n.setSelectionRange(keep.a, keep.b); } catch (e) { /* not a text field */ } }
      } else if (focusNew) { focusNew.focus({ preventScroll: true }); }
      focusNew = null;
      for (const p of popups) if (p.open && p.place) p.place();
    },
  };
}
PAGES.appearance = () => formPage('appearance');
PAGES.behaviour = () => formPage('behaviour');
PAGES.devices = () => formPage('devices');
for (const id of ['bindings', 'fxlearn', 'modes', 'favourites', 'stickypot', 'parametergroups', 'selectionsets', 'exchange']) PAGES[id] = () => formPage(id);

// A search hit that was clicked: the pane it is in and the heading it sits under.
// Once that pane is drawn the card with that heading is scrolled into view, as
// the pane of the ImGui window scrolled to the section (a pane without such a
// heading just opens).
let wantCard = null;
function showWantedCard() {
  if (!wantCard || built !== wantCard.pane || !page) return;
  const want = wantCard; wantCard = null;
  if (!want.title) return;
  const h = [...page.root.querySelectorAll('.card > h3')].find(x => x.firstChild && x.firstChild.textContent === want.title);
  if (h) h.parentNode.scrollIntoView({ block: 'nearest' });
}
// ⚠ WebKit gives container units (cqw, cqh) without the zoom of the page: with
// Font Size Small 100cqw of a 200 px container came out as 172 px, with Large as
// 257, and the drawings' keys and dials no longer fitted their places. Measured
// here instead of assumed, so an engine that has it right gets 1. Whoever uses
// a container unit multiplies it by --cq (devices.css, hud.css).
let zoomed = 0;
function containerUnits() {
  const box = el('div'), in_ = el('div');
  box.style.cssText = 'position:absolute;visibility:hidden;width:1000px;height:10px;container-type:size';
  in_.style.cssText = 'width:100cqw;height:1px';
  box.appendChild(in_); document.body.appendChild(box);
  const got = in_.offsetWidth;
  box.remove();
  document.documentElement.style.setProperty('--cq', got > 0 ? (1000 / got).toFixed(5) : '1');
}
// The accent colour picked in Appearance, and what goes with it (webui/Accent.h).
// Without one the style sheet's own yellow stands.
let accentKey = '';
function accent(a) {
  const key = a ? [a.c, a.on, a.ink, a.dark].join() : '';
  if (key === accentKey) return;
  accentKey = key;
  const s = document.documentElement.style, hex = c => '#' + c.toString(16).padStart(6, '0');
  for (const [name, c] of [['--acc', 'c'], ['--acc-fg', 'on'], ['--acc-ink', 'ink'], ['--acc-lcd', 'dark']])
    if (a) s.setProperty(name, hex(a[c])); else s.removeProperty(name);
}
function render() {
  const sh = state.shell;
  document.documentElement.dataset.theme = sh.theme;
  accent(sh.accent);
  // Appearance, Font Size: the ImGui window draws 12, 14 or 18 px; the page scales alike.
  const zoom = [12 / 14, 1, 18 / 14][sh.font] || 1;
  if (zoom !== zoomed) { zoomed = zoom; document.body.style.zoom = zoom; containerUnits(); }
  if (VIEW === 'hud') {
    // The Learn-HUD's window: no rail and no heading, the one page is all of it.
    if (!page) { page = formPage('hud'); const main = $('main'); main.textContent = ''; if (page.head) main.appendChild(page.head); main.appendChild(page.root); }
    if (state.hud) page.update(state.hud);
    return;
  }
  renderRail(sh);
  if (built !== sh.page) {
    built = sh.page;
    const main = $('main');
    main.textContent = '';
    const head = el('div', 'ph');
    const label = (sh.rail.find(r => r.id === sh.page) || {}).label || '';
    head.appendChild(el('h2', '', label));
    main.appendChild(head);
    page = PAGES[sh.page] ? PAGES[sh.page]() : null;
    if (page && page.head) head.appendChild(page.head);
    if (page) main.appendChild(page.root);
  }
  if (page) page.update(state.data);
  showWantedCard();
}

// The columns are dealt again when the window's width or the font changes.
window.addEventListener('resize', () => { if (page && page.resize) page.resize(); else if (page && page.cards) flow(page.root, page.cards); });
if (document.fonts && document.fonts.ready) document.fonts.ready.then(() => { if (page && page.reflow) page.reflow(); });

connect();
// The extension knows a window of its own is open; a page in a browser it only
// knows by this sign of life.
setInterval(() => { if (ws && ws.readyState === 1) send({ t: 'alive', view: VIEW }); }, 2000);
