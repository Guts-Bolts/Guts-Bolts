// The Assembly Line: a monthly rewards track. Everything you do on Guts&Bolts that gives XP
// (playing, posting, making things, your daily claim: XP_FOR in levels.js) also moves you along
// this month's line. Every kStationXp XP is one station, up to kStations. Each station has a
// reward on two lanes:
//
//   - the Main Line, free for everyone signed up: Bolts, and a plaque at stations 10, 20 and 30
//     (bronze, silver, gold) that stays on your profile for good.
//   - the Boltworks Line, for Boltworks Club members. Each station says which tier it needs:
//     Boltworks Club for most, Turbo for every 5th (5, 15, 25) and Overclocked for every 10th
//     (10, 20, 30, with the Overclocked plaque at 30). A higher tier counts for the lower ones.
//     Join (or move up) later in the month and you can still collect the stations you've passed.
//
// A run is one calendar month (UTC). When a new month starts, your line XP goes back to 0; Main
// Line rewards you reached but didn't collect are collected for you then (Boltworks Line ones
// aren't: they need the membership when you collect them).
//
// Safety (nothing here trusts the website or the Player):
//   - Line XP only comes from giveXp (levels.js), on the server, after a request worked, with
//     each request's daily cap. The page can't send XP.
//   - Playtime (bolts.play) only counts here while the server itself sees you in a live game
//     session (sessionOf), on top of bolts.play's own 5-minute timer and daily cap.
//   - Guests, banned people and accounts that aren't signed up get nothing.
//   - The club tier is read on the server when you collect (clubOf: signed staff grants or a paid
//     membership), never from the request.
//   - Every reward has its own ledger ref, so it can't be paid twice, even if two collects race.
//     Main Line Bolts are "free Bolts" (ref line:...): Farm Guard holds them for farmed accounts
//     like daily and level Bolts. Boltworks Line Bolts (ref clubline:...) come with a membership.
//
// Profile rewards (cosmetics.js): some stations also give a profile reward, like a Showcase
// background (cosmetics.js LINE_SLOTS says which; the one they give turns over every month).
// You get it when you collect the station, once.
//
// Kept with the account, u.line: {run: 'YYYY-MM', xp, main: [stations collected], club: [...],
//   plaques: [{run, kind}]}
//
// Staff can change a run's rewards (#/line/edit): any station's Bolts on either lane, and a free
// item from the catalog (a hat, a shirt, gear...) to go with it, and a profile reward (any one,
// or 'none' to take a station's built-in one off). Kept in the meta table
// ('linerewards': {runs: {'YYYY-MM': {main: {n: {bolts?, item?, cosmetic?}}, club: {...}}}}); a station with
// no change keeps the built-in reward above. Only this month's run and next month's can be
// changed (never a run that's over), plaques and the club tier a station needs never change, and
// items must be catalog items that aren't Limited (those are numbered copies people trade). You
// get the item when you collect the station, once: if you already own it, you just get the Bolts.
//
// Requests:
//   line.get      {}                    -> {line, canEdit}  the track, your progress (guests: the track only);
//                                                           canEdit: you're staff
//   line.collect  {lane?, station?}     -> {line, got, plaques, items, cosmetics}   everything you can collect,
//                                                           or just one station ('main' or 'club')
//   admin.lineRewards    {}             -> {runs: [this month, next month]}  (staff) each station's reward,
//                                          the built-in one, and whether staff changed it
//   admin.lineRewardSave {run, lane, station, bolts, item, cosmetic?, reset?}   (staff) change one station
//                                          (reset: back to the built-in reward; cosmetic: '' the built-in
//                                          one, 'none', or a profile reward's id)
// src/server/ServerAssemblyLine.cpp has the same rules.
import { clubAtLeast } from './club-pay.js';
import { builtinCosmetic, cosmeticOf, cosmeticJson, COSMETICS } from './cosmetics.js';

export const kStations = 30, kStationXp = 120, kPlaquesKept = 60;
export const kRewardBoltsMax = 1000, kRewardRunsKept = 6;
export const LINE_LOOK_ONLY = ['line.get'];
export const LINE_COSTLY = { 'line.collect': [30, 90, 600] };
export const LANES = ['main', 'club'];
const CLUB_NAME = { bwc: 'Boltworks Club', tbc: 'Turbo Boltworks Club', obc: 'Overclocked Boltworks Club' };
const MONTHS = ['January', 'February', 'March', 'April', 'May', 'June', 'July', 'August', 'September', 'October', 'November', 'December'];
export const PLAQUE_NAMES = { bronze: 'Bronze plaque', silver: 'Silver plaque', gold: 'Gold plaque', overclocked: 'Overclocked plaque' };

