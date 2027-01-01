// The Christmas 2026 items (assets/christmas/christmas-2026.gbitems, made by
// tools/make_christmas_2026.py): six mesh accessories with their own textures, and six gift
// boxes that are on sale until Christmas Day, then open and give their owners the accessory.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { makeServer } from './helpers.mjs';

const file = JSON.parse(readFileSync(new URL('../../assets/christmas/christmas-2026.gbitems', import.meta.url), 'utf8'));
const CHRISTMAS_DAY = Date.UTC(2026, 11, 25) / 1000;
const boxes = file.items.filter((it) => it.giftItem);
const gifts = file.items.filter((it) => boxes.some((b) => b.giftItem === it.id));
const bundle = file.items.find((it) => it.bundle);
const NEW_YEAR = Date.UTC(2027, 0, 1) / 1000;

test('the file has six accessories and six gift boxes, each one textured mesh', () => {
  assert.equal(gifts.length, 6);
  assert.equal(boxes.length, 6);
  const decals = new Set(file.decals.map((d) => d.id));
  for (const it of file.items.filter((x) => x.accessory)) {
    const parts = it.accessory.node.children;
    assert.equal(it.accessory.format, 'gbaccessory');
    assert.equal(parts.length, 1, it.id + ' is one mesh');
    const p = parts[0];
    assert.equal(p.shape, 'Mesh');
    assert.ok(p.mesh.v.length / 3 > 100, it.id + ' is a real mesh');
    assert.equal(p.mesh.uv.length, p.mesh.f.length, it.id + ' has u,v for every face');
    assert.ok(p.mesh.v.every((x) => Math.abs(x) <= 0.5001), 'points fit the part (-0.5 to 0.5)');
    assert.ok(p.mesh.f.every((f) => f.every((k) => k < p.mesh.v.length / 3)), 'faces use real points');
    assert.ok(decals.has(p.texture.replace(/^gb:/, '')), it.id + "'s texture is in the file");
  }
  for (const b of boxes) {
    assert.ok(gifts.some((g) => g.id === b.giftItem), b.id + ' gives one of the accessories');
    assert.equal(b.offsaleAt, CHRISTMAS_DAY);
  }
});

test('both servers\' catalogs get them: textures as decals, accessories Exclusive, boxes for sale', () => {
  const s = makeServer();
  const bob = s.signUp('bob');
  for (const d of file.decals) {
    const a = s.assets.get(d.id);
    assert.ok(a && a.kind === 'decal' && a.creator === s.staff.id, d.id);
    assert.ok(Buffer.from(s.readFile(a.id)).subarray(0, 2).equals(Buffer.from([0xff, 0xd8])), d.id + ' is a JPG');
  }
  for (const g of gifts) {
    const a = s.assets.get(g.id);
    assert.ok(a.exclusive, g.id + ' is Exclusive');
    assert.equal(s.call(bob, 'buy', { id: g.id }).ok, false, 'can\'t be bought');
  }
  for (const b of boxes) {
    const a = s.assets.get(b.id);
    assert.equal(a.giftItem, b.giftItem);
    assert.equal(a.offsaleAt, CHRISTMAS_DAY);
    assert.equal(a.kind, 'hat');
  }
  // the hat's file is the accessory, and its texture loads from /decal/
  const got = s.call(bob, 'get', { id: 'item-xmas26-santa-hat' });
  assert.ok(got.ok, got.error);
  const acc = JSON.parse(Buffer.from(got.data, 'base64').toString());
  assert.equal(acc.node.children[0].texture, 'gb:decal-xmas26-santa-hat');
});

test('a box bought before Christmas opens into its accessory on Christmas Day', () => {
  const s = makeServer();
  const bob = s.signUp('bob');
  const box = s.assets.get('item-xmas26-gift-ruby');
  box.offsaleAt = Math.floor(Date.now() / 1000) + 3600;   // (pretend it's before Christmas)
  s.add(bob, 1000, 'test');
  assert.ok(s.call(bob, 'buy', { id: box.id }).ok);
  s.openGiftBoxes(true);
  assert.ok(!bob.owned.includes('item-xmas26-santa-hat'), 'not yet');
  box.offsaleAt = Math.floor(Date.now() / 1000) - 1;   // Christmas Day
  s.openGiftBoxes(true);
  assert.ok(bob.owned.includes('item-xmas26-santa-hat'), 'the Santa Hat is theirs');
  const amy = s.signUp('amy');
  s.add(amy, 1000, 'test');
  assert.equal(s.call(amy, 'buy', { id: box.id }).ok, false, 'the box is off sale now');
});

test('restarting keeps what staff changed (price, date)', () => {
  const s = makeServer();
  const box = s.assets.get('item-xmas26-gift-pine');
  box.price = 5; box.offsaleAt = CHRISTMAS_DAY + 3600;
  s.addEventItems(readFileSync(new URL('../../assets/christmas/christmas-2026.gbitems', import.meta.url), 'utf8'));
  assert.equal(box.price, 5);
  assert.equal(box.offsaleAt, CHRISTMAS_DAY + 3600);
});

test('the Santa Claus 2026 bundle: a body, suit, beard and hat, for Bolts until New Year', () => {
  assert.ok(bundle, 'the bundle is in the file');
  assert.equal(bundle.price, 250);
  assert.equal(bundle.offsaleAt, NEW_YEAR);
  assert.ok(bundle.bundle.body.Torso && bundle.bundle.body['Left Leg'], 'it has its own body');
  const s = makeServer();
  const a = s.assets.get(bundle.id);
  assert.equal(a.kind, 'bundle');
  assert.deepEqual(a.meta.items, bundle.bundle.items);
  for (const id of bundle.bundle.items) {
    const part = s.assets.get(id);
    assert.ok(part && part.exclusive, id + ' only comes in the bundle');
  }
  assert.equal(s.assets.get('item-xmas26-santa-suit-shirt').kind, 'shirt');
  assert.equal(s.assets.get('item-xmas26-santa-suit-pants').kind, 'pants');
  const bob = s.signUp('bob');
  s.add(bob, 1000, 'test');
  a.offsaleAt = Math.floor(Date.now() / 1000) + 3600;   // (pretend it's before New Year, whatever today is)
  const r = s.call(bob, 'buy', { id: bundle.id });
  assert.ok(r.ok, r.error);
  for (const id of bundle.bundle.items) assert.ok(bob.owned.includes(id), 'bob got ' + id);
  a.offsaleAt = Math.floor(Date.now() / 1000) - 1;   // New Year
  const amy = s.signUp('amy');
  s.add(amy, 1000, 'test');
  assert.equal(s.call(amy, 'buy', { id: bundle.id }).ok, false, 'off sale after New Year');
});
