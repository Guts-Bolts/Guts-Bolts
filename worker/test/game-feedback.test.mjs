// Player feedback for games: bug reports and ideas go to the game's creator's inbox
// (worker/game-feedback.js; src/server/ServerGameFeedback.cpp has the same rules).
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { makeServer } from './helpers.mjs';
import { kFeedbackKept } from '../game-feedback.js';

const bells = (u) => (u.notes || []).filter((n) => n.kind === 'feedback');

test('players send feedback; only the creator reads it, and their bell rings once an hour at most', () => {
  const s = makeServer();
  const ann = s.signUp('ann'), bob = s.signUp('bob'), cat = s.signUp('cat');
  const g = s.addGame(ann, 'Ann Land');
  let r = s.call(bob, 'feedback.send', { game: g.id, kind: 'bug', text: 'I fell through the floor near spawn.' });
  assert.ok(r.ok, r.error);
  assert.ok(s.call(cat, 'feedback.send', { game: g.id, kind: 'idea', text: 'Add a racing mode!' }).ok);
  assert.equal(bells(ann).length, 1, 'one ring for a burst of feedback');
  assert.match(bells(ann)[0].text, /New player feedback for Ann Land/);
  assert.equal(bells(ann)[0].about, g.id);
  r = s.call(ann, 'feedback.list', { game: g.id });
  assert.ok(r.ok, r.error);
  assert.deepEqual(r.items.map((x) => x.kind), ['idea', 'bug'], 'newest first');
  assert.equal(r.items[1].by.name, 'bob');
  assert.deepEqual(r.counts, { open: 2, done: 0, bug: 1, idea: 1, other: 0 });
  assert.deepEqual(s.call(ann, 'feedback.list', { game: g.id, show: 'bug' }).items.map((x) => x.text), ['I fell through the floor near spawn.']);
  assert.match(s.call(bob, 'feedback.list', { game: g.id }).error, /Only the game's creator/);
  assert.ok(s.call(s.staff, 'feedback.list', { game: g.id }).ok, 'staff can look');
});

test('marking done, deleting, and the open/done lists', () => {
  const s = makeServer();
  const ann = s.signUp('ann'), bob = s.signUp('bob');
  const g = s.addGame(ann, 'Ann Land');
  assert.ok(s.call(bob, 'feedback.send', { game: g.id, kind: 'other', text: 'Great game, thanks!' }).ok);
  const id = s.call(ann, 'feedback.list', { game: g.id }).items[0].id;
  assert.match(s.call(bob, 'feedback.mark', { game: g.id, id }).error, /Only the game's creator/);
  assert.equal(s.call(ann, 'feedback.mark', { game: g.id, id }).item.done, true);
  assert.equal(s.call(ann, 'feedback.list', { game: g.id }).items.length, 0, 'done ones leave the open list');
  assert.equal(s.call(ann, 'feedback.list', { game: g.id, show: 'done' }).items.length, 1);
  assert.equal(s.call(ann, 'feedback.mark', { game: g.id, id, done: false }).item.done, false);
  assert.ok(s.call(ann, 'feedback.delete', { game: g.id, id }).ok);
  assert.equal(s.call(ann, 'feedback.list', { game: g.id, show: 'all' }).items.length, 0);
  assert.match(s.call(ann, 'feedback.delete', { game: g.id, id }).error, /already gone/);
});

test('who can send, and how often', () => {
  const s = makeServer();
  const ann = s.signUp('ann'), bob = s.signUp('bob'), cat = s.signUp('cat');
  const g = s.addGame(ann, 'Ann Land');
  assert.match(s.call(ann, 'feedback.send', { game: g.id, kind: 'bug', text: 'my own game' }).error, /your own game/);
  assert.match(s.call(bob, 'feedback.send', { game: g.id, kind: 'rant', text: 'hello there' }).error, /Pick what it is/);
  assert.match(s.call(bob, 'feedback.send', { game: g.id, kind: 'bug', text: 'x' }).error, /Write a little more/);
  assert.ok(s.call(bob, 'feedback.send', { game: g.id, kind: 'bug', text: 'Door is stuck.' }).ok);
  assert.match(s.call(bob, 'feedback.send', { game: g.id, kind: 'bug', text: 'Door is still stuck.' }).error, /Wait a few minutes/);
  assert.ok(s.call(ann, 'block.add', { user: cat.id }).ok);
  assert.match(s.call(cat, 'feedback.send', { game: g.id, kind: 'idea', text: 'More levels please' }).error, /can't send feedback/);
  s.canPlay = (a, u) => u.id !== cat.id;
  assert.equal(s.call(cat, 'feedback.send', { game: g.id, kind: 'idea', text: 'More levels please' }).ok, false, 'can\'t play it: can\'t send');
  assert.match(s.call(bob, 'feedback.send', { game: 'nope', kind: 'bug', text: 'hello' }).error, /doesn't exist/);
});

test('the inbox keeps the newest 500, muted bells stay quiet, and it\'s kept after a restart', () => {
  const s = makeServer();
  const ann = s.signUp('ann'), bob = s.signUp('bob');
  const g = s.addGame(ann, 'Ann Land');
  assert.ok(s.call(ann, 'notes.mute', { kind: 'feedback', muted: true }).ok);
  for (let i = 0; i < kFeedbackKept + 3; i++) {
    s.lastPost.clear();
    assert.ok(s.call(bob, 'feedback.send', { game: g.id, kind: 'idea', text: 'Idea number ' + i }).ok);
  }
  assert.equal(bells(ann).length, 0, 'muted');
  s.feedback = null;   // as if the server started again: read back from the database
  const r = s.call(ann, 'feedback.list', { game: g.id, show: 'all' });
  assert.equal(r.counts.open, kFeedbackKept);
  assert.equal(r.items[0].text, 'Idea number ' + (kFeedbackKept + 2));
});
