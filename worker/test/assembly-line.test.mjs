// The Assembly Line: a monthly rewards track with a Boltworks Club lane (worker/assembly-line.js).
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { makeServer } from './helpers.mjs';
import { XP_FOR } from '../levels.js';
import { isFreeRef } from '../farmguard.js';
import { kStations, kStationXp, stationOf, mainReward, clubReward, runOf, runEnds, runName } from '../assembly-line.js';

const join = (u, tier) => { u.subs = { sub_test: { tier, at: 1 } }; };   // a paid membership (club-pay.js)
const thisRun = () => runOf(Math.floor(Date.now() / 1000));

test('the track: 30 stations, Bolts on each, plaques at 10, 20 and 30, club tiers on the Boltworks Line', () => {
  assert.equal(kStations, 30);
  assert.equal(stationOf(0), 0);
  assert.equal(stationOf(kStationXp - 1), 0);
  assert.equal(stationOf(kStationXp), 1);
  assert.equal(stationOf(1e9), kStations, 'stops at the last station');
  assert.deepEqual(mainReward(1), { bolts: 10 });
  assert.deepEqual(mainReward(5), { bolts: 30 });
  assert.equal(mainReward(10).plaque, 'bronze');
  assert.equal(mainReward(20).plaque, 'silver');
  assert.equal(mainReward(30).plaque, 'gold');
  assert.equal(clubReward(1).need, 'bwc');
  assert.equal(clubReward(5).need, 'tbc');
  assert.equal(clubReward(15).need, 'tbc');
  assert.equal(clubReward(10).need, 'obc');
  assert.equal(clubReward(30).plaque, 'overclocked');
  assert.equal(runOf(Date.UTC(2026, 11, 14) / 1000), '2026-12');
  assert.equal(runEnds('2026-12'), Date.UTC(2027, 0, 1) / 1000, 'December ends on New Year');
  assert.equal(runEnds('2026-03'), Date.UTC(2026, 3, 1) / 1000);
  assert.equal(runName('2026-12'), 'December 2026 Run');
});

test('XP from doing things moves you down the line; the page can\'t send any', () => {
  const s = makeServer();
  const ann = s.signUp('ann');
  assert.equal(s.call(ann, 'line.get').line.xp, 0);
  assert.ok(s.call(ann, 'bolts.daily').ok);
  assert.equal(s.call(ann, 'line.get').line.xp, 20, 'the daily claim\'s XP counts');
  // Made-up XP in the request is ignored.
  s.call(ann, 'line.get', { xp: 99999 });
  s.call(ann, 'line.collect', { xp: 99999, station: 30, lane: 'main' });
  assert.equal(s.call(ann, 'line.get').line.xp, 20);
  // Level XP and line XP go up together.
  s.giveXp(ann, 500, 'upload');
  const ln = s.call(ann, 'line.get').line;
  assert.equal(ln.xp, 520);
  assert.equal(ln.station, 4);
  assert.equal(s.call(ann, 'levels.me').levels.xp, 520);
});

test('playtime only counts while the server sees you in a live game', () => {
  const s = makeServer();
  const ann = s.signUp('ann');
  assert.ok(s.call(ann, 'bolts.play').ok);
  assert.equal(s.call(ann, 'levels.me').levels.xp, XP_FOR['bolts.play'][0], 'your level still gets it');
  assert.equal(s.call(ann, 'line.get').line.xp, 0, 'but not the line: no game session on the server');
  ann.lastPlay = 0;
  const real = s.sessionOf.bind(s);
  s.sessionOf = (id) => (id === ann.id ? { id: 'session', game: 'g' } : real(id));
  assert.ok(s.call(ann, 'bolts.play').ok);
  assert.equal(s.call(ann, 'line.get').line.xp, XP_FOR['bolts.play'][0], 'in a live game it counts');
  assert.equal(s.call(ann, 'bolts.play').ok, false, 'and the 5-minute timer still applies');
  assert.equal(s.call(ann, 'line.get').line.xp, XP_FOR['bolts.play'][0]);
});

test('collecting the Main Line: Bolts once per station, plaques at 10, 20 and 30', () => {
  const s = makeServer();
  const ann = s.signUp('ann');
  assert.equal(s.call(ann, 'line.collect').ok, false, 'nothing yet');
  s.giveXp(ann, kStationXp * 10, 'upload');
  let ln = s.call(ann, 'line.get').line;
  assert.equal(ln.station, 10);
  assert.equal(ln.ready, 10, 'only the Main Line: not a member');
  assert.equal(s.call(ann, 'line.collect', { lane: 'main', station: 11 }).ok, false, 'not reached yet');
  assert.equal(s.call(ann, 'line.collect', { lane: 'club', station: 1 }).ok, false, 'the Boltworks Line needs a membership');
  const before = s.balance(ann);
  const one = s.call(ann, 'line.collect', { lane: 'main', station: 1 });
  assert.ok(one.ok, one.error);
  assert.equal(one.got, 10);
  assert.equal(s.call(ann, 'line.collect', { lane: 'main', station: 1 }).ok, false, 'once');
  const rest = s.call(ann, 'line.collect');
  assert.ok(rest.ok, rest.error);
  let want = 0;
  for (let n = 2; n <= 10; n++) want += mainReward(n).bolts;
  assert.equal(rest.got, want);
  assert.deepEqual(rest.plaques, ['bronze']);
  assert.equal(s.balance(ann), before + 10 + want);
  assert.equal(s.call(ann, 'line.collect').ok, false, 'nothing left');
  // A stale state can't pay twice: the ledger ref stops it.
  ann.line.main = [];
  const again = s.call(ann, 'line.collect');
  assert.equal(again.got || 0, 0);
  assert.equal(s.balance(ann), before + 10 + want);
  assert.equal(ann.line.plaques.filter((p) => p.kind === 'bronze').length, 1, 'one bronze plaque per run');
  // The profile shows it.
  const p = s.call(ann, 'profile', { id: String(ann.userId) });
  assert.equal(p.plaques[0].kind, 'bronze');
  assert.equal(p.plaques[0].name, runName(thisRun()));
});

