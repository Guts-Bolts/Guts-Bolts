// Farm Guard (worker/farmguard.js): no farming free Bolts with lots of accounts.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { makeServer, signUp, device } from './helpers.mjs';
import { kDeviceFree, kNetworkNew, networkOf, isFreeRef } from '../farmguard.js';

const DEV = 'd'.repeat(32), DEV2 = 'e'.repeat(32);
// A request "from" a place: s.op is called the way handle() would, with farmFrom set.
function from(s, me, op, args, place) {
  s.farmFrom = place;
  try { return s.call(me, op, args || {}); } finally { s.farmFrom = null; }
}
// A new account made on a device/network: its welcome Bolts are checked like account.signup does.
function makeAccount(s, name, place) {
  const u = signUp(s, name);
  u.ledger = u.ledger.filter((e) => e[3] !== 'welcome');   // (signUp gave them; do it the real way)
  s.farmRecord(u, place);
  Object.assign(s.farmOf(u), { madeNet: s.farmPrint('net', networkOf(place.ip)), madeAt: Math.floor(Date.now() / 1000) });
  s.add(u, 100, 'Welcome to Guts&Bolts!', 'welcome');
  s.flush();
  return u;
}

test('which Bolts are free, and the network part of an address', () => {
  for (const r of ['welcome', 'daily:2026-11-30', 'play:2026-11-30', 'level:3', 'promo:GUTS']) assert.ok(isFreeRef(r), r);
  for (const r of ['gift:ab', 'stripe:1', 'code:x', 'buy:5', 'carry']) assert.ok(!isFreeRef(r), r);
  assert.equal(networkOf('1.2.3.4'), '1.2.3.4');
  assert.equal(networkOf('2001:db8:1:2:aaaa:bbbb:cccc:dddd'), '2001:db8:1:2');
  assert.equal(networkOf('2001:db8::1'), '2001:db8:0:0', 'short IPv6 is filled in');
  assert.equal(networkOf('unknown'), '');
});

test('the IP address is never kept, only a salted fingerprint', () => {
  const s = makeServer();
  const ann = makeAccount(s, 'ann', { ip: '203.0.113.9', device: DEV });
  const saved = JSON.stringify(ann.farm);
  assert.ok(!saved.includes('203.0.113'), 'no raw IP');
  assert.ok(!saved.includes(DEV), 'no raw device id');
  assert.equal(ann.farm.net.length, 1);
  assert.equal(ann.farm.dev.length, 1);
});

test('one device: the first few accounts get free Bolts, the rest are held (not lost)', () => {
  const s = makeServer();
  const place = { ip: '198.51.100.7', device: DEV };
  const people = [];
  for (let i = 0; i < kDeviceFree + 2; i++) people.push(makeAccount(s, 'farm' + i, place));
  for (let i = 0; i < kDeviceFree; i++) assert.equal(s.balance(people[i]), 100, 'account ' + i + ' got its welcome Bolts');
  const extra = people[kDeviceFree];
  assert.equal(s.balance(extra), 0, 'the 4th account on one device has its welcome Bolts held');
  assert.equal(s.farmHeldTotal(extra), 100);
  assert.equal(s.meJson(extra).heldBolts, 100);
  // Daily Bolts are held too, and can't be claimed twice while held.
  const d = from(s, extra, 'bolts.daily', {}, place);
  assert.ok(d.ok, d.error);
  assert.equal(d.held, 25);
  assert.match(d.heldNote, /quick check/);
  assert.equal(from(s, extra, 'bolts.daily', {}, place).ok, false, 'already claimed today');
  assert.equal(s.farmHeldTotal(extra), 125);
  // Bought Bolts and staff gifts are never held.
  s.add(extra, 500, 'Bought 500 Bolts', 'stripe:test');
  assert.equal(s.balance(extra), 500);
});

test('a different device on another network is not affected', () => {
  const s = makeServer();
  for (let i = 0; i < kDeviceFree + 1; i++) makeAccount(s, 'farm' + i, { ip: '198.51.100.7', device: DEV });
  const bob = makeAccount(s, 'bob', { ip: '192.0.2.50', device: DEV2 });
  assert.equal(s.balance(bob), 100);
});

