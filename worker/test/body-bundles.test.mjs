// The body bundles (assets/bundles/body-bundles.gbitems, made by tools/make_body_bundles.py):
// new body shapes that any shirt and pants fit on. Both servers put them in the catalog.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { makeServer } from './helpers.mjs';

const file = JSON.parse(readFileSync(new URL('../../assets/bundles/body-bundles.gbitems', import.meta.url), 'utf8'));
const PARTS = ['Torso', 'Left Arm', 'Right Arm', 'Left Leg', 'Right Leg'];
const look = (wearing) => ({ head: [1, 2, 3], torso: [1, 2, 3], leftArm: [1, 2, 3], rightArm: [1, 2, 3], leftLeg: [1, 2, 3], rightLeg: [1, 2, 3], wearing });

test('eight body bundles, each a whole body with a clothing UV map on every face', () => {
  assert.equal(file.format, 'gbitems');
  assert.equal(file.items.length, 8);
  const ids = new Set();
  for (const it of file.items) {
    assert.equal(it.kind, 'bundle');
    assert.ok(it.id.startsWith('item-body-'), it.id);
    assert.ok(!ids.has(it.id), 'ids are different'); ids.add(it.id);
    assert.ok(it.price >= 100 && it.price <= 300, it.id + ' has a sensible price');
    assert.ok(!it.offsaleAt && !it.exclusive, 'on sale for good');
    for (const name of PARTS) {
      const p = it.bundle.body[name];
      assert.ok(p, it.id + ' changes the ' + name);
      const corners = p.v.length / 3;
      assert.ok(corners > 200 && corners < 20000, it.id + ' ' + name + ' is a real (not too big) mesh');
      assert.ok(p.v.every((x) => Math.abs(x) <= 0.5001), 'points fit the part');
      assert.equal(p.uv.length, p.f.length, 'u,v for every face');
      p.f.forEach((f, i) => assert.equal(p.uv[i].length, f.length * 2));
      assert.ok(p.uv.every((u) => u.every((x) => x >= 0 && x <= 1)), 'on the template');
      assert.ok(p.f.every((f) => f.every((k) => k < corners)), 'faces use real points');
    }
    assert.ok(!it.bundle.body.Head, 'the head stays (so faces and hats fit)');
  }
});

test('the catalog has them, and buying one lets you wear it, or just one part of it', () => {
  const s = makeServer();
  const bob = s.signUp('bob');
  s.add(bob, 1000, 'test');
  for (const it of file.items) {
    const a = s.assets.get(it.id);
    assert.ok(a, it.id + ' is in the catalog');
    assert.equal(a.kind, 'bundle');
    assert.equal(a.creator, s.staff.id);
    assert.equal(a.price, it.price);
    assert.ok(a.meta.body, it.id + ' has a body');
    const saved = JSON.parse(Buffer.from(s.readFile(a.id)).toString());
    assert.equal(saved.format, 'gbbundle');
    assert.deepEqual(Object.keys(saved.body).sort(), [...PARTS].sort());
  }
  const dog = 'item-body-sea-dog';
  const r = s.call(bob, 'buy', { id: dog });
  assert.ok(r.ok, r.error);
  assert.ok(bob.owned.includes(dog));
  assert.ok(s.call(bob, 'avatar.set', { avatar: look([dog + '-leftleg']) }).ok);
  assert.deepEqual(bob.avatar.wearing, [dog + '-leftleg'], 'the peg leg on its own');
});

test('restarting keeps a price staff changed', () => {
  const s = makeServer();
  const a = s.assets.get('item-body-noodle');
  a.price = 7;
  s.addEventItems(readFileSync(new URL('../../assets/bundles/body-bundles.gbitems', import.meta.url), 'utf8'));
  assert.equal(a.price, 7);
});
