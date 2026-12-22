// Personal spaces (personal-spaces.js): your own room with your items, games and achievements,
// who can visit, likes, visitors and inviting friends over.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { makeServer } from './helpers.mjs';

function setup() {
  const s = makeServer();
  const ann = s.signUp('ann'), pal = s.signUp('pal'), stranger = s.signUp('stranger');
  ann.friends.push(pal.id); pal.friends.push(ann.id);
  const hat = { id: 'hat-1', num: 9001, kind: 'hat', name: 'Golden Bolt', creator: s.staff.id, created: 1, price: 10, sales: 1, meta: {} };
  s.assets.set(hat.id, hat);
  ann.owned.push(hat.id);
  const g = s.addGame(ann, 'Ann\'s Obby');
  return { s, ann, pal, stranger, hat, g };
}

test('set up your space with things you own and games you made', () => {
  const { s, ann, pal, hat, g } = setup();
  let r = s.call(ann, 'space.get', { id: ann.userId });
  assert.ok(r.ok, r.error);
  assert.equal(r.space.theme, 'workshop');
  assert.equal(r.space.mine, true);
  assert.match(s.call(ann, 'space.set', { items: ['nope'] }).error, /own/);
  assert.match(s.call(ann, 'space.set', { games: [s.addGame(pal, 'Not mine').id] }).error, /made/);
  assert.match(s.call(ann, 'space.set', { theme: 'castle' }).error, /looks/);
  r = s.call(ann, 'space.set', { theme: 'neon', motto: 'Welcome in!', items: [hat.id], games: [g.id] });
  assert.ok(r.ok, r.error);
  assert.equal(r.space.items[0].name, 'Golden Bolt');
  assert.equal(r.space.games[0].name, 'Ann\'s Obby');
  assert.equal(r.space.motto, 'Welcome in!');
  // something you sold leaves the shelf by itself
  ann.owned = [];
  assert.equal(s.call(pal, 'space.get', { id: ann.userId }).space.items.length, 0);
});

test('who can visit, visits counted once a day, likes and invites', () => {
  const { s, ann, pal, stranger } = setup();
  assert.ok(s.call(s.user('c'.repeat(64)), 'space.get', { id: ann.userId }).ok, 'guests can look at open spaces');
  s.call(pal, 'space.get', { id: ann.userId });
  s.call(pal, 'space.get', { id: ann.userId });
  let mine = s.call(ann, 'space.get', { id: ann.userId }).space;
  assert.equal(mine.visits, 1);
  assert.equal(mine.guests[0].name, 'pal');
  assert.ok(s.call(pal, 'space.like', { id: ann.userId, on: true }).space.liked);
  assert.equal(s.call(ann, 'space.get', { id: ann.userId }).space.likes, 1);
  assert.match(s.call(ann, 'space.like', { id: ann.userId }).error, /own space/);
  s.call(ann, 'space.set', { who: 'friends' });
  assert.match(s.call(stranger, 'space.get', { id: ann.userId }).error, /friends/);
  assert.ok(s.call(pal, 'space.get', { id: ann.userId }).ok);
  s.call(ann, 'space.set', { who: 'nobody' });
  assert.match(s.call(pal, 'space.get', { id: ann.userId }).error, /closed/);
  assert.ok(s.call(ann, 'space.get', { id: ann.userId }).ok, 'you can always see your own');
  assert.match(s.call(ann, 'space.invite', { who: [stranger.userId] }).error, /friends/);
  const r = s.call(ann, 'space.invite', { who: [pal.userId] });
  assert.deepEqual(r.invited, [pal.userId]);
  assert.ok(pal.notes.some((n) => n.kind === 'space' && n.about === String(ann.userId)));
});