test('one network: the first few NEW accounts get free Bolts, then they are held (a school can be marked fine)', () => {
  const s = makeServer();
  const people = [];
  for (let i = 0; i < kNetworkNew + 1; i++) {
    const dev = (i + 1).toString(16).padStart(32, '0');   // all different browsers
    people.push(makeAccount(s, 'kid' + i, { ip: '203.0.113.20', device: dev }));
  }
  for (let i = 0; i < kNetworkNew; i++) assert.equal(s.balance(people[i]), 100, 'kid ' + i);
  const last = people[kNetworkNew];
  assert.equal(s.farmHeldTotal(last), 100, 'the next new account on the same network waits for a check');
  // Old accounts just visiting from that network are fine (only where accounts were MADE counts).
  const old = signUp(s, 'teacher');
  from(s, old, 'bolts.daily', {}, { ip: '203.0.113.20', device: 'f'.repeat(32) });
  assert.equal(s.farmHeldTotal(old), 0);
});

test('staff see the linked accounts and can release, drop or trust', () => {
  const s = makeServer();
  const place = { ip: '198.51.100.7', device: DEV };
  const people = [];
  for (let i = 0; i < kDeviceFree + 2; i++) people.push(makeAccount(s, 'farm' + i, place));
  const [a, b] = people.slice(kDeviceFree);
  assert.equal(s.call(people[0], 'admin.farmList').ok, false, 'staff only');

  const list = s.call(s.staff, 'admin.farmList');
  assert.ok(list.ok, list.error);
  assert.equal(list.waiting.length, 2);
  assert.equal(list.waiting[0].linked, people.length - 1);
  assert.match(list.waiting[0].why, /one device/);
  assert.equal(list.groups[0].size, people.length, 'the device group');

  const who = s.call(s.staff, 'admin.farmWho', { to: a.id });
  assert.ok(who.ok, who.error);
  assert.equal(who.total, people.length - 1);
  assert.deepEqual(who.linked[0].how, ['device', 'network']);

  // admin.find shows how many accounts are linked to each person.
  const found = s.call(s.staff, 'admin.find', { query: 'farm0' });
  assert.equal(found.users.find((u) => u.id === people[0].id).linked, people.length - 1);

  assert.equal(s.call(s.staff, 'admin.farmRelease', { to: a.id }).released, 100);
  assert.equal(s.balance(a), 100);
  assert.equal(s.farmHeldTotal(a), 0);
  assert.equal(s.call(s.staff, 'admin.farmDrop', { to: b.id }).dropped, 100);
  assert.equal(s.balance(b), 0);

  // Trusted: nothing is held for them any more.
  assert.ok(s.call(s.staff, 'admin.farmTrust', { to: b.id, on: true }).ok);
  const d = from(s, b, 'bolts.daily', {}, place);
  assert.equal(d.held, undefined);
  assert.equal(s.balance(b), 25);
  assert.ok(s.staffLog.some((x) => /linked accounts check/.test(x.text)), 'staff actions are in the log');
});

test('real sign ups: the 4th account made in one browser gets its welcome Bolts held', () => {
  const s = makeServer();
  const auth = 'c'.repeat(64);
  const where = { ip: '198.51.100.99', device: DEV, web: true };
  const made = [];
  for (let n = 1; n <= kDeviceFree + 1; n++) {
    const d = device(s, 40 + n);   // a fresh key pair each time (like logging out and signing up again)
    const up = s.handle(d.request('account.signup', { username: 'alt' + n, salt: '1'.repeat(32), auth, key: '2'.repeat(208) }), where);
    assert.ok(up.ok, up.error);
    made.push({ up, u: s.users.get(d.account) });
  }
  for (let i = 0; i < kDeviceFree; i++) assert.equal(s.balance(made[i].u), 100);
  const last = made[kDeviceFree];
  assert.equal(s.balance(last.u), 0);
  assert.equal(last.up.held, 100, 'the sign-up answer says the Bolts are held');
  assert.equal(last.up.me.heldBolts, 100);
  assert.equal(s.farmFrom, null, 'cleared after the request');
  assert.ok(!JSON.stringify(last.u.farm).includes('198.51.100'), 'no raw IP saved');
});