const okay = (extra) => Object.assign({ ok: true }, extra || {});
const fail = (error) => ({ ok: false, error });
const now = () => Math.floor(Date.now() / 1000);

// This month's run ('2026-12') and when it ends (the first second of next month, UTC).
export const runOf = (t) => new Date(t * 1000).toISOString().slice(0, 7);
export function runEnds(run) {
  const [y, m] = run.split('-').map(Number);
  return Date.UTC(m === 12 ? y + 1 : y, m === 12 ? 0 : m, 1) / 1000;
}
export const runName = (run) => MONTHS[Number(run.slice(5, 7)) - 1] + ' ' + run.slice(0, 4) + ' Run';

// The station reached with this much line XP (0 = none yet).
export const stationOf = (xp) => Math.min(kStations, Math.floor(Math.max(0, xp) / kStationXp));

// What station n gives on the Main Line: {bolts, plaque?}.
export function mainReward(n) {
  const plaque = n === 10 ? 'bronze' : n === 20 ? 'silver' : n === kStations ? 'gold' : '';
  return Object.assign({ bolts: n === kStations ? 100 : n % 5 === 0 ? 30 : 10 }, plaque ? { plaque } : {});
}
// What station n gives on the Boltworks Line, and the tier it needs: {need, bolts, plaque?}.
export function clubReward(n) {
  if (n % 10 === 0) return Object.assign({ need: 'obc', bolts: 150 }, n === kStations ? { plaque: 'overclocked' } : {});
  if (n % 5 === 0) return { need: 'tbc', bolts: 60 };
  return { need: 'bwc', bolts: 15 };
}

// The run after this one ('2026-12' -> '2027-01').
export function runAfter(run) { return runOf(runEnds(run)); }

