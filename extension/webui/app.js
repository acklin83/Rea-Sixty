// Rea-Sixty's web settings: the page. ⛔ It computes nothing. The extension sends
// the state (lists and, per field, the value), and the page sends what the user
// changed. Every rule is in the extension (src/webui).
'use strict';
const $ = id => document.getElementById(id);
const el = (tag, cls, text) => { const e = document.createElement(tag); if (cls) e.className = cls; if (text != null) e.textContent = text; return e; };

// ── The line to the extension ────────────────────────────────────────────────
let ws = null, state = null;
const send = o => { if (ws && ws.readyState === 1) ws.send(JSON.stringify(o)); };
function connect() {
  ws = new WebSocket(location.origin.replace(/^http/, 'ws') + location.pathname + 'ws');
  ws.onopen = () => { send({ t: 'hello' }); fieldHasKeys = null; syncFocus(); };
  ws.onmessage = e => { const m = JSON.parse(e.data); if (m.t === 'state') { state = m; render(); } };
  ws.onclose = () => setTimeout(connect, 500);
}

// The extension lets REAPER's shortcuts through unless a field has the keyboard.
const isField = e => e && (e.tagName === 'TEXTAREA' || (e.tagName === 'INPUT' && !/^(checkbox|radio|range|button)$/.test(e.type)) || e.isContentEditable);
// Sent when it changes, and asked again after anything that can move the focus.
let fieldHasKeys = null;
function syncFocus() {
  // Whether the window itself has the keyboard is the extension's to know.
  const on = !!isField(document.activeElement);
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
    if (h.built) a.onclick = () => send({ t: 'page', id: h.pane });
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
// the page's order. Dealt again when the width, the set of visible cards or the
// font changes; never by CSS columns (app.css says why).
function flow(root, cards) {
  const visible = cards.filter(c => c.style.display !== 'none');
  const n = Math.max(1, Math.min(3, Math.floor((root.clientWidth + 12) / 312)));
  const key = n + ':' + visible.map(c => cards.indexOf(c)).join(',');
  if (root.dataset.flow === key) return;
  root.dataset.flow = key;
  const cols = [];
  for (let i = 0; i < n; i++) cols.push(el('div', 'col'));
  root.replaceChildren(...cols);
  for (const c of visible) {
    let best = cols[0];
    for (const col of cols) if (col.offsetHeight < best.offsetHeight) best = col;
    best.appendChild(c);
  }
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
  const root = el('div', 'cols');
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
  { const [k, v] = 'ReaImGui: bundled v0.10 ABI'.split(': '); kv.appendChild(el('span', '', k + ':')); kv.appendChild(el('span', '', v)); }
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
    Object.assign(p('ReaImGui (cfillion) handles all on-screen rendering.'), { style: 'margin:0 0 3px' }),
    p('libusb drives the UF8 / UC1 / UF1 vendor-USB endpoints.')));

  const show = (e, on) => { e.style.display = on ? '' : 'none'; };
  return {
    root,
    cards: cols.list,
    reflow() { delete root.dataset.flow; flow(root, cols.list); },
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

function render() {
  const sh = state.shell;
  document.documentElement.dataset.theme = sh.theme;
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
    if (page) main.appendChild(page.root);
  }
  if (page) page.update(state.data);
}

// The columns are dealt again when the window's width or the font changes.
window.addEventListener('resize', () => { if (page && page.cards) flow(page.root, page.cards); });
if (document.fonts && document.fonts.ready) document.fonts.ready.then(() => { if (page && page.reflow) page.reflow(); });

connect();
