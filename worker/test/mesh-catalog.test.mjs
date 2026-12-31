// The mesh catalog items (assets/catalog/mesh-catalog.gbitems, made by tools/make_mesh_catalog.py):
// hairs, hats, face and body accessories, and gear, each one real mesh with its own texture.
// Both servers sell them (src/server: tests/ServerMeshCatalogTests.cpp).
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { makeServer } from './helpers.mjs';

const text = readFileSync(new URL('../../assets/catalog/mesh-catalog.gbitems', import.meta.url), 'utf8');
const file = JSON.parse(text);
const ACCESSORIES = ['hat', 'hair', 'faceacc', 'neck', 'shoulder', 'waist'];
const meshOf = (it) => (it.kind === 'gear' ? it.gear.nodes[0].children.find((c) => c.name === 'Handle') : it.accessory.node.children[0]);

test('lots of hairs, hats, accessories and gear, each a real textured mesh', () => {
  assert.equal(file.format, 'gbitems');
  const count = (k) => file.items.filter((it) => it.kind === k).length;
  assert.ok(count('hair') >= 16, 'at least 16 hairs');
  assert.ok(count('hat') >= 15, 'at least 15 hats');
  assert.ok(count('gear') >= 12, 'at least 12 gear');
  assert.ok(['faceacc', 'neck', 'shoulder', 'waist'].every((k) => count(k) >= 1), 'an accessory for every body spot');
  const ids = new Set();
  const decals = new Set(file.decals.map((d) => d.id));
  for (const it of file.items) {
    assert.ok(it.id.startsWith('item-mesh-'), it.id);
    assert.ok(!ids.has(it.id), 'ids are different'); ids.add(it.id);
    assert.ok(it.price > 0 && it.price <= 150, it.id + ' has a sensible price');
    assert.ok(!it.offsaleAt && !it.exclusive, 'on sale for good');
    assert.ok(ACCESSORIES.includes(it.kind) || it.kind === 'gear', it.id + ' is wearable or holdable');
    const part = meshOf(it);
    assert.equal(part.shape, 'Mesh', it.id + ' is a mesh, not blocks');
    const m = part.mesh;
    const corners = m.v.length / 3;
    assert.ok(corners > 150 && corners < 5000, it.id + ' is a real (not too big) mesh: ' + corners);
    assert.ok(m.v.every((x) => Math.abs(x) <= 0.5001), 'points fit the part');
    assert.equal(m.uv.length, m.f.length, 'u,v for every face');
    m.f.forEach((f, i) => assert.equal(m.uv[i].length, f.length * 2));
    assert.ok(m.f.every((f) => f.every((k) => k < corners)), 'faces use real points');
    assert.ok(part.texture.startsWith('gb:decal-mesh-') && decals.has(part.texture.slice(3)), it.id + ' has its own texture');
    if (it.kind === 'gear') {
      const tool = it.gear.nodes[0];
      assert.equal(tool.kind, 'Tool');
      assert.equal(it.gear.nodes.length, 1, 'one Tool, like Studio publishes');
      assert.ok(tool.children.some((c) => c.kind === 'Script' && c.source.includes('tool.')), it.id + ' does something');
      assert.ok(Array.isArray(tool.gripPos) && tool.gripPos.length === 3, it.id + ' says where the hand holds it');
    }
  }
  assert.ok(text.length < 8 << 20, 'the file stays small enough to ship in the worker (about 2 MB once compressed)');
});

test('the catalog sells them; gear can be bought and put in the backpack', () => {
  const s = makeServer();
  const bob = s.signUp('bob');
  s.add(bob, 1000, 'test');
  for (const it of file.items) {
    const a = s.assets.get(it.id);
    assert.ok(a, it.id + ' is in the catalog');
    assert.equal(a.kind, it.kind);
    assert.equal(a.creator, s.staff.id);
    assert.equal(a.price, it.price);
    assert.ok(!s.isOffsale(a), it.id + ' is on sale');
    const saved = JSON.parse(Buffer.from(s.readFile(a.id)).toString());
    assert.equal(saved.format, it.kind === 'gear' ? 'gbmodel' : 'gbaccessory');
  }
  for (const d of file.decals) assert.equal(s.assets.get(d.id).kind, 'decal', d.id + ' (a texture) is there too');
  const blade = 'item-mesh-bolt-blade';
  assert.ok(s.call(bob, 'buy', { id: blade }).ok);
  const r = s.call(bob, 'gear.equip', { id: blade });
  assert.ok(r.ok, r.error);
  assert.deepEqual(bob.gear, [blade]);
  const hair = 'item-mesh-ponytail';
  assert.ok(s.call(bob, 'buy', { id: hair }).ok);
  assert.ok(bob.owned.includes(hair));
});

test('restarting keeps a price staff changed', () => {
  const s = makeServer();
  const a = s.assets.get('item-mesh-afro');
  a.price = 7;
  s.addEventItems(text);
  assert.equal(a.price, 7);
});
