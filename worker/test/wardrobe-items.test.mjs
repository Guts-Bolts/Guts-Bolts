// The wardrobe (assets/wardrobe/wardrobe-items.gbitems, made by tools/make_wardrobe_items.py):
// mesh hairstyles, hats and accessories, each one real mesh with its own painted texture. Both
// servers put them in the catalog (tests/ServerWardrobeTests.cpp checks the C++ one), free.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { makeServer } from './helpers.mjs';

const text = readFileSync(new URL('../../assets/wardrobe/wardrobe-items.gbitems', import.meta.url), 'utf8');
const file = JSON.parse(text);
const look = (wearing) => ({ head: [1, 2, 3], torso: [1, 2, 3], leftArm: [1, 2, 3], rightArm: [1, 2, 3], leftLeg: [1, 2, 3], rightLeg: [1, 2, 3], wearing });
// Where each kind goes (studs from the feet; the head's top is at about 2.65, the neck at 2.0).
const SPOT = {
  hair: (lo, hi) => lo[1] > 1.2 && hi[1] < 3.0 && hi[1] > 2.65,
  hat: (lo, hi) => lo[1] > 2.1 && hi[1] < 3.3,
  faceacc: (lo, hi) => lo[1] > 1.7 && hi[1] < 2.7 && hi[2] > 0.36,
  neck: (lo, hi) => lo[1] > 1.2 && hi[1] < 2.3,
  shoulder: (lo, hi) => lo[1] > 1.8 && hi[1] < 2.8 && Math.abs((lo[0] + hi[0]) / 2) > 0.5,
  waist: (lo, hi) => lo[1] > 0.0 && hi[1] < 2.7 && lo[2] < -0.25,
};

test('a wardrobe of at least 20 mesh hairstyles, hats and accessories, each with its own texture', () => {
  assert.equal(file.format, 'gbitems');
  assert.ok(file.items.length >= 20, file.items.length + ' items');
  const kinds = {};
  const decals = new Map(file.decals.map((d) => [d.id, d]));
  const ids = new Set();
  for (const it of file.items) {
    assert.ok(it.id.startsWith('item-wardrobe-'), it.id);
    assert.ok(!ids.has(it.id), 'ids are different'); ids.add(it.id);
    assert.ok(Object.keys(SPOT).includes(it.kind), it.id + ' is a kind the avatar editor knows');
    kinds[it.kind] = (kinds[it.kind] || 0) + 1;
    assert.equal(it.price, 0, it.id + ' is free (staff can price it on its page)');
    assert.ok(it.name.length >= 3 && it.name.length <= 50 && it.description.length > 20, it.id + ' has a name and a description');
    assert.doesNotMatch(it.name + ' ' + it.description, /roblox|marketplace/i, 'our own names');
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
    // It sits where its kind goes on the character.
    const lo = [0, 1, 2].map((k) => part.pos[k] - part.size[k] / 2), hi = [0, 1, 2].map((k) => part.pos[k] + part.size[k] / 2);
    assert.ok(SPOT[it.kind](lo, hi), it.id + ' sits where a ' + it.kind + ' goes: ' + lo.map((x) => x.toFixed(2)) + ' to ' + hi.map((x) => x.toFixed(2)));
  }
  assert.ok(kinds.hair >= 5 && kinds.hat >= 5, 'plenty of hair and hats');
  assert.ok((kinds.faceacc || 0) + (kinds.neck || 0) + (kinds.shoulder || 0) + (kinds.waist || 0) >= 7, 'and accessories');
});

test('none of them repeat an item already in the catalog files', () => {
  const others = ['../../assets/christmas/christmas-2026.gbitems', '../../assets/bundles/body-bundles.gbitems'];
  const names = new Set();
  for (const f of others) for (const it of JSON.parse(readFileSync(new URL(f, import.meta.url), 'utf8')).items) names.add(it.name.toLowerCase());
  for (const it of file.items) assert.ok(!names.has(it.name.toLowerCase()), it.name + ' is new');
});

test('the catalog has them, free; getting one lets you wear it', () => {
  const s = makeServer();
  const bob = s.signUp('bob');
  for (const it of file.items) {
    const a = s.assets.get(it.id);
    assert.ok(a, it.id + ' is in the catalog');
    assert.equal(a.kind, it.kind);
    assert.equal(a.creator, s.staff.id);
    assert.equal(a.price, 0);
    assert.ok(a.meta.model, it.id + ' is a model accessory');
    const saved = JSON.parse(Buffer.from(s.readFile(a.id)).toString());
    assert.equal(saved.format, 'gbaccessory');
    assert.equal(saved.node.children[0].mesh.v.length, it.accessory.node.children[0].mesh.v.length, it.id + ' keeps its whole mesh');
  }
  const hair = file.items.find((it) => it.kind === 'hair').id, hat = file.items.find((it) => it.kind === 'hat').id;
  for (const id of [hair, hat]) {
    const r = s.call(bob, 'buy', { id });
    assert.ok(r.ok, r.error);
    assert.ok(bob.owned.includes(id));
  }
  const r = s.call(bob, 'avatar.set', { avatar: look([hair, hat]) });
  assert.ok(r.ok, r.error);
  assert.deepEqual([...bob.avatar.wearing].sort(), [hair, hat].sort(), 'wearing the hair and the hat together');
});

test('restarting keeps a price staff set', () => {
  const s = makeServer();
  const a = s.assets.get(file.items[0].id);
  a.price = 25;
  s.addEventItems(text);
  assert.equal(a.price, 25);
});

test('the update log and the roadmap say what was added', () => {
  const update = readFileSync(new URL('../updates/closet-raid.js', import.meta.url), 'utf8');
  assert.match(update, /Closet Raid/);
  const road = readFileSync(new URL('../roadmap/wardrobe-items.js', import.meta.url), 'utf8');
  assert.match(road, /status: 'done'/);
});

// Hair is a round cap plus lots of separate clumps (locks) that taper to points, not one smooth
// shell over the head (that read as a box). Count each hair's separate pieces of mesh.
test('the hairstyles (but the buzz cut) are built from lots of separate clumps', () => {
  const pieces = (mesh) => {
    const n = mesh.v.length / 3, up = Array.from({ length: n }, (_, i) => i);
    const find = (i) => { while (up[i] !== i) i = up[i] = up[up[i]]; return i; };
    for (const f of mesh.f) for (let k = 1; k < f.length; ++k) up[find(f[k])] = find(f[0]);
    return new Set(Array.from({ length: n }, (_, i) => find(i))).size;
  };
  const hairs = file.items.filter((it) => it.kind === 'hair');
  assert.ok(hairs.length >= 10, 'at least 10 hairstyles: ' + hairs.length);
  for (const it of hairs) {
    if (it.id === 'item-wardrobe-buzz-cut') continue;
    const count = pieces(it.accessory.node.children[0].mesh);
    assert.ok(count >= 25, it.id + ' has ' + count + ' pieces');
  }
  // The same items as before keep their ids (so whoever has one keeps it).
  for (const id of ['buzz-cut', 'pixie-cut', 'low-ponytail', 'long-locs', 'curtain-bangs', 'back-braid', 'slicked-back'])
    assert.ok(hairs.some((it) => it.id === 'item-wardrobe-' + id), id + ' is still there');
});
