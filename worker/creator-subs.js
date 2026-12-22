// Creator subscriptions ("Supporters"): support a creator you like with Bolts every month.
// src/server/ServerSubs.cpp has the same rules.
//
// How it works:
//   - A creator turns it on (Communities > Supporters) with a monthly price in Bolts
//     (kSubMin to kSubMax), a line about what supporters get, and an optional thank-you note
//     that only their supporters can read (a secret word, a Discord link, early news...).
//   - Anyone signed up can press Support on their profile. They pay the price now and are a
//     supporter for kSubDays days. The creator gets kSharePercent of it (the same split as a
//     sale, worker/earnings.js splitSale); the rest is the fee.
//   - It renews by itself, the first time the supporter uses Guts&Bolts after their month runs
//     out (never charged for time they missed). They can switch renewing off at any time and
//     stay a supporter until the end of the month they paid for.
//   - The price a supporter pays is locked when they join: if the creator raises it later,
//     old supporters keep their price. If the creator lowers it, they pay the lower one.
//   - Renewing stops (and the supporter's bell rings) when they don't have enough Bolts, the
//     creator stopped taking supporters, either of them blocked the other, or the creator's
//     account was banned or deleted.
//   - Everyone sees how many supporters a creator has. Only the creator sees who they are.
//   - At most kSubMaxTo creators per supporter.
//
// Requests (need a signed-up account, except sub.info):
//   sub.setup  {price, perk, thanks}     -> {setup}         price 0 = stop taking supporters (renewing stops too)
//   sub.info   {creator}                 -> {creator, open, price, perk, supporters, self, mine, thanks}
//                                           creator: account id or user number. mine: {price, since, until, renew, months, active} or null.
//                                           thanks: only for the creator, their active supporters and staff.
//   sub.join   {creator}                 -> same as sub.info  (pays the price now)
//   sub.renew  {creator, on}             -> same as sub.info  (switch renewing on or off)
//   sub.mine   {}                        -> {setup, supporting: [...], supporters: [...], active, earned}

import { splitSale } from './earnings.js';

export const kSubMin = 10, kSubMax = 5000, kSubDays = 30, kSubPerk = 300, kSubThanks = 500, kSubMaxTo = 50;
export const kSubTerm = kSubDays * 86400;
export const SUB_LOOK_ONLY = ['sub.info'];
export const SUB_COSTLY = { 'sub.join': [10, 30, 86400], 'sub.setup': [20, 60, 3600] };

const okay = (extra) => Object.assign({ ok: true }, extra || {});
const fail = (error) => ({ ok: false, error });
const now = () => Math.floor(Date.now() / 1000);
const str = (a, k) => (a && typeof a[k] === 'string' ? a[k] : '');

