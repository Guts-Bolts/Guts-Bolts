// Finding games (discover.js): Game of the Day, Surprise me, hidden gems, popular with your
// friends, and game lists people make.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { makeServer } from './helpers.mjs';
import { dayHash, pickForDay, openToAll, isGem } from '../discover.js';

const guest = (s) => s.user('c'.repeat(64));
const befriend = (a, b) => { a.friends.push(b.id); b.friends.push(a.id); };

test('the day hash is FNV-1a (the C++ server must pick the same game)', () => {
  assert.equal(dayHash(''), 0x811c9dc5);
  assert.equal(dayHash('a'), 0xe40c292c);
  assert.equal(dayHash('gotd-20000'), dayHash('gotd-20000'));
});

test('Game of the Day: same game all day, only public all-ages games, good ones first, no repeats', () => {
  const s = makeServer();
  const ann = s.signUp('ann');
  const meh = s.addGame(ann, 'Meh');
  const good = s.addGame(ann, 'Good', { likes: 9, dislikes: 1, plays: 50 });
  s.addGame(ann, 'Private', { access: 'friends', likes: 50, plays: 900 });
  s.addGame(ann, 'Gory', { rating: 'strong', likes: 50, plays: 900 });
  s.addGame(ann, 'Pending', { review: 'pending', likes: 50, plays: 900 });
  const r1 = s.call(guest(s), 'discover.today');
  assert.ok(r1.ok, r1.error);
  assert.equal(r1.game.id, good.id, 'the only good, open game');
  assert.equal(s.call(ann, 'discover.today').game.id, good.id, 'the same for everybody');
  assert.equal(r1.next, (r1.day + 1) * 86400);
  // tomorrow it can't be the same one again
  assert.equal(pickForDay([meh, good], r1.day + 1, [good.id]), meh.id);
  assert.equal(pickForDay([], 5, []), '');
  // it stops being public: a new pick
  good.access = 'private';
  assert.equal(s.call(ann, 'discover.today').game.id, meh.id);
  assert.ok(!openToAll(good));
});

test('staff can pick the Game of the Day; others cannot', () => {
  const s = makeServer();
  const ann = s.signUp('ann');
  s.addGame(ann, 'Good', { likes: 9, plays: 50 });
  const pick = s.addGame(ann, 'Staff pick');
  const gory = s.addGame(ann, 'Gory', { rating: 'extreme' });
  assert.match(s.call(ann, 'discover.pick', { game: pick.id }).error, /staff/);
  assert.match(s.call(s.staff, 'discover.pick', { game: gory.id }).error, /everybody/);
  assert.ok(s.call(s.staff, 'discover.pick', { game: pick.id }).ok);
  const r = s.call(ann, 'discover.today');
  assert.equal(r.game.id, pick.id);
  assert.equal(r.staffPick, true);
  assert.ok(s.call(s.staff, 'discover.pick', { game: pick.id, when: 'tomorrow' }).ok);
  assert.ok(s.call(s.staff, 'discover.pick', { game: '' }).ok, 'back to picking by itself');
  assert.equal(s.call(ann, 'discover.today').staffPick, false);
});

test('Surprise me and hidden gems', () => {
  const s = makeServer();
  const ann = s.signUp('ann'), bob = s.signUp('bob');
  assert.match(s.call(bob, 'discover.random').error, /no games/);
  const gem = s.addGame(ann, 'Gem', { likes: 8, dislikes: 0, plays: 20 });
  s.addGame(ann, 'Famous', { likes: 80, dislikes: 2, plays: 5000 });
  s.addGame(ann, 'Disliked', { likes: 1, dislikes: 9, plays: 20 });
  s.addGame(ann, 'Featured', { likes: 8, plays: 20, featured: 5 });
  s.addGame(ann, 'Secret gem', { likes: 8, plays: 20, access: 'private' });
  const mine = s.addGame(bob, 'Mine', { likes: 8, plays: 20 });
  assert.ok(isGem(gem));
  const gems = s.call(guest(s), 'discover.gems').assets.map((a) => a.name);
  assert.deepEqual(gems.sort(), ['Gem', 'Mine']);
  for (let i = 0; i < 20; i++) {
    const r = s.call(bob, 'discover.random', { gem: true });
    assert.equal(r.game.id, gem.id, 'only gems, never your own');
    assert.notEqual(s.call(bob, 'discover.random').game.id, mine.id);
  }
  assert.ok(s.call(guest(s), 'discover.random').ok, 'guests too');
});

