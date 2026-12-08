// Settings > Notifications: switch off kinds of bell notes (worker/notify-prefs.js).
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { makeServer } from './helpers.mjs';
import { NOTIFY_GROUPS, ALWAYS_ON, MUTABLE_KINDS } from '../notify-prefs.js';

test('the settings list every kind once, in groups, and nothing is muted at first', () => {
  const s = makeServer();
  const ann = s.signUp('ann');
  const r = s.call(ann, 'notes.prefs', {});
  assert.ok(r.ok, r.error);
  assert.deepEqual(r.muted, []);
  assert.equal(r.groups.length, NOTIFY_GROUPS.length);
  const kinds = r.groups.flatMap((g) => g.kinds.map((k) => k.kind));
  assert.equal(new Set(kinds).size, kinds.length, 'no kind twice');
  for (const [k] of ALWAYS_ON) assert.ok(!MUTABLE_KINDS.has(k), k + ' is always on');
  assert.ok(r.always.length >= 5);
  assert.ok(kinds.includes('gameupdate'), 'game update notes can be muted too');
});

test('a muted kind never reaches the bell; others still do', () => {
  const s = makeServer();
  const ann = s.signUp('ann'), bob = s.signUp('bob');
  const r = s.call(ann, 'notes.mute', { kind: 'follow', muted: true });
  assert.ok(r.ok, r.error);
  assert.deepEqual(r.muted, ['follow']);
  assert.ok(s.call(bob, 'follow.add', { user: String(ann.userId) }).ok);
  assert.ok(!(ann.notes || []).some((n) => n.kind === 'follow'), 'no follow note');
  s.notify(ann, 'friendRequest', 'bob sent you a friend request.', bob.id);
  assert.ok(ann.notes.some((n) => n.kind === 'friendRequest'), 'other kinds still arrive');
  // and turning it back on works
  assert.deepEqual(s.call(ann, 'notes.mute', { kind: 'follow', muted: false }).muted, []);
  s.notify(ann, 'follow', 'bob follows you now.', bob.id);
  assert.ok(ann.notes.some((n) => n.kind === 'follow'));
});

test('safety, money and support notes can\'t be muted', () => {
  const s = makeServer();
  const ann = s.signUp('ann');
  assert.match(s.call(ann, 'notes.mute', { kind: 'security', muted: true }).error, /can't be switched off/);
  const r = s.call(ann, 'notes.mute', { muted: ['security', 'sale', 'nonsense', 'sale'] });
  assert.ok(r.ok, r.error);
  assert.deepEqual(r.muted, ['sale'], 'only real, mutable kinds are kept, once');
  ann.notifyMuted.push('security');   // even if it got in somehow
  s.notify(ann, 'security', 'You made a recovery key.');
  assert.ok(ann.notes.some((n) => n.kind === 'security'));
});

test('guests can\'t set notification settings', () => {
  const s = makeServer();
  const guest = s.user('c'.repeat(64));   // never signed up: user number 0
  assert.equal(s.call(guest, 'notes.prefs', {}).ok, false);
});

test('every kind of bell note the server sends is on the settings page (or always on)', async () => {
  const { readdirSync, readFileSync } = await import('node:fs');
  const dir = new URL('../', import.meta.url);
  const always = new Set(ALWAYS_ON.map(([k]) => k));
  const missing = new Set();
  for (const f of readdirSync(dir).filter((n) => n.endsWith('.js'))) {
    const src = readFileSync(new URL(f, dir), 'utf8');
    for (const m of src.matchAll(/\bnotify\([^,()]+(?:\([^()]*\))?[^,()]*, '([a-zA-Z]+)'/g)) {
      if (!MUTABLE_KINDS.has(m[1]) && !always.has(m[1])) missing.add(f + ': ' + m[1]);
    }
  }
  assert.deepEqual([...missing], [], 'add new kinds to NOTIFY_GROUPS or ALWAYS_ON in worker/notify-prefs.js');
});
