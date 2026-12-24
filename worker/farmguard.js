// Farm Guard: stops people farming free Bolts with lots of accounts (src/server/ServerFarm.cpp
// has the same rules for the C++ server).
//
// The problem: every new account gets 100 welcome Bolts, then daily Bolts, Bolts for playing,
// Bolts for levels and promo codes. Someone could make 50 accounts, collect all of that and
// pass it to their main account. So we notice which accounts come from the same place:
//
//   - the same device: a random id the website keeps in a cookie (gb_dev, set by worker/index.js)
//   - the same network: the internet address (IP) the requests come from
//
// Both are kept only as scrambled fingerprints (a hash with a secret salt), never the real IP
// address, and at most kKeep of each per account.
//
// The rules (soft, so a family, a school or a phone network isn't punished):
//   - one device: the kDeviceFree oldest accounts on it get free Bolts as usual
//   - one network: the first kNetworkNew accounts MADE on it in any kNetworkDays days do too
// Any other account still works normally (it can play, chat, buy...), but its FREE Bolts are
// held instead of given: they wait on the account until staff look (Staff > Linked accounts)
// and release them, drop them, or mark the person as fine (then nothing is held for them again).
// Nobody is banned by this. Bought Bolts, sales and staff gifts are never held.
//
// Requests (staff only):
//   admin.farmList     {}               -> {waiting, groups, rules}  accounts with held Bolts, biggest linked groups
//   admin.farmWho      {to}             -> {user, held, why, fine, linked: [{user, how, made}]}
//   admin.farmRelease  {to}             give them their held Bolts
//   admin.farmDrop     {to}             throw their held Bolts away
//   admin.farmTrust    {to, on}         "this person is fine": release, and never hold for them again (on: false undoes it)
//   admin.farmBanAll   {to, reason, note, days, network}
//                      a "poison ban": bans them AND every account on the same device (and, with network: true,
//                      the same network too; careful, that can be a whole school). Staff and accounts marked fine
//                      are skipped. Their devices (and networks) are then "poisoned": nobody can SIGN UP there
//                      until the ban ends (days 0 = for good) or staff lift it.
//                      Any staff member can do this, though a single admin.ban is owner only: the owner
//                      chose that on purpose (Dec 2026), so staff can clear farms without waiting.
//   admin.farmUnpoison {to}             let their devices and networks make new accounts again (doesn't unban anyone)
// Everyone: "me" has heldBolts; a reply that held something has held (how many) and heldNote.
// admin.find results get linked (how many other accounts share a device or network with them).

const now = () => Math.floor(Date.now() / 1000);
const okay = (extra) => Object.assign({ ok: true }, extra || {});
const fail = (error) => ({ ok: false, error });
const randomHex = (n) => Array.from(crypto.getRandomValues(new Uint8Array(n)), (b) => b.toString(16).padStart(2, '0')).join('');

export const kDeviceFree = 3;     // accounts per device that get free Bolts
export const kNetworkNew = 5;     // new accounts per network...
export const kNetworkDays = 30;   // ...in this many days that get free Bolts
const kKeep = 8;                  // fingerprints kept per account (newest)
const kHeldMax = 200;             // held entries kept per account

// Which Bolts are "free" (the ledger ref says where they came from).
export const isFreeRef = (ref) => typeof ref === 'string' &&
  (ref === 'welcome' || ref.startsWith('daily:') || ref.startsWith('play:') || ref.startsWith('level:') || ref.startsWith('promo:') || ref.startsWith('line:') || ref.startsWith('mission:'));   // line: Assembly Line Main Line Bolts; mission: missions.js rewards

// The network part of an IP: a whole IPv4 address, or the first half (/64) of an IPv6 one
// (phones and homes get a whole /64, and change the rest all the time).
export function networkOf(ip) {
  const s = String(ip || '').trim().toLowerCase();
  if (!s || s === 'unknown') return '';
  if (!s.includes(':')) return s;
  const [head, tail] = s.split('::');
  const parts = head ? head.split(':') : [];
  if (tail === undefined) return parts.slice(0, 4).join(':');
  const back = tail ? tail.split(':') : [];
  const full = [...parts, ...Array(Math.max(0, 8 - parts.length - back.length)).fill('0'), ...back];
  return full.slice(0, 4).map((x) => x.replace(/^0+(?=.)/, '')).join(':');
}

