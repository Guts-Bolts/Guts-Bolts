// The built-in games (EXAMPLE_GAMES) belong to Guts, the staff account, so it can open one in
// Studio and publish its own changes (new sounds in Ball Bearing Bash, say). Those changes are
// kept: restarting the server, or a newer copy coming with it, no longer puts the original back.
// (server.js addExampleGames, src/server addExampleGames)
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { makeServer } from './helpers.mjs';

const ID = 'game-sample';
const game = (title, extra = '') => JSON.stringify({ format: 'gbscene', info: { title, description: 'Roll around.' }, nodes: [], extra });
const b64 = (t) => Buffer.from(t).toString('base64');
const text = (s) => new TextDecoder().decode(s.readFile(ID));
const list = (t) => [{ id: ID, text: t, genres: ['Sports'] }];

test('the built-in game is Guts\'s, and only Guts can publish changes to it', () => {
  const s = makeServer();
  s.addExampleGames(list(game('Sample')));
  const a = s.assets.get(ID);
  assert.equal(a.creator, s.staff.id);
  const bob = s.signUp('bob');
  assert.equal(s.call(bob, 'update', { id: ID, data: b64(game('Mine')) }).ok, false, 'other people can\'t');
  assert.ok(s.call(s.staff, 'update', { id: ID, data: b64(game('Sample', 'new sounds')), name: 'Sample Remix' }).ok, 'Guts can (from Studio)');
  assert.match(text(s), /new sounds/);
});

test('Guts\'s changes stay after a restart, and when a newer copy comes with the server', () => {
  const s = makeServer();
  s.addExampleGames(list(game('Sample')));
  assert.ok(s.call(s.staff, 'update', { id: ID, data: b64(game('Sample', 'new sounds')), name: 'Sample Remix', description: 'My sounds.' }).ok);
  s.addExampleGames(list(game('Sample')));   // (the server restarts)
  assert.match(text(s), /new sounds/, 'a restart keeps them');
  s.addExampleGames(list(game('Sample', 'a fix from the repository')));   // (a new server version)
  assert.match(text(s), /new sounds/, 'a newer built-in copy doesn\'t replace them either');
  const a = s.assets.get(ID);
  assert.equal(a.name, 'Sample Remix', 'nor its name');
  assert.equal(a.description, 'My sounds.', 'nor its description');
});

test('a game nobody changed still gets the newer copy', () => {
  const s = makeServer();
  s.addExampleGames(list(game('Sample')));
  s.addExampleGames(list(game('Sample', 'a fix from the repository')));
  assert.match(text(s), /a fix from the repository/);
  const before = s.call(s.staff, 'game.versions', { id: ID }).versions.length;
  s.addExampleGames(list(game('Sample', 'a fix from the repository')));
  assert.equal(s.call(s.staff, 'game.versions', { id: ID }).versions.length, before, 'restarting adds no versions');
});

test('putting the original back (Version history) lets newer copies in again', () => {
  const s = makeServer();
  s.addExampleGames(list(game('Sample')));
  assert.ok(s.call(s.staff, 'update', { id: ID, data: b64(game('Sample', 'new sounds')) }).ok);
  const versions = s.call(s.staff, 'game.versions', { id: ID }).versions;
  const original = versions[versions.length - 1].v;   // (newest first)
  assert.ok(s.call(s.staff, 'game.restore', { id: ID, version: original }).ok);
  s.addExampleGames(list(game('Sample', 'a fix from the repository')));
  assert.match(text(s), /a fix from the repository/);
});

test('games saved by older servers (no fingerprint) still get the newest copy once', () => {
  const s = makeServer();
  s.addExampleGames(list(game('Sample')));
  delete s.assets.get(ID).shipped;
  s.addExampleGames(list(game('Sample', 'a fix from the repository')));
  assert.match(text(s), /a fix from the repository/);
  assert.ok(s.assets.get(ID).shipped, 'and remember it from then on');
});
