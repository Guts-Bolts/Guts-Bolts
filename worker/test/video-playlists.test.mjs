// Videos playlists (worker/video-playlists.js) and creator stats (worker/video-stats.js).
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { makeServer } from './helpers.mjs';
import { kStatDays, tallyDaily, statDay } from '../video-stats.js';
import { PRODUCTS, activeLink } from '../../website/app/products.js';
import { watchHours } from '../../website/app/videos.js';

const MP4 = Buffer.concat([Buffer.from([0, 0, 0, 0x18]), Buffer.from('ftypisom'), Buffer.alloc(200, 7)]);

function fakeBucket() {
  const files = new Map();
  return {
    files,
    async put(key, body) { const c = []; for await (const x of body) c.push(Buffer.from(x)); files.set(key, Buffer.concat(c)); },
    async get(key, opts) {
      const all = files.get(key);
      if (!all) return null;
      const r = opts && opts.range, part = r ? all.subarray(r.offset, r.offset + r.length) : all;
      return { size: all.length, body: new Blob([part]).stream(), arrayBuffer: async () => part.buffer.slice(part.byteOffset, part.byteOffset + part.length) };
    },
    async head(key) { const all = files.get(key); return all ? { size: all.length } : null; },
    async delete(key) { files.delete(key); },
  };
}
function setup() {
  const s = makeServer({ DOWNLOADS: fakeBucket() });
  return { s, ann: s.signUp('ann'), bob: s.signUp('bob') };
}
// A ready video. Staff's go public straight away; other people's wait for a check.
async function upload(s, who, title = 'A video', secs = 100) {
  const r = s.call(who, 'video.start', { title, cat: 'gaming', size: MP4.length, secs });
  assert.ok(r.ok, r.error);
  const res = await s.fetch(new Request('https://gutsandbolts.net' + r.upload, { method: 'PUT', body: MP4,
    headers: { 'content-length': String(MP4.length) }, duplex: 'half' }));
  const done = await res.json();
  assert.ok(done.ok, done.error);
  return done.video.id;
}

test('making a playlist, adding videos, playing them in order', async () => {
  const { s, ann, bob } = setup();
  const a = await upload(s, s.staff, 'One'), b = await upload(s, s.staff, 'Two'), c = await upload(s, s.staff, 'Three');
  const guest = s.user('c'.repeat(64));
  assert.match(s.call(guest, 'video.playlistMake', { title: 'x' }).error, /Sign up/);
  assert.match(s.call(ann, 'video.playlistMake', { title: '  ' }).error, /name/);
  const made = s.call(ann, 'video.playlistMake', { title: 'Best speedruns', text: 'Fast ones', video: a });
  assert.ok(made.ok, made.error);
  const id = made.playlist.id;
  assert.match(id, /^pl-[0-9a-f]{12}$/);
  assert.deepEqual(made.playlist.videos.map((v) => v.id), [a]);
  assert.ok(s.call(ann, 'video.playlistAdd', { id, video: b }).ok);
  assert.ok(s.call(ann, 'video.playlistAdd', { id, video: c }).ok);
  assert.ok(s.call(ann, 'video.playlistAdd', { id, video: c }).ok, 'adding twice is fine');
  let p = s.call(bob, 'video.playlist', { id }).playlist;
  assert.deepEqual(p.videos.map((v) => v.title), ['One', 'Two', 'Three']);
  assert.equal(p.count, 3);
  assert.equal(p.secs, 300);
  assert.equal(p.first, a);
  assert.equal(p.mine, false);
  assert.equal(s.call(guest, 'video.playlist', { id }).ok, true, 'guests can look at public ones');
  // Moving and taking out.
  p = s.call(ann, 'video.playlistMove', { id, video: c, to: 0 }).playlist;
  assert.deepEqual(p.videos.map((v) => v.title), ['Three', 'One', 'Two']);
  p = s.call(ann, 'video.playlistMove', { id, video: c, to: 2 }).playlist;
  assert.deepEqual(p.videos.map((v) => v.title), ['One', 'Two', 'Three']);
  p = s.call(ann, 'video.playlistAdd', { id, video: b, on: false }).playlist;
  assert.deepEqual(p.videos.map((v) => v.title), ['One', 'Three']);
  // Only the maker changes it.
  assert.match(s.call(bob, 'video.playlistAdd', { id, video: b }).error, /Only the person/);
  assert.match(s.call(bob, 'video.playlistEdit', { id, title: 'Mine now' }).error, /Only the person/);
  assert.match(s.call(bob, 'video.playlistDelete', { id }).error, /Only the person/);
  // The save box: which of my playlists has this video?
  const mine = s.call(ann, 'video.playlists', { video: a }).playlists;
  assert.deepEqual(mine.map((x) => [x.title, x.has]), [['Best speedruns', true]]);
  assert.equal(s.call(ann, 'video.playlists', { video: b }).playlists[0].has, false);
});

