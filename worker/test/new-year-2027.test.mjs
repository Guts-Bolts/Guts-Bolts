// The New Year 2027 set (assets/new-year/new-year-2027.gbitems, made by tools/make_new_year_2027.py):
// mesh hats and accessories, each one real mesh with its own painted texture, and clothes painted on
// the shirt and pants template. Both servers put them in the catalog (tests/ServerNewYear2027Tests.cpp
// checks the C++ one), free.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { makeServer } from './helpers.mjs';

const text = readFileSync(new URL('../../assets/new-year/new-year-2027.gbitems', import.meta.url), 'utf8');
const file = JSON.parse(text);
const look = (wearing) => ({ head: [1, 2, 3], torso: [1, 2, 3], leftArm: [1, 2, 3], rightArm: [1, 2, 3], leftLeg: [1, 2, 3], rightLeg: [1, 2, 3], wearing });
// Where each kind goes (studs from the feet; the head's top is at about 2.65, the neck at 2.0).
const SPOT = {
  hat: (lo, hi) => lo[1] > 2.1 && hi[1] < 3.4,
  faceacc: (lo, hi) => lo[1] > 1.7 && hi[1] < 2.7 && hi[2] > 0.36,
  neck: (lo, hi) => lo[1] > 1.2 && hi[1] < 2.3,
  shoulder: (lo, hi) => lo[1] > 1.8 && hi[1] < 2.8 && Math.abs((lo[0] + hi[0]) / 2) > 0.5,
  waist: (lo, hi) => lo[1] > 0.0 && hi[1] < 3.6 && lo[2] < -0.25,   // (the balloons float up behind the head)
};
const accessories = file.items.filter((it) => it.accessory);
const clothes = file.items.filter((it) => it.kind === 'shirt' || it.kind === 'pants');
const pngSize = (b) => [b.readUInt32BE(16), b.readUInt32BE(20)];

test('New Year hats and accessories: real meshes, each with its own texture, where they go', () => {
  assert.equal(file.format, 'gbitems');
  assert.ok(accessories.length >= 8, accessories.length + ' accessories');
  const decals = new Map(file.decals.map((d) => [d.id, d]));
  const ids = new Set();
  const kinds = {};
  for (const it of file.items) {
    assert.ok(it.id.startsWith('item-ny27-'), it.id);
    assert.ok(!ids.has(it.id), 'ids are different'); ids.add(it.id);
    assert.equal(it.price, 0, it.id + ' is free (staff can price it on its page)');
    assert.ok(it.name.length >= 3 && it.name.length <= 50 && it.description.length > 20, it.id + ' has a name and a description');
    assert.doesNotMatch(it.name + ' ' + it.description, /roblox|marketplace/i, 'our own names');
    kinds[it.kind] = (kinds[it.kind] || 0) + 1;
  }
  for (const it of accessories) {
    assert.ok(Object.keys(SPOT).includes(it.kind), it.id + ' is a kind the avatar editor knows');
    const acc = it.accessory;
    assert.equal(acc.format, 'gbaccessory');
    assert.equal(acc.kind, it.kind);
    const part = acc.node.children[0];
    assert.equal(part.shape, 'Mesh');
    const corners = part.mesh.v.length / 3;
    assert.ok(corners >= 100 && corners < 20000, it.id + ' is a real (not too big) mesh: ' + corners);
    assert.ok(part.mesh.v.every((x) => Math.abs(x) <= 0.5001), 'points fit the part');
    assert.equal(part.mesh.uv.length, part.mesh.f.length, 'u,v for every face');
    assert.ok(part.mesh.f.every((f) => f.every((k) => k < corners)), 'faces use real points');
    const decal = decals.get(part.texture.replace(/^gb:/, ''));
    assert.ok(decal && decal.data.length > 1000, it.id + ' has its own texture');
    assert.equal(Buffer.from(decal.data, 'base64')[0], 0xff, 'a JPEG picture');
    const lo = [0, 1, 2].map((k) => part.pos[k] - part.size[k] / 2), hi = [0, 1, 2].map((k) => part.pos[k] + part.size[k] / 2);
    assert.ok(SPOT[it.kind](lo, hi), it.id + ' sits where a ' + it.kind + ' goes: ' + lo.map((x) => x.toFixed(2)) + ' to ' + hi.map((x) => x.toFixed(2)));
  }
  assert.ok(kinds.hat >= 3, 'hats');
  assert.ok(kinds.shirt >= 2 && kinds.pants >= 1, 'and clothes');
});

