// G&B Convention (convention.js): staff put one on the calendar, creators ask for booths, staff
// add talks and hangouts, and visitors collect booth stamps for XP.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { makeServer } from './helpers.mjs';
import { kPassport, kPassportXp } from '../convention.js';

const now = () => Math.floor(Date.now() / 1000);
const H = 3600, D = 86400;

function setup() {
  const s = makeServer();
  const t = now();
  const ann = s.signUp('ann'), bob = s.signUp('bob');
  const r = s.call(s.staff, 'con.make', { title: 'G&B Con 2027', text: 'Booths, talks, hangouts.', start: t + H, end: t + 3 * D });
  assert.ok(r.ok, r.error);
  const ev = s.calendar.get(r.con.id);
  const open = () => { ev.start = now() - H; ev.end = now() + 2 * D; };
  return { s, ann, bob, id: r.con.id, ev, open };
}

test('staff only; it is a Convention on the calendar, which can\'t change it', () => {
  const { s, ann, id } = setup();
  const t = now();
  assert.match(s.call(ann, 'con.make', { title: 'Mine', start: t + H, end: t + D }).error, /staff/);
  assert.match(s.call(ann, 'calendar.make', { title: 'Fake con', kind: 'con', start: t + H, end: t + D }).error, /staff/);
  const ev = s.call(ann, 'calendar.get', { id }).event;
  assert.equal(ev.kind, 'con');
  assert.equal(ev.con, true);
  assert.match(s.call(s.staff, 'calendar.edit', { id, title: 'x', start: t + H, end: t + D }).error, /own page/);
  assert.ok(s.call(s.staff, 'con.edit', { id, title: 'G&B Con', start: t + H, end: t + 2 * D }).ok);
  assert.equal(s.call(s.user('c'.repeat(64)), 'con.list', {}).cons.length, 1, 'guests can look');
});

test('booths: ask with your own public game, staff say yes or no', () => {
  const { s, ann, bob, id } = setup();
  const g = s.addGame(ann, 'Tower Defense');
  assert.match(s.call(bob, 'con.apply', { id, game: g.id, pitch: 'Mine now' }).error, /your own/);
  assert.match(s.call(ann, 'con.apply', { id, game: g.id, pitch: '' }).error, /pitch/);
  let r = s.call(ann, 'con.apply', { id, game: g.id, pitch: 'Build towers, stop robots.' });
  assert.ok(r.ok, r.error);
  assert.equal(r.con.mine.state, 'pending');
  assert.equal(r.con.list.length, 0, 'not shown until staff say yes');
  const booth = r.con.mine.booth;
  assert.equal(s.call(s.staff, 'con.get', { id }).con.pending.length, 1);
  assert.match(s.call(ann, 'con.review', { id, booth, ok: true }).error, /staff/);
  r = s.call(s.staff, 'con.review', { id, booth, ok: true });
  assert.equal(r.con.list.length, 1);
  assert.ok(ann.notes.some((n) => n.kind === 'convention' && /is in/.test(n.text)));
});

test('talks and hangouts link inside G&B; stamps give the passport XP once', () => {
  const { s, ann, bob, id, ev, open } = setup();
  assert.match(s.call(s.staff, 'con.talk', { id, title: 'Making games', speaker: 'Guts', start: ev.start - D, link: '' }).error, /during/);
  assert.match(s.call(s.staff, 'con.talk', { id, title: 'Making games', speaker: 'Guts', start: ev.start + 60, link: 'https://evil.example' }).error, /Guts&Bolts/);
  assert.ok(s.call(s.staff, 'con.talk', { id, title: 'Making games', speaker: 'Guts', start: ev.start + 60, minutes: 45, link: '#/live' }).ok);
  const r = s.call(s.staff, 'con.hangout', { id, title: 'The lobby', link: '#/forum' });
  assert.equal(r.con.hangouts.length, 1);
  assert.ok(s.call(s.staff, 'con.drop', { id, what: 'hangout', item: r.con.hangouts[0].id }).ok);
  // booths to stamp
  const booths = [];
  for (let i = 0; i < kPassport; i++) {
    const maker = s.signUp('maker' + i), g = s.addGame(maker, 'Game ' + i);
    const b = s.call(maker, 'con.apply', { id, game: g.id, pitch: 'Play it!' }).con.mine.booth;
    s.call(s.staff, 'con.review', { id, booth: b, ok: true });
    booths.push(b);
  }
  assert.match(s.call(bob, 'con.stamp', { id, booth: booths[0] }).error, /hasn't started/);
  open();
  const xp = (bob.levels && bob.levels.xp) || 0;
  let got = 0;
  for (const b of booths) got += s.call(bob, 'con.stamp', { id, booth: b }).got;
  assert.equal(got, kPassportXp);
  assert.equal(bob.levels.xp, xp + kPassportXp);
  assert.equal(s.call(bob, 'con.stamp', { id, booth: booths[0] }).got, 0, 'once');
  const c = s.call(bob, 'con.get', { id }).con;
  assert.equal(c.stamps, kPassport);
  assert.equal(c.passportDone, true);
  assert.equal(c.list[0].visits, 1);
  void ann;
});