test('private playlists, videos that aren\'t public, and deleted videos', async () => {
  const { s, ann, bob } = setup();
  const pub = await upload(s, s.staff, 'Public');
  const waiting = await upload(s, bob, 'Bob waits');   // (bob isn't Verified: it waits for a check)
  const own = await upload(s, ann, 'Ann waits');
  assert.match(s.call(ann, 'video.playlistMake', { title: 'x', video: waiting }).error, /can't go in/, 'not someone else\'s hidden video');
  const id = s.call(ann, 'video.playlistMake', { title: 'Secret', open: false, video: own }).playlist.id;
  assert.ok(s.call(ann, 'video.playlistAdd', { id, video: pub }).ok);
  assert.deepEqual(s.call(ann, 'video.playlist', { id }).playlist.videos.map((v) => v.title), ['Ann waits', 'Public'], 'the maker sees their own waiting video');
  assert.match(s.call(bob, 'video.playlist', { id }).error, /isn't here/, 'private: only the maker');
  assert.equal(s.call(bob, 'video.playlists', { by: ann.userId }).playlists.length, 0, 'and it isn\'t on their channel');
  assert.equal(s.call(s.staff, 'video.playlist', { id }).ok, true, 'staff can look');
  assert.ok(s.call(ann, 'video.playlistEdit', { id, title: 'Not secret', open: true }).ok);
  assert.deepEqual(s.call(bob, 'video.playlist', { id }).playlist.videos.map((v) => v.title), ['Public'], 'others only see public videos');
  assert.equal(s.call(bob, 'video.playlists', { by: ann.userId }).playlists[0].title, 'Not secret');
  // A deleted video drops out.
  assert.ok(s.call(s.staff, 'video.delete', { id: pub }).ok);
  assert.equal(s.call(bob, 'video.playlist', { id }).playlist.count, 0);
  assert.ok(s.call(ann, 'video.playlistDelete', { id }).ok);
  assert.equal(s.call(ann, 'video.playlists', {}).playlists.length, 0);
});

test('watch time and views per day add up in the creator\'s stats', async () => {
  const { s, ann, bob } = setup();
  const a = await upload(s, s.staff, 'Long one', 120), b = await upload(s, s.staff, 'Short one', 30);
  const guest = s.user('c'.repeat(64));
  s.call(bob, 'video.get', { id: a });
  s.call(ann, 'video.get', { id: a });
  s.call(guest, 'video.get', { id: b });
  s.call(s.staff, 'video.get', { id: a });   // (the uploader's own view doesn't count)
  assert.ok(s.call(bob, 'video.watched', { id: a, secs: 90 }).ok);
  assert.ok(s.call(guest, 'video.watched', { id: a, secs: 9999 }).ok, 'guests count too, but only up to the video\'s length');
  s.call(s.staff, 'video.watched', { id: a, secs: 50 });   // (not the uploader)
  s.call(ann, 'video.watched', { id: b, secs: 15 });
  assert.match(s.call(ann, 'video.stats', { by: s.staff.userId }).error, /your own/);
  assert.match(s.call(guest, 'video.stats', {}).error, /Sign up/);
  const r = s.call(s.staff, 'video.stats', { days: 7 });
  assert.ok(r.ok, r.error);
  assert.equal(r.range, 7);
  assert.equal(r.days.length, 7);
  const today = r.days[6];
  assert.equal(today.views, 3);
  assert.equal(today.secs, 90 + 125 + 15);
  assert.equal(r.totals.videos, 2);
  assert.equal(r.totals.views, 3);
  assert.equal(r.totals.watched, 230);
  assert.deepEqual(r.videos.map((v) => v.title), ['Long one', 'Short one'], 'most viewed first');
  assert.equal(r.videos[0].avgSecs, 108);   // 215 seconds over 2 views
  assert.equal(r.videos[0].avgPart, 0.896);
  assert.equal(s.call(ann, 'video.stats', {}).totals.videos, 0, 'everyone has their own');
});

test('old days are forgotten, and Videos has the new pages', () => {
  const day = statDay(Date.now() / 1000);
  let d = tallyDaily({ [day - kStatDays - 3]: [5, 50] }, day, 1, 10);
  d = tallyDaily(d, day, 1, 0);
  assert.deepEqual(d, { [day]: [2, 10] });
  assert.equal(watchHours(40), '40 s');
  assert.equal(watchHours(300), '5 min');
  assert.equal(watchHours(5400), '1.5 h');
  const p = PRODUCTS.find((x) => x.id === 'videos');
  for (const page of ['playlists', 'playlist', 'videostats']) assert.ok(p.pages.includes(page), page);
  assert.equal(activeLink('playlists', '#/playlists?by=me'), 'videos-playlists');
  assert.equal(activeLink('playlist', '#/playlist/pl-1'), 'videos-playlists');
  assert.equal(activeLink('videostats', '#/videostats'), 'videos-stats');
});
