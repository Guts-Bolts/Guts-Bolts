// Animations by ID: Studio publishes an animation and shows its ID; a game script sets
// Animation.AnimationId = "gb:<ID>" and the game fetches it with 'get'. Like private sounds
// and decals, a private animation stays out of the Library but still loads by its ID, so a
// creator's own animations play in their games. (src/online/Protocol.h has the same rule.)
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { makeServer } from './helpers.mjs';

const gbanim = Buffer.from(JSON.stringify({ format: 'gbanim', version: 1, name: 'Wave',
  clip: { loop: false, priority: 'Action', keys: [{ t: 0, poses: {} }, { t: 1, poses: {} }] } })).toString('base64');
const inLibrary = (s, who, id) => s.call(who, 'list', { kind: 'animation', limit: 100 }).assets.some((a) => a.id === id);

test('a published animation gets a number to put in AnimationId', () => {
  const s = makeServer();
  const r = s.call(s.staff, 'upload', { kind: 'animation', name: 'Wave', data: gbanim, access: 'public' });
  assert.ok(r.ok, r.error);
  assert.ok(Number.isInteger(r.asset.num) && r.asset.num > 0, 'it has a number');
  const got = s.call(s.signUp('bob'), 'get', { id: String(r.asset.num) });
  assert.ok(got.ok, 'its number fetches it: ' + got.error);
  assert.equal(JSON.parse(Buffer.from(got.data, 'base64').toString()).format, 'gbanim');
});

test('a private animation stays out of the Library but still plays in games by its ID', () => {
  const s = makeServer();
  const bob = s.signUp('bob');
  const r = s.call(s.staff, 'upload', { kind: 'animation', name: 'Secret Dance', data: gbanim });
  assert.ok(r.ok, r.error);
  assert.equal(r.asset.access, 'private');
  delete s.assets.get(r.asset.id).review;   // (as if staff passed their check)
  assert.ok(!inLibrary(s, bob, r.asset.id), 'not in the Library for others');
  assert.equal(s.call(bob, 'asset.info', { id: r.asset.id }).ok, false, 'its page is hidden from others');
  const got = s.call(bob, 'get', { id: String(r.asset.num) });
  assert.ok(got.ok, 'a game that uses its ID can still play it: ' + got.error);
});

test('a private model still needs its creator (only sounds, decals and animations load by ID)', () => {
  const s = makeServer();
  const bob = s.signUp('bob');
  const m = s.call(s.staff, 'upload', { kind: 'model', name: 'Crate', data: Buffer.from('{"nodes":[]}').toString('base64') });
  assert.ok(m.ok, m.error);
  delete s.assets.get(m.asset.id).review;
  assert.equal(s.call(bob, 'get', { id: m.asset.id }).ok, false);
});
