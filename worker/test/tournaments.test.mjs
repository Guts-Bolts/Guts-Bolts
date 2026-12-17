// Tournaments and ranked play (tournaments.js): the game's maker runs a knockout bracket, the host
// reports winners, the bracket fills in, and every match moves the season's ranked ladder.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { makeServer } from './helpers.mjs';
import { firstRound, seatsFor, elo, seasonOf, kStartRating } from '../tournaments.js';

const now = () => Math.floor(Date.now() / 1000);

test('brackets: seats, byes never meet each other, Elo, seasons', () => {
  assert.equal(seatsFor(2), 2); assert.equal(seatsFor(3), 4); assert.equal(seatsFor(5), 8); assert.equal(seatsFor(16), 16);
  const r = firstRound(['a', 'b', 'c', 'd', 'e'], 8);
  assert.equal(r.length, 4);
  assert.deepEqual(r.map((m) => m.b === ''), [true, true, true, false]);
  assert.deepEqual(r.map((m) => m.win), ['a', 'b', 'c', '']);
  const [a, b] = elo(1000, 1000);
  assert.equal(a, 1016); assert.equal(b, 984);
  assert.equal(seasonOf(Date.parse('2026-12-15T00:00:00Z') / 1000), '2026-Q4');
  assert.equal(seasonOf(Date.parse('2027-01-01T00:00:00Z') / 1000), '2027-Q1');
});

function setup() {
  const s = makeServer();
  const host = s.signUp('host'), p = ['ann', 'bob', 'cat'].map((n) => s.signUp(n));
  const g = s.addGame(host, 'Sword Fight');
  return { s, host, p, g };
}

test('only the game\'s maker (or staff) can run one, for a public game', () => {
  const { s, host, p, g } = setup();
  const t = now();
  assert.match(s.call(p[0], 'tourney.make', { game: g.id, title: 'Cup', size: 4, start: t }).error, /maker/);
  assert.match(s.call(host, 'tourney.make', { game: g.id, title: 'Cup', size: 5, start: t }).error, /4, 8, 16 or 32/);
  assert.match(s.call(host, 'tourney.make', { game: s.addGame(host, 'Secret', { access: 'friends' }).id, title: 'Cup', size: 4, start: t }).error, /public/);
  const r = s.call(host, 'tourney.make', { game: g.id, title: 'Winter Cup', size: 4, start: t + 3600 });
  assert.ok(r.ok, r.error);
  assert.equal(r.tournament.state, 'signup');
  assert.ok(s.call(s.staff, 'tourney.make', { game: g.id, title: 'Staff Cup', size: 8, start: t }).ok);
  assert.equal(s.call(s.user('c'.repeat(64)), 'tourney.list', {}).tournaments.length, 2, 'guests can look');
});

test('sign up, start with a bye, report results, a champion and a ranked ladder', () => {
  const { s, host, p, g } = setup();
  const id = s.call(host, 'tourney.make', { game: g.id, title: 'Winter Cup', size: 4, start: now() }).tournament.id;
  assert.match(s.call(host, 'tourney.begin', { id }).error, /at least 2/);
  for (const u of p) assert.ok(s.call(u, 'tourney.join', { id }).ok);
  assert.match(s.call(p[0], 'tourney.begin', { id }).error, /host/);
  let r = s.call(host, 'tourney.begin', { id });
  assert.ok(r.ok, r.error);
  assert.equal(r.tournament.state, 'running');
  const round0 = s.tourneys.get(id).rounds[0];
  assert.equal(round0.length, 2);
  assert.equal(round0[0].b, '', 'one bye for 3 players in 4 seats');
  assert.ok(p.every((u) => u.notes.some((n) => n.kind === 'tournament')), 'everyone heard it started');
  assert.match(s.call(p[0], 'tourney.join', { id }).error, /closed/);
  const m = round0[1];
  assert.match(s.call(host, 'tourney.report', { id, round: 0, match: 1, win: host.id }).error, /one of the two/);
  r = s.call(host, 'tourney.report', { id, round: 0, match: 1, win: m.a });
  assert.ok(r.ok, r.error);
  assert.equal(r.tournament.rounds.length, 2, 'the final filled in');
  // one fix is allowed before the next round plays
  r = s.call(host, 'tourney.report', { id, round: 0, match: 1, win: m.b });
  assert.ok(r.ok, r.error);
  let ranks = s.call(p[0], 'tourney.ranks', { game: g.id });
  const rowOf = (uid) => ranks.list.find((x) => x.user.id === uid);
  assert.equal(rowOf(m.b).rating, kStartRating + 16);
  assert.equal(rowOf(m.a).rating, kStartRating - 16);
  assert.equal(rowOf(m.a).wins, 0, 'the first result was taken back');
  const final = s.tourneys.get(id).rounds[1][0];
  assert.equal(final.b, m.b);
  r = s.call(host, 'tourney.report', { id, round: 1, match: 0, win: final.a });
  assert.equal(r.tournament.state, 'done');
  assert.equal(r.tournament.champ.id, final.a);
  assert.match(s.call(host, 'tourney.report', { id, round: 0, match: 1, win: m.a }).error, /isn't running/);
  ranks = s.call(p[0], 'tourney.ranks', { game: g.id });
  assert.equal(ranks.list[0].user.id, final.a);
  assert.equal(ranks.season, seasonOf(now()));
  assert.equal(s.call(p[0], 'tourney.list', { when: 'done' }).tournaments.length, 1);
});

test('hosts can cancel; blocked people can\'t join; leaving before the start', () => {
  const { s, host, p, g } = setup();
  const id = s.call(host, 'tourney.make', { game: g.id, title: 'Cup', size: 4, start: now() }).tournament.id;
  host.blocked = [p[2].id];
  assert.match(s.call(p[2], 'tourney.join', { id }).error, /can't join/);
  assert.ok(s.call(p[0], 'tourney.join', { id }).ok);
  assert.ok(s.call(p[0], 'tourney.leave', { id }).ok);
  assert.equal(s.call(p[0], 'tourney.get', { id }).tournament.players, 0);
  assert.ok(s.call(p[0], 'tourney.join', { id }).ok);
  assert.equal(s.call(host, 'tourney.cancel', { id }).tournament.state, 'cancelled');
  assert.ok(p[0].notes.some((n) => n.kind === 'tournament' && /called off/.test(n.text)));
});
