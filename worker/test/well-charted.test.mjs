// "Well Charted" (worker/seo.js): the sitemap index and its files, Library and catalog items in it,
// profiles only for people who said yes to search engines, real last-changed dates, one address
// per page (301s for slashes, "?", .html, www and http), and robots.txt naming the sitemap.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { makeServer } from './helpers.mjs';
import { build, sitemap, handleSeo, fixedPageRedirect, hostRedirect, SEO_OPS, SITEMAP_PARTS } from '../seo.js';
import { PUBLIC_OPS } from '../public-api.js';
import { robotsTxt } from '../legal.js';

const read = (p) => readFileSync(new URL('../../' + p, import.meta.url), 'utf8');
const SITE = 'https://gutsandbolts.net';
const D = 86400;
const now = () => Math.floor(Date.now() / 1000);
const day = (sec) => new Date(sec * 1000).toISOString().slice(0, 10);

function setup() {
  const s = makeServer();
  const ann = s.signUp('ann'), bob = s.signUp('bob');
  return { s, ann, bob, ask: async (req) => s.seoAsk(req) };
}
// Every <url> of every file the index points to, as a Map loc -> lastmod ('' when there's none).
async function allUrls(ask) {
  const index = await sitemap(ask);
  const out = new Map();
  for (const m of index.matchAll(/<loc>https:\/\/gutsandbolts\.net(\/sitemaps\/[^<]+)<\/loc>/g)) {
    const xml = await sitemap(ask, m[1]);
    for (const u of xml.matchAll(/<url><loc>([^<]+)<\/loc>(?:<lastmod>([^<]+)<\/lastmod>)?<\/url>/g)) {
      assert.ok(!out.has(u[1]), u[1] + ' is listed twice');
      out.set(u[1], u[2] || '');
    }
  }
  return out;
}

test('/sitemap.xml is an index of the parts; each part is its own urlset; unknown parts are 404s', async () => {
  const { s, ann, ask } = setup();
  s.addGame(ann, 'Glass Lagoon');
  const index = await sitemap(ask);
  assert.match(index, /^<\?xml version="1\.0" encoding="UTF-8"\?>\n<sitemapindex xmlns="http:\/\/www\.sitemaps\.org\/schemas\/sitemap\/0\.9">/);
  for (const part of ['pages', 'games', 'items', 'media']) assert.ok(index.includes('<loc>' + SITE + '/sitemaps/' + part + '.xml</loc>'), part);
  assert.deepEqual(SITEMAP_PARTS, ['pages', 'games', 'items', 'media', 'people']);
  assert.ok(!index.includes('/sitemaps/people.xml'), 'no empty file: nobody said yes yet');
  const games = await sitemap(ask, '/sitemaps/games.xml');
  assert.match(games, /<urlset xmlns="http:\/\/www\.sitemaps\.org\/schemas\/sitemap\/0\.9">/);
  assert.equal(await sitemap(ask, '/sitemaps/nope.xml'), null);
  assert.equal(await sitemap(ask, '/sitemaps/games-2.xml'), null, 'only as many files as there are addresses');
  assert.equal(await sitemap(ask, '/sitemaps/games-1.xml'), null, 'the first file is games.xml');
  const url = (p) => new URL(SITE + p);
  const res = await handleSeo(new Request(url('/sitemaps/items.xml')), {}, url('/sitemaps/items.xml'), ask);
  assert.equal(res.status, 200);
  assert.match(res.headers.get('content-type'), /application\/xml/);
  assert.equal((await handleSeo(new Request(url('/sitemaps/nope.xml')), {}, url('/sitemaps/nope.xml'), ask)).status, 404);
});