test('poison ban: one click bans every account on the device, and blocks new ones there', () => {
  const s = makeServer();
  const place = { ip: '198.51.100.7', device: DEV };
  const alts = [0, 1, 2].map((i) => makeAccount(s, 'alt' + i, place));
  const sameNet = makeAccount(s, 'sibling', { ip: '198.51.100.7', device: DEV2 });   // same house, own laptop
  const family = makeAccount(s, 'mum', place);
  s.call(s.staff, 'admin.farmTrust', { to: family.id, on: true });
  assert.equal(s.call(alts[0], 'admin.farmBanAll', { to: alts[1].id, reason: 'exploit' }).ok, false, 'staff only');
  assert.equal(s.call(s.staff, 'admin.farmBanAll', { to: alts[0].id }).ok, false, 'needs a reason');

  const r = s.call(s.staff, 'admin.farmBanAll', { to: alts[0].id, reason: 'exploit', note: 'Bolts farm', days: 0 });
  assert.ok(r.ok, r.error);
  assert.deepEqual(r.banned.map((u) => u.username).sort(), ['alt0', 'alt1', 'alt2']);
  assert.ok(alts.every((u) => u.banned), 'every account on the device is banned');
  assert.equal(sameNet.banned, false, 'same network only: left alone unless staff ask');
  assert.equal(family.banned, false, 'accounts marked fine are skipped');
  assert.equal(s.call(s.staff, 'admin.farmWho', { to: alts[0].id }).poisoned, true);
  assert.ok(s.staffLog.some((x) => /Poison ban on alt0/.test(x.text)));

  // A brand new account in the same browser can't be made.
  const auth = 'c'.repeat(64);
  const d = device(s, 77);
  const up = s.handle(d.request('account.signup', { username: 'alt9', salt: '1'.repeat(32), auth, key: '2'.repeat(208) }), place);
  assert.equal(up.ok, false);
  assert.match(up.error, /New accounts can't be made here/);
  // A different browser on the same network still can (the network wasn't included).
  const d2 = device(s, 78);
  const ok = s.handle(d2.request('account.signup', { username: 'neighbour', salt: '1'.repeat(32), auth, key: '2'.repeat(208) }), { ip: '198.51.100.7', device: 'a'.repeat(32) });
  assert.ok(ok.ok, ok.error);

  // Lifting the block lets the device sign up again (the bans stay).
  assert.ok(s.call(s.staff, 'admin.farmUnpoison', { to: alts[0].id }).unblocked > 0);
  const again = s.handle(d.request('account.signup', { username: 'alt9', salt: '1'.repeat(32), auth, key: '2'.repeat(208) }), place);
  assert.ok(again.ok, again.error);
  assert.ok(alts[0].banned);
});

test('poison ban with the network: also bans same-network accounts and blocks that network', () => {
  const s = makeServer();
  const a = makeAccount(s, 'a', { ip: '203.0.113.5', device: DEV });
  const b = makeAccount(s, 'b', { ip: '203.0.113.5', device: DEV2 });
  const r = s.call(s.staff, 'admin.farmBanAll', { to: a.id, reason: 'exploit', network: true, days: 7 });
  assert.ok(r.ok, r.error);
  assert.ok(b.banned && b.bannedUntil > 0, 'a timed ban for both');
  const d = device(s, 90);
  const up = s.handle(d.request('account.signup', { username: 'c', salt: '1'.repeat(32), auth: 'c'.repeat(64), key: '2'.repeat(208) }), { ip: '203.0.113.5', device: 'b'.repeat(32) });
  assert.equal(up.ok, false, 'the whole network is blocked while the ban lasts');
});

test('old fingerprints are forgotten: an account that moved on is no longer linked through them', () => {
  const s = makeServer();
  const a = makeAccount(s, 'a', { ip: '192.0.2.1', device: DEV });
  const b = makeAccount(s, 'b', { ip: '192.0.2.200', device: DEV2 });
  s.farmRecord(b, { ip: '192.0.2.1' });   // b once used a's network
  assert.ok(s.farmLinked(a).has(b.id));
  for (let i = 0; i < 10; i++) s.farmRecord(b, { ip: '198.18.0.' + i });   // then 10 other networks
  assert.ok(!b.farm.net.includes(s.farmPrint('net', '192.0.2.1')), 'only the newest 8 are kept');
  assert.ok(!s.farmLinked(a).has(b.id), 'and the old link is gone');
  delete s.farmIdx;   // (same answer when the index is built again from saved data)
  assert.ok(!s.farmLinked(a).has(b.id));
});

test('a very long list of held Bolts is folded together, never lost', () => {
  const s = makeServer();
  const place = { ip: '198.51.100.7', device: DEV };
  const people = [];
  for (let i = 0; i < kDeviceFree + 1; i++) people.push(makeAccount(s, 'farm' + i, place));
  const extra = people[kDeviceFree];
  for (let i = 0; i < 250; i++) s.add(extra, 5, 'Playing games', 'play:test' + i);
  assert.equal(s.farmHeldTotal(extra), 100 + 250 * 5, 'every Bolt is still there');
  assert.ok(extra.farm.held.length <= 200);
  assert.equal(extra.farm.held[0][3], 'farmcarry');
  assert.equal(s.call(s.staff, 'admin.farmRelease', { to: extra.id }).released, 1350);
  assert.equal(s.balance(extra), 1350);
});
