// Ball Bearing Bash needs app version 0.8.3, so the site keeps it private until that's released
// (server.js EXAMPLE_GAMES' since, openWaitingGames).
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync, existsSync } from 'node:fs';
import { makeServer } from './helpers.mjs';
import { versionAtLeast } from '../server.js';

const ID = 'game-ball-bearing-bash';
const text = readFileSync(new URL('../../games/Ball Bearing Bash.gbscene', import.meta.url), 'utf8');
const list = [{ id: ID, text, genres: ['Sports', 'Fighting'], maxPlayers: 10, since: '0.8.3' }];

function setup() {
  let latest = null;
  const s = makeServer({ DOWNLOADS: { get: async (k) => (k === 'latest.json' && latest ? { text: async () => latest } : null) } });
  s.addExampleGames(list);
  const seen = (me) => s.call(me, 'servers.play', { game: ID }).ok;
  return { s, bob: s.signUp('bob'), seen, release: (v) => { latest = v === null ? null : JSON.stringify({ version: v }); return s.openWaitingGames(); } };
}

test('hidden until 0.8.3 is released, then public by itself', async () => {
  const { s, bob, seen, release } = setup();
  const a = s.assets.get(ID);
  assert.equal(a.name, 'Ball Bearing Bash');
  assert.equal(a.maxPlayers, 10);
  for (const v of [null, '0.8.2', 'nonsense']) {
    await release(v);
    assert.equal(a.access, 'private', String(v));
    assert.equal(seen(bob), false, 'players can\'t play it');
    assert.ok(!JSON.stringify(s.call(bob, 'list', { kind: 'game' })).includes(ID), 'and don\'t see it in the games list');
  }
  assert.equal(seen(s.staff), true, 'staff can');
  await release('0.8.3');
  assert.equal(a.access, 'public');
  assert.equal(seen(bob), true);
  assert.ok(JSON.stringify(s.call(bob, 'list', { kind: 'game' })).includes(ID), 'it\'s in the games list');
  s.addExampleGames(list);   // (the server restarts)
  assert.equal(a.access, 'public', 'and it stays public');
});

test('who staff picked is kept after the release', async () => {
  const { s, release } = setup();
  assert.ok(s.call(s.staff, 'game.settings', { id: ID, access: 'friends' }).ok);
  await release('0.9.0');
  assert.equal(s.assets.get(ID).access, 'friends');
  assert.equal(s.gamesWaiting().length, 0);
});

test('versions compare by number', () => {
  assert.ok(versionAtLeast('0.8.10', '0.8.3') && versionAtLeast('1.0', '0.8.3') && versionAtLeast('0.8.3', '0.8.3'));
  assert.ok(!versionAtLeast('0.8.2', '0.8.3') && !versionAtLeast('', '0.8.3') && !versionAtLeast('v9', '0.8.3'));
});

test('every picture and sound it uses is in the games folder, which ships with the apps', () => {
  const files = [...new Set(text.match(/Ball Bearing Bash\/[\w-]+\.(?:png|wav)/g))];
  assert.ok(files.length >= 3);
  for (const f of files) assert.ok(existsSync(new URL('../../games/' + f, import.meta.url)), f);
});