test('public catalog and Library items are listed; private, Exclusive, promo-only and unchecked ones are not', async () => {
  const { s, ann, ask } = setup();
  const hat = s.addGame(ann, 'Red Cap', { kind: 'hat', price: 10 });
  const model = s.addGame(ann, 'Oak Tree', { kind: 'model' });
  const plugin = s.addGame(ann, 'Align Tool', { kind: 'plugin' });
  const secret = s.addGame(ann, 'Secret Model', { kind: 'model', access: 'private' });
  const excl = s.addGame(ann, 'Gold Crown', { kind: 'hat', exclusive: true });
  const promo = s.addGame(ann, 'Promo Scarf', { kind: 'hat', promoOnly: true });
  const pending = s.addGame(ann, 'Pending Hat', { kind: 'hat', review: 'pending' });
  const pass = s.addGame(ann, 'VIP', { kind: 'gamepass' });
  const song = s.addGame(ann, 'Theme Song', { kind: 'audio' });
  const urls = await allUrls(ask);
  for (const a of [hat, model, plugin]) assert.ok(urls.has(SITE + '/items/' + a.id), a.name);
  for (const a of [secret, excl, promo, pending, pass, song]) assert.ok(!urls.has(SITE + '/items/' + a.id), a.name + ' stays out');
  // A sound has one address: its Audio page.
  assert.deepEqual(await build(ask, '/items/' + song.id), { moved: '/audio/' + song.id });
});

test('only published, public games are listed, with their real last-changed day', async () => {
  const { s, ann, bob, ask } = setup();
  const t = now();
  const g = s.addGame(ann, 'Old But Updated', { created: t - 300 * D, updated: t - 2 * D });
  const priv = s.addGame(ann, 'Hidden', { access: 'private' });
  const friends = s.addGame(ann, 'Friends Only', { access: 'friends' });
  const testers = s.addGame(ann, 'In Testing', { access: 'testers' });
  const checking = s.addGame(ann, 'Checking', { review: 'pending' });
  const urls = await allUrls(ask);
  assert.equal(urls.get(SITE + '/games/' + g.id), day(t - 2 * D), 'lastmod is when it was last published, not when it was made');
  for (const a of [priv, friends, testers, checking]) assert.ok(!urls.has(SITE + '/games/' + a.id), a.name + ' stays out');
  // The games list page changes when its newest game does.
  const newest = [...s.assets.values()].filter((a) => a.kind === 'game' && !a.review && (a.access || 'public') === 'public').reduce((m, a) => Math.max(m, a.updated || a.created), 0);
  assert.equal(urls.get(SITE + '/games'), day(newest));
  void bob;
});

