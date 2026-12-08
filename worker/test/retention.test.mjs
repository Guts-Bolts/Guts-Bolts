// Come-back numbers (retention) on Staff > Numbers: signing up sends one hashed row to
// Supabase (gb_signup_days), the Staff page reads gb_retention_numbers, and deleting an
// account takes its sign-up row away too.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { makeServer, device } from './helpers.mjs';
import { signupRow } from '../active.js';

const ENV = { SUPABASE_URL: 'https://pfpzmmsosyetkcoymoct.supabase.co', SUPABASE_SECRET_KEY: 'sb_secret_test_only' };
const SIGNUP = { salt: '1'.repeat(32), auth: 'ab'.repeat(32), key: '2'.repeat(208) };
const signups = (s) => [...s.sql.exec("SELECT payload FROM supabase_outbox WHERE table_name = 'gb_signup_days'")].map((r) => JSON.parse(r.payload));

function withFetch(mock, run) {
  const original = globalThis.fetch;
  globalThis.fetch = mock;
  return Promise.resolve().then(run).finally(() => { globalThis.fetch = original; });
}

test('a sign-up row is just the hash and the day', () => {
  assert.deepEqual(signupRow('a'.repeat(40), '2026-12-08'), { id: 'a'.repeat(40), day: '2026-12-08', who: 'a'.repeat(40) });
});

test('signing up sends one hashed sign-up row, and nothing that names them', () => {
  const s = makeServer(ENV);
  const d = device(s, 71);
  const up = d.call('account.signup', { username: 'NewcomerOne', ...SIGNUP });
  assert.ok(up.ok, up.error);
  const me = s.users.get(d.account);
  const rows = signups(s);
  assert.equal(rows.length, 1);
  assert.deepEqual(Object.keys(rows[0]).sort(), ['day', 'id', 'who']);
  assert.equal(rows[0].who, s.activeWho(me));
  assert.equal(rows[0].id, rows[0].who);
  assert.match(rows[0].day, /^\d{4}-\d{2}-\d{2}$/);
  const text = JSON.stringify(rows);
  assert(!text.includes(me.id) && !text.includes('NewcomerOne'));
  // A failed second sign-up on the same device doesn't make another row.
  assert.equal(d.call('account.signup', { username: 'NewcomerTwo', ...SIGNUP }).ok, false);
  assert.equal(signups(s).length, 1);
});

test('without Supabase no sign-up row is kept', () => {
  const s = makeServer();
  const d = device(s, 72);
  assert.ok(d.call('account.signup', { username: 'NoSupabaseNewcomer', ...SIGNUP }).ok);
  assert.equal(signups(s).length, 0);
});

test('deleting an account drops its waiting sign-up row', () => {
  const s = makeServer(ENV);
  const leaving = device(s, 73), staying = device(s, 74);
  assert.ok(leaving.call('account.signup', { username: 'LeavingNewcomer', ...SIGNUP }).ok);
  assert.ok(staying.call('account.signup', { username: 'StayingNewcomer', ...SIGNUP }).ok);
  s.forgetActive(s.users.get(leaving.account));
  assert.deepEqual(signups(s).map((r) => r.who), [s.activeWho(s.users.get(staying.account))]);
});

test('Staff numbers read the come-back numbers, and a failure leaves the rest standing', async () => {
  const s = makeServer(ENV);
  const retention = { today: '2026-12-08', since: '2026-12-08', d1: { base: 0, back: 0 }, d7: { base: 0, back: 0 }, d30: { base: 0, back: 0 },
    weeks: [{ from: '2026-12-02', to: '2026-12-08', joined: 3, d1: { base: 0, back: 0 }, d7: { base: 0, back: 0 }, d30: { base: 0, back: 0 } }] };
  await withFetch(async (input) => {
    const fn = new URL(input).pathname;
    if (fn.endsWith('gb_staff_numbers')) return Response.json({ days: [], topGames: [] });
    if (fn.endsWith('gb_active_numbers')) return Response.json({ week: 1 });
    assert.equal(fn, '/rest/v1/rpc/gb_retention_numbers');
    return Response.json(retention);
  }, async () => {
    const r = await s.supabaseFollowUp(s.call(s.staff, 'admin.numbers', {}));
    assert.deepEqual(r.retention, retention);
    assert.equal(r.retentionUnavailable, undefined);
  });
  await withFetch(async (input) => new URL(input).pathname.endsWith('gb_retention_numbers')
    ? new Response('no', { status: 404 }) : Response.json({ days: [], topGames: [] }), async () => {
    const r = await s.supabaseFollowUp(s.call(s.staff, 'admin.numbers', {}));
    assert.equal(r.retention, null);
    assert.equal(r.retentionUnavailable, true);
    assert.equal(r.unavailable, undefined);
    assert.equal(r.activeUnavailable, undefined);
  });
});

test('only staff can see the numbers', () => {
  const s = makeServer(ENV);
  const d = device(s, 75);
  assert.ok(d.call('account.signup', { username: 'CuriousNewcomer', ...SIGNUP }).ok);
  const r = d.call('admin.numbers', {});
  assert.equal(r.ok, false);
});
