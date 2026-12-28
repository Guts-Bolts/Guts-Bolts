// Live chat polish (0.8.4, worker/streams.js): pin a line on top, quick reactions, badges for the
// streamer and staff, and the Shorts feed's new buttons (website/app/shorts.js).
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { makeServer } from './helpers.mjs';
import { REACT_KINDS } from '../streams.js';

const read = (p) => readFileSync(new URL('../../' + p, import.meta.url), 'utf8');
const JPG = Buffer.concat([Buffer.from([0xff, 0xd8, 0xff, 0xe0]), Buffer.alloc(60, 3)]).toString('base64');
const bucket = () => { const f = new Map(); return { async put(k, b) { f.set(k, b); }, async get() { return null; }, async delete(k) { f.delete(k); } }; };

function setup() {
  const s = makeServer({ DOWNLOADS: bucket() });
  const ann = s.signUp('ann'), bob = s.signUp('bob'), cat = s.signUp('cat');
  const was = s.isVerified.bind(s);
  s.isVerified = (u) => u.id === ann.id || was(u);
  const live = s.call(ann, 'stream.start', { title: 'Speed building', cat: 'gaming', thumb: JPG });
  assert.ok(live.ok, live.error);
  return { s, ann, bob, cat, id: live.stream.id };
}

test('the streamer pins a chat line; deleting it or timing its writer out unpins it', () => {
  const { s, ann, bob, cat, id } = setup();
  const line = s.call(bob, 'stream.chat', { id, text: 'first!' }).chat;
  assert.match(s.call(cat, 'stream.pin', { id, chat: line.id }).error, /streamer or staff/);
  let r = s.call(ann, 'stream.pin', { id, chat: line.id });
  assert.ok(r.ok, r.error);
  assert.equal(r.stream.pin.text, 'first!');
  assert.equal(r.stream.pin.by.name, 'bob');
  assert.equal(s.call(cat, 'stream.get', { id }).stream.pin.id, line.id, 'everyone sees it');
  assert.equal(s.call(ann, 'stream.pin', { id, chat: '' }).stream.pin, null, 'unpinned');
  s.call(ann, 'stream.pin', { id, chat: line.id });
  assert.ok(s.call(ann, 'stream.timeout', { id, user: bob.id }).ok);
  assert.equal(s.call(cat, 'stream.get', { id }).stream.pin, null);
  const two = s.call(cat, 'stream.chat', { id, text: 'nice build' }).chat;
  s.call(s.staff, 'stream.pin', { id, chat: two.id });
  assert.ok(s.call(cat, 'stream.unchat', { id, chat: two.id }).ok);
  assert.equal(s.call(ann, 'stream.get', { id }).stream.pin, null);
  assert.match(s.call(ann, 'stream.pin', { id, chat: 'gone' }).error, /isn't there/);
});

test('quick reactions add up while it\'s live', () => {
  const { s, ann, bob, cat, id } = setup();
  assert.deepEqual(REACT_KINDS, ['heart', 'laugh', 'fire', 'clap', 'wow']);
  assert.equal(s.call(bob, 'stream.get', { id }).stream.reacts.heart, 0);
  assert.equal(s.call(bob, 'stream.react', { id, kind: 'heart' }).reacts.heart, 1);
  assert.equal(s.call(cat, 'stream.react', { id, kind: 'heart' }).reacts.heart, 2);
  assert.equal(s.call(cat, 'stream.react', { id, kind: 'fire' }).reacts.fire, 1);
  assert.match(s.call(cat, 'stream.react', { id, kind: 'poop' }).error, /can't react/);
  assert.match(s.call(s.user('e'.repeat(64)), 'stream.react', { id, kind: 'heart' }).error, /Sign up/);
  s.call(ann, 'stream.end', { id });
  assert.match(s.call(bob, 'stream.react', { id, kind: 'heart' }).error, /ended/);
});

test('chat lines say who is the streamer and who is staff', () => {
  const { s, ann, bob, id } = setup();
  s.call(ann, 'stream.chat', { id, text: 'welcome!' });
  s.call(bob, 'stream.chat', { id, text: 'hi' });
  s.call(s.staff, 'stream.chat', { id, text: 'be nice' });
  const chat = s.call(bob, 'stream.get', { id }).chat;
  assert.equal(chat[0].streamer, true);
  assert.equal(chat[1].streamer, undefined);
  assert.equal(chat[2].staff, true);
});

test('the pages have the new bits, and the home server too', () => {
  const live = read('website/app/streams.js');
  for (const bit of ['data-chat-pin', 'data-react', 'liveNewer', 'live-me', "call('stream.react'"]) assert.ok(live.includes(bit), bit);
  const shorts = read('website/app/shorts.js');
  for (const bit of ['short-progress', 'data-short="comments"', 'data-short="follow"', 'data-shorts-auto', "call('video.comment'", 'e.detail === 2'])
    assert.ok(shorts.includes(bit), bit);
  const cpp = read('src/server/ServerStream.cpp');
  assert.match(cpp, /name == "stream\.pin"/);
  assert.match(cpp, /name == "stream\.react"/);
});
