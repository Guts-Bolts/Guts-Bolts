// Creator earnings (Create > Earnings, worker/earnings.js): Bolts earned per thing you made and
// the fee Guts&Bolts kept, lifetime and for the last 30 days.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { makeServer } from './helpers.mjs';
import { splitSale, dayFee, lifetimeOf, earningsReport } from '../earnings.js';

test('a sale splits into the creator share and the fee', () => {
  assert.deepEqual(splitSale(40), { gross: 40, share: 28, fee: 12 });
  assert.deepEqual(splitSale(1), { gross: 1, share: 0, fee: 1 });
  assert.deepEqual(splitSale(0), { gross: 0, share: 0, fee: 0 });
  assert.deepEqual(splitSale(-5), { gross: 0, share: 0, fee: 0 });
});

test('older days without a fee work it out from the share, and say so', () => {
  assert.deepEqual(dayFee({ bolts: 70 }), { fee: 30, estimated: true });
  assert.deepEqual(dayFee({ bolts: 70, fee: 31 }), { fee: 31, estimated: false });
  assert.deepEqual(dayFee({ plays: 3 }), { fee: 0, estimated: false });
  assert.deepEqual(lifetimeOf({ days: { '2026-11-01': { bolts: 14 }, '2026-11-02': { bolts: 7 } } }), { bolts: 21, fee: 9, estimated: true });
});

test('selling an item shows up on the earnings page with its fee', () => {
  const s = makeServer();
  const maker = s.signUp('EarnMaker'), buyer = s.signUp('EarnBuyer'), buyer2 = s.signUp('EarnBuyer2');
  const hat = s.addGame(maker, 'Earning Hat', { kind: 'hat', price: 40 });
  assert.ok(s.call(buyer, 'buy', { id: hat.id }).ok);
  assert.ok(s.call(buyer2, 'buy', { id: hat.id }).ok);
  const r = s.call(maker, 'creator.earnings');
  assert.ok(r.ok, r.error);
  assert.equal(r.sharePercent, 70);
  assert.equal(r.days.length, 30);
  const it = r.items.find((x) => x.id === hat.id);
  assert.equal(it.earned, 56);
  assert.equal(it.fees, 24);
  assert.equal(it.gross, 80);
  assert.equal(it.earned30, 56);
  assert.equal(it.fees30, 24);
  assert.equal(it.bolts30[29], 56);
  assert.equal(it.fees30Days[29], 24);
  assert.equal(it.estimated, false);
  assert.equal(r.totals.earned, 56);
  assert.equal(r.totals.fees, 24);
  assert.equal(r.totals.sales, 2);
  // The money really moved like the page says.
  assert.equal(s.balance(maker), 100 + 56);
});

test('passes and products count on their game, but only once in the totals', () => {
  const s = makeServer();
  const maker = s.signUp('PassMaker'), buyer = s.signUp('PassBuyer');
  const game = s.addGame(maker, 'Pass Game');
  const pass = s.addGame(maker, 'VIP', { kind: 'gamepass', price: 50, meta: { game: game.id } });
  s.paySeller(pass, buyer, 50, 'test:1');
  const r = s.call(maker, 'creator.earnings');
  const g = r.items.find((x) => x.id === game.id), p = r.items.find((x) => x.id === pass.id);
  assert.equal(p.earned, 35);
  assert.equal(p.game, game.id);
  assert.equal(g.earned, 35);
  assert.equal(g.fees, 15);
  assert.equal(r.totals.earned, 35);
  assert.equal(r.totals.fees, 15);
});

test('upload fees paid show next to what the item earned', () => {
  const s = makeServer();
  const maker = s.signUp('UploadPayer');
  const decal = s.addGame(maker, 'Paid Decal', { kind: 'decal', price: 0 });
  s.add(maker, -5, 'Upload fee: Paid Decal', 'upload:' + decal.id);
  const r = s.call(maker, 'creator.earnings');
  const it = r.items.find((x) => x.id === decal.id);
  assert.equal(it.uploadFee, 5);
  assert.equal(r.totals.uploadFees, 5);
});

test('only your own things, and guests are asked to sign up', () => {
  const s = makeServer();
  const maker = s.signUp('Mine1'), other = s.signUp('NotMine1');
  s.addGame(maker, 'Secret Hat', { kind: 'hat', price: 10 });
  const r = s.call(other, 'creator.earnings');
  assert.ok(r.ok);
  assert.equal(r.items.length, 0);
  const guest = s.user('c'.repeat(64));
  assert.equal(s.call(guest, 'creator.earnings').ok, false);
});

test('a thing from before this update starts from its kept days', () => {
  const day = new Date().toISOString().slice(0, 10);
  const r = earningsReport([{ id: 'x', kind: 'hat', name: 'Old Hat', price: 10, sales: 3, days: { [day]: { bolts: 21 } } }], [], [day], () => '');
  assert.equal(r.items[0].earned, 21);
  assert.equal(r.items[0].fees, 9);
  assert.equal(r.items[0].estimated, true);
});
