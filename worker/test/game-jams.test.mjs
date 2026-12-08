// Game Jams (jams.js): staff start a jam with a theme and dates, creators enter a game, players
// vote (one counted vote per account and per device, Farm Guard respected), and the results.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { makeServer } from './helpers.mjs';
import { jamTally, jamVoteProblem } from '../jams.js';

const now = () => Math.floor(Date.now() / 1000);
const H = 3600, D = 86400;

function setup() {
  const s = makeServer();
  const t = now();
  const ann = s.signUp('ann'), bob = s.signUp('bob'), cat = s.signUp('cat'), dan = s.signUp('dan');
  for (const u of [ann, bob, cat, dan]) u.created = t - 30 * D;   // old enough to vote
  const r = s.call(s.staff, 'jam.make', { title: 'Winter Jam', text: 'Make a game in a week.', theme: 'Frozen',
    start: t + H, end: t + 7 * D, voteEnd: t + 10 * D });
  assert.ok(r.ok, r.error);
  const id = r.jam.id;
  const ev = s.calendar.get(id);
  // move the clock: shift the jam's times instead of the server's
  const stage = (which) => {
    const tt = now();
    const [start, end, voteEnd] = which === 'soon' ? [tt + H, tt + 7 * D, tt + 10 * D]
      : which === 'making' ? [tt - D, tt + 6 * D, tt + 9 * D]
        : which === 'voting' ? [tt - 8 * D, tt - D, tt + 2 * D] : [tt - 12 * D, tt - 5 * D, tt - H];
    Object.assign(ev, { start, end }); ev.jam.voteEnd = voteEnd;
  };
  return { s, ann, bob, cat, dan, id, ev, stage };
}

test('only staff start a jam; it is an official Game jam on the calendar; the theme stays secret until it starts', () => {
  const { s, ann, id } = setup();
  const t = now();
  assert.match(s.call(ann, 'jam.make', { title: 'Mine', theme: 'x', start: t + H, end: t + D, voteEnd: t + 2 * D }).error, /staff/);
  assert.match(s.call(s.staff, 'jam.make', { title: 'J', theme: '', start: t + H, end: t + D, voteEnd: t + 2 * D }).error, /theme/);
  assert.match(s.call(s.staff, 'jam.make', { title: 'J', theme: 'x', start: t + H, end: t + D, voteEnd: t + D + 60 }).error, /at least an hour/);
  const ev = s.call(ann, 'calendar.get', { id }).event;
  assert.equal(ev.kind, 'jam');
  assert.equal(ev.official, true);
  assert.equal(ev.jam, true);
  assert.equal(s.call(ann, 'jam.get', { id }).jam.theme, '', 'secret before the start');
  assert.equal(s.call(s.staff, 'jam.get', { id }).jam.theme, 'Frozen');
  assert.equal(s.call(s.user('c'.repeat(64)), 'jam.list', {}).jams.length, 1, 'guests can look');
  assert.match(s.call(s.staff, 'calendar.edit', { id, title: 'x', start: t, end: t + D }).error, /own page/);
});

