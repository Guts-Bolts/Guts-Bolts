// Personal spaces: a room of your own on Guts&Bolts to show off the things you collected, your
// achievements and the games you made, and to invite friends over. src/server/ServerSpaces.cpp has
// the same rules.
//
// What's in a space (all picked by its owner):
//   - a look (SPACE_THEMES: the walls and floor) and a short motto
//   - up to kShelf items you own, on the shelves (limited items show their serial number)
//   - up to kGames of your own public games, on the arcade wall
//   - your achievements: player badges, staff-given badges and your level come by themselves
//   - who can visit: everyone, friends, or nobody (only you)
// Visitors can leave a like, and the owner sees who came by lately (kVisitors, newest first).
// A visit counts once per visitor per day. You can invite friends over (a bell note), kInvitesADay a day.
//
// Kept on the account, u.space: {theme, motto, items, games, who, visits, likes: [ids],
//   guests: [{id, day}], invDay, invToday}
//
// Requests:
//   space.get    {id}                                   -> {space}   (guests can look at open spaces)
//   space.set    {theme, motto, items, games, who}      -> {space}   your own
//   space.like   {id, on}                               -> {space}
//   space.invite {who: [user numbers]}                  -> {invited}
import { clean } from './banlists.js';

export const SPACE_THEMES = { workshop: 'Workshop', arcade: 'Arcade', garage: 'Garage', cosmos: 'Outer space', beach: 'Beach house',
  winter: 'Winter cabin', neon: 'Neon lounge', library: 'Library' };
export const SPACE_WHO = ['everyone', 'friends', 'nobody'];
export const kShelf = 12, kGames = 6, kMotto = 120, kVisitors = 10, kInvitesADay = 20, kLikesKept = 5000;
export const SPACE_LOOK_ONLY = ['space.get'];
export const SPACE_COSTLY = { 'space.invite': [10, 30, 3600], 'space.like': [30, 90, 600] };

const okay = (extra) => Object.assign({ ok: true }, extra || {});
const fail = (error) => ({ ok: false, error });
const str = (args, k) => (typeof args[k] === 'string' ? args[k] : typeof args[k] === 'number' ? String(args[k]) : '');
const now = () => Math.floor(Date.now() / 1000);
const utcDay = (t) => new Date(t * 1000).toISOString().slice(0, 10);

export function spaceOf(u) {
  if (!u.space || typeof u.space !== 'object') u.space = {};
  const s = u.space;
  if (!Object.hasOwn(SPACE_THEMES, s.theme)) s.theme = 'workshop';
  if (!SPACE_WHO.includes(s.who)) s.who = 'everyone';
  for (const k of ['items', 'games', 'likes', 'guests']) if (!Array.isArray(s[k])) s[k] = [];
  if (typeof s.motto !== 'string') s.motto = '';
  if (!Number.isFinite(s.visits)) s.visits = 0;
  return s;
}