export function installFarmGuard(GbServerObject, hashHex) {
  const P = GbServerObject.prototype;
  const why = { device: 'Lots of accounts on one device', network: 'Lots of new accounts on one network' };

  // The secret salt: made once, kept in the database (meta), so the fingerprints can't be
  // turned back into IP addresses by trying every address.
  P.farmSalt = function () {
    if (!this.farmSaltValue) {
      this.farmSaltValue = this.getMeta('farmSalt', '');
      if (!this.farmSaltValue) {
        this.farmSaltValue = randomHex(16);
        this.sql.exec('INSERT OR REPLACE INTO meta (key, value) VALUES (?, ?)', 'farmSalt', JSON.stringify(this.farmSaltValue));
      }
    }
    return this.farmSaltValue;
  };
  P.farmPrint = function (kind, value) { return value ? hashHex(this.farmSalt() + '|' + kind + '|' + value).slice(0, 24) : ''; };
  P.farmOf = function (u) {
    if (!u.farm || typeof u.farm !== 'object') u.farm = {};
    const f = u.farm;
    if (!Array.isArray(f.dev)) f.dev = [];
    if (!Array.isArray(f.net)) f.net = [];
    if (!Array.isArray(f.held)) f.held = [];
    return f;
  };
  const counts = (u) => u && u.userId > 0 && !u.deleted;

  // Fingerprint -> the accounts that used it (built from everyone once, then kept up to date).
  P.farmIndex = function () {
    if (!this.farmIdx) {
      this.farmIdx = { dev: new Map(), net: new Map() };
      for (const u of this.users.values()) if (u.farm) this.farmIndexAdd(u);
    }
    return this.farmIdx;
  };
  P.farmIndexAdd = function (u) {
    const idx = this.farmIdx;
    if (!idx || !u.farm) return;
    for (const kind of ['dev', 'net']) for (const h of u.farm[kind] || []) {
      if (!idx[kind].has(h)) idx[kind].set(h, new Set());
      idx[kind].get(h).add(u.id);
    }
  };

  // Remember where this request came from (only new fingerprints are saved).
  P.farmRecord = function (u, from) {
    if (!from) return;
    const dev = /^[0-9a-f]{32}$/.test(from.device || '') ? this.farmPrint('dev', from.device) : '';
    const net = this.farmPrint('net', networkOf(from.ip));
    if (!dev && !net) return;
    const f = this.farmOf(u);
    let changed = false;
    const dropped = [];
    for (const [kind, h] of [['dev', dev], ['net', net]]) {
      if (!h || f[kind][0] === h) continue;
      const all = [h, ...f[kind].filter((x) => x !== h)];
      f[kind] = all.slice(0, kKeep);
      for (const old of all.slice(kKeep)) dropped.push([kind, old]);   // (too old: forget it, in the index too)
      changed = true;
    }
    if (dropped.length && this.farmIdx) for (const [kind, old] of dropped) {
      const set = this.farmIdx[kind].get(old);
      if (set) { set.delete(u.id); if (!set.size) this.farmIdx[kind].delete(old); }
    }
    if (changed) { this.farmIndex(); this.farmIndexAdd(u); this.saveUser(u); }
    return { dev, net };
  };

  // The other accounts that share a device or a network with u: id -> {dev, net}.
  P.farmLinked = function (u) {
    const out = new Map(), idx = this.farmIndex(), f = u.farm || {};
    for (const kind of ['dev', 'net']) for (const h of f[kind] || []) for (const id of idx[kind].get(h) || []) {
      if (id === u.id) continue;
      const v = this.users.get(id);
      if (!counts(v) || !(v.farm && (v.farm[kind] || []).includes(h))) continue;   // (only fingerprints they still have)
      if (!out.has(id)) out.set(id, { dev: false, net: false });
      out.get(id)[kind] = true;
    }
    return out;
  };

  // Should u's free Bolts be held? '' = no, else 'device' or 'network'.
  P.farmHold = function (u) {
    if (!counts(u) || this.isStaff(u)) return '';
    const f = u.farm;
    if (!f || f.ok) return '';
    const idx = this.farmIndex();
    for (const h of f.dev || []) {
      let older = 0;
      for (const id of idx.dev.get(h) || []) {
        const v = this.users.get(id);
        if (v && v.id !== u.id && counts(v) && v.userId < u.userId) older++;
      }
      if (older >= kDeviceFree) return 'device';
    }
    if (f.madeNet && f.madeAt) {
      let before = 0;
      for (const id of idx.net.get(f.madeNet) || []) {
        const v = this.users.get(id), vf = v && v.farm;
        if (!v || v.id === u.id || !counts(v) || !vf || vf.madeNet !== f.madeNet) continue;
        const earlier = vf.madeAt < f.madeAt || (vf.madeAt === f.madeAt && v.userId < u.userId);
        if (earlier && f.madeAt - vf.madeAt < kNetworkDays * 86400) before++;
      }
      if (before >= kNetworkNew) return 'network';
    }
    return '';
  };
  P.farmHeldTotal = function (u) { return (u.farm && Array.isArray(u.farm.held) ? u.farm.held : []).reduce((s, e) => s + e[0], 0); };

  // Free Bolts go through here: held instead of given when farmHold says so.
  const add = P.add;
  P.add = function (u, amount, reason, ref) {
    if (amount > 0 && isFreeRef(ref)) {
      const w = this.farmHold(u);
      if (w) {
        const f = this.farmOf(u);
        f.held.push([amount, reason, now(), ref]);
        // A very long list: fold the oldest ones together, so no held Bolts are ever lost.
        if (f.held.length > kHeldMax) {
          const old = f.held.splice(0, f.held.length - kHeldMax + 1);
          f.held.unshift([old.reduce((n, e) => n + e[0], 0), 'Earlier free Bolts', old[0][2], 'farmcarry']);
        }
        f.why = w;
        this.farmHeldNow = (this.farmHeldNow || 0) + amount;
        this.saveUser(u);
        return;
      }
    }
    return add.call(this, u, amount, reason, ref);
  };
  // (Held Bolts count as "got" already: no claiming today's daily Bolts over and over.)
  const hasRef = P.hasRef;
  P.hasRef = function (u, ref) {
    return hasRef.call(this, u, ref) || !!(u.farm && Array.isArray(u.farm.held) && u.farm.held.some((e) => e[3] === ref));
  };
  P.farmRelease = function (u) {
    const f = this.farmOf(u), list = f.held;
    f.held = [];
    delete f.why;
    let total = 0;
    for (const [amount, reason, , ref] of list) { add.call(this, u, amount, reason, ref); total += amount; }
    this.saveUser(u);
    return total;
  };

  // Where a request came from (worker/shield.js), for op() below.
  const handle = P.handle;
  P.handle = function (req, from = {}) {
    this.farmFrom = from;
    try { return handle.call(this, req, from); } finally { this.farmFrom = null; }
  };

  // Poisoned fingerprints (meta farmPoison): {dev: {hash: {until, at, by, about}}, net: {...}}. until 0 = for good.
  P.farmPoison = function () {
    if (!this.farmPoisonMap) {
      const m = this.getMeta('farmPoison', null);
      this.farmPoisonMap = m && typeof m === 'object' ? { dev: m.dev || {}, net: m.net || {} } : { dev: {}, net: {} };
    }
    return this.farmPoisonMap;
  };
  P.farmPoisonSave = function () {
    this.sql.exec('INSERT OR REPLACE INTO meta (key, value) VALUES (?, ?)', 'farmPoison', JSON.stringify(this.farmPoisonMap));
  };
  P.farmIsPoisoned = function (kind, h, t = now()) {
    const x = h && this.farmPoison()[kind][h];
    return !!x && (!x.until || x.until > t);
  };
  P.farmUserPoisoned = function (u) {
    const f = u.farm || {};
    return (f.dev || []).some((h) => this.farmIsPoisoned('dev', h)) || (f.net || []).some((h) => this.farmIsPoisoned('net', h));
  };

  P.farmUserJson = function (u) { return Object.assign(this.publicUser(u), { created: u.created || 0 }); };
  P.farmOp = function (name, me, args) {
    if (!this.isStaff(me)) return fail('Only staff can do that.');
    if (name === 'admin.farmList') {
      const waiting = [];
      for (const u of this.users.values()) {
        if (!counts(u) || !u.farm || !u.farm.held || !u.farm.held.length) continue;
        waiting.push({ user: this.farmUserJson(u), held: this.farmHeldTotal(u), why: why[u.farm.why] || '', linked: this.farmLinked(u).size,
          since: u.farm.held[0][2] });
      }
      waiting.sort((a, b) => b.held - a.held);
      // The biggest groups on one device (networks can be whole schools, so only devices here).
      const groups = [];
      for (const [, ids] of this.farmIndex().dev) {
        const people = [...ids].map((id) => this.users.get(id)).filter(counts);
        if (people.length >= 2) groups.push(people.sort((a, b) => a.userId - b.userId));
      }
      groups.sort((a, b) => b.length - a.length);
      return okay({ waiting: waiting.slice(0, 200), groups: groups.slice(0, 20).map((g) => ({ size: g.length, accounts: g.slice(0, 30).map((u) => this.farmUserJson(u)) })),
        rules: { deviceFree: kDeviceFree, networkNew: kNetworkNew, networkDays: kNetworkDays } });
    }
    const to = this.findPerson(args.to);
    if (!to || !counts(to)) return fail('There\'s no account like that.');
    const f = this.farmOf(to);
    if (name === 'admin.farmWho') {
      const linked = [...this.farmLinked(to)].map(([id, how]) => {
        const v = this.users.get(id);
        return { user: this.farmUserJson(v), how: [how.dev ? 'device' : '', how.net ? 'network' : ''].filter(Boolean),
          made: !!(v.farm && f.madeNet && v.farm.madeNet === f.madeNet), held: this.farmHeldTotal(v) };
      }).sort((a, b) => a.user.userId - b.user.userId);
      return okay({ user: this.farmUserJson(to), held: this.farmHeldTotal(to), why: why[f.why] || '', fine: !!f.ok, linked: linked.slice(0, 200), total: linked.length,
        poisoned: this.farmUserPoisoned(to) });
    }
    const label = (to.username || to.name) + ' (#' + to.userId + ')';
    if (name === 'admin.farmRelease') {
      const n = this.farmRelease(to);
      this.staffDid(me, 'bolts', 'Gave ' + label + ' their ' + n + ' held free Bolts (linked accounts check)', to.id);
      return okay({ released: n });
    }
    if (name === 'admin.farmDrop') {
      const n = this.farmHeldTotal(to);
      f.held = []; delete f.why;
      this.saveUser(to);
      this.staffDid(me, 'bolts', 'Threw away ' + label + '\'s ' + n + ' held free Bolts (linked accounts check)', to.id);
      return okay({ dropped: n });
    }
    if (name === 'admin.farmTrust') {
      const on = args.on !== false;
      f.ok = on;
      if (!on) delete f.ok;
      const n = on ? this.farmRelease(to) : 0;
      this.saveUser(to);
      this.staffDid(me, 'bolts', on ? 'Marked ' + label + ' as fine in the linked accounts check' + (n ? ' and gave them ' + n + ' held Bolts' : '')
        : 'Took away ' + label + '\'s "fine" mark in the linked accounts check', to.id);
      return okay({ fine: on, released: n });
    }
    if (name === 'admin.farmBanAll') {
      const network = args.network === true, t = now();
      const days = Math.max(0, Math.min(3650, Math.trunc(Number(args.days)) || 0));
      const targets = [to];
      for (const [id, how] of this.farmLinked(to)) {
        const v = this.users.get(id);
        if (!how.dev && !network) continue;   // (only the same network: left alone unless asked)
        if (this.isStaff(v) || this.isOfficial(v) || (v.farm && v.farm.ok)) continue;
        targets.push(v);
      }
      const banned = [], skipped = [];
      for (const v of targets) {
        if (v.banned) { skipped.push(this.farmUserJson(v)); continue; }
        const problem = this.setBan(me, v, true, { reason: args.reason, note: args.note, days });
        if (problem) { if (v === to) return fail(problem); skipped.push(this.farmUserJson(v)); continue; }
        banned.push(this.farmUserJson(v));
      }
      // Poison every device (and network) these accounts used, so no new accounts can be made there.
      const poison = this.farmPoison(), until = days ? t + days * 86400 : 0;
      let spots = 0;
      for (const v of targets) for (const kind of network ? ['dev', 'net'] : ['dev']) for (const h of (v.farm && v.farm[kind]) || []) {
        poison[kind][h] = { until, at: t, by: me.id, about: to.id };
        spots++;
      }
      this.farmPoisonSave();
      this.staffDid(me, 'ban', 'Poison ban on ' + label + ': banned ' + banned.length + ' linked account' + (banned.length === 1 ? '' : 's') +
        (network ? ' (same device or network)' : ' (same device)') + ', and blocked new accounts there' + (days ? ' for ' + days + ' days' : ''), to.id);
      return okay({ banned, skipped, blocked: spots });
    }
    if (name === 'admin.farmUnpoison') {
      const poison = this.farmPoison();
      let n = 0;
      for (const kind of ['dev', 'net']) for (const h of f[kind] || []) if (poison[kind][h]) { delete poison[kind][h]; n++; }
      this.farmPoisonSave();
      this.staffDid(me, 'unban', 'Let ' + label + '\'s devices and networks make new accounts again', to.id);
      return okay({ unblocked: n });
    }
    return fail('Unknown request.');
  };

  const op = P.op;
  P.op = function (name, me, args) {
    if (name.startsWith('admin.farm')) return this.farmOp(name, me, args || {});
    const from = this.farmFrom;
    const signingUp = name === 'account.signup' && me && me.userId === 0;
    if (from && me && (me.userId > 0 || signingUp)) {
      const p = this.farmRecord(me, from);
      // A new account: remember the network it was made on (the welcome Bolts are checked against it).
      if (signingUp && p && p.net) Object.assign(this.farmOf(me), { madeNet: p.net, madeAt: now() });
      // A poison ban (admin.farmBanAll) blocks new accounts on that device or network.
      if (signingUp && p && !this.isOfficial(me) && (this.farmIsPoisoned('dev', p.dev) || this.farmIsPoisoned('net', p.net))) {
        delete me.farm.madeNet; delete me.farm.madeAt;
        return fail('New accounts can\'t be made here, because accounts from this device or network were banned. ' +
          'If you think that\'s a mistake, send a support ticket.');
      }
    }
    this.farmHeldNow = 0;
    const reply = op.call(this, name, me, args);
    if (signingUp && me.userId === 0 && me.farm) { delete me.farm.madeNet; delete me.farm.madeAt; }
    const held = this.farmHeldNow;
    this.farmHeldNow = 0;
    if (held > 0 && reply && reply.ok === true) {
      reply.held = held;
      reply.heldNote = 'Your ' + held + ' free Bolts are waiting for a quick check, because lots of accounts were made on this device or network. ' +
        'Staff will look soon. Everything else works as normal.';
      if (reply.me && me) reply.me = this.meJson(me);
    }
    if (name === 'admin.find' && reply && reply.ok === true && Array.isArray(reply.users) && this.isStaff(me))
      for (const x of reply.users) { const u = this.users.get(x.id); if (u) x.linked = this.farmLinked(u).size; }
    return reply;
  };

  const meJson = P.meJson;
  P.meJson = function (u) {
    const j = meJson.call(this, u);
    const held = this.farmHeldTotal(u);
    if (held > 0) j.heldBolts = held;
    return j;
  };
}
