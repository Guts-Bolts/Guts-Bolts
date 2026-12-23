// "Big Screen Energy": Videos' cleaner, video-site look (website/app/videos.js + videos.css). Checks the
// uploader's avatar reaches the page (both servers), the menu, chips and card parts are there, and
// nothing that was on the page before went missing.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { makeServer } from './helpers.mjs';

const read = (p) => readFileSync(new URL('../../' + p, import.meta.url), 'utf8');

test('videos carry the uploader\'s avatar for the round face', () => {
  const s = makeServer();
  const ann = s.signUp('ann');
  s.users.get(ann.id).avatar = { wearing: [], colors: {} };
  s.videoInit();
  s.videos.set('vid-face1', { id: 'vid-face1', title: 'Hi', text: '', cat: 'other', tags: [], secs: 30, at: 1790000000,
    by: ann.id, likes: [], views: 0, comments: [], state: 'ready', thumb: 1, key: 'k', w: 1280, h: 720, type: 'mp4' });
  const list = s.call(null, 'video.list', {});
  assert.ok(list.ok);
  assert.deepEqual(list.videos[0].by.avatar, { wearing: [], colors: {} });
  const one = s.call(null, 'video.get', { id: 'vid-face1' });
  assert.deepEqual(one.video.by.avatar, { wearing: [], colors: {} });
  assert.equal(s.videoPerson('nobody').avatar, null);
});

test('the C++ server sends the avatar too', () => {
  assert.match(read('src/server/ServerVideo.cpp'), /\{"avatar", u->second\.avatar\}/);
});

test('the Videos pages have the menu, chips, faces and a bare watch page', () => {
  const js = read('website/app/videos.js'), css = read('website/app/videos.css');
  for (const bit of ['video-side', 'video-chips', 'video-chip', 'video-card-face', 'video-search', 'video-channel-head', 'video-comment-face'])
    assert.ok(js.includes(bit), bit + ' in videos.js');
  for (const bit of ['.video-page', '.video-side', '.video-chip.on', '.video-card-meta', '@media (max-width: 600px)'])
    assert.ok(css.includes(bit), bit + ' in videos.css');
  assert.match(js, /showBare\(html`<p class="small video-back">/, 'the watch page gets the whole width');
  assert.doesNotMatch(js, /portal-hero video-hero/, 'the big banner is gone');
  // Kept features
  for (const bit of ['#/shorts', '#/live', '#/golive', '#/videoupload', '#/playlists?by=me', '#/videostats', 'data-video="together"', 'Play this game', 'sort=pending'])
    assert.ok(js.includes(bit), bit + ' still there');
  // Only the site's colour tokens, so dark mode and the seasonal themes keep working.
  assert.match(css, /var\(--gb-red, #d4202a\)/);
  assert.match(read('website/app/app.js'), /videoPages\(\{[^}]*headshot/);
});

test('the left menu and the Videos bar under the top bar are never both on screen', async () => {
  const css = read('website/app/videos.css');
  // Wide screens: the menu shows, so the bar with the same links steps aside on menu pages.
  assert.match(css, /@media \(min-width: 961px\) \{ body:has\(\.video-page\) #sectionBar\.product-videos \{ display: none; \} \}/);
  // Narrow screens: the menu hides and the bar is back.
  assert.match(css, /@media \(max-width: 960px\) \{[^}]*\.video-page[^}]*\}\s*\.video-side \{ display: none; \}/);
  assert.match(read('website/app/index.html'), /id="sectionBar"/);
  // Every link in the menu is in the bar too, so phones don't lose any (Shorts included).
  const { PRODUCTS } = await import('../../website/app/products.js');
  const bar = PRODUCTS.find((p) => p.id === 'videos').links.map(([, href]) => href);
  const js = read('website/app/videos.js');
  const menu = [...js.matchAll(/sideLink\('([^']+)'/g)].map((m) => m[1]).filter((h) => !h.includes('pending') && !h.endsWith('='));
  for (const sort of ['week', 'top', 'views']) menu.push('#/videos?sort=' + sort);   // (the Explore links, made from SORTS)
  assert.match(js, /SORTS\.filter\(\(\[k\]\) => k !== 'new'\)/);
  for (const href of menu) assert.ok(bar.includes(href), `${href} is in the Videos bar`);
});
