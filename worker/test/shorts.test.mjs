// Shorts (worker/videos.js isShort, website/app/shorts.js): tall videos of a minute or less also show
// in a phone-style feed. src/server ServerVideoTests.cpp checks the C++ server the same way.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { makeServer } from './helpers.mjs';
import { isShort, kShortSecs } from '../videos.js';

const read = (p) => readFileSync(new URL('../../' + p, import.meta.url), 'utf8');

function setup() {
  const s = makeServer();
  const ann = s.signUp('ann'), bob = s.signUp('bob');
  s.videoInit();
  let n = 0;
  const add = (w, h, secs, extra = {}) => {
    const v = Object.assign({ id: 'vid-s' + (++n), title: 'Video ' + n, text: '', cat: 'funny', tags: [], secs, at: 1790000000 + n,
      by: ann.id, likes: [], views: 0, comments: [], state: 'ready', thumb: 0, key: 'k' + n, w, h, type: 'mp4' }, extra);
    s.videos.set(v.id, v);
    return v;
  };
  return { s, ann, bob, add };
}

test('a Short is taller than wide and at most a minute long', () => {
  assert.equal(kShortSecs, 60);
  assert.ok(isShort({ w: 1080, h: 1920, secs: 30 }));
  assert.ok(isShort({ w: 720, h: 1280, secs: 60 }));
  assert.ok(!isShort({ w: 1920, h: 1080, secs: 30 }), 'wide');
  assert.ok(!isShort({ w: 1080, h: 1080, secs: 30 }), 'square');
  assert.ok(!isShort({ w: 1080, h: 1920, secs: 61 }), 'too long');
  assert.ok(!isShort({ w: 0, h: 0, secs: 30 }), 'size unknown');
  assert.ok(!isShort({ w: 1080, h: 1920, secs: 0 }), 'length unknown');
  assert.ok(!isShort(null));
});

test('video.list shape=short gives only Shorts, shape=long leaves them out, and each says short', () => {
  const { s, bob, add } = setup();
  const tall = add(1080, 1920, 20), wide = add(1920, 1080, 20), longTall = add(1080, 1920, 300);
  add(1080, 1920, 15, { review: 'pending' });   // not public yet
  const shorts = s.call(bob, 'video.list', { shape: 'short' });
  assert.ok(shorts.ok, shorts.error);
  assert.deepEqual(shorts.videos.map((v) => v.id), [tall.id]);
  assert.equal(shorts.videos[0].short, true);
  const long = s.call(bob, 'video.list', { shape: 'long' });
  assert.deepEqual(long.videos.map((v) => v.id).sort(), [wide.id, longTall.id].sort());
  assert.equal(long.videos[0].short, undefined);
  assert.equal(s.call(bob, 'video.list', {}).total, 3, 'no shape: everything public, like before');
  assert.equal(s.call(bob, 'video.list', { shape: 'nonsense' }).total, 3);
  assert.equal(s.call(null, 'video.list', { shape: 'short' }).videos.length, 1, 'guests too');
  assert.equal(s.call(bob, 'video.get', { id: tall.id }).video.short, true);
});

test('an uploaded tall clip becomes a Short by itself (no extra storage)', () => {
  const { s, ann } = setup();
  const r = s.call(ann, 'video.start', { title: 'Upright', size: 1000, secs: 12.4, w: 720, h: 1280 });
  assert.ok(r.ok, r.error);
  assert.equal(r.video.short, true);
  assert.equal(Object.keys(s.videos.get(r.video.id)).includes('short'), false, 'worked out, never stored');
});

test('the website has the Shorts feed, the row on Videos home and the upload hint', () => {
  const app = read('website/app/app.js'), shorts = read('website/app/shorts.js'), videos = read('website/app/videos.js'), index = read('website/app/index.html');
  assert.match(app, /shortsPages\(/);
  assert.match(shorts, /pages\.shorts = async/);
  assert.match(shorts, /shape: 'short'/);
  assert.match(shorts, /IntersectionObserver/, 'only the one on screen plays');
  assert.match(shorts, /video\.watched/, 'watch time goes to the uploader\'s stats');
  assert.match(videos, /shortsRow\(ctx/);
  assert.match(videos, /href="#\/shorts"/);
  assert.match(index, /shorts\.css/);
});