test('the Boltworks Line: each station needs its tier (or higher), checked on the server', () => {
  const s = makeServer();
  const bob = s.signUp('bob');
  s.giveXp(bob, kStationXp * kStations, 'upload');
  join(bob, 'bwc');
  let ln = s.call(bob, 'line.get').line;
  assert.equal(ln.club, 'bwc');
  assert.equal(ln.list[0].club.ready, true);
  assert.equal(ln.list[4].club.ready, false, 'station 5 is for Turbo');
  assert.equal(ln.list[9].club.ready, false, 'station 10 is for Overclocked');
  assert.equal(s.call(bob, 'line.collect', { lane: 'club', station: 5 }).ok, false);
  const r = s.call(bob, 'line.collect', { lane: 'club' });
  assert.ok(r.ok, r.error);
  assert.equal(r.got, 24 * clubReward(1).bolts, '24 Boltworks Club stations');
  // Asking for a tier in the request does nothing.
  assert.equal(s.call(bob, 'line.collect', { lane: 'club', station: 5, club: 'obc', tier: 'obc' }).ok, false);
  // Move up to Turbo: the stations at 5, 15 and 25 open (even though they were passed earlier).
  join(bob, 'tbc');
  const t = s.call(bob, 'line.collect', { lane: 'club' });
  assert.equal(t.got, 3 * clubReward(5).bolts);
  // Overclocked: the rest, with the plaque.
  join(bob, 'obc');
  const o = s.call(bob, 'line.collect', { lane: 'club' });
  assert.equal(o.got, 3 * clubReward(10).bolts);
  assert.deepEqual(o.plaques, ['overclocked']);
  ln = s.call(bob, 'line.get').line;
  assert.ok(ln.list.every((x) => x.club.got), 'every club station collected');
  // Staff-given tiers count too.
  const cat = s.signUp('cat');
  s.giveXp(cat, kStationXp * 5, 'upload');
  cat.grants = { tbc: 'not a real signature' };
  assert.equal(s.call(cat, 'line.collect', { lane: 'club', station: 5 }).ok, false, 'a made-up grant doesn\'t count');
  // Membership ended: no more club rewards.
  bob.subs = {};
  const dan = s.signUp('dan');
  dan.subs = {};
  s.giveXp(dan, kStationXp, 'upload');
  assert.equal(s.call(dan, 'line.collect', { lane: 'club', station: 1 }).ok, false);
});

test('guests see the track, can\'t collect; banned accounts get nothing', () => {
  const s = makeServer();
  const guest = s.user('c'.repeat(64));
  const g = s.call(guest, 'line.get');
  assert.ok(g.ok);
  assert.equal(g.line.signedIn, false);
  assert.equal(g.line.list.length, kStations);
  assert.equal(s.call(guest, 'line.collect').ok, false);
  s.giveXp(guest, 1000, 'upload');
  assert.equal(guest.line, undefined, 'no line XP for guests');
  const eve = s.signUp('eve');
  eve.banned = true;
  s.lineEarn(eve, 1000, 'upload');
  assert.equal(s.lineOf(eve).xp, 0);
  assert.equal(s.call(eve, 'line.collect').ok, false);
});

test('a new month: the line starts again, and Main Line rewards you forgot are collected for you', () => {
  const s = makeServer();
  const ann = s.signUp('ann');
  join(ann, 'obc');
  // Last month: 20 stations reached, only station 1 collected, nothing on the Boltworks Line.
  ann.line = { run: '2020-01', xp: kStationXp * 20, main: [1], club: [], plaques: [] };
  const before = s.balance(ann);
  const ln = s.call(ann, 'line.get').line;
  assert.equal(ln.run, thisRun());
  assert.equal(ln.xp, 0);
  let want = 0;
  for (let n = 2; n <= 20; n++) want += mainReward(n).bolts;
  assert.equal(s.balance(ann), before + want, 'the Main Line was settled');
  assert.deepEqual(ann.line.plaques.map((p) => p.kind).sort(), ['bronze', 'silver']);
  assert.ok(ann.ledger.some((e) => e[3] === 'line:2020-01:2'));
  assert.ok(!ann.ledger.some((e) => String(e[3]).startsWith('clubline:2020-01')), 'the Boltworks Line isn\'t settled');
});

test('Main Line Bolts are free Bolts (Farm Guard holds them for farmed accounts); club ones aren\'t', () => {
  assert.ok(isFreeRef('line:2026-12:3'));
  assert.ok(!isFreeRef('clubline:2026-12:3'));
});

test('reaching stations rings the bell at 1, 5, 10...', () => {
  const s = makeServer();
  const ann = s.signUp('ann');
  s.giveXp(ann, kStationXp, 'upload');
  assert.equal((ann.notes || []).filter((n) => n.kind === 'line').length, 1);
  s.giveXp(ann, kStationXp * 2, 'upload');
  assert.equal((ann.notes || []).filter((n) => n.kind === 'line').length, 1, 'not every station');
  s.giveXp(ann, kStationXp * 2, 'upload');
  assert.equal((ann.notes || []).filter((n) => n.kind === 'line').length, 2, 'station 5');
});
