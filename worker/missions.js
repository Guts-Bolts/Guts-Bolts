// Daily and weekly missions: small, optional goals that nudge you to try parts of Guts&Bolts you
// haven't yet. src/server/ServerMissions.cpp has the same rules.
//
// The rules:
//   - every day you get kDailyCount missions from DAILY_MISSIONS, and every week (Monday to
//     Sunday, UTC) kWeeklyCount from WEEKLY_MISSIONS. Which ones is picked from your user number
//     and the day (or week), so they don't change when you reload
//   - a mission is done when you've done its request `need` times since the day (week) started.
//     Done missions give XP straight away (no claiming, no Bolts, so it can't be farmed for Bolts)
//   - no streaks and nothing to lose: missed missions just go away, and new ones come
//   - one swap a day and one a week: trade a mission you don't fancy for another
//   - you can hide the missions box altogether (missions.set {hidden})
//   - counting happens after a request worked: installMissions wraps op(), like levels.js
//
// Kept in u.levels.missions (saved with the levels): {day, dayKeys, dayGot, dayDone, daySwaps,
//   week, weekKeys, weekGot, weekDone, weekSwaps, hidden}
//
// Requests:
//   missions.get  {}            -> {daily: {items, swaps, ends}, weekly: {items, swaps, ends}, hidden}
//   missions.swap {key}         -> the same, with that mission traded for another
//   missions.set  {hidden}      -> the same
// A request that finishes a mission gets missionDone: [{key, text, xp}] in its reply.

// [key, request that counts, how many times, what it says, XP]
import { dayHash } from './discover.js';

export const DAILY_MISSIONS = [
  ['play', 'bolts.play', 3, 'Play games for 15 minutes', 25],
  ['reply', 'forum.reply', 1, 'Reply to a forum thread', 25],
  ['comment', 'comments.post', 1, 'Leave a comment on a game', 25],
  ['wall', 'wall.post', 1, 'Write on someone\'s profile wall', 25],
  ['rate', 'game.vote', 1, 'Give a game you played a thumbs up or down', 25],
  ['favorite', 'game.favorite', 1, 'Favourite a game you like', 25],
  ['feedback', 'feedback.send', 1, 'Send feedback to a game\'s creator', 25],
  ['lesson', 'academy.done', 1, 'Finish a lesson in G&B Academy', 25],
  ['artnote', 'art.comment', 1, 'Comment on someone\'s art', 25],
  ['videonote', 'video.comment', 1, 'Comment on a video', 25],
  ['wishlist', 'item.favorite', 1, 'Add a Library item to your wishlist', 25],
  ['likevideo', 'video.like', 1, 'Like a video', 25],
];
export const WEEKLY_MISSIONS = [
  ['playlong', 'bolts.play', 24, 'Play games for 2 hours this week', 75],
  ['upload', 'upload', 1, 'Upload something you made', 75],
  ['thread', 'forum.post', 1, 'Start a new forum thread', 75],
  ['art', 'art.post', 1, 'Post a piece of art', 75],
  ['lessons', 'academy.done', 3, 'Finish 3 lessons in G&B Academy', 75],
  ['paste', 'paste.make', 1, 'Share some code on G&B Paste', 75],
  ['friend', 'friends.accept', 1, 'Make a new friend', 75],
  ['rate3', 'game.vote', 3, 'Rate 3 games you played', 75],
];
export const kDailyCount = 3, kWeeklyCount = 2;
export const MISSIONS_COSTLY = { 'missions.swap': [10, 30, 3600] };

const okay = (extra) => Object.assign({ ok: true }, extra || {});
const fail = (error) => ({ ok: false, error });
const str = (a, k) => (a && typeof a[k] === 'string' ? a[k] : '');
const now = () => Math.floor(Date.now() / 1000);
const utcDay = (t) => new Date(t * 1000).toISOString().slice(0, 10);
// Weeks start on Monday (1 Jan 1970 was a Thursday, so shift by 3 days).
export const weekOf = (t) => Math.floor((Math.floor(t / 86400) + 3) / 7);
export const weekEnds = (w) => ((w + 1) * 7 - 3) * 86400;

// FNV-1a, a small stable hash (discover.js; the C++ server's discoverHash is the same, so both pick the same missions).
export const fnv = dayHash;
// The `count` missions from `pool` for this seed (e.g. "5:2026-12-15"), leaving out `skip`.
export function pickMissions(pool, seed, count, skip = []) {
  return pool.filter((m) => !skip.includes(m[0]))
    .map((m) => [fnv(seed + ':' + m[0]), m[0]]).sort((x, y) => x[0] - y[0] || (x[1] < y[1] ? -1 : 1))
    .slice(0, count).map((x) => x[1]);
}

