// Creator subscriptions ("Supporters"): back a creator with Bolts every month
// (worker/creator-subs.js; src/server/ServerSubs.cpp has the same rules).
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { makeServer } from './helpers.mjs';
import { kSubTerm, kSubMaxTo } from '../creator-subs.js';

const bells = (u, kind = 'supporter') => (u.notes || []).filter((n) => n.kind === kind);

test('a creator sets a price; a supporter pays it, the creator gets 70%, and only supporters read the thank-you note', () => {
  const s = makeServer();
  const ann = s.signUp('ann'), bob = s.signUp('bob'), cat = s.signUp('cat');
  let r = s.call(bob, 'sub.join', { creator: ann.id });
  assert.match(r.error, /isn't taking supporters/);
  assert.match(s.call(ann, 'sub.setup', { price: 5 }).error, /from 10 to 5000/);
  r = s.call(ann, 'sub.setup', { price: 50, perk: 'A shout-out in every video', thanks: 'Secret word: bolts' });
  assert.ok(r.ok, r.error);
  assert.deepEqual(r.setup, { price: 50, perk: 'A shout-out in every video', thanks: 'Secret word: bolts', open: true });
  r = s.call(cat, 'sub.info', { creator: ann.userId });
  assert.equal(r.price, 50);
  assert.equal(r.supporters, 0);
  assert.equal(r.thanks, undefined, 'not a supporter: no thank-you note');
  r = s.call(bob, 'sub.join', { creator: String(ann.userId) });
  assert.ok(r.ok, r.error);
  assert.equal(r.supporters, 1);
  assert.equal(r.mine.active, true);
  assert.equal(r.mine.months, 1);
  assert.equal(r.thanks, 'Secret word: bolts');
  assert.equal(s.balance(bob), 50);
  assert.equal(s.balance(ann), 135, 'welcome 100 + 70% of 50');
  assert.match(bells(ann)[0].text, /bob is now supporting you! You got 35 Bolts/);
  assert.match(s.call(bob, 'sub.join', { creator: ann.id }).error, /already support/);
  r = s.call(ann, 'sub.mine', {});
  assert.equal(r.active, 1);
  assert.equal(r.earned, 35);
  assert.equal(r.supporters[0].user.name, 'bob');
  r = s.call(bob, 'sub.mine', {});
  assert.equal(r.supporting[0].creator.name, 'ann');
  assert.equal(r.supporting[0].thanks, 'Secret word: bolts');
});

test('who can support whom', () => {
  const s = makeServer();
  const ann = s.signUp('ann'), bob = s.signUp('bob'), cat = s.signUp('cat');
  assert.ok(s.call(ann, 'sub.setup', { price: 500 }).ok);
  assert.match(s.call(ann, 'sub.join', { creator: ann.id }).error, /yourself/);
  assert.match(s.call(bob, 'sub.join', { creator: ann.id }).error, /need 400 more Bolts/);
  assert.equal(s.balance(bob), 100, 'nothing taken');
  assert.ok(s.call(ann, 'block.add', { user: cat.id }).ok);
  s.add(cat, 1000, 'test', 'test');
  assert.match(s.call(cat, 'sub.join', { creator: ann.id }).error, /can't support/);
  assert.match(s.call(bob, 'sub.join', { creator: 'nobody' }).error, /doesn't exist/);
  const guest = s.user('c'.repeat(64));
  assert.match(s.call(guest, 'sub.join', { creator: ann.id }).error, /Sign up/);
  assert.ok(s.call(guest, 'sub.info', { creator: ann.id }).ok, 'anyone can look');
});

test('it renews by itself when the month runs out, at the locked (or lower) price, and stops when Bolts run out', () => {
  const s = makeServer();
  const ann = s.signUp('ann'), bob = s.signUp('bob');
  assert.ok(s.call(ann, 'sub.setup', { price: 40 }).ok);
  assert.ok(s.call(bob, 'sub.join', { creator: ann.id }).ok);
  assert.ok(s.call(ann, 'sub.setup', { price: 100 }).ok, 'price goes up: bob keeps 40');
  const fan = () => s.subs.get(ann.id).fans[bob.id];
  fan().until = Math.floor(Date.now() / 1000) - 1;   // a month went by
  let r = s.call(bob, 'sub.info', { creator: ann.id });   // any request renews
  assert.equal(r.mine.months, 2);
  assert.equal(r.mine.active, true);
  assert.equal(s.balance(bob), 20);
  assert.ok(fan().until > Math.floor(Date.now() / 1000) + kSubTerm - 10);
  fan().until = 1;
  r = s.call(bob, 'sub.info', { creator: ann.id });
  assert.equal(r.mine.active, false, 'only 20 Bolts left: not renewed');
  assert.equal(r.mine.renew, false);
  assert.equal(s.balance(bob), 20);
  assert.match(bells(bob)[0].text, /support for ann ended: you didn't have 40 Bolts/);
  assert.equal(r.thanks, undefined);
  // Coming back later pays the price of today.
  s.add(bob, 200, 'test', 'test');
  assert.ok(s.call(bob, 'sub.join', { creator: ann.id }).ok);
  assert.equal(fan().price, 100);
  assert.equal(fan().months, 3);
});

test('switching renewing off keeps the month you paid for; the creator stopping ends renewals', () => {
  const s = makeServer();
  const ann = s.signUp('ann'), bob = s.signUp('bob'), cat = s.signUp('cat');
  assert.ok(s.call(ann, 'sub.setup', { price: 10 }).ok);
  assert.ok(s.call(bob, 'sub.join', { creator: ann.id }).ok);
  assert.ok(s.call(cat, 'sub.join', { creator: ann.id }).ok);
  let r = s.call(bob, 'sub.renew', { creator: ann.id, on: false });
  assert.equal(r.mine.renew, false);
  assert.equal(r.mine.active, true);
  s.subs.get(ann.id).fans[bob.id].until = 1;
  r = s.call(bob, 'sub.info', { creator: ann.id });
  assert.equal(r.mine.active, false);
  assert.equal(s.balance(bob), 90, 'not charged again');
  assert.equal(bells(bob).length, 0);
  assert.ok(s.call(ann, 'sub.setup', { price: 0 }).ok);
  assert.match(s.call(bob, 'sub.renew', { creator: ann.id, on: true }).error, /isn't taking supporters/);
  s.subs.get(ann.id).fans[cat.id].until = 1;
  s.call(cat, 'sub.mine', {});
  assert.equal(s.balance(cat), 90);
  assert.match(bells(cat)[0].text, /ann stopped taking supporters/);
});

test('at most 50 creators each, and it\'s all kept after a restart', () => {
  const s = makeServer();
  const bob = s.signUp('bob');
  s.add(bob, 10000, 'test', 'test');
  let last;
  for (let i = 0; i <= kSubMaxTo; i++) {
    last = s.signUp('maker' + i);
    assert.ok(s.call(last, 'sub.setup', { price: 10 }).ok);
    const r = s.call(bob, 'sub.join', { creator: last.id });
    if (i < kSubMaxTo) assert.ok(r.ok, r.error); else assert.match(r.error, /up to 50/);
  }
  s.subs = null;
  s.subsTo = null;
  assert.equal(s.call(bob, 'sub.mine', {}).supporting.length, kSubMaxTo);
});
