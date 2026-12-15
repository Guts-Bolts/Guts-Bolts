// Daily and weekly missions (missions.js): picked per account and day, counted by the server after
// a request worked, collected once for XP and Bolts, one swap a day, no streaks.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { makeServer } from './helpers.mjs';
import { pickMissions, utcWeek, MISSION_POOL, kDaily, kWeekly } from '../missions.js';

test('picks: the same for the same account and day, never repeated, and weeks start on Monday', () => {
  const a = pickMissions('abc', '2026-12-15', 'd', kDaily);
  assert.deepEqual(a, pickMissions('abc', '2026-12-15', 'd', kDaily));
  assert.equal(new Set(a).size, kDaily);
  assert.ok(a.every((id) => id.startsWith('d-')));
  assert.ok(!pickMissions('abc', 'x', 'd', 1, a).some((id) => a.includes(id)), 'skip works');
  assert.equal(utcWeek(Date.parse('2026-12-15T12:00:00Z') / 1000), '2026-12-14');   // a Tuesday -> Monday
  assert.equal(utcWeek(Date.parse('2026-12-14T00:00:00Z') / 1000), '2026-12-14');
  assert.equal(utcWeek(Date.parse('2026-12-13T23:59:59Z') / 1000), '2026-12-07');   // Sunday -> the Monday before
  assert.ok(MISSION_POOL.filter((m) => m[1] === 'w').length >= kWeekly);
});

test('missions count only after a request worked, and pay out once', () => {
  const s = makeServer();
  const ann = s.signUp('ann'), bob = s.signUp('bob');
  let r = s.call(ann, 'missions.list');
  assert.ok(r.ok, r.error);
  assert.equal(r.daily.list.length, kDaily);
  assert.equal(r.weekly.list.length, kWeekly);
  assert.ok(r.daily.canSwap);
  // give ann a known mission: leave a comment
  ann.missions.dPicks[0] = 'd-comment';
  const g = s.addGame(bob, 'Rocket Race');
  assert.match(s.call(ann, 'missions.claim', { id: 'd-comment' }).error, /Finish/);
  assert.equal(s.call(ann, 'comments.post', { game: g.id, text: '' }).ok, false);   // a failed comment doesn't count
  assert.equal(s.call(ann, 'missions.list').daily.list[0].have, 0);
  assert.ok(s.call(ann, 'comments.post', { game: g.id, text: 'So much fun!' }).ok);
  r = s.call(ann, 'missions.list');
  assert.equal(r.daily.list[0].done, true);
  const bolts = ann.ledger.reduce((n, e) => n + e[0], 0), xp = ann.levels.xp;
  r = s.call(ann, 'missions.claim', { id: 'd-comment' });
  assert.ok(r.ok, r.error);
  assert.deepEqual(r.got, { xp: 15, bolts: 10 });
  assert.equal(ann.ledger.reduce((n, e) => n + e[0], 0), bolts + 10);
  assert.ok(ann.levels.xp >= xp + 15);
  assert.match(s.call(ann, 'missions.claim', { id: 'd-comment' }).error, /already/);
  assert.match(s.call(ann, 'missions.claim', { id: 'w-nothing' }).error, /isn't one of your missions/);
  assert.match(s.call(s.user('c'.repeat(64)), 'missions.list').error, /Sign up/);
});

test('one swap a day: a different mission, not a finished one', () => {
  const s = makeServer();
  const ann = s.signUp('ann');
  const before = s.call(ann, 'missions.list').daily.list.map((m) => m.id);
  const r = s.call(ann, 'missions.swap', { id: before[1] });
  assert.ok(r.ok, r.error);
  const after = r.daily.list.map((m) => m.id);
  assert.equal(after[0], before[0]);
  assert.ok(!before.includes(after[1]), 'a new one');
  assert.equal(r.daily.canSwap, false);
  assert.match(s.call(ann, 'missions.swap', { id: after[2] }).error, /one daily mission a day/);
  // a new day starts fresh (no streak, nothing carried over)
  ann.missions.day = '2000-01-01';
  assert.equal(s.call(ann, 'missions.list').daily.canSwap, true);
});
