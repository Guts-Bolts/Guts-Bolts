// Shared ban lists (worker/banlists.js): other creators can use a list in their games but never
// change it, players are told where a ban came from, and one bad list owner can't ban people
// everywhere (a day's wait before new bans reach other games, a daily cap, "let in anyway",
// and the list stops working for others when sharing is off or its owner is banned).
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { makeServer } from './helpers.mjs';
import { kFollowDelay, kSharedPerDay } from '../banlists.js';

function setup() {
  const s = makeServer();
  const ann = s.signUp('ann'), bob = s.signUp('bob'), cat = s.signUp('cat'), dan = s.signUp('dan');
  const annGame = s.addGame(ann, 'Ann Obby'), catGame = s.addGame(cat, 'Cat Racer');
  const id = s.call(ann, 'banlist.create', { name: 'Known cheaters' }).list.id;
  assert.ok(s.call(ann, 'game.banLists', { game: annGame.id, lists: [id] }).ok);
  return { s, ann, bob, cat, dan, annGame, catGame, id };
}
const age = (s, id, who, secs) => { const e = s.banLists.get(id).entries.find((x) => x.who === who.id); e.at -= secs; };

test('only shared lists can be used by other creators, and only the owner can share', () => {
  const { s, ann, cat, catGame, id } = setup();
  assert.match(s.call(cat, 'game.banLists', { game: catGame.id, lists: [id] }).error, /own, were added to, or that their owner shared/);
  assert.equal(s.call(cat, 'banlist.get', { id }).ok, false, 'not shared: strangers can\'t even see it');
  assert.equal(s.call(cat, 'banlist.shared', {}).lists.length, 0);
  assert.match(s.call(cat, 'banlist.publish', { id, on: true }).error, /isn't yours/);
  const pub = s.call(ann, 'banlist.publish', { id, on: true });
  assert.ok(pub.ok, pub.error);
  assert.equal(pub.list.shared, true);
  assert.equal(pub.list.log[0].did, 'publish');
  const found = s.call(cat, 'banlist.shared', { q: 'cheat' });
  assert.deepEqual(found.lists.map((l) => l.id), [id]);
  assert.equal(s.call(cat, 'banlist.shared', { q: 'nothing like it' }).lists.length, 0);
  assert.ok(s.call(cat, 'game.banLists', { game: catGame.id, lists: [id] }).ok);
  assert.equal(s.call(ann, 'banlist.get', { id }).list.followers, 1, 'the owner sees a count of other games, not which');
  assert.deepEqual(s.call(ann, 'banlist.get', { id }).list.games.map((g) => g.name), ['Ann Obby']);
});

test('people using a shared list see its outside, never who is on it, and can\'t change it', () => {
  const { s, ann, bob, cat, id } = setup();
  s.call(ann, 'banlist.publish', { id, on: true });
  s.call(ann, 'banlist.add', { id, who: 'bob', reason: 'Speed hacking' });
  const seen = s.call(cat, 'banlist.get', { id });
  assert.ok(seen.ok, seen.error);
  assert.equal(seen.list.bans, 1);
  assert.equal(seen.list.entries, undefined);
  assert.equal(seen.list.log, undefined);
  assert.equal(seen.list.role, '');
  for (const [op, args] of [['banlist.add', { who: 'dan', reason: 'x' }], ['banlist.remove', { who: 'bob' }], ['banlist.rename', { name: 'Mine' }],
    ['banlist.share', { who: 'cat' }], ['banlist.publish', { on: false }], ['banlist.delete', {}]])
    assert.equal(s.call(cat, op, Object.assign({ id }, args)).ok, false, op + ' is the list team\'s');
  assert.equal(s.banLists.get(id).entries.length, 1);
});

test('a new ban reaches other creators\' games only after a day, and says where it came from', () => {
  const { s, ann, bob, cat, annGame, catGame, id } = setup();
  s.call(ann, 'banlist.publish', { id, on: true });
  s.call(cat, 'game.banLists', { game: catGame.id, lists: [id] });
  assert.ok(s.call(ann, 'banlist.add', { id, who: 'bob', reason: 'Speed hacking' }).ok);
  assert.equal(s.call(bob, 'servers.play', { game: annGame.id }).ok, false, 'at once in the list team\'s own games');
  assert.ok(s.call(bob, 'servers.play', { game: catGame.id }).ok, 'not yet in someone else\'s');
  age(s, id, bob, kFollowDelay + 1);
  const play = s.call(bob, 'servers.play', { game: catGame.id });
  assert.equal(play.ok, false);
  assert.match(play.error, /Reason: Speed hacking\. It came from the shared ban list "Known cheaters" by ann/);
  const check = s.call(bob, 'banlist.check', { game: catGame.id });
  assert.equal(check.ban.shared, true);
  assert.equal(check.ban.owner.name, 'ann');
  assert.equal(s.call(bob, 'banlist.check', { game: annGame.id }).ban.shared, false);
});

test('the game\'s creator can let someone in anyway, and hears about appeals', () => {
  const { s, ann, bob, cat, dan, catGame, id } = setup();
  s.call(ann, 'banlist.publish', { id, on: true });
  s.call(cat, 'game.banLists', { game: catGame.id, lists: [id] });
  s.call(ann, 'banlist.add', { id, who: 'bob', reason: 'Speed hacking' });
  age(s, id, bob, kFollowDelay + 1);
  assert.equal(s.call(bob, 'servers.play', { game: catGame.id }).ok, false);
  const before = (cat.notes || []).length;
  assert.ok(s.call(bob, 'banlist.appeal', { game: catGame.id, text: 'That was my little brother, sorry.' }).ok);
  assert.ok((cat.notes || []).length > before, 'the game\'s creator is told');
  assert.match(s.call(dan, 'game.letIn', { game: catGame.id, who: 'bob' }).error, /Only the game's creator/);
  const r = s.call(cat, 'game.letIn', { game: catGame.id, who: 'bob' });
  assert.ok(r.ok, r.error);
  assert.deepEqual(r.passes.map((p) => p.name), ['bob']);
  assert.ok(s.call(bob, 'servers.play', { game: catGame.id }).ok, 'let in');
  assert.equal(s.banLists.get(id).entries.length, 1, 'still on the list everywhere else');
  assert.ok(s.call(cat, 'game.letIn', { game: catGame.id, who: 'bob', remove: true }).ok);
  assert.equal(s.call(bob, 'servers.play', { game: catGame.id }).ok, false);
});

test('a pass only works against someone else\'s list, not the creator\'s own', () => {
  const { s, ann, bob, annGame, id } = setup();
  s.call(ann, 'banlist.add', { id, who: 'bob', reason: 'Spam' });
  assert.ok(s.call(ann, 'game.letIn', { game: annGame.id, who: 'bob' }).ok);
  assert.equal(s.call(bob, 'servers.play', { game: annGame.id }).ok, false, 'take them off your own list instead');
});

test('turning sharing off, or the owner being banned, stops the list in other games at once', () => {
  const { s, ann, bob, cat, catGame, annGame, id } = setup();
  s.call(ann, 'banlist.publish', { id, on: true });
  s.call(cat, 'game.banLists', { game: catGame.id, lists: [id] });
  s.call(ann, 'banlist.add', { id, who: 'bob', reason: 'Speed hacking' });
  age(s, id, bob, kFollowDelay + 1);
  assert.equal(s.call(bob, 'servers.play', { game: catGame.id }).ok, false);
  ann.banned = true;
  assert.ok(s.call(bob, 'servers.play', { game: catGame.id }).ok, 'a banned owner\'s list stops working for others');
  assert.equal(s.call(cat, 'banlist.shared', {}).lists.length, 0);
  ann.banned = false;
  assert.ok(s.call(ann, 'banlist.publish', { id, on: false }).ok);
  assert.ok(s.call(bob, 'servers.play', { game: catGame.id }).ok, 'sharing off: gone from other games');
  assert.equal(s.call(bob, 'servers.play', { game: annGame.id }).ok, false, 'still works in the team\'s own games');
  assert.ok(s.call(cat, 'game.banLists', { game: catGame.id, lists: [id] }).ok, 'cat can keep it on their list (it does nothing) or take it off');
});

test('staff can turn a shared list off', () => {
  const { s, ann, id } = setup();
  s.call(ann, 'banlist.publish', { id, on: true });
  const r = s.call(s.staff, 'banlist.publish', { id, on: false });
  assert.ok(r.ok, r.error);
  assert.equal(r.list.shared, false);
});

test('a shared list can add only so many bans a day', () => {
  const { s, ann, id } = setup();
  s.call(ann, 'banlist.publish', { id, on: true });
  for (let i = 0; i < kSharedPerDay; i++) {
    s.signUp('p' + i);
    const r = s.call(ann, 'banlist.add', { id, who: 'p' + i, reason: 'Griefing' });
    assert.ok(r.ok, r.error);
  }
  s.signUp('late');
  assert.match(s.call(ann, 'banlist.add', { id, who: 'late', reason: 'Griefing' }).error, /bans a day at most/);
  for (const e of s.banLists.get(id).entries) e.at -= 86401;
  assert.ok(s.call(ann, 'banlist.add', { id, who: 'late', reason: 'Griefing' }).ok, 'the next day is fine');
});