test('popular with your friends respects privacy, blocks and bans', () => {
  const s = makeServer();
  const me = s.signUp('me'), ann = s.signUp('ann'), bob = s.signUp('bob'), cat = s.signUp('cat'), dan = s.signUp('dan'), eve = s.signUp('eve');
  const maker = s.signUp('maker');
  const g1 = s.addGame(maker, 'One'), g2 = s.addGame(maker, 'Two'), g3 = s.addGame(maker, 'Three'), g4 = s.addGame(maker, 'Private', { access: 'private' });
  for (const f of [ann, bob, cat, dan, eve]) befriend(me, f);
  ann.recent = [g1.id, g2.id]; bob.recent = [g1.id]; bob.favorites = [g1.id, g4.id];
  cat.recent = [g3.id]; cat.privacy = { status: 'nobody' };
  dan.recent = [g3.id]; dan.banned = true;
  eve.recent = [g3.id]; me.blocked = [eve.id];
  const r = s.call(me, 'discover.friends');
  assert.ok(r.ok, r.error);
  assert.deepEqual(r.games.map((g) => [g.name, g.friendCount]), [['One', 2], ['Two', 1]]);
  assert.deepEqual(r.games[0].friends.map((f) => f.name).sort(), ['ann', 'bob']);
  assert.deepEqual(s.call(guest(s), 'discover.friends').games, []);
});

test('game lists: make, share, edit, hidden games, limits and who can change them', () => {
  const s = makeServer();
  const ann = s.signUp('ann'), bob = s.signUp('bob');
  const g1 = s.addGame(bob, 'Obby 1'), g2 = s.addGame(bob, 'Obby 2'), secret = s.addGame(bob, 'Secret', { access: 'private' });
  assert.match(s.call(guest(s), 'gamelist.make', { title: 'x' }).error, /Sign up/);
  assert.match(s.call(ann, 'gamelist.make', { title: '  ' }).error, /name/);
  assert.match(s.call(ann, 'gamelist.make', { title: 'x', games: [secret.id] }).error, /private/);
  let r = s.call(ann, 'gamelist.make', { title: 'Best obbies', text: 'My favourites', games: [g1.id, g1.id, g2.id] });
  assert.ok(r.ok, r.error);
  const id = r.list.id;
  assert.deepEqual(r.list.games.map((g) => g.name), ['Obby 1', 'Obby 2'], 'no repeats');
  assert.equal(r.list.mine, true);
  // anyone can look, and it's in the public lists
  r = s.call(guest(s), 'gamelist.get', { id });
  assert.equal(r.list.count, 2);
  assert.equal(r.list.mine, false);
  assert.equal(r.list.views, 1);
  assert.equal(s.call(guest(s), 'gamelist.list').lists.length, 1);
  // a game going private is hidden from people who can't play it
  g2.access = 'private';
  r = s.call(guest(s), 'gamelist.get', { id });
  assert.equal(r.list.count, 1);
  assert.equal(r.list.hidden, 1);
  g2.access = 'public';
  // only the maker changes it
  assert.match(s.call(bob, 'gamelist.add', { id, game: g1.id }).error, /Only the person/);
  r = s.call(ann, 'gamelist.edit', { id, games: [g2.id, g1.id], visibility: 'unlisted' });
  assert.deepEqual(r.list.games.map((g) => g.name), ['Obby 2', 'Obby 1'], 'reordered');
  assert.equal(s.call(guest(s), 'gamelist.list').lists.length, 0, 'unlisted lists are not on the page');
  assert.ok(s.call(guest(s), 'gamelist.get', { id }).ok, 'but open with the link');
  r = s.call(ann, 'gamelist.remove', { id, game: g2.id });
  assert.equal(r.list.count, 1);
  r = s.call(ann, 'gamelist.mine', { game: g1.id });
  assert.equal(r.lists[0].has, true);
  // staff can delete anyone's; others can't
  assert.match(s.call(bob, 'gamelist.delete', { id }).error, /Only the person/);
  assert.ok(s.call(s.staff, 'gamelist.delete', { id }).ok);
  assert.match(s.call(ann, 'gamelist.get', { id }).error, /isn't there/);
  // too many games
  const many = Array.from({ length: 51 }, (_, i) => s.addGame(bob, 'G' + i).id);
  assert.match(s.call(ann, 'gamelist.make', { title: 'Big', games: many }).error, /up to 50/);
  // a banned maker's lists disappear
  r = s.call(ann, 'gamelist.make', { title: 'Mine', games: [g1.id] });
  ann.banned = true;
  assert.match(s.call(bob, 'gamelist.get', { id: r.list.id }).error, /isn't there/);
});
