// Close friends: pinned friends, "played with recently" and playtime milestones
// (worker/close-friends.js; src/server/ServerCloseFriends.cpp has the same rules).
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { makeServer } from './helpers.mjs';
import { kMaxPinned, kMaxStay } from '../close-friends.js';

const befriend = (s, a, b) => { a.friends.push(b.id); b.friends.push(a.id); s.saveUser(a, b); };

test('pinned friends come first, only friends can be pinned, and unfriending unpins', () => {
  const s = makeServer();
  const ann = s.signUp('ann'), bob = s.signUp('bob'), cat = s.signUp('cat'), dan = s.signUp('dan');
  befriend(s, ann, bob); befriend(s, ann, cat);
  assert.deepEqual(s.call(ann, 'friends.list').friends.map((f) => f.name), ['bob', 'cat']);
  const r = s.call(ann, 'friends.pin', { user: 'cat' });
  assert.ok(r.ok, r.error);
  assert.deepEqual(r.pinned, [cat.id]);
  const list = s.call(ann, 'friends.list').friends;
  assert.deepEqual(list.map((f) => f.name), ['cat', 'bob'], 'cat is pinned, so first');
  assert.equal(list[0].pinned, true);
  assert.equal(list[1].pinned, undefined);
  assert.match(s.call(ann, 'friends.pin', { user: 'dan' }).error, /only pin your friends/);
  assert.ok(s.call(ann, 'friends.pin', { user: 'cat', on: false }).ok);
  assert.deepEqual(s.call(ann, 'friends.list').friends.map((f) => f.name), ['bob', 'cat']);
  assert.ok(s.call(ann, 'friends.pin', { user: 'bob' }).ok);
  assert.ok(s.call(ann, 'friends.remove', { user: bob.id }).ok);
  assert.deepEqual(ann.social.pinned, [], 'unfriended: unpinned');
  assert.equal(dan.social, undefined);
});

test('at most 10 pinned friends', () => {
  const s = makeServer();
  const ann = s.signUp('ann');
  const pals = Array.from({ length: kMaxPinned + 1 }, (_, i) => s.signUp('pal' + i));
  for (const p of pals) befriend(s, ann, p);
  for (const p of pals.slice(0, kMaxPinned)) assert.ok(s.call(ann, 'friends.pin', { user: p.id }).ok);
  assert.match(s.call(ann, 'friends.pin', { user: pals[kMaxPinned].id }).error, /up to 10/);
});

function relay(s) {
  s.checkRequest = (req) => ({ me: s.users.get(req.account), args: req.args || {}, opName: req.op });
  const conn = () => {
    const sent = [];
    const c = { id: Math.random().toString(16).slice(2, 10), mode: 'request', ws: { send: (m) => sent.push(JSON.parse(m)), close() {} }, sent };
    s.conns.set(c.id, c);
    return c;
  };
  const host = (u, game) => { const c = conn(); s.onMessage(c, JSON.stringify({ op: 'relay.host', account: u.id, args: { game } })); return c; };
  const join = (u, h) => {
    const j = conn();
    s.onMessage(j, JSON.stringify({ op: 'relay.join', account: u.id, args: { session: h.session } }));
    assert.equal(j.mode, 'pending');
    s.relayAccept(conn(), j.ticket);
    assert.equal(j.mode, 'pipe');
    return j;
  };
  return { host, join };
}

test('playing in the same server puts you on each other\'s "played with recently" list', () => {
  const s = makeServer();
  const ann = s.signUp('ann'), bob = s.signUp('bob'), cat = s.signUp('cat');
  const g = s.addGame(ann, 'Ann Land');
  const { host, join } = relay(s);
  const h = host(ann, g.id);
  join(bob, h);
  join(cat, h);
  const r = s.call(bob, 'friends.recent');
  assert.ok(r.ok, r.error);
  assert.deepEqual(r.people.map((p) => p.name), ['cat', 'ann'], 'newest first');
  assert.deepEqual(r.people[0].game, { id: g.id, name: 'Ann Land' });
  assert.equal(r.people[0].friend, false);
  assert.deepEqual(s.call(ann, 'friends.recent').people.map((p) => p.name), ['cat', 'bob']);
  // Blocked people drop off the list.
  assert.ok(s.call(bob, 'block.add', { user: cat.id }).ok);
  assert.deepEqual(s.call(bob, 'friends.recent').people.map((p) => p.name), ['ann']);
});

test('time in a server counts, with a cap per stay, and milestones ring once', () => {
  const s = makeServer();
  const ann = s.signUp('ann'), bob = s.signUp('bob');
  const g = s.addGame(ann, 'Ann Land');
  const { host, join } = relay(s);
  const h = host(ann, g.id);
  const j = join(bob, h);
  j.playingSince -= 2 * 3600 + 30;   // (as if bob joined two hours ago)
  s.drop(j.id);
  const prof = s.call(ann, 'profile', { id: String(bob.userId) });
  assert.deepEqual(prof.playtime, { hours: 2, milestone: 1 });
  const notes = (bob.notes || []).filter((n) => n.kind === 'milestone');
  assert.equal(notes.length, 1);
  assert.match(notes[0].text, /1 hour on Guts&Bolts/);
  // A computer left on for a week counts for 12 hours at most.
  s.addPlaytime(bob.id, 7 * 86400);
  assert.equal(bob.social.secs, 2 * 3600 + 30 + kMaxStay);
  assert.deepEqual(s.call(bob, 'profile', { id: String(bob.userId) }).playtime, { hours: 14, milestone: 10 });
  assert.equal((bob.notes || []).filter((n) => n.kind === 'milestone').length, 2, '10 hours rang once');
  // The host's own time counts when the server closes.
  h.playingSince -= 3700;
  s.drop(h.id);
  assert.equal(s.call(ann, 'profile', { id: String(ann.userId) }).playtime.milestone, 1);
});

test('milestone notes can be muted', () => {
  const s = makeServer();
  const bob = s.signUp('bob');
  assert.ok(s.call(bob, 'notes.mute', { kind: 'milestone', muted: true }).ok);
  s.addPlaytime(bob.id, 3600);
  assert.equal((bob.notes || []).filter((n) => n.kind === 'milestone').length, 0);
  assert.deepEqual(bob.social.miles, [1], 'still passed, just no bell');
});
