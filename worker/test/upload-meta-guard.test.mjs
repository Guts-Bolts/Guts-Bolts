// Uploads can't bring their own server-only extra information (SERVER_META in worker/server.js):
// gift boxes, Boltworks Club items, email awards, Limiteds, featuring, ratings, groups... Only
// the server and staff set those, through their own requests. src/server/Server.cpp has the same
// list (kServerMeta); the last test checks the two lists match.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { makeServer } from './helpers.mjs';
import { SERVER_META } from '../server.js';

const png = Buffer.from([0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0, 0, 0, 0]).toString('base64');
const model = Buffer.from('{"nodes":[]}').toString('base64');

test('an upload drops server-only extra information', () => {
  const s = makeServer();
  const bob = s.signUp('bob');
  const meta = { ext: 'png' };
  for (const k of SERVER_META) meta[k] = k === 'offsaleAt' ? 1 : k === 'giftItem' ? '1' : true;
  meta.clubGift = 'bwc';
  meta.award = 'email';
  meta.limitedType = 'limited';
  const r = s.call(bob, 'upload', { kind: 'decal', name: 'Sign', data: png, meta });
  assert.ok(r.ok, r.error);
  const saved = s.assets.get(r.asset.id);
  for (const k of SERVER_META) assert.ok(!(k in (saved.meta || {})), k + ' was kept');
  assert.equal(saved.meta.ext, 'png', 'ordinary extra information is still kept');
  assert.ok(!r.asset.clubGift, 'not shown as a Boltworks Club item');
});

test('a model upload pretending to be a gift box gives nothing away', () => {
  const s = makeServer();
  const bob = s.signUp('bob');
  const prize = s.call(s.staff, 'upload', { kind: 'model', name: 'Prize', data: model });
  assert.ok(prize.ok, prize.error);
  const r = s.call(bob, 'upload', { kind: 'model', name: 'Box', data: model, meta: { giftItem: prize.asset.id, offsaleAt: 1 } });
  assert.ok(r.ok, r.error);
  s.openGiftBoxes(true);
  s.flush();
  assert.ok(!s.user(bob.id).owned.includes(prize.asset.id), 'bob did not get the prize');
});

test('the website server and the C++ server strip the same keys', () => {
  const cpp = readFileSync(new URL('../../src/server/Server.cpp', import.meta.url), 'utf8');
  const m = cpp.match(/kServerMeta\[\]\s*=\s*\{([^}]*)\}/);
  assert.ok(m, 'kServerMeta is in Server.cpp');
  const keys = [...m[1].matchAll(/"([^"]+)"/g)].map((x) => x[1]);
  assert.deepEqual([...keys].sort(), [...SERVER_META].sort());
});