export function installSpaces(Cls) {
  const P = Cls.prototype;

  const person = (srv, u) => ({ id: u.id, name: u.username || u.name, userId: u.userId, avatar: u.avatar || null, verified: srv.isVerified(u) });

  // Can `me` come into u's space?
  P.spaceCanVisit = function (u, me) {
    if (me && me.id === u.id) return true;
    if (u.banned) return false;
    const s = spaceOf(u);
    if (me && this.blocks(me, u)) return false;
    if (s.who === 'everyone') return true;
    return s.who === 'friends' && !!me && u.friends.includes(me.id);
  };

  P.spaceJson = function (u, me) {
    const s = spaceOf(u), mine = !!me && me.id === u.id;
    const items = s.items.filter((id) => (u.owned || []).includes(id)).map((id) => this.assets.get(id)).filter(Boolean).map((a) => {
      const serials = a.limited ? (a.copies || []).filter((c) => c.owner === u.id).map((c) => c.serial).sort((x, y) => x - y) : [];
      return Object.assign(this.publicAsset(a), { serials });
    });
    const games = s.games.map((id) => this.assets.get(id))
      .filter((a) => a && a.kind === 'game' && a.creator === u.id && !a.review && (a.access || 'public') === 'public')
      .map((a) => this.publicAsset(a));
    const out = { owner: person(this, u), theme: s.theme, themeName: SPACE_THEMES[s.theme], motto: s.motto, who: s.who, mine,
      items, games, visits: s.visits, likes: s.likes.length, liked: !!me && s.likes.includes(me.id),
      badges: this.playerBadgesOf(u).map((b) => ({ key: b.key, name: b.name })), grants: this.badgesOf(u),
      level: typeof this.levelsJson === 'function' ? this.levelsJson(u).level : 1 };
    if (mine) {
      out.guests = s.guests.map((g) => { const v = this.users.get(g.id); return v ? Object.assign(person(this, v), { day: g.day }) : null; }).filter(Boolean);
      out.themes = SPACE_THEMES;
    }
    return out;
  };

  P.spaceOp = function (name, me, args) {
    const t = now(), today = utcDay(t);
    const signed = !!me && me.userId !== 0;
    if (name === 'space.get') {
      const want = str(args, 'id');
      const u = /^\d{1,11}$/.test(want) ? this.findUserId(Number(want)) : this.users.get(want);
      if (!u || u.userId === 0) return fail('There\'s no one with that ID.');
      if (!this.spaceCanVisit(u, signed ? me : null)) {
        const who = spaceOf(u).who;
        return fail(who === 'friends' ? 'Only ' + (u.username || u.name) + '\'s friends can visit this space.' : 'This space is closed to visitors.');
      }
      const s = spaceOf(u);
      if (signed && me.id !== u.id && !me.banned) {
        const g = s.guests.find((x) => x.id === me.id);
        if (!g || g.day !== today) {
          s.visits++;
          s.guests = [{ id: me.id, day: today }, ...s.guests.filter((x) => x.id !== me.id)].slice(0, kVisitors);
          this.saveUser(u);
        }
      }
      return okay({ space: this.spaceJson(u, signed ? me : null) });
    }
    if (!signed) return fail('Sign up to have a space of your own.');
    if (name === 'space.set') {
      const s = spaceOf(me);
      if (Object.hasOwn(args, 'theme')) {
        if (!Object.hasOwn(SPACE_THEMES, str(args, 'theme'))) return fail('Pick one of the looks.');
        s.theme = str(args, 'theme');
      }
      if (Object.hasOwn(args, 'who')) {
        if (!SPACE_WHO.includes(str(args, 'who'))) return fail('Pick who can visit: everyone, friends or nobody.');
        s.who = str(args, 'who');
      }
      if (Object.hasOwn(args, 'motto')) s.motto = clean(str(args, 'motto'), kMotto);
      if (Object.hasOwn(args, 'items')) {
        const ids = Array.isArray(args.items) ? [...new Set(args.items.filter((x) => typeof x === 'string'))] : [];
        if (ids.length > kShelf) return fail('The shelves hold ' + kShelf + ' things.');
        if (ids.some((id) => !(me.owned || []).includes(id))) return fail('You can only show things you own.');
        s.items = ids;
      }
      if (Object.hasOwn(args, 'games')) {
        const ids = Array.isArray(args.games) ? [...new Set(args.games.filter((x) => typeof x === 'string'))] : [];
        if (ids.length > kGames) return fail('The arcade wall holds ' + kGames + ' games.');
        if (ids.some((id) => { const a = this.assets.get(id); return !a || a.kind !== 'game' || a.creator !== me.id; })) return fail('You can only show games you made.');
        s.games = ids;
      }
      this.saveUser(me);
      return okay({ space: this.spaceJson(me, me) });
    }
    if (name === 'space.like') {
      const u = this.findUserId(Number(str(args, 'id')));
      if (!u || !this.spaceCanVisit(u, me)) return fail('You can\'t visit this space.');
      if (u.id === me.id) return fail('You can\'t like your own space (but we\'re sure it\'s great).');
      const s = spaceOf(u);
      s.likes = s.likes.filter((id) => id !== me.id);
      if (args.on !== false && !me.banned) { s.likes.push(me.id); if (s.likes.length > kLikesKept) s.likes.shift(); }
      this.saveUser(u);
      return okay({ space: this.spaceJson(u, me) });
    }
    if (name === 'space.invite') {
      if (me.banned) return fail('Banned accounts can\'t invite people.');
      const s = spaceOf(me);
      if (s.invDay !== today) { s.invDay = today; s.invToday = 0; }
      const who = Array.isArray(args.who) ? args.who : [];
      const invited = [];
      for (const n of who) {
        if (s.invToday >= kInvitesADay) break;
        const u = this.findUserId(Number(n));
        if (!u || u.id === me.id || u.banned || !me.friends.includes(u.id) || this.blocks(me, u) || invited.includes(u.userId)) continue;
        s.invToday++;
        invited.push(u.userId);
        this.notify(u, 'space', (me.username || me.name) + ' invited you to come and see their space.', String(me.userId));
      }
      this.saveUser(me);
      if (!invited.length) return fail(s.invToday >= kInvitesADay ? 'That\'s enough invites for today.' : 'Pick some of your friends to invite.');
      return okay({ invited });
    }
    return fail('Unknown request.');
  };
}
