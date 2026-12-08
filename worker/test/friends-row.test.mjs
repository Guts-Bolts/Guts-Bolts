// The friends row with the Join/Chat card (website/app/friendsrow.js) on Home and the Friends page.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { sortFriends, friendsRowBox, friendCard } from '../../website/app/friendsrow.js';

const app = readFileSync(new URL('../../website/app/app.js', import.meta.url), 'utf8');
const index = readFileSync(new URL('../../website/app/index.html', import.meta.url), 'utf8');
const chat = readFileSync(new URL('../../website/app/chatdock.js', import.meta.url), 'utf8');
const cpp = readFileSync(new URL('../../src/server/ServerFriends.cpp', import.meta.url), 'utf8');
const server = readFileSync(new URL('../../worker/server.js', import.meta.url), 'utf8');

const friend = (id, name, extra = {}) => ({ id: 'acc' + id, userId: id, username: name, name, online: false, ...extra });

test('playing friends come first, then online, then offline', () => {
  const list = sortFriends([friend(1, 'Zed'), friend(2, 'Bob', { online: true }),
    friend(3, 'Ann', { online: true, playing: { game: 'g1', title: 'Obby', session: 's1' } }), friend(4, 'Al')]);
  assert.deepEqual(list.map((p) => p.username), ['Ann', 'Bob', 'Al', 'Zed']);
});

test('the row has badges, game names and the Add Friends circle with requests', () => {
  const box = friendsRowBox([friend(1, 'Ann', { online: true, playing: { game: 'g1', title: 'Obby', session: 's1' } }),
    friend(2, 'Bob', { online: true }), friend(3, 'Cy')], { requests: 3 });
  assert.match(box, /Friends \(3\)/);
  assert.match(box, /Add Friends/);
  assert.match(box, /class="fr-count"[^>]*>3</);
  assert.match(box, /fr-badge playing/);
  assert.match(box, /fr-badge online/);
  assert.match(box, /class="fr-game">Obby</);
  assert.equal((box.match(/fr-badge/g) || []).length, 2);   // nothing on offline friends
});

test('the card: Join when you can, Can\'t join when privacy says no, always Chat and View Profile', () => {
  const join = friendCard(friend(1, 'Ann', { online: true, playing: { game: 'g1', title: 'Obby', session: 's1' } }));
  assert.match(join, /<b>Ann<\/b> is playing/);
  assert.match(join, /data-act="joinServer" data-id="g1" data-name="Obby" data-server="s1">Join</);
  assert.match(join, /data-fr-chat="acc1">Chat</);
  assert.match(join, /href="#\/user\/1">View Profile/);
  assert.match(friendCard(friend(2, 'Bob', { playing: { game: 'g2', title: 'Tag', session: null } })), /Can't join/);
  assert.match(friendCard(friend(3, 'Cy', { playing: { game: 'g3', title: 'Race', session: 's3', full: true } })), /disabled[^>]*>Full</);
  const online = friendCard(friend(4, 'Dee', { online: true }));
  assert.doesNotMatch(online, /joinServer/);
  assert.match(online, /Online/);
});

test('names and titles are escaped', () => {
  const p = friend(1, '<b>x</b>', { playing: { game: 'g"1', title: '<script>', session: 's1' } });
  for (const out of [friendsRowBox([p]), friendCard(p)]) {
    assert.doesNotMatch(out, /<script>|<b>x<\/b>/);
    assert.match(out, /&lt;script&gt;/);
  }
});

test('the page, chat panel and both servers are wired up', () => {
  assert.match(index, /friendsrow\.css/);
  assert.match(app, /friendsRowBox\(friends/);
  assert.equal((app.match(/mountFriendsRow\(/g) || []).length, 2);   // Home and the Friends page
  assert.match(chat, /export async function chatWith/);
  assert.match(server, /avatar: u\.avatar \|\| null, wearing: this\.wornItems\(u\)/);
  assert.match(cpp, /f\["avatar"\] = u->avatar;/);
  assert.match(cpp, /f\["wearing"\] = worn;/);
});
