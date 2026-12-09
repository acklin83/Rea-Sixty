// Plug-in identity by the plug-in's own ID (2026-12-09). The extension puts
// `plugin_key` into the map payload; the server files a map under the plug-in
// with that key before it looks at any name.

import test from 'node:test';
import assert from 'node:assert/strict';
import { rmSync } from 'node:fs';
import { join } from 'node:path';
import { tmpdir } from 'node:os';

const DATA_DIR = join(tmpdir(), `rea60-pluginkey-${process.pid}`);
rmSync(DATA_DIR, { recursive: true, force: true });
process.env.DATA_DIR = DATA_DIR;

const { migrate, getDb, closeDb } = await import('../src/db/index.js');
const { ingestMap } = await import('../src/ingest/service.js');

function envelope({ match = 'Pro-C 2', originalName = 'VST3: Pro-C 2 (FabFilter)',
                    key = undefined, p7 = 7 } = {}) {
  const map = {
    match, domain: 'BusComp', uf8Mode: false,
    slots: [{ linkIdx: 0, vst3Param: 0 }, { linkIdx: 7, vst3Param: p7 }],
    paramSnapshot: [{ vst3Param: 0, name: 'Bypass' }, { vst3Param: p7, name: 'Mix' }],
  };
  if (key !== undefined) map.plugin_key = key;
  return JSON.stringify({
    format: 'rea-sixty-map', version: 2, plugin: match, original_name: originalName,
    vendor: '', surfaces: 'uc1', author: 'a', description: '', licence: 'CC0-1.0',
    created_at: 0, map: JSON.stringify({ format_version: 18, plugins: [map] }),
  });
}

function fresh() {
  closeDb();
  rmSync(DATA_DIR, { recursive: true, force: true });
  migrate();
  const db = getDb();
  const acct = Number(db.prepare('INSERT INTO accounts (display_name, created_at) VALUES (?,?)')
    .run('a', 0).lastInsertRowid);
  return { db, acct };
}

test('a map with a key files under that key, and the key sticks to the plug-in', () => {
  const { db, acct } = fresh();
  const a = ingestMap(envelope({ key: 'VST3:FFPROC2' }), { accountId: acct });
  const row = db.prepare('SELECT plugin_key FROM plugins WHERE id = ?').get(a.pluginId);
  assert.equal(row.plugin_key, 'VST3:FFPROC2');
  // Same plug-in under another spelling: the key wins over the name.
  const b = ingestMap(envelope({ match: 'FabFilter Pro-C 2 renamed', originalName: '',
                                 key: 'VST3:FFPROC2', p7: 8 }), { accountId: acct });
  assert.equal(b.pluginId, a.pluginId);
});

test('same name, different key = different plug-in (VST3 vs AU)', () => {
  const { db, acct } = fresh();
  const v = ingestMap(envelope({ key: 'VST3:FFPROC2' }), { accountId: acct });
  const au = ingestMap(envelope({ originalName: 'AU: Pro-C 2 (FabFilter)',
                                  key: 'AU:1 2 3', p7: 8 }), { accountId: acct });
  assert.notEqual(au.pluginId, v.pluginId);
  assert.equal(db.prepare('SELECT COUNT(*) c FROM plugins').get().c, 2);
});

test('an older map without a key resolves by name, and a later keyed map claims that row', () => {
  const { db, acct } = fresh();
  const old = ingestMap(envelope(), { accountId: acct });
  assert.equal(db.prepare('SELECT plugin_key FROM plugins WHERE id = ?').get(old.pluginId).plugin_key, null);
  const keyed = ingestMap(envelope({ key: 'VST3:FFPROC2', p7: 8 }), { accountId: acct });
  assert.equal(keyed.pluginId, old.pluginId);
  assert.equal(db.prepare('SELECT plugin_key FROM plugins WHERE id = ?').get(old.pluginId).plugin_key,
               'VST3:FFPROC2');
});

test('migrate() adds the column to a database from before keys', () => {
  closeDb();
  rmSync(DATA_DIR, { recursive: true, force: true });
  // The plugins table exactly as it was before keys, then the migration.
  getDb().exec(`CREATE TABLE plugins (
    id INTEGER PRIMARY KEY, slug TEXT NOT NULL UNIQUE, name TEXT NOT NULL,
    norm TEXT NOT NULL UNIQUE, vendor_id INTEGER, fx_type TEXT,
    created_at INTEGER NOT NULL);`);
  migrate();
  const db = getDb();
  const cols = db.prepare('PRAGMA table_info(plugins)').all().map((c) => c.name);
  assert.ok(cols.includes('plugin_key'));
  assert.ok(db.prepare("SELECT 1 FROM sqlite_master WHERE name = 'idx_plugins_key'").get());
});
