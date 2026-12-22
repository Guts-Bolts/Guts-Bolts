// Daily and weekly missions: a few small, optional goals that nudge you to try something new on
// Guts&Bolts (play for a bit, leave a comment, make some art...). src/server/ServerMissions.cpp has
// the same rules.
//
// No streak pressure, on purpose:
//   - Every day (UTC) you get kDaily missions, and every week (Monday to Sunday, UTC) kWeekly
//     bigger ones. Skip a day and nothing is lost: there's no streak, no "missed" badge, nothing
//     to catch up on. Unfinished missions just go away when the day or week ends.
//   - Don't fancy one? Swap it for another, once a day (and once a week for the weekly ones).
//
// How missions count:
//   - Each mission is "do this request N times" (MISSION_POOL). After a request worked, installMissions
//     looks it up and counts it for today's and this week's missions, the same way levels.js gives XP.
//     The page can't say "I did it": only the server counts.
//   - Which missions you get is picked from the pool by a hash of your account and the day (or week),
//     so it's the same every time you look, and different people get different ones.
//
// Rewards: press Collect on a finished mission for its XP (levels.js giveXp) and a few Bolts. Each
// reward has its own ledger ref (mission:<day or week>:<id>), so it can't be paid twice, and the
// Bolts count as free Bolts (Farm Guard holds them for farmed accounts).
//
// Kept on the account, u.missions:
//   {day, dPicks: [ids], dGot: {id: n}, dDone: [ids], dSwapped, week, wPicks, wGot, wDone, wSwapped}
//
// Requests (signed-up accounts):
//   missions.list  {}        -> {daily: {ends, list, canSwap}, weekly: {...}}
//   missions.claim {id}      -> same as missions.list, plus {got: {xp, bolts}}
//   missions.swap  {id}      -> same as missions.list
export const kDaily = 3, kWeekly = 3;
export const MISSIONS_COSTLY = { 'missions.claim': [30, 90, 600], 'missions.swap': [10, 30, 600] };

// id -> [daily or weekly, the request it counts, how many, what it says, XP, Bolts]
export const MISSION_POOL = [
  ['d-play', 'd', 'bolts.play', 3, 'Play any game for 15 minutes', 15, 10],
  ['d-comment', 'd', 'comments.post', 1, 'Leave a comment on a game or item', 15, 10],
  ['d-reply', 'd', 'forum.reply', 1, 'Reply to someone in the forum', 15, 10],
  ['d-wall', 'd', 'wall.post', 1, 'Write on a friend\'s profile wall', 15, 10],
  ['d-art', 'd', 'art.comment', 1, 'Say something nice about a piece of art', 15, 10],
  ['d-video', 'd', 'video.comment', 1, 'Comment on a video', 15, 10],
  ['d-group', 'd', 'groups.post', 1, 'Post on a group wall', 15, 10],
  ['d-lesson', 'd', 'academy.done', 1, 'Finish an Academy lesson', 15, 10],
  ['w-play', 'w', 'bolts.play', 12, 'Play games for an hour this week', 60, 40],
  ['w-comments', 'w', 'comments.post', 5, 'Leave 5 comments on games or items', 60, 40],
  ['w-thread', 'w', 'forum.post', 1, 'Start a forum thread', 60, 40],
  ['w-upload', 'w', 'upload', 1, 'Upload something to the Library', 60, 40],
  ['w-art', 'w', 'art.post', 1, 'Post a piece of art', 60, 40],
  ['w-paste', 'w', 'paste.make', 1, 'Share some code with G&B Paste', 60, 40],
  ['w-friend', 'w', 'friends.accept', 1, 'Make a new friend', 60, 40],
  ['w-lessons', 'w', 'academy.done', 3, 'Finish 3 Academy lessons', 60, 40],
  ['w-update', 'w', 'update', 1, 'Update one of your games', 60, 40],
];
const ofKind = (k) => MISSION_POOL.filter((m) => m[1] === k);
const byId = (id) => MISSION_POOL.find((m) => m[0] === id);
export const MISSION_OPS = new Set(MISSION_POOL.map((m) => m[2]));

const okay = (extra) => Object.assign({ ok: true }, extra || {});
const fail = (error) => ({ ok: false, error });
const str = (args, k) => (typeof args[k] === 'string' ? args[k] : '');
const now = () => Math.floor(Date.now() / 1000);
const utcDay = (t) => new Date(t * 1000).toISOString().slice(0, 10);
// The Monday (UTC) of t's week, as YYYY-MM-DD.
export const utcWeek = (t) => { const d = Math.floor(t / 86400); return utcDay((d - ((d + 3) % 7)) * 86400); };
// When the day / week that t is in ends.
const dayEnds = (t) => (Math.floor(t / 86400) + 1) * 86400;
const weekEnds = (t) => { const d = Math.floor(t / 86400); return (d - ((d + 3) % 7) + 7) * 86400; };

