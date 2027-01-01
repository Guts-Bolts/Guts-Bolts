// Quiet Restarts: the server only writes rows that change. Cloudflare's free plan allows
// 100,000 rows written a day, and the server starts up again many times a day when nobody's
// on; it used to write every built-in item (about 230 rows) each time.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { DatabaseSync } from 'node:sqlite';
import { GbServerObject } from '../server.js';
import { STAFF, signUp, device } from './helpers.mjs';

// Cloudflare's ctx.storage.sql on node:sqlite, counting the rows each write changes.
function countingStorage() {
  const db = new DatabaseSync(':memory:');
  const storage = { written: 0, transactionSync: (fn) => fn() };
  storage.sql = {
    exec(query, ...bind) {
      if (!bind.length && query.split(';').filter((x) => x.trim()).length > 1) { db.exec(query); return []; }
      const st = db.prepare(query);
      if (/^\s*(select|pragma)/i.test(query)) return st.all(...bind);
      storage.written += Number(st.run(...bind).changes || 0);
      return [];
    },
  };
  return storage;
}
const start = (storage) => { const s = new GbServerObject({ storage }, { OFFICIAL: STAFF }); s.flush(); return s; };

test('starting up again writes nothing when nothing changed', () => {
  const storage = countingStorage();
  const first = start(storage);
  assert.ok(first.assets.size > 200, 'the built-in items are there');
  assert.ok(storage.written > 200, 'the first start saves them');
  start(storage);   // (once more: anything filled in on the way is saved now)
  for (let i = 0; i < 3; i++) {
    storage.written = 0;
    const s = start(storage);
    assert.equal(storage.written, 0, 'start ' + (i + 3) + ' wrote rows');
    assert.equal(s.assets.size, first.assets.size);
  }
});

test('a changed item is still saved, and a deleted one still goes', () => {
  const storage = countingStorage();
  let s = start(storage);
  const id = 'item-ny27-party-hat';
  const a = s.assets.get(id);
  assert.ok(a, 'the New Year party hat is a built-in item');
  a.sales += 3;
  s.saveAsset(a);
  storage.written = 0;
  s.flush();
  assert.ok(storage.written >= 1, 'the change was written');
  s = start(storage);
  assert.equal(s.assets.get(id).sales, a.sales, 'and is there after a restart');
  // Saving it again without a change writes nothing.
  storage.written = 0;
  s.saveAsset(s.assets.get(id));
  s.flush();
  assert.equal(storage.written, 0);
  // A deleted asset goes from the database.
  const game = { id: '9001', kind: 'game', name: 'Gone Soon', creator: STAFF, price: 0, created: 1, sales: 0, plays: 0, meta: {}, access: 'public' };
  s.assets.set(game.id, game); s.saveAsset(game); s.flush();
  assert.ok(start(storage).assets.get('9001'));
  s.assets.delete('9001'); s.dirty.assets.add('9001'); s.flush();
  assert.equal(start(storage).assets.get('9001'), undefined);
});

test('when someone was last seen is saved at most once a minute', () => {
  const storage = countingStorage();
  const s = start(storage);
  s.staff = signUp(s, 'Guts', STAFF);
  const d = device(s, 7);
  const me = signUp(s, 'Wren', d.account);
  me.lastSeen = 0; s.saveUser(me); s.flush();
  const userRow = () => JSON.parse([...storage.sql.exec('SELECT data FROM users WHERE id = ?', d.account)][0].data);
  d.call('ping');
  const saved = userRow().lastSeen;
  assert.ok(saved > 0, 'the first request saves it');
  me.lastSeen = saved - 30; s.saveUser(me); s.flush();   // (as if they were seen 30 seconds ago)
  d.call('ping');
  assert.equal(userRow().lastSeen, saved - 30, 'not saved again within a minute');
  assert.ok(s.users.get(d.account).lastSeen >= saved, 'but online still counts from the newest request');
  assert.ok(s.isOnline(s.users.get(d.account)));
  me.lastSeen = saved - 61; s.saveUser(me); s.flush();
  d.call('ping');
  assert.ok(userRow().lastSeen >= saved, 'saved again after a minute');
});

test('Quiet Restarts update and roadmap entry', async () => {
  const update = (await import('../updates/quiet-restarts.js')).default;
  assert.equal(update.id, 'quiet-restarts');
  assert.ok(update.items.length >= 2);
  const road = (await import('../roadmap/quiet-restarts.js')).default;
  assert.equal(road.status, 'done');
});
