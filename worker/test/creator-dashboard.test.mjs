// Creator dashboard (0.8.4, worker/creator-dashboard.js): page views and favourites over time
// on Create > Stats, counted once a day per person, never for the creator.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { makeServer } from './helpers.mjs';

const read = (p) => readFileSync(new URL('../../' + p, import.meta.url), 'utf8');
const today = (stats, f) => stats[f][stats[f].length - 1];

test('page views count once a day per person, and never for the creator', () => {
  const s = makeServer();
  const ann = s.signUp('ann'), bob = s.signUp('bob'), cat = s.signUp('cat');
  const g = s.addGame(ann, 'Lava Run');
  assert.equal(s.call(bob, 'asset.view', { id: g.id }).counted, true);
  assert.equal(s.call(bob, 'asset.view', { id: g.id }).counted, false, 'the same person again today');
  assert.equal(s.call(cat, 'asset.view', { id: 'gb:' + g.id }).counted, true);
  assert.equal(s.call(ann, 'asset.view', { id: g.id }).counted, false, 'your own visits don\'t count');
  // Guests count too.
  const guest = s.user('d'.repeat(64));
  assert.equal(s.call(guest, 'asset.view', { id: g.id }).counted, true);
  assert.ok(!s.call(bob, 'asset.view', { id: 'nope' }).ok);
  const mine = s.call(ann, 'creator.stats').items.find((x) => x.id === g.id);
  assert.equal(mine.views30.length, 30);
  assert.equal(today(mine, 'views30'), 3);
  assert.equal(mine.views60, 3);
});

test('a private game\'s page can\'t be counted by others', () => {
  const s = makeServer();
  const ann = s.signUp('ann'), bob = s.signUp('bob');
  const g = s.addGame(ann, 'Secret', { access: 'private' });
  assert.ok(!s.call(bob, 'asset.view', { id: g.id }).ok);
});

test('favourites are counted on the day they happen, and taking one off counts too', () => {
  const s = makeServer();
  const ann = s.signUp('ann'), bob = s.signUp('bob'), cat = s.signUp('cat');
  const g = s.addGame(ann, 'Lava Run');
  assert.ok(s.call(bob, 'game.favorite', { id: g.id, on: true }).ok);
  assert.ok(s.call(cat, 'game.favorite', { id: g.id, on: true }).ok);
  assert.ok(s.call(cat, 'game.favorite', { id: g.id, on: false }).ok);
  assert.ok(s.call(cat, 'game.favorite', { id: g.id, on: false }).ok, 'twice off changes nothing');
  const mine = s.call(ann, 'creator.stats').items.find((x) => x.id === g.id);
  assert.equal(today(mine, 'favs30'), 2);
  assert.equal(today(mine, 'unfavs30'), 1);
  assert.equal(mine.favorites, 1);
});

test('the Stats page shows the dashboard, and pages ask to count their view', () => {
  const app = read('website/app/app.js');
  assert.match(app, /Views and favorites over time/);
  assert.match(app, /const countView = \(id\) =>/);
  assert.ok((app.match(/countView\((g|a)\.id\);/g) || []).length >= 3, 'game, item and Library pages');
  // The home server has the same.
  assert.match(read('src/server/ServerDashboard.cpp'), /json GbServer::assetViewOp\(/);
  assert.match(read('src/server/ServerSocial.cpp'), /tally\(&a, "favs"\)/);
  assert.match(read('src/server/ServerItems.cpp'), /tally\(&a, "unfavs"\)/);
  assert.match(read('CMakeLists.txt'), /src\/server\/ServerDashboard\.cpp/);
});