// FNV-1a, 32 bits (the same in ServerMissions.cpp).
export function fnv(s) {
  let h = 0x811c9dc5;
  for (const b of new TextEncoder().encode(s)) { h ^= b; h = Math.imul(h, 0x01000193) >>> 0; }
  return h >>> 0;
}
// n missions of kind k for this account and period, never one in `skip`.
export function pickMissions(account, period, k, n, skip = []) {
  const pool = ofKind(k).map((m) => m[0]).filter((id) => !skip.includes(id));
  const out = [];
  let h = fnv(account + '|' + period + '|' + k);
  while (out.length < n && pool.length) {
    const i = h % pool.length;
    out.push(pool.splice(i, 1)[0]);
    h = (Math.imul(h, 1103515245) + 12345) >>> 0;
  }
  return out;
}

export function installMissions(Cls) {
  const P = Cls.prototype;

  // u.missions, moved on to today and this week (a new day or week starts fresh).
  P.missionsOf = function (u, t = now()) {
    if (!u.missions || typeof u.missions !== 'object') u.missions = {};
    const m = u.missions, day = utcDay(t), week = utcWeek(t);
    if (m.day !== day) Object.assign(m, { day, dPicks: pickMissions(u.id, day, 'd', kDaily), dGot: {}, dDone: [], dSwapped: false });
    if (m.week !== week) Object.assign(m, { week, wPicks: pickMissions(u.id, week, 'w', kWeekly), wGot: {}, wDone: [], wSwapped: false });
    return m;
  };

  P.missionsJson = function (u, t = now()) {
    const m = this.missionsOf(u, t);
    const one = (picks, got, done) => picks.map((id) => {
      const x = byId(id);
      if (!x) return null;
      const have = Math.min(got[id] || 0, x[3]);
      return { id, text: x[4], need: x[3], have, done: have >= x[3], claimed: done.includes(id), xp: x[5], bolts: x[6] };
    }).filter(Boolean);
    return {
      daily: { ends: dayEnds(t), canSwap: !m.dSwapped, list: one(m.dPicks, m.dGot, m.dDone) },
      weekly: { ends: weekEnds(t), canSwap: !m.wSwapped, list: one(m.wPicks, m.wGot, m.wDone) },
    };
  };

  // After a request worked: count it for any mission that wants it.
  P.missionsCount = function (name, me) {
    if (!MISSION_OPS.has(name) || !me || me.userId === 0 || me.banned) return;
    const m = this.missionsOf(me);
    let changed = false;
    for (const [picks, got] of [[m.dPicks, m.dGot], [m.wPicks, m.wGot]]) {
      for (const id of picks) {
        const x = byId(id);
        if (x && x[2] === name && (got[id] || 0) < x[3]) { got[id] = (got[id] || 0) + 1; changed = true; }
      }
    }
    if (changed) this.saveUser(me);
  };

  P.missionsOp = function (name, me, args) {
    if (!me || me.userId === 0) return fail('Sign up to get missions.');
    const t = now(), m = this.missionsOf(me, t), id = str(args, 'id');
    const x = byId(id);
    const daily = !!x && x[1] === 'd';
    const picks = daily ? m.dPicks : m.wPicks;
    if (name === 'missions.list') return okay(this.missionsJson(me, t));
    if (!x || !picks.includes(id)) return fail('That isn\'t one of your missions right now.');
    const got = daily ? m.dGot : m.wGot, done = daily ? m.dDone : m.wDone;
    if (name === 'missions.claim') {
      if (me.banned) return fail('Banned accounts can\'t collect rewards.');
      if (done.includes(id)) return fail('You already collected this one.');
      if ((got[id] || 0) < x[3]) return fail('Finish the mission first.');
      const ref = 'mission:' + (daily ? m.day : m.week) + ':' + id;
      if (this.hasRef(me, ref)) { done.push(id); this.saveUser(me); return fail('You already collected this one.'); }
      done.push(id);
      this.add(me, x[6], 'Mission: ' + x[4], ref);
      this.giveXp(me, x[5], 'mission');
      this.saveUser(me);
      return okay(Object.assign(this.missionsJson(me, t), { got: { xp: x[5], bolts: x[6] }, me: this.meJson(me) }));
    }
    if (name === 'missions.swap') {
      if (daily ? m.dSwapped : m.wSwapped) return fail(daily ? 'You can swap one daily mission a day.' : 'You can swap one weekly mission a week.');
      if (done.includes(id) || (got[id] || 0) >= x[3]) return fail('This one is done already: collect it instead!');
      const [fresh] = pickMissions(me.id, (daily ? m.day : m.week) + '|swap', daily ? 'd' : 'w', 1, picks);
      if (!fresh) return fail('There isn\'t another mission to swap to.');
      picks[picks.indexOf(id)] = fresh;
      delete got[id];
      if (daily) m.dSwapped = true; else m.wSwapped = true;
      this.saveUser(me);
      return okay(this.missionsJson(me, t));
    }
    return fail('Unknown request.');
  };

  // Count missions after every request that worked (like levels.js does for XP).
  const op = P.op;
  P.op = function (name, me, args) {
    const reply = op.call(this, name, me, args);
    if (reply && reply.ok === true && MISSION_OPS.has(name)) this.missionsCount(name, me);
    return reply;
  };
}
