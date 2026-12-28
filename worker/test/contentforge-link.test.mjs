// Linking ContentForge (a desktop app) with a code, then uploading a video to G&B Videos with it
// (worker/connect-device.js, the OAuth 2.0 "device" kind).
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { makeServer } from './helpers.mjs';
import { DEVICE_GRANT, tidyUserCode, newUserCode, kDeviceInterval } from '../connect-device.js';

const MP4 = Buffer.concat([Buffer.from([0, 0, 0, 0x18]), Buffer.from('ftypisom'), Buffer.alloc(200, 7)]);

function fakeBucket() {
  const files = new Map();
  return {
    files,
    async put(key, body) {
      const chunks = [];
      for await (const c of body) chunks.push(Buffer.from(c));
      files.set(key, Buffer.concat(chunks));
    },
    async get(key) { const all = files.get(key); return all ? { size: all.length, body: new Blob([all]).stream(), arrayBuffer: async () => all.buffer.slice(all.byteOffset, all.byteOffset + all.length) } : null; },
    async head(key) { const all = files.get(key); return all ? { size: all.length } : null; },
    async delete(key) { files.delete(key); },
  };
}
const open = (s, op, args) => { try { return s.handle({ op, args }); } finally { s.flush(); } };
const start = (s, scope = 'videos.upload') => open(s, 'connect.deviceStart', { client_id: 'contentforge', scope, origin: 'https://gutsandbolts.net' });
const poll = (s, d) => open(s, 'connect.token', { grant_type: DEVICE_GRANT, client_id: 'contentforge', device_code: d.device_code });
// The app waits `interval` seconds between asks: pretend the time went by.
const later = (s, d) => { const x = s.connect.devices.find((y) => y.user === d.user_code); if (x) x.asked -= kDeviceInterval; };

function linked(s, who) {
  const d = start(s);
  assert.ok(d.ok, d.error);
  assert.ok(s.call(who, 'connect.deviceApprove', { user_code: d.user_code, ok: true }).ok);
  const t = poll(s, d);
  assert.ok(t.ok, t.error);
  return t.access_token;
}

test('codes are 8 letters, and typing them any way works', () => {
  for (let i = 0; i < 50; i++) assert.match(newUserCode(), /^[B-DF-HJ-NP-TV-XZ]{4}-[B-DF-HJ-NP-TV-XZ]{4}$/);
  assert.equal(tidyUserCode('bcdf ghjk'), 'BCDF-GHJK');
  assert.equal(tidyUserCode('BCDFGHJK'), 'BCDF-GHJK');
  assert.equal(tidyUserCode('BCD'), '');
});

test('the app gets a code, the person approves it on the website, and the app gets a token', () => {
  const s = makeServer();
  const ann = s.signUp('ann');
  const d = start(s);
  assert.ok(d.ok, d.error);
  assert.match(d.device_code, /^gbd_/);
  assert.equal(d.verification_uri_complete, 'https://gutsandbolts.net/app/#/link?code=' + d.user_code);
  assert.equal(d.interval, kDeviceInterval);
  // Before Approve: wait (and too-fast asking is told to slow down).
  assert.equal(poll(s, d).oauth, 'authorization_pending');
  assert.equal(poll(s, d).oauth, 'slow_down');
  // The website page shows what it wants, with the code typed any way.
  const page = s.call(ann, 'connect.device', { user_code: d.user_code.toLowerCase().replace('-', ' ') });
  assert.ok(page.ok, page.error);
  assert.equal(page.app.name, 'ContentForge');
  assert.deepEqual(page.scopes.map((x) => x.id), ['identify', 'videos.upload']);
  assert.ok(s.call(ann, 'connect.deviceApprove', { user_code: d.user_code, ok: true }).ok);
  later(s, d);
  const t = poll(s, d);
  assert.ok(t.ok, t.error);
  assert.match(t.access_token, /^gbt_/);
  assert.equal(t.scope, 'identify videos.upload');
  assert.equal(t.user.username, 'ann');
  // The code works once.
  assert.equal(poll(s, d).oauth, 'expired_token');
  assert.equal(s.call(ann, 'connect.device', { user_code: d.user_code }).ok, false);
  // It shows in Settings > Connected apps.
  assert.deepEqual(s.call(ann, 'connect.list').apps.map((a) => a.id), ['contentforge']);
});

