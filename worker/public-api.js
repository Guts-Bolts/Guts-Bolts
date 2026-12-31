// The public API: read-only JSON about public things, for anyone's app, bot or website, with no key
// and no account. The developer docs (website/developers.html, gutsandbolts.net/developers) explain it.
//
//   GET /api/public/<op>?<args>
//       /api/public/list?kind=game&sort=popular&limit=10
//       /api/public/video.list?shape=short&sort=top
//       /api/public/asset.info?id=12
//
// It's the same answers a visitor who isn't signed in gets on the website (seo.js seoAsk, as a guest
// that's never saved), only for the ops in PUBLIC_OPS, and opening something here never counts as a
// view. Args come from the address: numbers (page, limit...) become numbers, everything else stays
// text. Answers carry "Access-Control-Allow-Origin: *" so web pages on other sites can use them, and
// are kept in Cloudflare's cache for kCacheSecs, so popular addresses cost the server nothing.
// worker/index.js sends /api/public/ here (after the flood limit in shield.js). The server on a
// computer (GB_SERVER) has no seoAsk, so there it says the public API is only on gutsandbolts.net.

import { SEO_OPS, PUBLIC_EXTRA_OPS } from './seo.js';

export const PUBLIC_OPS = new Set([...[...SEO_OPS].filter((op) => op !== 'sitemap.list'), ...PUBLIC_EXTRA_OPS]);   // (sitemap.list is for the sitemap only)
export const kCacheSecs = 60;
const kMostArgs = 12, kMostArgText = 200;
const NUMBER_ARGS = new Set(['page', 'limit', 'offset', 'userId', 'days']);

const reply = (body, status = 200, extra = {}) => new Response(JSON.stringify(body), { status, headers: Object.assign({
  'content-type': 'application/json; charset=utf-8', 'access-control-allow-origin': '*', 'x-content-type-options': 'nosniff',
  'cache-control': status === 200 && body.ok ? 'public, max-age=' + kCacheSecs : 'no-store' }, extra) });

export const isPublicApiPath = (path) => path === '/api/public' || path.startsWith('/api/public/');

// The op and args an address asks for: { op, args } or { error }.
export function publicRequest(url) {
  const op = decodeURIComponent(url.pathname.slice('/api/public/'.length)).replace(/\/$/, '');
  if (!op) return { error: 'Put the request\'s name after /api/public/, like /api/public/list?kind=game. The list is on gutsandbolts.net/developers.' };
  if (!PUBLIC_OPS.has(op)) return { error: '"' + op.slice(0, 40) + '" isn\'t one of the public requests. The list is on gutsandbolts.net/developers.' };
  const args = {};
  let n = 0;
  for (const [k, v] of url.searchParams) {
    if (++n > kMostArgs) return { error: 'Too many arguments (' + kMostArgs + ' at most).' };
    if (!/^[A-Za-z][A-Za-z0-9_]{0,30}$/.test(k)) return { error: 'Argument names are letters, numbers and _.' };
    const text = v.slice(0, kMostArgText);
    args[k] = NUMBER_ARGS.has(k) && /^-?\d{1,9}$/.test(text) ? Number(text) : text === 'true' ? true : text === 'false' ? false : text;
  }
  return { op, args };
}

// ask(req): seoAsk on the server's Durable Object, or null on a server on a computer.
export async function handlePublicApi(request, url, ask, ctx) {
  if (request.method === 'OPTIONS')
    return new Response(null, { status: 204, headers: { 'access-control-allow-origin': '*', 'access-control-allow-methods': 'GET, HEAD', 'access-control-max-age': '86400' } });
  if (request.method !== 'GET' && request.method !== 'HEAD') return reply({ ok: false, error: 'Use GET.' }, 405, { allow: 'GET, HEAD, OPTIONS' });
  if (!ask) return reply({ ok: false, error: 'The public API is only on gutsandbolts.net.' }, 404);
  const want = publicRequest(url);
  if (want.error) return reply({ ok: false, error: want.error }, 400);
  const cache = typeof caches !== 'undefined' ? caches.default : null;
  const key = new Request(url.origin + url.pathname + url.search, { method: 'GET' });
  if (cache) {
    const hit = await cache.match(key);
    if (hit) return request.method === 'HEAD' ? new Response(null, hit) : hit;
  }
  let body;
  try { body = await ask({ op: want.op, args: want.args, open: true }); } catch { body = { ok: false, error: 'Guts&Bolts is busy. Try again in a moment.' }; }
  const res = reply(body, body && body.ok ? 200 : 400);
  if (cache && body && body.ok && ctx && ctx.waitUntil) ctx.waitUntil(cache.put(key, res.clone()));
  return request.method === 'HEAD' ? new Response(null, res) : res;
}