test('the clothes are pictures on the shirt and pants template', () => {
  for (const it of clothes) {
    const png = Buffer.from(it.image, 'base64');
    assert.equal(png.toString('latin1', 1, 4), 'PNG', it.id + ' is a PNG');
    assert.deepEqual(pngSize(png), [585, 559], it.id + ' is the template size');
    assert.ok(png.length < (1 << 20), it.id + ' fits the clothing size limit');
  }
});

test('none of them repeat an item already in the catalog files', () => {
  const others = ['../../assets/christmas/christmas-2026.gbitems', '../../assets/bundles/body-bundles.gbitems', '../../assets/wardrobe/wardrobe-items.gbitems'];
  const names = new Set();
  for (const f of others) for (const it of JSON.parse(readFileSync(new URL(f, import.meta.url), 'utf8')).items) names.add(it.name.toLowerCase());
  for (const it of file.items) assert.ok(!names.has(it.name.toLowerCase()), it.name + ' is new');
});

test('the catalog has them, free; you can get them and wear a whole New Year outfit', () => {
  const s = makeServer();
  const bob = s.signUp('bob');
  for (const it of file.items) {
    const a = s.assets.get(it.id);
    assert.ok(a, it.id + ' is in the catalog');
    assert.equal(a.kind, it.kind);
    assert.equal(a.creator, s.staff.id);
    assert.equal(a.price, 0);
    const saved = Buffer.from(s.readFile(a.id));
    if (it.accessory) {
      assert.ok(a.meta.model, it.id + ' is a model accessory');
      assert.equal(JSON.parse(saved.toString()).node.children[0].mesh.v.length, it.accessory.node.children[0].mesh.v.length, it.id + ' keeps its whole mesh');
    } else {
      assert.ok(a.meta.image, it.id + ' is a clothing picture');
      assert.equal(saved.length, Buffer.from(it.image, 'base64').length);
    }
  }
  const pick = (kind) => file.items.find((it) => it.kind === kind).id;
  const outfit = [pick('hat'), pick('faceacc'), pick('shirt'), pick('pants')];
  for (const id of outfit) {
    const r = s.call(bob, 'buy', { id });
    assert.ok(r.ok, r.error);
    assert.ok(bob.owned.includes(id));
  }
  const r = s.call(bob, 'avatar.set', { avatar: look(outfit) });
  assert.ok(r.ok, r.error);
  for (const id of outfit) assert.ok(bob.avatar.wearing.includes(id) || Object.values(bob.avatar).includes(id), id + ' is worn');
});

test('restarting keeps a price staff set', () => {
  const s = makeServer();
  const a = s.assets.get(file.items[0].id);
  a.price = 25;
  s.addEventItems(text);
  assert.equal(a.price, 25);
});

test('the update log and the roadmap say what was added', () => {
  const update = readFileSync(new URL('../updates/midnight-sparkle.js', import.meta.url), 'utf8');
  assert.match(update, /Midnight Sparkle/);
  const road = readFileSync(new URL('../roadmap/new-year-2027-items.js', import.meta.url), 'utf8');
  assert.match(road, /status: 'done'/);
});

test("the Countdown Top Hat: Script's own top hat model, fitted to the head, with a 2027 band", () => {
  const it = file.items.find((x) => x.id === 'item-ny27-countdown-top-hat');
  assert.ok(it, 'it is in the set');
  assert.equal(it.kind, 'hat');
  assert.equal(it.price, 0);
  const part = it.accessory.node.children[0];
  // The model's 290 corners, kept as they are (only moved and sized).
  assert.equal(part.mesh.v.length / 3, 290);
  assert.equal(part.mesh.f.length, 400);
  // Sized to the head (a cylinder 0.72 across, its top at 2.65): the brim about 1.1 across, and
  // seated down over the top of the head, above the eyes (2.38), not floating above it.
  assert.ok(part.size[0] > 0.95 && part.size[0] < 1.2 && part.size[2] > 0.9 && part.size[2] < 1.2, 'size ' + part.size);
  const bottom = part.pos[1] - part.size[1] / 2, top = part.pos[1] + part.size[1] / 2;
  assert.ok(bottom > 2.42 && bottom < 2.6, 'the brim sits down over the head: ' + bottom.toFixed(2));
  assert.ok(top < 3.1, 'not too tall: ' + top.toFixed(2));
  const source = readFileSync(new URL('../../assets/new-year/countdown-top-hat.obj', import.meta.url), 'utf8');
  assert.doesNotMatch(source, /roblox/i, 'our own file, no other company named in it');
});