test('profiles: off by default; only people who say yes are listed and indexed; banned people never', async () => {
  const { s, ann, bob, ask } = setup();
  const t = now();
  ann.created = t - 100 * D;
  s.addGame(ann, 'Ann Game', { created: t - 50 * D, updated: t - 5 * D });
  assert.equal(s.privacyOf(ann).search, 'nobody', 'off unless they turn it on');
  let urls = await allUrls(ask);
  assert.ok(![...urls.keys()].some((u) => u.includes('/users/')), 'no profiles before anyone says yes');
  assert.match((await build(ask, '/users/' + ann.userId)).html, /<meta name="robots" content="noindex">/, 'the page works but says noindex');
  const r = s.call(ann, 'account.privacy', { search: 'everyone' });
  assert.ok(r.ok, r.error);
  assert.equal(r.me.privacy.search, 'everyone');
  assert.equal(s.call(bob, 'account.privacy', { search: 'friends' }).me.privacy.search, 'nobody', 'only yes or no');
  urls = await allUrls(ask);
  assert.equal(urls.get(SITE + '/users/' + ann.userId), day(t - 5 * D), 'lastmod: their newest game here');
  assert.ok(!urls.has(SITE + '/users/' + bob.userId));
  assert.match((await build(ask, '/users/' + ann.userId)).html, /<meta name="robots" content="index, follow/);
  // Changing "About me" moves the date.
  s.call(ann, 'profile.set', { blurb: 'I make obbies.' });
  urls = await allUrls(ask);
  assert.equal(urls.get(SITE + '/users/' + ann.userId), day(now()));
  // Turning it off again takes them out; so does a ban.
  s.call(ann, 'account.privacy', { search: 'nobody' });
  assert.ok(!(await allUrls(ask)).has(SITE + '/users/' + ann.userId));
  s.call(bob, 'account.privacy', { search: 'everyone' });
  s.users.get(bob.id).banned = true;
  assert.ok(!(await allUrls(ask)).has(SITE + '/users/' + bob.userId), 'banned people stay out');
});

test('media dates: edits count, calendar events use when they were posted or edited (not when they start), groups have none', async () => {
  const { s, ann, ask } = setup();
  const t = now();
  const ev = s.call(ann, 'calendar.make', { title: 'Winter Jam', text: 'Make a game about snow.', kind: 'jam', start: t + 20 * D, end: t + 27 * D });
  assert.ok(ev.ok, ev.error);
  const e = s.calendar.get(ev.event.id);
  e.at = t - 10 * D; e.edited = t - 3 * D;
  const grp = s.call(ann, 'groups.create', { name: 'Builders Club' });
  let urls = await allUrls(ask);
  assert.equal(urls.get(SITE + '/calendar/' + e.id), day(t - 3 * D), 'the last edit, not the start day');
  assert.ok(!urls.get(SITE + '/calendar/' + e.id).startsWith(day(t + 20 * D)));
  if (grp.ok && grp.group) assert.equal(urls.get(SITE + '/groups/' + grp.group.id), '', 'no made-up date for groups');
  // Lists carry edit dates now, so the sitemap can use them.
  for (const f of ['worker/videos.js', 'worker/art.js']) assert.match(read(f), /edited: [vp]\.edited \|\| 0,? ?/, f);
  assert.match(read('worker/audio.js'), /edited: a\.updated > \(a\.created \|\| 0\) \? a\.updated : 0/);
  urls = null;
});

test('long lists are read whole: more than 300 calendar events, 60 groups and 100 pages of pastes all make it in', async () => {
  const { s, ann, ask } = setup();
  const t = now();
  s.calendarInit();
  const base = [...s.calendar.values()][0];
  for (let i = 0; i < 320; i++) s.calendar.set('ev-many-' + i, Object.assign({}, base || {}, { id: 'ev-many-' + i, by: ann.id, title: 'E' + i, kind: 'jam', start: t + D, end: t + 2 * D, at: t - D, going: [] }));
  const g0 = [...s.groups.values()][0];
  for (let i = 0; i < 70; i++) s.groups.set('grp-many-' + i, Object.assign({}, g0 || {}, { id: 'grp-many-' + i, name: 'G' + i, members: {}, created: t }));
  const media = await sitemap(ask, '/sitemaps/media.xml');
  assert.ok(media.includes('/calendar/ev-many-319<'), 'the 320th event is there');
  assert.ok(media.includes('/groups/grp-many-69<'), 'the 70th group is there');
  assert.equal((media.match(/\/calendar\/ev-many-/g) || []).length, 320);
  assert.equal((media.match(/\/groups\/grp-many-/g) || []).length, 70);
  // An event that ended more than a year ago is tidied away, not listed.
  s.calendar.set('ev-old', Object.assign({}, s.calendar.get('ev-many-0'), { id: 'ev-old', start: t - 400 * D, end: t - 399 * D, at: t - 410 * D }));
  assert.ok(!(await sitemap(ask, '/sitemaps/media.xml')).includes('/calendar/ev-old<'), 'over for more than a year: out');
  assert.ok(!s.calendar.has('ev-old'));
  // Pastes come 30 to a page: 3,100 of them is more than the old 100-page stop.
  s.pasteInit();
  for (let i = 0; i < 3100; i++) s.pastes.set('pst-many-' + i, { id: 'pst-many-' + i, by: ann.id, title: 'P' + i, text: 'x', lang: 'text', visibility: 'public', at: t - i, lines: 1, size: 1, views: 0 });
  const again = await sitemap(ask, '/sitemaps/media.xml');
  assert.equal((again.match(/\/paste\/pst-many-/g) || []).length, 3100);
});

test('one address per page: trailing slashes and "?" move to the clean address; the embed player keeps its query', async () => {
  const { s, ann, ask } = setup();
  const g = s.addGame(ann, 'Slashy');
  const url = (p) => new URL(SITE + p);
  const go = async (p, a = ask) => handleSeo(new Request(url(p)), {}, url(p), a);
  let r = await go('/games/' + g.id + '/');
  assert.equal(r.status, 301);
  assert.equal(r.headers.get('location'), SITE + '/games/' + g.id);
  r = await go('/games/' + g.id + '?utm_source=x');
  assert.equal(r.status, 301);
  assert.equal(r.headers.get('location'), SITE + '/games/' + g.id);
  r = await go('/games/');
  assert.equal(r.headers.get('location'), SITE + '/games');
  r = await go('/embed/vid-abc/?t=5');
  assert.equal(r.headers.get('location'), SITE + '/embed/vid-abc?t=5');
  assert.equal((await go('/games/' + g.id)).status, 200);
  // The fixed pages' other spellings.
  const fixed = (p, method = 'GET') => fixedPageRedirect(new Request(url(p), { method }), url(p));
  assert.equal(fixed('/index.html').headers.get('location'), SITE + '/');
  assert.equal(fixed('/app/index.html').headers.get('location'), SITE + '/app/');
  assert.equal(fixed('/privacy.html?x=1').headers.get('location'), SITE + '/privacy?x=1');
  assert.equal(fixed('/products.html').headers.get('location'), SITE + '/products');
  assert.equal(fixed('/products/sysfix').headers.get('location'), SITE + '/products/Sysfix');
  assert.equal(fixed('/products/starstruckos.html').headers.get('location'), SITE + '/products/StarstruckOS');
  assert.equal(fixed('/products/Sysfix'), null);
  assert.equal(fixed('/privacy'), null);
  assert.equal(fixed('/'), null);
  assert.equal(fixed('/index.html', 'POST'), null);
  for (const r301 of [fixed('/index.html')]) assert.equal(r301.status, 301);
  // www. and http:// move to https://gutsandbolts.net (pages only, never the API or live connections).
  const host = (u, init = {}) => hostRedirect(new Request(u, init), new URL(u));
  assert.equal(host('https://www.gutsandbolts.net/games/1?a=b').headers.get('location'), SITE + '/games/1?a=b');
  assert.equal(host('http://gutsandbolts.net/privacy').headers.get('location'), SITE + '/privacy');
  assert.equal(host('https://www.gutsandbolts.net/games/1').status, 301);
  assert.equal(host('https://gutsandbolts.net/games/1'), null);
  assert.equal(host('https://www.gutsandbolts.net/api'), null);
  assert.equal(host('https://www.gutsandbolts.net/ws', { headers: { upgrade: 'websocket' } }), null);
  assert.equal(host('https://www.gutsandbolts.net/', { method: 'POST' }), null);
  assert.equal(host('http://localhost:8787/'), null, 'test copies are left alone');
});

test('robots.txt names the sitemap; sitemap.list is only for the sitemap; the wiring and both servers are in place', () => {
  assert.match(robotsTxt(SITE), /^Sitemap: https:\/\/gutsandbolts\.net\/sitemap\.xml$/m);
  const { s } = setup();
  assert.ok(SEO_OPS.has('sitemap.list'));
  assert.ok(!PUBLIC_OPS.has('sitemap.list'), 'not in the public API');
  assert.match(s.seoAsk({ op: 'sitemap.list', args: {}, open: true }).error, /Not a page op/);
  assert.match(s.call(s.signUp('cat'), 'sitemap.list', {}).error || '', /./, 'not an app op either');
  const wrangler = read('wrangler.jsonc');
  for (const p of ['"/sitemaps/*"', '"/audio/*"', '"/press/*"', '"/calendar/*"', '"/developers.html"', '"/products.html"']) assert.ok(wrangler.includes(p), p + ' runs the worker first');
  assert.match(read('worker/index.js'), /hostRedirect\(request, url\) \|\| fixedPageRedirect\(request, url\)/);
  // The search-engine switch exists on both servers, the website and the Player.
  assert.match(read('src/server/Server.h'), /privacySearch = "nobody"/);
  assert.match(read('src/server/ServerAccounts.cpp'), /me\.privacySearch = str\("search"\)/);
  assert.match(read('src/server/Server.cpp'), /\{"search", u\.privacySearch\}/);
  assert.match(read('src/server/Server.cpp'), /r\["indexable"\]/);
  assert.match(read('src/player/PlayerApp.cpp'), /Show my profile on Google and other search engines/);
  assert.match(read('website/app/app.js'), /<select name="search">/);
  assert.match(read('website/app/app.js'), /search: f\.search\.value/);
  assert.match(read('docs/google-search.md'), /\/sitemaps\/items\.xml/);
});