export function installAssemblyLine(Cls) {
  const P = Cls.prototype;

  // Staff changes to the rewards (see the top of this file).
  P.lineRewards = function () {
    if (!this.lineRewardsMap) {
      const m = this.getMeta('linerewards', null);
      this.lineRewardsMap = m && typeof m === 'object' && m.runs && typeof m.runs === 'object' ? m : { runs: {} };
    }
    return this.lineRewardsMap;
  };
  P.lineRewardsSave = function () {
    const runs = this.lineRewardsMap.runs;
    for (const old of Object.keys(runs).sort().reverse().slice(kRewardRunsKept)) delete runs[old];   // only the newest few runs
    this.sql.exec('INSERT OR REPLACE INTO meta (key, value) VALUES (?, ?)', 'linerewards', JSON.stringify(this.lineRewardsMap));
  };
  // A catalog item that can be a reward: {id, name, kind}, or null.
  P.lineItem = function (id) {
    const a = id ? this.assets.get(id) : null;
    return a && !a.limited && this.eventItem(a.id) ? { id: a.id, name: a.name, kind: a.kind } : null;
  };
  // What station n gives on a lane in a run, with staff changes: {bolts, plaque?, need?, item?, cosmetic?, changed?}.
  P.lineReward = function (run, lane, n) {
    const r = lane === 'main' ? mainReward(n) : clubReward(n);
    const built = builtinCosmetic(run, lane, n);
    if (built) r.cosmetic = built;
    const runs = this.lineRewards().runs, x = runs[run] && runs[run][lane] && runs[run][lane][n];
    if (!x || typeof x !== 'object') return r;
    if (Number.isInteger(x.bolts) && x.bolts >= 0) r.bolts = Math.min(kRewardBoltsMax, x.bolts);
    if (typeof x.item === 'string' && x.item) r.item = x.item;
    if (x.cosmetic === 'none') delete r.cosmetic;
    else if (cosmeticOf(x.cosmetic)) r.cosmetic = x.cosmetic;
    r.changed = true;
    return r;
  };

  // u.line for this month. A new month: collect the last run's Main Line rewards, then start over.
  P.lineOf = function (u, t = now()) {
    if (!u.line || typeof u.line !== 'object') u.line = {};
    const ln = u.line, run = runOf(t);
    if (!Array.isArray(ln.plaques)) ln.plaques = [];
    if (ln.run !== run) {
      if (typeof ln.run === 'string' && /^\d{4}-\d{2}$/.test(ln.run) && u.userId > 0 && !u.banned) this.lineSettle(u, ln);
      ln.run = run; ln.xp = 0; ln.main = []; ln.club = [];
      this.saveUser(u);
    }
    if (!Number.isFinite(ln.xp) || ln.xp < 0) ln.xp = 0;
    if (!Array.isArray(ln.main)) ln.main = [];
    if (!Array.isArray(ln.club)) ln.club = [];
    return ln;
  };
  // The end of a run: Main Line rewards they reached but didn't collect.
  P.lineSettle = function (u, ln) {
    const reached = stationOf(ln.xp), got = new Set(Array.isArray(ln.main) ? ln.main : []);
    for (let n = 1; n <= reached; n++) if (!got.has(n)) this.lineGive(u, ln.run, 'main', n);
  };
  // Pay one station's reward (once: the ledger ref and the plaque list both say if it was paid).
  P.lineGive = function (u, run, lane, n) {
    const r = this.lineReward(run, lane, n);
    const ref = (lane === 'main' ? 'line:' : 'clubline:') + run + ':' + n;
    let bolts = 0, plaque = '', item = null, cosmetic = null;
    if (r.bolts > 0 && !this.hasRef(u, ref)) {
      this.add(u, r.bolts, (lane === 'main' ? 'Assembly Line' : 'Boltworks Line') + ', ' + runName(run) + ', station ' + n, ref);
      bolts = r.bolts;
    }
    // A staff-picked item: given once (never a Limited one, never twice).
    const a = r.item ? this.assets.get(r.item) : null;
    if (a && !a.limited && this.eventItem(a.id) && Array.isArray(u.owned) && !u.owned.includes(a.id)) {
      u.owned.push(a.id);
      this.giveBundle(u, a);
      a.sales++;
      this.saveAsset(a);
      item = { id: a.id, name: a.name };
      this.notify(u, 'gift', 'You got ' + a.name + ' from the Assembly Line (' + runName(run) + ', station ' + n + ')!', a.id);
    }
    // A profile reward (cosmetics.js): yours for good, once.
    if (r.cosmetic) cosmetic = this.giveCosmetic(u, r.cosmetic, 'the Assembly Line (' + runName(run) + ', station ' + n + ')');
    const ln = u.line;
    if (r.plaque && !ln.plaques.some((p) => p.run === run && p.kind === r.plaque)) {
      ln.plaques.unshift({ run, kind: r.plaque });
      if (ln.plaques.length > kPlaquesKept) ln.plaques.length = kPlaquesKept;
      plaque = r.plaque;
    }
    if (run === ln.run) { const list = ln[lane]; if (!list.includes(n)) list.push(n); }
    this.saveUser(u);
    return { bolts, plaque, item, cosmetic };
  };

  // Line XP: whatever XP levels.js gives (after its own caps). Playtime only in a live game.
  P.lineEarn = function (u, amount, why) {
    if (!u || u.userId === 0 || u.banned || !(amount > 0)) return 0;
    if (why === 'bolts.play' && !this.sessionOf(u.id)) return 0;
    const ln = this.lineOf(u), before = stationOf(ln.xp);
    ln.xp += amount;
    const after = stationOf(ln.xp);
    this.saveUser(u);
    if (after > before && (before === 0 || Math.floor(after / 5) > Math.floor(before / 5)))   // station 1, 5, 10...
      this.notify(u, 'line', 'You reached station ' + after + ' on the Assembly Line. Collect your rewards!', 'line');
    return amount;
  };
  const giveXp = P.giveXp;
  P.giveXp = function (u, amount, why = '') {
    const got = giveXp.call(this, u, amount, why);
    if (got > 0) this.lineEarn(u, got, why);
    return got;
  };

  // The whole track for the page. `me` may be a guest (then: no progress, nothing to collect).
  P.lineJson = function (me) {
    const t = now(), signed = !!me && me.userId > 0;
    const ln = signed ? this.lineOf(me, t) : { run: runOf(t), xp: 0, main: [], club: [], plaques: [] };
    const tier = signed ? this.clubOf(me) : '', reached = stationOf(ln.xp);
    const mainGot = new Set(ln.main), clubGot = new Set(ln.club);
    const stations = [];
    const shown = (r) => {
      const x = Object.assign({}, r), item = this.lineItem(r.item), cos = cosmeticJson(r.cosmetic);
      delete x.changed; delete x.item; delete x.cosmetic;
      if (item) x.item = item;
      if (cos) x.cosmetic = Object.assign(cos, { owned: signed && this.ownsCosmetic(me, cos.id) });
      return x;
    };
    for (let n = 1; n <= kStations; n++) {
      const m = shown(this.lineReward(ln.run, 'main', n)), c = shown(this.lineReward(ln.run, 'club', n)), here = signed && n <= reached;
      stations.push({ n, xp: n * kStationXp, reached: here,
        main: Object.assign({}, m, { got: mainGot.has(n), ready: here && !mainGot.has(n) && !me.banned }),
        club: Object.assign({}, c, { needName: CLUB_NAME[c.need], member: clubAtLeast(tier, c.need), got: clubGot.has(n),
          ready: here && !clubGot.has(n) && !me.banned && clubAtLeast(tier, c.need) }) });
    }
    return { run: ln.run, name: runName(ln.run), ends: runEnds(ln.run), xp: ln.xp, station: reached, stations: kStations, stationXp: kStationXp,
      next: reached >= kStations ? 0 : (reached + 1) * kStationXp, club: tier, clubName: CLUB_NAME[tier] || '',
      ready: stations.reduce((k, s) => k + (s.main.ready ? 1 : 0) + (s.club.ready ? 1 : 0), 0),
      plaques: ln.plaques.slice(0, 12), signedIn: signed, list: stations };
  };

  P.lineOp = function (name, me, args) {
    if (name === 'line.get') return okay({ line: this.lineJson(me), canEdit: !!me && me.userId > 0 && this.isStaff(me) });
    if (name !== 'line.collect') return fail('Unknown request.');
    if (!me || me.userId === 0) return fail('Sign up first.');
    if (me.banned) return fail('Banned accounts can\'t collect rewards.');
    const ln = this.lineOf(me), reached = stationOf(ln.xp), tier = this.clubOf(me);
    const lane = typeof args.lane === 'string' ? args.lane : '';
    const one = Number.isInteger(args.station) ? args.station : 0;
    if (lane && !LANES.includes(lane)) return fail('Pick the main line or the Boltworks Line.');
    if (args.station !== undefined && (one < 1 || one > kStations)) return fail('There are ' + kStations + ' stations.');
    if (one && !lane) return fail('Say which line the station is on.');
    if (one && one > reached) return fail('You haven\'t reached station ' + one + ' yet. Keep going!');
    if (one && lane === 'club') {
      const need = clubReward(one).need;
      if (!clubAtLeast(tier, need)) return fail('Station ' + one + ' on the Boltworks Line is for ' + CLUB_NAME[need] + (need === 'obc' ? '' : ' or higher') + ' members. Join on the Bolts page!');
    }
    if (one && ln[lane].includes(one)) return fail('You already collected that.');
    let bolts = 0;
    const plaques = [], items = [], cosmetics = [];
    for (const l of lane ? [lane] : LANES) {
      for (let n = one || 1; n <= (one || reached); n++) {
        if (ln[l].includes(n)) continue;
        if (l === 'club' && !clubAtLeast(tier, clubReward(n).need)) continue;
        const g = this.lineGive(me, ln.run, l, n);
        bolts += g.bolts;
        if (g.plaque) plaques.push(g.plaque);
        if (g.item) items.push(g.item);
        if (g.cosmetic) cosmetics.push(g.cosmetic);
      }
    }
    if (!bolts && !plaques.length && !items.length && !cosmetics.length && !one) return fail(reached ? 'Nothing new to collect right now.' : 'Reach station 1 first: earn ' + kStationXp + ' XP by playing and making things.');
    return okay({ line: this.lineJson(me), got: bolts, plaques, items, cosmetics, me: this.meJson(me) });
  };

  // Staff: see and change a run's rewards (this month's and next month's).
  P.lineAdmin = function (name, me, args) {
    if (!me || !this.isStaff(me)) return fail('Only staff can do that.');
    const thisRun = runOf(now()), nextRun = runAfter(thisRun);
    const view = (run) => {
      const list = [];
      for (let n = 1; n <= kStations; n++) {
        const lane = (l) => {
          const r = this.lineReward(run, l, n), base = l === 'main' ? mainReward(n) : clubReward(n);
          const x = { bolts: r.bolts, normal: base.bolts, changed: !!r.changed };
          if (r.plaque) x.plaque = r.plaque;
          if (r.need) { x.need = r.need; x.needName = CLUB_NAME[r.need]; }
          if (r.item) x.item = this.lineItem(r.item) || { id: r.item, name: 'An item that can\'t be given any more', gone: true };
          // The profile reward it gives, the built-in one, and what staff picked ('' built-in, 'none', or an id).
          const ch = this.lineRewards().runs[run], pick = ch && ch[l] && ch[l][n] && ch[l][n].cosmetic;
          x.cosmetic = cosmeticJson(r.cosmetic);
          x.normalCosmetic = cosmeticJson(builtinCosmetic(run, l, n));
          x.cosmeticPick = pick === 'none' || cosmeticOf(pick) ? pick : '';
          return x;
        };
        list.push({ n, main: lane('main'), club: lane('club') });
      }
      return { run, name: runName(run), now: run === thisRun, list };
    };
    const all = () => COSMETICS.map((c) => cosmeticJson(c.id));
    if (name === 'admin.lineRewards') return okay({ runs: [view(thisRun), view(nextRun)], boltsMax: kRewardBoltsMax, cosmetics: all() });
    if (name !== 'admin.lineRewardSave') return fail('Unknown request.');
    const run = typeof args.run === 'string' ? args.run : '';
    if (run !== thisRun && run !== nextRun) return fail('You can only change this month\'s run or next month\'s.');
    const lane = args.lane, n = args.station;
    if (!LANES.includes(lane)) return fail('Pick the main line or the Boltworks Line.');
    if (!Number.isInteger(n) || n < 1 || n > kStations) return fail('There are ' + kStations + ' stations.');
    const runs = this.lineRewards().runs;
    const where = 'station ' + n + ' on the ' + (lane === 'main' ? 'Main Line' : 'Boltworks Line') + ' (' + runName(run) + ')';
    if (args.reset === true) {
      if (runs[run] && runs[run][lane]) delete runs[run][lane][n];
      this.staffDid(me, 'line', 'Put back the normal reward for ' + where);
    } else {
      const bolts = args.bolts;
      if (!Number.isInteger(bolts) || bolts < 0 || bolts > kRewardBoltsMax) return fail('Bolts must be a whole number from 0 to ' + kRewardBoltsMax + '.');
      const id = typeof args.item === 'string' ? args.item.trim().slice(0, 80) : '';
      const item = id ? this.lineItem(id) : null;
      if (id && !item) {
        const a = this.assets.get(id);
        return fail(a && a.limited ? 'Limited items can\'t be rewards (they\'re numbered copies people trade).' : 'The item must be in the catalog (a hat, shirt, gear and so on). Leave it empty for none.');
      }
      const pick = typeof args.cosmetic === 'string' ? args.cosmetic.trim() : '';
      if (pick && pick !== 'none' && !cosmeticOf(pick)) return fail('Pick a profile reward from the list.');
      const cos = cosmeticOf(pick === 'none' ? '' : pick || builtinCosmetic(run, lane, n));
      if (!bolts && !item && !cos) return fail('Give the station some Bolts, an item or a profile reward.');
      if (!runs[run]) runs[run] = {};
      if (!runs[run][lane]) runs[run][lane] = {};
      const change = { bolts };
      if (item) change.item = item.id;
      if (pick) change.cosmetic = pick;
      runs[run][lane][n] = change;
      this.staffDid(me, 'line', 'Set ' + where + ' to ' + bolts + ' Bolts' + (item ? ' and "' + item.name + '"' : '') + (cos ? ' and the ' + cos.name + ' profile reward' : ''));
    }
    this.lineRewardsSave();
    return okay({ runs: [view(thisRun), view(nextRun)], boltsMax: kRewardBoltsMax, cosmetics: all() });
  };

  // Profiles show the plaques someone has earned.
  const op = P.op;
  P.op = function (name, me, args) {
    if (name === 'admin.lineRewards' || name === 'admin.lineRewardSave') return this.lineAdmin(name, me, args || {});
    const reply = op.call(this, name, me, args);
    if (name === 'profile' && reply && reply.ok === true && reply.user) {
      const u = this.users.get(reply.user.id);
      if (u && u.line && Array.isArray(u.line.plaques) && u.line.plaques.length) reply.plaques = u.line.plaques.slice(0, 12).map((p) => ({ run: p.run, kind: p.kind, name: runName(p.run) }));
    }
    return reply;
  };
}
