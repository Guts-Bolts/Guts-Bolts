// Watch parties (watch-parties.js): watch a video together in sync, with friends and people the
// host invited, a little chat, and the host in control (unless they let everyone control it).
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { makeServer } from './helpers.mjs';
import { partyPosition, kIdle } from '../watch-parties.js';

function setup() {
  const s = makeServer();
  const host = s.signUp('host'), pal = s.signUp('pal'), other = s.signUp('other'), stranger = s.signUp('stranger');
  for (const [a, b] of [[host, pal], [host, other]]) { a.friends.push(b.id); b.friends.push(a.id); }
  s.videoInit();
  const v = { id: 'v1', by: other.id, title: 'Speedrun', text: '', tags: [], cat: 'gaming', state: 'ready', at: 1, secs: 300, key: 'k', views: 0, likes: [], comments: [] };
  s.videos.set(v.id, v);
  return { s, host, pal, other, stranger, v };
}

test('where the video should be: paused stays put, playing moves on', () => {
  assert.equal(partyPosition({ playing: false, pos: 12, at: 0 }, 99000), 12);
  assert.equal(partyPosition({ playing: true, pos: 12, at: 1000 }, 4000), 15);
});

test('friends join, strangers can\'t (until invited), the host controls the video', () => {
  const { s, host, pal, other, stranger, v } = setup();
  assert.match(s.call(host, 'watch.make', { kind: 'video', what: 'nope' }).error, /can't be watched/);
  let r = s.call(host, 'watch.make', { kind: 'video', what: v.id });
  assert.ok(r.ok, r.error);
  const id = r.party.id;
  assert.equal(r.party.watching.title, 'Speedrun');
  assert.equal(r.party.watching.secs, 300);
  assert.ok(s.call(pal, 'watch.join', { id }).ok);
  assert.match(s.call(stranger, 'watch.join', { id }).error, /friends/);
  assert.match(s.call(stranger, 'watch.get', { id }).error, /friends/);
  // the host plays from 30 seconds
  r = s.call(host, 'watch.sync', { id, playing: true, pos: 30 });
  assert.ok(r.ok, r.error);
  r = s.call(pal, 'watch.get', { id });
  assert.equal(r.party.state.playing, true);
  assert.ok(r.party.state.should >= 30 && r.party.state.should < 32);
  assert.match(s.call(pal, 'watch.sync', { id, playing: false, pos: 0 }).error, /host controls/);
  assert.ok(s.call(host, 'watch.set', { id, anyone: true }).ok);
  assert.ok(s.call(pal, 'watch.sync', { id, playing: false, pos: 40 }).ok);
  assert.equal(s.call(host, 'watch.get', { id }).party.state.should, 40);
  assert.match(s.call(host, 'watch.sync', { id, playing: true, pos: -5 }).error, /place in the video/);
  // invites: friends only; the invite lets a non-member in
  assert.match(s.call(host, 'watch.invite', { id, who: [stranger.userId] }).error, /friends/);
  r = s.call(host, 'watch.invite', { id, who: [other.userId] });
  assert.deepEqual(r.invited, [other.userId]);
  assert.ok(other.notes.some((n) => n.kind === 'watchparty' && n.about === id));
  assert.ok(s.call(other, 'watch.join', { id }).ok);
  assert.equal(s.call(other, 'watch.mine', {}).parties.length, 1);
});

test('chat, leaving, ending, and idle parties tidy themselves away', () => {
  const { s, host, pal, v } = setup();
  const id = s.call(host, 'watch.make', { kind: 'video', what: v.id }).party.id;
  assert.match(s.call(pal, 'watch.say', { id, text: 'hi' }).error, /Join/);
  s.call(pal, 'watch.join', { id });
  assert.ok(s.call(pal, 'watch.say', { id, text: 'this part is great' }).ok);
  let r = s.call(host, 'watch.get', { id, after: 0 });
  assert.equal(r.chat.length, 1);
  assert.equal(r.chat[0].text, 'this part is great');
  assert.equal(s.call(host, 'watch.get', { id, after: r.chat[0].n }).chat.length, 0);
  assert.ok(r.party.people.find((x) => x.id === host.id).here);
  assert.ok(s.call(pal, 'watch.leave', { id }).ok);
  assert.equal(s.call(host, 'watch.get', { id }).party.people.length, 1);
  assert.match(s.call(pal, 'watch.end', { id }).error, /host/);
  s.parties.get(id).last -= kIdle + 1;
  assert.match(s.call(host, 'watch.get', { id }).error, /ended/);
  const id2 = s.call(host, 'watch.make', { kind: 'video', what: v.id }).party.id;
  assert.ok(s.call(host, 'watch.end', { id: id2 }).ok);
  assert.match(s.call(host, 'watch.get', { id: id2 }).error, /ended/);
});