export function installMissions(Cls) {
  const P = Cls.prototype;

  // Their missions, started fresh for a new day or week.
  P.missionsOf = function (u, t = now()) {
    const lv = this.levelsOf(u);
    if (!lv.missions || typeof lv.missions !== 'object') lv.missions = {};
    const m = lv.missions, day = utcDay(t), week = weekOf(t);
    if (m.day !== day) {
      Object.assign(m, { day, dayKeys: pickMissions(DAILY_MISSIONS, u.userId + ':' + day, kDailyCount), dayGot: {}, dayDone: [], daySwaps: 0 });
    }
    if (m.week !== week) {
      Object.assign(m, { week, weekKeys: pickMissions(WEEKLY_MISSIONS, u.userId + ':w' + week, kWeeklyCount), weekGot: {}, weekDone: [], weekSwaps: 0 });
    }
    return m;
  };
  P.missionsJson = function (u) {
    const t = now(), m = this.missionsOf(u, t);
    const items = (pool, keys, got, done) => keys.map((k) => {
      const d = pool.find((x) => x[0] === k);
      return d ? { key: k, text: d[3], need: d[2], got: Math.min(d[2], got[k] || 0), done: done.includes(k), xp: d[4] } : null;
    }).filter(Boolean);
    return {
      daily: { items: items(DAILY_MISSIONS, m.dayKeys, m.dayGot, m.dayDone), swaps: m.daySwaps ? 0 : 1, ends: (Math.floor(t / 86400) + 1) * 86400 },
      weekly: { items: items(WEEKLY_MISSIONS, m.weekKeys, m.weekGot, m.weekDone), swaps: m.weekSwaps ? 0 : 1, ends: weekEnds(m.week) },
      hidden: !!m.hidden,
    };
  };
  // After a request worked: count it toward their missions. Returns the ones it finished.
  P.missionsCount = function (name, me) {
    if (!me || me.userId === 0 || me.banned) return [];
    const m = this.missionsOf(me), finished = [];
    const tally = (pool, keys, got, done) => {
      for (const k of keys) {
        const d = pool.find((x) => x[0] === k);
        if (!d || d[1] !== name || done.includes(k)) continue;
        got[k] = (got[k] || 0) + 1;
        if (got[k] >= d[2]) { done.push(k); finished.push({ key: k, text: d[3], xp: d[4] }); }
      }
    };
    tally(DAILY_MISSIONS, m.dayKeys, m.dayGot, m.dayDone);
    tally(WEEKLY_MISSIONS, m.weekKeys, m.weekGot, m.weekDone);
    for (const f of finished) this.giveXp(me, f.xp, 'mission');   // (giveXp saves)
    if (!finished.length && (DAILY_MISSIONS.some((d) => d[1] === name) || WEEKLY_MISSIONS.some((d) => d[1] === name))) this.saveUser(me);
    return finished;
  };

  P.missionsOp = function (name, me, args) {
    if (!me || me.userId === 0) return fail('Sign up to get missions.');
    const m = this.missionsOf(me);
    if (name === 'missions.get') { this.saveUser(me); return okay(this.missionsJson(me)); }
    if (name === 'missions.set') {
      if ('hidden' in args) m.hidden = args.hidden === true;
      this.saveUser(me);
      return okay(this.missionsJson(me));
    }
    if (name === 'missions.swap') {
      const key = str(args, 'key');
      const daily = m.dayKeys.includes(key), weekly = m.weekKeys.includes(key);
      if (!daily && !weekly) return fail('That isn\'t one of your missions.');
      if ((daily ? m.dayDone : m.weekDone).includes(key)) return fail('You already finished that one.');
      if (daily ? m.daySwaps : m.weekSwaps) return fail(daily ? 'You already swapped a mission today.' : 'You already swapped a mission this week.');
      const pool = daily ? DAILY_MISSIONS : WEEKLY_MISSIONS, keys = daily ? m.dayKeys : m.weekKeys;
      const seed = me.userId + ':' + (daily ? m.day : 'w' + m.week) + ':swap';
      const [next] = pickMissions(pool, seed, 1, keys);
      if (!next) return fail('There\'s nothing to swap it for.');
      keys[keys.indexOf(key)] = next;
      if (daily) m.daySwaps = 1; else m.weekSwaps = 1;
      this.saveUser(me);
      return okay(this.missionsJson(me));
    }
    return fail('Unknown request.');
  };

  // Count missions after every request that worked (see the top).
  const counted = new Set([...DAILY_MISSIONS, ...WEEKLY_MISSIONS].map((d) => d[1]));
  const op = P.op;
  P.op = function (name, me, args) {
    const reply = op.call(this, name, me, args);
    if (reply && reply.ok === true && counted.has(name) && me && me.userId > 0) {
      const done = this.missionsCount(name, me);
      if (done.length) reply.missionDone = done;
    }
    return reply;
  };
}
