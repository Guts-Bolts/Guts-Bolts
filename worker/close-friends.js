// Close friends: favourite friends, "played with recently", and playtime milestones.
// src/server/ServerCloseFriends.cpp has the same rules.
//
// Kept with the account (u.social): {pinned: [account ids], with: [{id, game, at}], secs, miles: [hours]}
//   - pinned: up to kMaxPinned friends you starred. They go first in your friends list (and so in
//     the friends row on Home). Only you see who you pinned. Unfriending someone unpins them.
//   - with: the people you were in a game server with, newest first, at most kMaxWith. Both of
//     you get each other when one joins the other's server. Only you see your own list.
//   - secs: seconds spent in game servers (as a player, or hosting from your own computer). One
//     stay counts for at most kMaxStay, so a computer left on all week doesn't count it all.
//   - miles: the playtime milestones (PLAY_MILESTONES, in hours) you passed. Each one rings the
//     bell once ('milestone', can be muted) and shows as a small badge on your profile.
//
// Requests:
//   friends.pin    {user, on}  -> {pinned: [account ids]}      (friends only, on: false unpins)
//   friends.recent {}          -> {people: [{id, userId, username, name, verified, game: {id, name}|null, at, friend}]}
// friends.list answers each friend's `pinned`, pinned ones first.
// profile answers `playtime`: {hours, milestone} (milestone = the biggest one passed, or 0).

export const kMaxPinned = 10, kMaxWith = 30, kMaxStay = 12 * 3600;
export const PLAY_MILESTONES = [1, 10, 25, 50, 100, 250, 500, 1000];

const okay = (extra) => Object.assign({ ok: true }, extra || {});
const fail = (error) => ({ ok: false, error });
const now = () => Math.floor(Date.now() / 1000);

export function socialOf(u) {
  const s = u.social && typeof u.social === 'object' ? u.social : (u.social = {});
  if (!Array.isArray(s.pinned)) s.pinned = [];
  if (!Array.isArray(s.with)) s.with = [];
  if (!Array.isArray(s.miles)) s.miles = [];
  if (typeof s.secs !== 'number' || !(s.secs >= 0)) s.secs = 0;
  return s;
}

// What a profile shows: whole hours played and the biggest milestone passed.
export function playtimeJson(u) {
  const s = socialOf(u);
  const miles = s.miles.filter((h) => PLAY_MILESTONES.includes(h));
  return { hours: Math.floor(s.secs / 3600), milestone: miles.length ? Math.max(...miles) : 0 };
}

export function installCloseFriends(Cls) {
  const P = Cls.prototype;

  // Pinned friends first (in the order they were pinned), then the rest as they were.
  P.sortPinnedFriends = function (me, friends) {
    const pinned = socialOf(me).pinned;
    for (const f of friends) if (pinned.includes(f.id)) f.pinned = true;
    const rank = (f) => (f.pinned ? pinned.indexOf(f.id) : kMaxPinned + 1);
    return friends.map((f, i) => [f, i]).sort((a, b) => rank(a[0]) - rank(b[0]) || a[1] - b[1]).map(([f]) => f);
  };

  // Unfriended: they can't stay pinned.
  P.unpinFriend = function (u, otherId) {
    if (!u || !u.social || !Array.isArray(u.social.pinned)) return;
    const before = u.social.pinned.length;
    u.social.pinned = u.social.pinned.filter((id) => id !== otherId);
    if (u.social.pinned.length !== before) this.saveUser(u);
  };

  // `joinerId` came into server s: everyone already there played with them (and they with everyone).
  P.notePlayedTogether = function (s, joinerId) {
    const joiner = this.findUser(joinerId);
    if (!joiner || joiner.userId === 0) return;
    const others = s.dedicated ? [] : [s.host];
    for (const p of s.players) { const c = this.conns.get(p); if (c && c.account) others.push(c.account); }
    const g = this.assets.get(s.game);
    const game = g && g.kind === 'game' ? g.id : '';
    const t = now();
    const add = (u, otherId) => {
      const list = socialOf(u).with.filter((x) => x.id !== otherId);
      list.unshift({ id: otherId, game, at: t });
      u.social.with = list.slice(0, kMaxWith);
      this.saveUser(u);
    };
    for (const id of others) {
      if (id === joiner.id) continue;
      const u = this.findUser(id);
      if (!u || u.userId === 0) continue;
      add(joiner, u.id);
      add(u, joiner.id);
    }
  };

  // Count time spent in a server; ring the bell for each milestone passed.
  P.addPlaytime = function (accountId, seconds) {
    const u = this.findUser(accountId);
    if (!u || u.userId === 0 || !(seconds > 0)) return;
    const s = socialOf(u);
    s.secs += Math.min(Math.floor(seconds), kMaxStay);
    const hours = Math.floor(s.secs / 3600);
    for (const h of PLAY_MILESTONES) {
      if (h > hours || s.miles.includes(h)) continue;
      s.miles.push(h);
      this.notify(u, 'milestone', 'You\'ve played ' + h + (h === 1 ? ' hour' : ' hours') + ' on Guts&Bolts! Your profile shows a new playtime badge.', String(u.userId));
    }
    this.saveUser(u);
  };

  P.closeFriendsOp = function (name, me, args) {
    if (me.userId === 0) return fail('Sign up first.');
    const s = socialOf(me);
    if (name === 'friends.pin') {
      const them = this.findPerson(args.user);
      if (!them || them.userId === 0) return fail('There\'s no account with that ID on this server.');
      const on = args.on !== false;
      if (on) {
        if (!me.friends.includes(them.id)) return fail('You can only pin your friends.');
        if (!s.pinned.includes(them.id)) {
          if (s.pinned.length >= kMaxPinned) return fail('You can pin up to ' + kMaxPinned + ' friends. Unpin someone first.');
          s.pinned.push(them.id);
        }
      } else s.pinned = s.pinned.filter((id) => id !== them.id);
      this.saveUser(me);
      return okay({ pinned: s.pinned.slice() });
    }
    if (name === 'friends.recent') {
      const people = [];
      for (const x of s.with) {
        const u = this.findUser(x.id);
        if (!u || u.userId === 0 || this.blocks(me, u) || this.blocks(u, me)) continue;
        const g = x.game ? this.assets.get(x.game) : null;
        people.push({ id: u.id, userId: u.userId, username: u.username, name: u.name, verified: this.isVerified(u),
          game: g && this.canPlay(g, me) ? { id: g.id, name: g.name } : null, at: x.at, friend: me.friends.includes(u.id) });
      }
      return okay({ people });
    }
    return fail('Unknown request.');
  };
}