export function installCreatorSubs(Cls, say) {
  const P = Cls.prototype;

  // this.subs: creator id -> {price, perk, thanks, fans: {supporter id: {price, since, until, renew, months, paid}}}
  // this.subsTo: supporter id -> Set of creator ids (worked out when loading)
  P.subsInit = function () {
    if (this.subs) return;
    this.sql.exec('CREATE TABLE IF NOT EXISTS creator_subs (id TEXT PRIMARY KEY, data TEXT NOT NULL)');
    this.subs = new Map();
    this.subsTo = new Map();
    for (const r of this.sql.exec('SELECT id, data FROM creator_subs')) {
      const box = JSON.parse(r.data);
      this.subs.set(r.id, box);
      for (const fan of Object.keys(box.fans || {})) this.subsLink(fan, r.id);
    }
  };
  P.subsLink = function (fan, creator) {
    if (!this.subsTo.has(fan)) this.subsTo.set(fan, new Set());
    this.subsTo.get(fan).add(creator);
  };
  P.subsBox = function (creatorId) {
    this.subsInit();
    let box = this.subs.get(creatorId);
    if (!box) { box = { price: 0, perk: '', thanks: '', fans: {} }; this.subs.set(creatorId, box); }
    if (!box.fans || typeof box.fans !== 'object') box.fans = {};
    return box;
  };
  P.subsSave = function (creatorId) {
    const box = this.subs.get(creatorId);
    if (box) this.sql.exec('INSERT OR REPLACE INTO creator_subs (id, data) VALUES (?, ?)', creatorId, JSON.stringify(box));
  };
  P.subsWho = function (u) {
    return u ? { id: u.id, userId: u.userId, name: u.name, username: u.username } : { id: '', userId: 0, name: '(deleted)', username: '' };
  };
  // Why `fan` can't support `creator` right now ('' = they can).
  P.subsBlocked = function (fan, creator) {
    if (!creator || creator.userId <= 0 || creator.deleted) return 'That person isn\'t on Guts&Bolts any more.';
    if (creator.banned) return 'You can\'t support this person right now.';
    if (this.blocks(fan, creator) || this.blocks(creator, fan)) return 'You can\'t support this person.';
    return '';
  };
  // Take a month's payment from fan and give the creator their share.
  P.subsPay = function (fan, creator, price, t, why) {
    const { share } = splitSale(price);
    const ref = 'sub:' + creator.id + ':' + t.toString(16);
    this.add(fan, -price, why + ' ' + creator.name + ' for a month', ref);
    if (share > 0) this.add(creator, share, 'Supporter: ' + fan.name, ref);
    return share;
  };
  // Renew the months that ran out for this person (called on each of their requests; cheap when there's nothing to do).
  P.subsTick = function (me) {
    this.subsInit();
    const mine = this.subsTo.get(me.id);
    if (!mine || !mine.size) return;
    const t = now();
    for (const cid of mine) {
      const box = this.subs.get(cid);
      const fan = box && box.fans[me.id];
      if (!fan || !fan.renew || fan.until > t) continue;
      const creator = this.findUser(cid);
      const price = Math.min(fan.price, box.price || 0);
      let why = '';
      if (!box.price) why = (creator ? creator.name : 'That creator') + ' stopped taking supporters';
      else if (this.subsBlocked(me, creator)) why = 'you can\'t support ' + (creator ? creator.name : 'them') + ' any more';
      else if (this.balance(me) < price) why = 'you didn\'t have ' + price + ' Bolts';
      if (why) {
        fan.renew = false;
        this.subsSave(cid);
        this.notify(me, 'supporter', 'Your support for ' + (creator ? creator.name : 'a creator') + ' ended: ' + why + '.', creator ? String(creator.userId) : '');
        continue;
      }
      const share = this.subsPay(me, creator, price, t, 'Supported');
      fan.price = price;
      fan.until = t + kSubTerm;
      fan.months = (fan.months || 0) + 1;
      fan.paid = (fan.paid || 0) + share;
      this.subsSave(cid);
    }
  };

  P.subsInfo = function (creator, me) {
    const box = this.subsBox(creator.id);
    const t = now();
    let supporters = 0;
    for (const f of Object.values(box.fans)) if (f.until > t) supporters++;
    const f = me ? box.fans[me.id] : null;
    const mine = f ? { price: f.price, since: f.since, until: f.until, renew: !!f.renew, months: f.months || 0, active: f.until > t } : null;
    const self = !!me && me.id === creator.id;
    const out = { creator: this.subsWho(creator), open: box.price > 0, price: box.price || 0, perk: box.perk || '', supporters, self, mine };
    if (self || (mine && mine.active) || (me && this.isStaff(me))) out.thanks = box.thanks || '';
    return out;
  };

  P.subOp = function (name, me, args) {
    this.subsInit();
    const t = now();
    const findCreator = () => {
      const raw = args && args.creator;
      const u = typeof raw === 'number' ? this.findUserId(raw) : /^\d{1,12}$/.test(String(raw || '')) ? this.findUserId(Number(raw)) : this.findUser(str(args, 'creator'));
      return u && u.userId > 0 && !u.deleted ? u : null;
    };
    if (name === 'sub.info') {
      const c = findCreator();
      if (!c) return fail('That person doesn\'t exist.');
      return okay(this.subsInfo(c, me && me.userId > 0 ? me : null));
    }
    if (me.userId === 0) return fail('Sign up to support creators.');
    if (name === 'sub.setup') {
      const price = Math.floor(Number(args.price) || 0);
      if (price !== 0 && (price < kSubMin || price > kSubMax)) return fail('Pick a monthly price from ' + kSubMin + ' to ' + kSubMax + ' Bolts (or 0 to stop).');
      const box = this.subsBox(me.id);
      box.price = price;
      box.perk = say(str(args, 'perk'), kSubPerk, false);
      box.thanks = say(str(args, 'thanks'), kSubThanks, true);
      this.subsSave(me.id);
      return okay({ setup: { price: box.price, perk: box.perk, thanks: box.thanks, open: box.price > 0 } });
    }
    if (name === 'sub.join' || name === 'sub.renew') {
      const c = findCreator();
      if (!c) return fail('That person doesn\'t exist.');
      if (c.id === me.id) return fail('You can\'t support yourself.');
      const box = this.subsBox(c.id);
      const fan = box.fans[me.id];
      if (name === 'sub.renew') {
        if (!fan) return fail('You don\'t support ' + c.name + '.');
        const on = args.on !== false;
        if (on && !box.price) return fail(c.name + ' isn\'t taking supporters right now.');
        fan.renew = on;
        this.subsSave(c.id);
        return okay(this.subsInfo(c, me));
      }
      if (fan && fan.until > t) return fail('You already support ' + c.name + '.');
      const why = this.subsBlocked(me, c);
      if (why) return fail(why);
      if (!box.price) return fail(c.name + ' isn\'t taking supporters right now.');
      const to = this.subsTo.get(me.id);
      if (!fan && to && to.size >= kSubMaxTo) return fail('You can support up to ' + kSubMaxTo + ' creators at once.');
      if (this.balance(me) < box.price) return fail('You need ' + (box.price - this.balance(me)) + ' more Bolts for that.');
      const share = this.subsPay(me, c, box.price, t, 'Supported');
      const f = fan || { since: t, months: 0, paid: 0 };
      if (fan && fan.until <= t) f.since = t;   // coming back after a gap starts a new run
      Object.assign(f, { price: box.price, until: t + kSubTerm, renew: true, months: (f.months || 0) + 1, paid: (f.paid || 0) + share });
      box.fans[me.id] = f;
      this.subsLink(me.id, c.id);
      this.subsSave(c.id);
      this.notify(c, 'supporter', me.name + ' is now supporting you! You got ' + share + ' Bolts.', String(me.userId));
      return okay(this.subsInfo(c, me));
    }
    if (name === 'sub.mine') {
      const box = this.subsBox(me.id);
      const supporting = [];
      for (const cid of this.subsTo.get(me.id) || []) {
        const b = this.subs.get(cid), f = b && b.fans[me.id];
        if (!f) continue;
        const c = this.findUser(cid);
        supporting.push({ creator: this.subsWho(c), price: f.price, since: f.since, until: f.until, renew: !!f.renew, months: f.months || 0,
          active: f.until > t, perk: b.perk || '', thanks: f.until > t ? b.thanks || '' : '' });
      }
      supporting.sort((a, b) => Number(b.active) - Number(a.active) || b.until - a.until);
      const supporters = Object.entries(box.fans).map(([id, f]) => ({ user: this.subsWho(this.findUser(id)), price: f.price, since: f.since,
        until: f.until, renew: !!f.renew, months: f.months || 0, paid: f.paid || 0, active: f.until > t }));
      supporters.sort((a, b) => Number(b.active) - Number(a.active) || b.months - a.months || a.since - b.since);
      return okay({ setup: { price: box.price || 0, perk: box.perk || '', thanks: box.thanks || '', open: box.price > 0 },
        supporting, supporters: supporters.slice(0, 500), active: supporters.filter((x) => x.active).length,
        earned: supporters.reduce((n, x) => n + x.paid, 0), limits: { min: kSubMin, max: kSubMax, days: kSubDays } });
    }
    return fail('Unknown request.');
  };
}
