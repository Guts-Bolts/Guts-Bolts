// Round profile pictures in lists are each person's real 2D avatar render
// (website/app/headshots.js), not the flat cartoon head they used to be.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { makeServer } from './helpers.mjs';
import { headshot, wornIds } from '../../website/app/headshots.js';

const read = (p) => readFileSync(new URL(p, import.meta.url), 'utf8');
const app = read('../../website/app/app.js');
const css = read('../../website/app/app.css');
const cpp = read('../../src/server/Server.cpp');

test('items.worn turns the ids people wear into catalog items, for anyone (guests too)', () => {
  const s = makeServer();
  const ann = s.signUp('ann');
  const shirt = s.addGame(ann, 'Red shirt', { kind: 'shirt', meta: { color: [200, 0, 0] } });
  const r = s.call(ann, 'items.worn', { ids: [shirt.id, shirt.id, 'nope', 5] });
  assert.ok(r.ok, r.error);
  assert.deepEqual(r.items.map((i) => i.id), [shirt.id], 'once each; unknown ids and non-strings are left out');
  assert.equal(r.items[0].kind, 'shirt');
  const guest = s.user('c'.repeat(64));
  assert.ok(s.call(guest, 'items.worn', { ids: [shirt.id] }).ok, 'visitors see the pictures too');
  assert.equal(s.call(ann, 'items.worn', { ids: Array.from({ length: 500 }, (_, i) => 'x' + i) }).items.length, 0);
  assert.match(cpp, /name == "items.worn"/, 'the C++ server has it too');
  assert.match(cpp, /"asset.info", "items.worn"/, '... and lets visitors use it');
});

test('forum posts and game comments say what their authors look like', () => {
  const s = makeServer();
  const ann = s.signUp('ann');
  assert.ok(s.call(ann, 'avatar.set', { avatar: { head: [1, 2, 3], torso: [4, 5, 6], leftArm: [1, 1, 1], rightArm: [1, 1, 1], leftLeg: [1, 1, 1], rightLeg: [1, 1, 1] } }).ok);
  const th = s.call(ann, 'forum.post', { board: 'games', title: 'Hi', text: 'Hello there' });
  assert.ok(th.ok, th.error);
  assert.deepEqual(th.thread.by.avatar.head, [1, 2, 3]);
  const t = s.call(ann, 'forum.thread', { thread: th.thread.id });
  assert.ok(t.ok, t.error);
  assert.deepEqual(t.posts[0].by.avatar.head, [1, 2, 3]);
  assert.match(read('../../src/server/ServerForum.cpp'), /\{"partner", isPartner\(\*u\)\}, \{"avatar", u->avatar\}/);
  assert.match(read('../../src/server/ServerSocial.cpp'), /\{"partner", isPartner\(\*u\)\}, \{"avatar", u->avatar\}/);
});

test('headshot markup is a round spot the page fills with the 2D render', () => {
  const h = headshot({ avatar: { head: [1, 2, 3], wearing: ['a', 'b'] } }, 32);
  assert.match(h, /^<span class="gb-headshot" data-headshot="h\d+" style="width:32px;height:32px" role="img" aria-label="Avatar"><\/span>$/);
  assert.deepEqual(wornIds({ avatar: { wearing: ['a', 7, 'b'] } }), ['a', 'b']);
  assert.deepEqual(wornIds({ avatar: { wearing: ['a'] }, wearing: [{ id: 'z', kind: 'shirt' }] }), ['z'], 'items the server already sent win');
  assert.deepEqual(wornIds(null), []);
  assert.match(css, /\.gb-headshot \{[^}]*border-radius: 50%/);
});

test('lists use the 2D render, not the flat cartoon head', () => {
  assert.equal((app.match(/avatarSvg\([^)]*, true\)/g) || []).length, 1, 'no flat heads left in app.js but the no-WebGL fallback');
  assert.match(app, /flatHead: \(av, size, items\) => avatarSvg\(av, size, items, true\)/);
  assert.match(app, /class="feed-pic">\$\{headshot\(p\.user, 44\)\}/, 'My Feed');
  assert.doesNotMatch(app, /feedPictures|loadForumAvatars/, 'the old full-body squeeze and the profile-per-author lookups are gone');
  assert.match(read('../../website/app/groups.js'), /avatarHead: \(p, size\) => headshot\(p, size\)\.s/, 'group channels');
  assert.match(read('../../website/app/channels.js'), /ch-mav">' \+ opts\.avatarHead\(p, 32\) \+ '<i class="ch-dot/, 'members keep their status dot');
  assert.match(read('../../website/app/leaderboards.js'), /headshot\(c, 40\)/);
  assert.match(app, /setupHeadshots\(\{ call,/);
});
