// Daily/weekly missions, and Library licenses + how-to notes
// (worker/missions.js, licenses.js; src/server has the same rules).
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { makeServer } from './helpers.mjs';
import { DAILY_MISSIONS, WEEKLY_MISSIONS, kDailyCount, kWeeklyCount, pickMissions, fnv, weekOf, weekEnds } from '../missions.js';

const b64 = (s) => Buffer.from(s).toString('base64');
const guest = (s) => s.user('c'.repeat(64));

// ------------------------------------------------------------------ missions
test('missions: same picks for the same day, the right counts, and a stable hash', () => {
  assert.equal(fnv('a'), 0xe40c292c, 'FNV-1a (the C++ server has the same)');
  const a = pickMissions(DAILY_MISSIONS, '5:2026-12-15', kDailyCount);
  assert.deepEqual(a, pickMissions(DAILY_MISSIONS, '5:2026-12-15', kDailyCount));
  assert.equal(a.length, kDailyCount);
  assert.equal(new Set(a).size, kDailyCount);
  assert.ok(!pickMissions(DAILY_MISSIONS, '5:2026-12-15', 1, a).some((k) => a.includes(k)), 'skip works');
  // Weeks start on Monday: 2026-12-14 is a Monday.
  const mon = Date.UTC(2026, 11, 14) / 1000, sun = Date.UTC(2026, 11, 20, 23) / 1000;
  assert.equal(weekOf(mon), weekOf(sun));
  assert.equal(weekOf(mon - 1), weekOf(mon) - 1);
  assert.equal(weekEnds(weekOf(mon)), Date.UTC(2026, 11, 21) / 1000);
});

test('doing a mission\'s request finishes it and gives XP once', () => {
  const s = makeServer();
  const ann = s.signUp('ann');
  let r = s.call(ann, 'missions.get', {});
  assert.ok(r.ok, r.error);
  assert.equal(r.daily.items.length, kDailyCount);
  assert.equal(r.weekly.items.length, kWeeklyCount);
  assert.equal(r.daily.swaps, 1);
  // Make "play" one of today's missions, then play three times.
  const m = s.missionsOf(ann);
  m.dayKeys[0] = 'play'; m.dayKeys = [...new Set(m.dayKeys)];
  const xp0 = s.levelsOf(ann).xp;
  let done = [];
  for (let i = 0; i < 3; i++) done = done.concat(s.missionsCount('bolts.play', ann));
  assert.deepEqual(done.map((d) => d.key).filter((k) => k === 'play'), ['play']);
  assert.ok(s.levelsOf(ann).xp >= xp0 + 25);
  const xp1 = s.levelsOf(ann).xp;
  s.missionsCount('bolts.play', ann);
  assert.ok(!s.missionsJson(ann).daily.items.find((x) => x.key === 'play' && !x.done));
  assert.ok(s.levelsOf(ann).xp - xp1 < 25, 'no second reward for the same mission');
});

test('a real request reports missionDone', () => {
  const s = makeServer();
  const ann = s.signUp('ann'), bob = s.signUp('bob');
  const g = s.addGame(bob, 'Bob World');
  s.missionsOf(ann).dayKeys = ['feedback', 'reply', 'wall'];
  const r = s.call(ann, 'feedback.send', { game: g.id, kind: 'idea', text: 'More levels please!' });
  assert.ok(r.ok, r.error);
  assert.deepEqual(r.missionDone.map((d) => d.key), ['feedback']);
});

test('one swap a day, not for finished missions; hiding the box', () => {
  const s = makeServer();
  const ann = s.signUp('ann');
  const before = s.call(ann, 'missions.get', {}).daily.items.map((x) => x.key);
  let r = s.call(ann, 'missions.swap', { key: before[1] });
  assert.ok(r.ok, r.error);
  const after = r.daily.items.map((x) => x.key);
  assert.equal(after.length, before.length);
  assert.ok(!after.includes(before[1]));
  assert.equal(after[0], before[0]);
  assert.equal(r.daily.swaps, 0);
  assert.match(s.call(ann, 'missions.swap', { key: after[0] }).error, /already swapped/);
  assert.match(s.call(ann, 'missions.swap', { key: 'nope' }).error, /isn't one of your missions/);
  const wk = r.weekly.items[0].key;
  s.missionsOf(ann).weekDone.push(wk);
  assert.match(s.call(ann, 'missions.swap', { key: wk }).error, /already finished/);
  assert.equal(s.call(ann, 'missions.set', { hidden: true }).hidden, true);
  assert.equal(s.call(ann, 'missions.get', {}).hidden, true);
  assert.match(s.call(guest(s), 'missions.get', {}).error, /./);
  // Every mission's request is real and has text.
  for (const d of [...DAILY_MISSIONS, ...WEEKLY_MISSIONS]) assert.ok(d[1] && d[2] > 0 && d[3] && d[4] > 0, d[0]);
});

// ------------------------------------------------------------------ licenses
test('pick a license and write a how-to note at upload; change them later', () => {
  const s = makeServer();
  const ann = s.signUp('ann'), bob = s.signUp('bob');
  let r = s.call(ann, 'upload', { kind: 'model', name: 'Tree', data: b64('{"nodes":[]}'), meta: { license: 'credit', howto: 'Drop it in and scale it.' } });
  assert.ok(r.ok, r.error);
  assert.equal(r.asset.meta.license, 'credit');
  assert.equal(r.asset.meta.howto, 'Drop it in and scale it.');
  const id = r.asset.id;
  r = s.call(ann, 'upload', { kind: 'model', name: 'Rock', data: b64('{"nodes":[]}'), meta: { license: 'steal-it' } });
  assert.equal(r.asset.meta.license, undefined, 'unknown licenses are dropped');
  r = s.call(ann, 'upload', { kind: 'shirt', name: 'Tee', data: b64('x'), meta: { license: 'use', howto: 'hi' } });
  if (r.ok) assert.equal(r.asset.meta.license, undefined, 'clothes have no license');
  assert.match(s.call(bob, 'asset.license', { id, license: 'use' }).error, /Only its creator/);
  r = s.call(ann, 'asset.license', { id, license: 'look', howto: '' });
  assert.ok(r.ok, r.error);
  assert.equal(r.asset.meta.license, 'look');
  assert.equal(r.asset.meta.howto, undefined);
  assert.match(s.call(ann, 'asset.license', { id, license: 'bogus' }).error, /Pick one/);
  assert.match(s.call(ann, 'asset.license', { id, howto: 'x'.repeat(1001) }).error, /under 1000/);
  assert.equal(s.call(ann, 'asset.license', { id, howto: 'Use the handle.' }).asset.meta.license, 'look', 'leaving one out keeps it');
  const g = s.addGame(ann, 'Ann Land');
  assert.match(s.call(ann, 'asset.license', { id: g.id, license: 'use' }).error, /Only models/);
  assert.ok(s.call(s.staff, 'asset.license', { id, license: 'use' }).ok, 'staff can fix one');
});