test('entering: your own public game, made during the jam, one per account, only while it is on', () => {
  const { s, ann, bob, id, ev, stage } = setup();
  const g = s.addGame(ann, 'Ice Slide');
  assert.match(s.call(ann, 'jam.submit', { id, game: g.id }).error, /hasn't started/);
  stage('making');
  assert.equal(s.call(ann, 'jam.get', { id }).jam.theme, 'Frozen');
  assert.match(s.call(bob, 'jam.submit', { id, game: g.id }).error, /your own/);
  const old = s.addGame(ann, 'Old one', { updated: ev.start - D, created: ev.start - D });
  assert.match(s.call(ann, 'jam.submit', { id, game: old.id }).error, /after the jam started/);
  const hidden = s.addGame(ann, 'Hidden', { access: 'friends' });
  assert.match(s.call(ann, 'jam.submit', { id, game: hidden.id }).error, /public/);
  let r = s.call(ann, 'jam.submit', { id, game: g.id });
  assert.ok(r.ok, r.error);
  assert.equal(r.jam.mine, g.id);
  const g2 = s.addGame(ann, 'Ice Slide 2');
  r = s.call(ann, 'jam.submit', { id, game: g2.id });
  assert.equal(r.jam.list.length, 1, 'swapping keeps one entry');
  assert.equal(r.jam.mine, g2.id);
  assert.ok(s.call(ann, 'jam.withdraw', { id }).ok);
  assert.equal(s.call(ann, 'jam.get', { id }).jam.list.length, 0);
  s.call(ann, 'jam.submit', { id, game: g.id });
  stage('voting');
  assert.match(s.call(ann, 'jam.withdraw', { id }).error, /while the jam is on/);
  assert.match(s.call(bob, 'jam.submit', { id, game: s.addGame(bob, 'Late').id }).error, /closed/);
});

test('voting: one each, played games only, not your own, new accounts wait, counts hidden until the end', () => {
  const { s, ann, bob, cat, dan, id, stage } = setup();
  stage('making');
  const ga = s.addGame(ann, 'A'), gb = s.addGame(bob, 'B');
  s.call(ann, 'jam.submit', { id, game: ga.id });
  s.call(bob, 'jam.submit', { id, game: gb.id });
  assert.match(s.call(cat, 'jam.vote', { id, game: ga.id }).error, /Voting starts/);
  stage('voting');
  assert.match(s.call(ann, 'jam.vote', { id, game: ga.id }).error, /own game/);
  assert.match(s.call(cat, 'jam.vote', { id, game: ga.id }).error, /Play the game first/);
  cat.played = [ga.id, gb.id]; dan.played = [gb.id]; ann.played = [gb.id];
  let r = s.call(cat, 'jam.vote', { id, game: ga.id });
  assert.ok(r.ok, r.error);
  assert.equal(r.jam.myVote, ga.id);
  r = s.call(cat, 'jam.vote', { id, game: gb.id });
  assert.equal(r.jam.myVote, gb.id, 'changing your vote');
  assert.equal(r.jam.results, null);
  assert.equal(JSON.stringify(r.jam).includes('"votes"'), false, 'no counts while voting');
  const fresh = s.signUp('fresh');
  fresh.played = [ga.id];
  assert.match(s.call(fresh, 'jam.vote', { id, game: ga.id }).error, /New accounts/);
  s.call(dan, 'jam.vote', { id, game: gb.id });
  s.call(ann, 'jam.vote', { id, game: gb.id });
  assert.ok(s.call(cat, 'jam.vote', { id, game: '' }).ok, 'take it back');
  stage('over');
  r = s.call(ann, 'jam.get', { id });
  assert.equal(r.jam.stage, 'over');
  assert.deepEqual(r.jam.results.ranked.map((x) => [x.name, x.votes, x.place]), [['B', 2, 1], ['A', 0, 2]]);
  assert.equal(r.jam.results.counted, 2);
  assert.match(bob.notes[0].text, /won "Winter Jam"/);
  assert.match(ann.notes[0].text, /came 2nd/);
  assert.match(s.call(dan, 'jam.vote', { id, game: ga.id }).error, /ended/);
  assert.equal(s.call(ann, 'jam.list', { when: 'past' }).jams.length, 1);
  assert.equal(s.call(ann, 'jam.list', {}).jams.length, 0);
});

test('Farm Guard: votes from held accounts and extra accounts on one device do not count', () => {
  const { s, ann, bob, cat, dan, id, stage } = setup();
  stage('making');
  const ga = s.addGame(ann, 'A'), gb = s.addGame(bob, 'B');
  s.call(ann, 'jam.submit', { id, game: ga.id });
  s.call(bob, 'jam.submit', { id, game: gb.id });
  stage('voting');
  const farm = [];
  for (let i = 0; i < 6; i++) { const u = s.signUp('farm' + i); u.created = now() - 30 * D; u.played = [ga.id]; farm.push(u); }
  // cat and dan share a device with each other; the farm accounts all share another one
  cat.farm = { dev: ['dev-home'], net: [], held: [] };
  dan.farm = { dev: ['dev-home'], net: [], held: [] };
  for (const u of farm) u.farm = { dev: ['dev-farm'], net: [], held: [] };
  s.farmIdx = null;   // (rebuild Farm Guard's index from these)
  cat.played = [gb.id]; dan.played = [gb.id];
  assert.ok(s.call(cat, 'jam.vote', { id, game: gb.id }).ok);
  assert.ok(s.call(dan, 'jam.vote', { id, game: gb.id }).ok, 'pressing Vote still works');
  for (const u of farm) assert.ok(s.call(u, 'jam.vote', { id, game: ga.id }).ok);
  stage('over');
  const r = s.call(ann, 'jam.get', { id }).jam.results;
  // B: cat counts, dan doesn't (same device). A: only the first farm account counts: the
  // others share its device, and the 4th to 6th accounts are held by Farm Guard anyway.
  assert.deepEqual(r.ranked.map((x) => [x.name, x.votes]), [['A', 1], ['B', 1]], 'a tie: A was entered first');
  assert.equal(r.counted, 2);
  assert.equal(r.notCounted, 6);
});

test('staff take an entry out with a reason; its votes go; the maker is told', () => {
  const { s, ann, bob, cat, id, stage } = setup();
  stage('making');
  const ga = s.addGame(ann, 'A');
  s.call(ann, 'jam.submit', { id, game: ga.id });
  stage('voting');
  cat.played = [ga.id];
  s.call(cat, 'jam.vote', { id, game: ga.id });
  assert.match(s.call(bob, 'jam.remove', { id, game: ga.id }).error, /staff/);
  const r = s.call(s.staff, 'jam.remove', { id, game: ga.id, reason: 'Made before the jam.' });
  assert.ok(r.ok, r.error);
  assert.equal(r.jam.list.length, 0);
  assert.equal(r.jam.removed[0].reason, 'Made before the jam.');
  assert.equal(s.call(cat, 'jam.get', { id }).jam.myVote, '');
  assert.match(ann.notes[0].text, /took your game out/);
});

test('the tally: ties go to the first entry, a device counts once, staff always count', () => {
  const entries = [{ game: 'a', by: 'x', at: 1 }, { game: 'b', by: 'y', at: 2 }];
  const v = {
    p: { game: 'b', at: 1, dev: 'd1', counts: true },
    q: { game: 'a', at: 2, dev: 'd1', counts: true },
    r: { game: 'a', at: 3, dev: '', counts: true },
    s: { game: 'a', at: 4, dev: 'd2', counts: false },
    t: { game: 'b', at: 5, dev: 'd1', counts: true, always: true },
  };
  const out = jamTally(entries, v);
  assert.deepEqual(out.ranked.map((x) => [x.game, x.votes]), [['b', 2], ['a', 1]]);
  assert.equal(out.notCounted, 2);
  assert.deepEqual(jamTally(entries, {}).ranked.map((x) => x.game), ['a', 'b']);
  assert.match(jamVoteProblem(100, 100 + 15 * D), /14 days/);
});
