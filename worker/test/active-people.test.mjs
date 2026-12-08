// Weekly active people (Staff > Numbers, worker/active.js): doing something counts, just
// looking doesn't; Supabase only ever gets a salted hash; deleting an account forgets it.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { makeServer, signUp, device } from './helpers.mjs';
import { ACTIVE_OPS, ACTIVE_KINDS } from '../active.js';

const ENV = { SUPABASE_URL: 'https://pfpzmmsosyetkcoymoct.supabase.co', SUPABASE_SECRET_KEY: 'sb_secret_test_only' };

function withFetch(mock, run) {
  const original = globalThis.fetch;
  globalThis.fetch = mock;
  return Promise.resolve().then(run).finally(() => { globalThis.fetch = original; });
}
const actives = (s) => [...s.sql.exec("SELECT payload FROM supabase_outbox WHERE table_name = 'gb_active_days'")].map((r) => JSON.parse(r.payload));

test('every counted request has a known kind', () => {
  for (const [op, kind] of Object.entries(ACTIVE_OPS)) assert(ACTIVE_KINDS.includes(kind), op + ' -> ' + kind);
  assert(!ACTIVE_OPS['ping'] && !ACTIVE_OPS['list'] && !ACTIVE_OPS['profile'], 'just looking around never counts');
});

test('playing someone else\'s game counts once a day, with no account id sent', () => {
  const s = makeServer(ENV);
  const maker = signUp(s, 'ActiveMaker'), fan = signUp(s, 'ActiveFan');
  const game = s.addGame(maker, 'Active Game');
  s.writeFile(game.id, new TextEncoder().encode('{"nodes":[]}'));
  s.call(fan, 'get', { id: game.id });
  s.call(fan, 'get', { id: game.id });
  s.call(maker, 'get', { id: game.id });   // your own game doesn't count as playing
  const rows = actives(s);
  assert.equal(rows.length, 1);
  assert.equal(rows[0].kind, 'played');
  assert.match(rows[0].day, /^\d{4}-\d{2}-\d{2}$/);
  assert.match(rows[0].who, /^[a-f0-9]{40}$/);
  assert.equal(rows[0].id, rows[0].day + ':played:' + rows[0].who);
  assert.deepEqual(Object.keys(rows[0]).sort(), ['day', 'id', 'kind', 'who'], 'only these, nothing that names them');
  const text = JSON.stringify(rows);
  assert(!text.includes(fan.id) && !text.includes(fan.name));
});

test('the hash needs the server\'s own salt, and is the same person all along', () => {
  const s = makeServer(ENV), t = makeServer(ENV);
  const u = signUp(s, 'SaltyOne');
  const who = s.activeWho(u);
  assert.equal(s.activeWho(u), who);
  const twin = t.user(u.id);   // the same account id on another server (another salt)
  assert.notEqual(t.activeWho(twin), who);
  assert.equal(s.getMeta('activeSalt', '').length, 64);
});

test('real requests through handle count by kind; guests, staff and failed requests don\'t', () => {
  const s = makeServer(ENV);
  const d = device(s, 41);
  d.call('ping');
  const me = s.users.get(d.account);
  assert(me);
  d.call('forum.list', { board: 'general' });
  assert.equal(actives(s).length, 0, 'a guest (not signed up) is never counted');
  me.userId = s.nextUserId++; me.username = me.name = 'ActiveHandle'; s.saveUser(me); s.flush();
  s.markActive(me, 'posted');
  s.markActive(me, 'posted');
  s.markActive(s.staff, 'posted');   // the official account isn't a player
  assert.deepEqual(actives(s).map((r) => r.kind), ['posted']);
  d.call('buy', { id: 'nothing-here' });   // fails, so it doesn't count
  assert.deepEqual(actives(s).map((r) => r.kind), ['posted']);
});

test('without Supabase nothing is kept', () => {
  const s = makeServer();
  const u = signUp(s, 'NoSupabase');
  s.markActive(u, 'made');
  assert.equal(actives(s).length, 0);
});

test('Staff numbers read the active counts from Supabase', async () => {
  const s = makeServer(ENV);
  const seen = [];
  await withFetch(async (input) => {
    const fn = new URL(input).pathname;
    seen.push(fn);
    if (fn === '/rest/v1/rpc/gb_staff_numbers') return Response.json({ days: [], topGames: [] });
    if (fn === '/rest/v1/rpc/gb_retention_numbers') return Response.json({ today: '2026-12-08', since: null, d1: { base: 0, back: 0 }, weeks: [] });
    assert.equal(fn, '/rest/v1/rpc/gb_active_numbers');
    return Response.json({ today: 2, week: 5, month: 9, lastWeek: 4, kinds: { played: 3 }, weeks: [], cameBack: { base: 4, back: 2 },
      newThisWeek: 1, d1: { base: 1, back: 1 }, d7: { base: 0, back: 0 }, d30: { base: 0, back: 0 } });
  }, async () => {
    const r = await s.supabaseFollowUp(s.call(s.staff, 'admin.numbers', {}));
    assert.equal(r.active.week, 5);
    assert.equal(r.activeUnavailable, undefined);
  });
  assert.deepEqual(seen, ['/rest/v1/rpc/gb_staff_numbers', '/rest/v1/rpc/gb_active_numbers', '/rest/v1/rpc/gb_retention_numbers']);
  // Supabase failing for this part leaves the rest standing.
  await withFetch(async (input) => new URL(input).pathname.endsWith('gb_staff_numbers')
    ? Response.json({ days: [], topGames: [] }) : new Response('no', { status: 500 }), async () => {
    const r = await s.supabaseFollowUp(s.call(s.staff, 'admin.numbers', {}));
    assert.equal(r.active, null);
    assert.equal(r.activeUnavailable, true);
    assert.equal(r.unavailable, undefined);
  });
});

test('deleting an account drops its waiting rows and asks Supabase to delete the rest', async () => {
  const s = makeServer(ENV);
  const u = signUp(s, 'LeavingSoon'), stay = signUp(s, 'StayingHere');
  s.markActive(u, 'posted');
  s.markActive(stay, 'posted');
  const who = s.activeWho(u);
  s.forgetActive(u);
  assert.deepEqual(actives(s).map((r) => r.who), [s.activeWho(stay)]);
  const calls = [];
  await withFetch(async (input, init) => { calls.push([init.method, new URL(input).pathname + new URL(input).search]); return new Response(null, { status: 204 }); },
    () => s.sendActiveForgets());
  assert.deepEqual(calls, [['DELETE', '/rest/v1/gb_signup_days?who=eq.' + who], ['DELETE', '/rest/v1/gb_active_days?who=eq.' + who]]);
  assert.equal(s.activeForget.length, 0);
});

test('old active days are trimmed once a day', async () => {
  const s = makeServer(ENV);
  const calls = [];
  await withFetch(async (input, init) => { calls.push([new URL(input).pathname, JSON.parse(init.body)]); return Response.json(0); }, async () => {
    await s.recordDailyNumbers();
    s.numbersAt = 0;
    await s.recordDailyNumbers();
  });
  const trims = calls.filter(([fn]) => fn === '/rest/v1/rpc/gb_trim_active_days');
  assert.equal(trims.length, 1);
  assert.deepEqual(trims[0][1], { p_keep_days: 400 });
});
