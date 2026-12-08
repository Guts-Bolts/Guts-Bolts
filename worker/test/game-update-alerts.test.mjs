// Game update alerts: when a game's creator posts an update note (gamelog.post), everyone who
// favourited (follows) the game gets a note on the bell. (worker/server.js gameUpdateAlert;
// src/server/ServerExtras.cpp has the same rules, tests/ServerGameUpdateAlertTests.cpp checks it.)
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { makeServer } from './helpers.mjs';

const updateNotes = (u) => (u.notes || []).filter((n) => n.kind === 'gameupdate');

test('posting an update rings everyone who favourited the game', () => {
  const s = makeServer();
  const bob = s.signUp('bob'), amy = s.signUp('amy'), cat = s.signUp('cat');
  const g = s.addGame(bob, 'Bob World');
  assert.ok(s.call(amy, 'game.favorite', { id: g.id }).ok);
  assert.ok(s.call(bob, 'game.favorite', { id: g.id }).ok, 'the creator can favourite their own game');
  assert.ok(s.call(bob, 'gamelog.post', { id: g.id, title: 'Winter map', text: 'Snow everywhere.' }).ok);
  assert.equal(updateNotes(amy).length, 1);
  assert.equal(updateNotes(amy)[0].text, 'Bob World has a new update: Winter map');
  assert.equal(updateNotes(amy)[0].about, g.id, 'the note opens the game');
  assert.equal(updateNotes(cat).length, 0, 'not favourited: not rung');
  assert.equal(updateNotes(bob).length, 0, 'the person who posted it isn\'t rung');
});

test('a refused post, a delete, or a taken-back favourite rings nobody', () => {
  const s = makeServer();
  const bob = s.signUp('bob'), amy = s.signUp('amy'), cat = s.signUp('cat');
  const g = s.addGame(bob, 'Bob World');
  assert.ok(s.call(amy, 'game.favorite', { id: g.id }).ok);
  assert.ok(s.call(cat, 'game.favorite', { id: g.id }).ok);
  assert.equal(s.call(cat, 'gamelog.post', { id: g.id, title: 'Hacked' }).ok, false, 'only the creator posts');
  assert.equal(s.call(bob, 'gamelog.post', { id: g.id, title: '' }).ok, false, 'no title');
  assert.equal(updateNotes(amy).length, 0);
  assert.ok(s.call(cat, 'game.favorite', { id: g.id, on: false }).ok);
  const r = s.call(bob, 'gamelog.post', { id: g.id, title: 'Bug fixes' });
  assert.ok(r.ok, r.error);
  assert.equal(updateNotes(amy).length, 1);
  assert.equal(updateNotes(cat).length, 0, 'took the favourite back');
  assert.ok(s.call(bob, 'gamelog.delete', { id: g.id, entry: r.entries[0].id }).ok);
  assert.equal(updateNotes(amy).length, 1, 'deleting a note rings nobody');
});

test('people who can no longer see the game aren\'t rung', () => {
  const s = makeServer();
  const bob = s.signUp('bob'), amy = s.signUp('amy');
  const g = s.addGame(bob, 'Bob World');
  assert.ok(s.call(amy, 'game.favorite', { id: g.id }).ok);
  s.canPlay = (a, u) => u.id !== amy.id;   // (as if the game went private for amy)
  assert.ok(s.call(bob, 'gamelog.post', { id: g.id, title: 'Secret' }).ok);
  assert.equal(updateNotes(amy).length, 0);
});
