// The public API (worker/public-api.js): read-only JSON at /api/public/<op> for anyone's app, and the
// developer docs page (website/developers.html) that explains it.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { makeServer } from './helpers.mjs';
import { handlePublicApi, publicRequest, PUBLIC_OPS, isPublicApiPath } from '../public-api.js';
import { PUBLIC_PAGES } from '../legal.js';

const read = (p) => readFileSync(new URL('../../' + p, import.meta.url), 'utf8');
const get = (path, method = 'GET') => new Request('https://gutsandbolts.net' + path, { method });

test('addresses turn into a request and args', () => {
  assert.ok(isPublicApiPath('/api/public/list'));
  assert.ok(!isPublicApiPath('/api'));
  assert.deepEqual(publicRequest(new URL('https://x/api/public/list?kind=game&limit=10&q=obby')), { op: 'list', args: { kind: 'game', limit: 10, q: 'obby' } });
  assert.deepEqual(publicRequest(new URL('https://x/api/public/video.list?shape=short&page=2')).args, { shape: 'short', page: 2 });
  assert.match(publicRequest(new URL('https://x/api/public/buy?id=1')).error, /isn't one of the public requests/);
  assert.match(publicRequest(new URL('https://x/api/public/')).error, /Put the request's name/);
  assert.match(publicRequest(new URL('https://x/api/public/list?bad-name=1')).error, /letters, numbers/);
  for (const op of ['buy', 'upload', 'account.signup', 'video.like', 'asset.license', 'admin.ban']) assert.ok(!PUBLIC_OPS.has(op), op);
});

test('it answers as a guest, with CORS and a cache header', async () => {
  const s = makeServer();
  const bob = s.signUp('bob');
  const g = s.addGame(bob, 'Tower Obby');
  s.addGame(bob, 'Secret', { access: 'friends' });
  const ask = (req) => s.seoAsk(req);
  let res = await handlePublicApi(get('/api/public/list?kind=game&limit=50'), new URL('https://gutsandbolts.net/api/public/list?kind=game&limit=50'), ask, null);
  assert.equal(res.status, 200);
  assert.equal(res.headers.get('access-control-allow-origin'), '*');
  assert.match(res.headers.get('cache-control'), /public, max-age=60/);
  const body = await res.json();
  assert.ok(body.ok, body.error);
  const names = body.assets.map((a) => a.name);
  assert.ok(names.includes('Tower Obby'));
  assert.ok(!names.includes('Secret'), 'private things stay private');
  res = await handlePublicApi(get('/api/public/asset.info?id=' + g.id), new URL('https://gutsandbolts.net/api/public/asset.info?id=' + g.id), ask, null);
  assert.equal((await res.json()).asset.name, 'Tower Obby');
  res = await handlePublicApi(get('/api/public/asset.licenses'), new URL('https://gutsandbolts.net/api/public/asset.licenses'), ask, null);
  assert.equal((await res.json()).licenses.length, 7, 'the public API may use a few more ops than the pages');
  assert.equal((await s.seoAsk({ op: 'asset.licenses' })).ok, false, '...but the pages still can\'t');
  res = await handlePublicApi(get('/api/public/buy?id=1'), new URL('https://gutsandbolts.net/api/public/buy?id=1'), ask, null);
  assert.equal(res.status, 400);
  assert.equal(res.headers.get('cache-control'), 'no-store');
  res = await handlePublicApi(get('/api/public/list', 'POST'), new URL('https://gutsandbolts.net/api/public/list'), ask, null);
  assert.equal(res.status, 405);
  res = await handlePublicApi(get('/api/public/list', 'OPTIONS'), new URL('https://gutsandbolts.net/api/public/list'), ask, null);
  assert.equal(res.status, 204);
  res = await handlePublicApi(get('/api/public/list'), new URL('https://gutsandbolts.net/api/public/list'), null, null);
  assert.match((await res.json()).error, /only on gutsandbolts.net/);
});

test('every public request works for a guest, and a video view isn\'t counted', () => {
  const s = makeServer();
  const ann = s.signUp('ann');
  s.videoInit();
  s.videos.set('vid-x', { id: 'vid-x', title: 'Hi', text: '', cat: 'other', tags: [], secs: 5, at: 1, by: ann.id, likes: [], views: 0, comments: [], state: 'ready', key: 'k', w: 9, h: 16 });
  for (const op of PUBLIC_OPS) {
    const r = s.seoAsk({ op, args: {}, open: true });
    assert.ok(r && typeof r.ok === 'boolean' && typeof r.then !== 'function', op);
  }
  assert.ok(s.seoAsk({ op: 'video.get', args: { id: 'vid-x' }, open: true }).ok);
  assert.equal(s.videos.get('vid-x').views, 0);
});

test('the developers page lists real requests, and is linked and in the sitemap', () => {
  const page = read('website/developers.html');
  for (const op of ['/api/oauth/authorize', '/api/oauth/token', '/api/oauth/userinfo', '/api/oauth/revoke', '/mcp', 'HttpService:GetSecret', '/api/public/'])
    assert.ok(page.includes(op), op);
  const listed = [...page.matchAll(/data-op="([^"]+)"/g)].map((m) => m[1]);
  assert.ok(listed.length >= 10);
  for (const op of listed) assert.ok(PUBLIC_OPS.has(op), op + ' is documented but not public');
  assert.ok(PUBLIC_PAGES.includes('/developers'));
  assert.match(read('website/app/index.html'), /href="\.\.\/developers"/);
  assert.match(read('worker/index.js'), /handlePublicApi\(/);
});
