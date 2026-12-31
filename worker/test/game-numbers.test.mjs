// Games go by their number, like everything else on the site (#/game/1012, /games/1012).
// Older games still have a text ID ("game-820d1da08d") inside: it keeps working everywhere,
// and links with it move to the number. Nothing stored is renamed.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { makeServer } from './helpers.mjs';
import { build } from '../seo.js';

// An older game: a text ID, and the number it was given later (numberAssets).
function oldGame(s, creator) {
  const g = s.addGame(creator, 'Old Timer Obby', { plays: 9 });
  s.assets.delete(g.id);
  g.id = 'game-820d1da08d';
  s.assets.set(g.id, g);
  s.saveAsset(g);
  s.flush();
  return g;
}

test('an older game answers to its number and to its text ID', () => {
  const s = makeServer();
  const ann = s.signUp('ann'), bob = s.signUp('bob');
  const g = oldGame(s, ann);
  const byNum = s.call(bob, 'asset.info', { id: String(g.num) });
  assert.ok(byNum.ok, byNum.error);
  assert.equal(byNum.asset.id, 'game-820d1da08d');   // (what's stored is unchanged)
  assert.equal(byNum.asset.num, g.num);
  assert.ok(s.call(bob, 'asset.info', { id: 'game-820d1da08d' }).ok);
  s.writeFile(g.id, new TextEncoder().encode('{}'));
  assert.ok(s.call(bob, 'get', { id: String(g.num) }).ok);   // the Player loads it by number too
});

test('its page moves from the text ID to the number, and links use the number', async () => {
  const s = makeServer();
  const ann = s.signUp('ann');
  const g = oldGame(s, ann);
  const ask = async (req) => s.seoAsk(req);
  assert.deepEqual(await build(ask, '/games/game-820d1da08d'), { moved: '/games/' + g.num });
  const r = await build(ask, '/games/' + g.num);
  assert.equal(r.status, 200);
  assert.match(r.html, new RegExp('<link rel="canonical" href="https://gutsandbolts.net/games/' + g.num + '">'));
  assert.match(r.html, new RegExp('#/game/' + g.num));
  assert.doesNotMatch(r.html, /href="[^"]*game-820d1da08d/);
  // The games list links to the number too.
  assert.match((await build(ask, '/games')).html, new RegExp('/games/' + g.num + '"'));
});

test('site search links an older game by its number', () => {
  const s = makeServer();
  const ann = s.signUp('ann');
  const g = oldGame(s, ann);
  const r = s.call(ann, 'search.all', { q: 'old timer' });
  assert.ok(r.ok, r.error);
  const games = r.groups.find((x) => x.kind === 'games');
  const hit = games && games.results.find((x) => x.id === g.id);
  assert.ok(hit, JSON.stringify(r.groups));
  assert.equal(hit.href, '#/game/' + g.num);
});

test('the website and app pages go by the game number', async () => {
  const { readFileSync } = await import('node:fs');
  const app = readFileSync(new URL('../../website/app/app.js', import.meta.url), 'utf8');
  assert.match(app, /location\.replace\('#\/game\/' \+ g\.num/);   // older links move to the number
  assert.match(app, /<a class="card" href="#\/game\/\$\{assetNum\(g\)\}">/);
  assert.match(app, /Game ID<\/td><td>\$\{assetNum\(g\)\}/);
});