test('Cancel stops it, and a code can\'t be approved twice', () => {
  const s = makeServer();
  const ann = s.signUp('ann'), bob = s.signUp('bob');
  const d = start(s);
  assert.ok(s.call(ann, 'connect.deviceApprove', { user_code: d.user_code, ok: false }).ok);
  assert.equal(s.call(bob, 'connect.deviceApprove', { user_code: d.user_code, ok: true }).ok, false);
  assert.equal(poll(s, d).oauth, 'access_denied');
});

test('only apps that link with a code can, only with their own permissions, and old codes stop working', () => {
  const s = makeServer();
  assert.equal(open(s, 'connect.deviceStart', { client_id: 'lyreto' }).oauth, 'invalid_client');
  assert.equal(start(s, 'studio.write').oauth, 'invalid_scope');
  // ContentForge can't use the "return address" kind of linking.
  const bob = s.signUp('bob');
  assert.equal(s.call(bob, 'connect.app', { client_id: 'contentforge', redirect_uri: '' }).ok, false);
  const d = start(s);
  for (const x of s.connect.devices) x.at -= 3600;
  assert.equal(s.call(bob, 'connect.deviceApprove', { user_code: d.user_code, ok: true }).ok, false);
  assert.equal(poll(s, d).oauth, 'expired_token');
  assert.equal(open(s, 'connect.token', { grant_type: DEVICE_GRANT, client_id: 'contentforge', device_code: 'gbd_nope' }).oauth, 'expired_token');
});

test('a linked app uploads a video as that person, with the same checks as the website', async () => {
  const bucket = fakeBucket();
  const s = makeServer({ DOWNLOADS: bucket });
  const ann = s.signUp('ann');
  const token = linked(s, ann);
  const r = open(s, 'connect.videoStart', { token, title: 'Why cats purr', text: 'Made with ContentForge', tags: 'cats, science',
    cat: 'science', size: MP4.length, secs: 52, w: 1080, h: 1920 });
  assert.ok(r.ok, r.error);
  assert.match(r.upload, /^\/vidup\/vid-[0-9a-f]+\?t=/);
  assert.equal(r.video.title, 'Why cats purr');
  // Not Verified: it waits for a staff check, like a website upload.
  assert.equal(s.videos.get(r.video.id).review, 'pending');
  const res = await s.fetch(new Request('https://gutsandbolts.net' + r.upload, { method: 'PUT', body: MP4,
    headers: { 'content-length': String(MP4.length) }, duplex: 'half' }));
  const done = await res.json();
  assert.ok(done.ok, done.error);
  assert.equal(s.videos.get(r.video.id).state, 'ready');
  // The daily limit counts these too.
  assert.equal(ann.videoToday, 1);
});

test('a wrong, taken-away or banned link can\'t upload', () => {
  const s = makeServer({ DOWNLOADS: fakeBucket() });
  const ann = s.signUp('ann');
  const args = { title: 'x', size: MP4.length };
  assert.equal(open(s, 'connect.videoStart', Object.assign({ token: 'gbt_nope' }, args)).oauth, 'invalid_token');
  const token = linked(s, ann);
  s.call(ann, 'connect.remove', { id: 'contentforge' });
  assert.equal(open(s, 'connect.videoStart', Object.assign({ token }, args)).oauth, 'invalid_token');
  const again = linked(s, ann);
  ann.banned = { until: Math.floor(Date.now() / 1000) + 3600, reason: 'test' };
  assert.equal(open(s, 'connect.videoStart', Object.assign({ token: again }, args)).oauth, 'invalid_token');
});
