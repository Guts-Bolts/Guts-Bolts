// Finding games: the extras on the Games page that help people find something to play.
// src/server/ServerDiscover.cpp has the same rules.
//
// Game of the Day
//   - one game for everybody each day (a day starts at midnight UTC), kept so it doesn't change.
//   - picked from public games that anyone can see (not waiting for a staff check, not Exclusive,
//     rated Mild or not rated yet, so nobody's content level hides it) that people like: at least
//     kDayVotes votes and liked by at least kDayLiked of them, or kDayPlays plays. When no game
//     is that good yet, any such public game will do.
//   - the pick is "random" but the same everywhere: a hash of the day number picks from the list
//     (sorted by id), skipping games that were the Game of the Day in the last kNoRepeat days.
//   - staff can pick it themselves, for today or tomorrow (discover.pick).
//   - if today's game stops being public, a new one is picked.
//
// Surprise me (discover.random {gem})
//   - a random game you can play (not your own). gem: only from the hidden gems.
//
// Hidden gems (discover.gems {limit})
//   - well-liked games that not many people have found yet: at least kGemVotes votes, liked by
//     at least kGemLiked (likes pulled towards 50% like the "Top Rated" sort), at most kGemPlays
//     plays, not featured by staff. Best liked first, then the fewest plays.
//
// Popular with your friends (discover.friends {limit})
//   - games your friends played lately (their kFriendRecent newest) or favourited (their
//     kFriendFavs newest), most friends first. A friend only counts when their privacy lets you
//     see what they're playing (the "Who can see me online" setting), and not when either of you
//     blocked the other or they're banned.
//
// Game lists (gamelist.*): lists of games anyone signed up can make, like "Best obbies".
//   - a title (filtered), a few words about it (filtered), up to kListGames games in your order.
//   - "public" lists are on the Game lists page; "unlisted" ones only open with their link.
//   - games that the person looking can't play (private, waiting for a check, above their content
//     level) are left out of what they see, and counted as "hidden".
//   - up to kListsEach lists each. Only the maker can change a list; the maker or staff can delete it.
//
// Requests:
//   discover.today  {}                  -> {day, game, staffPick, next}   (guests too)
//   discover.pick   {game, when}        -> {day, game}   staff: when "today" or "tomorrow"; game '' = pick by itself again
//   discover.random {gem}               -> {game}        (guests too)
//   discover.gems   {limit}             -> {assets}      (guests too)
//   discover.friends {limit}            -> {games}       each game also has friends [{id, name, userId}] and friendCount
//   gamelist.list   {by, page}          -> {lists, more} public lists, newest changed first (guests too)
//   gamelist.get    {id}                -> {list}        with its games (guests too; counts a view)
//   gamelist.mine   {game}              -> {lists}       yours; game: also says which ones have that game (has)
//   gamelist.make   {title, text, visibility, games}  -> {list}
//   gamelist.edit   {id, title, text, visibility, games}  -> {list}   (leave one out to keep it)
//   gamelist.add    {id, game}          -> {list}        put a game at the end
//   gamelist.remove {id, game}          -> {list}
//   gamelist.delete {id}                -> {}
import { clean } from './banlists.js';
import { ratingAllowed } from './ratings.js';

export const kDayVotes = 3, kDayLiked = 0.6, kDayPlays = 10, kNoRepeat = 30, kDaysKept = 400;
export const kGemVotes = 3, kGemLiked = 0.7, kGemPlays = 300;
export const kFriendRecent = 10, kFriendFavs = 20;
export const kListTitle = 60, kListText = 300, kListGames = 50, kListsEach = 50, kListPage = 24;
export const DISCOVER_LOOK_ONLY = ['discover.today', 'discover.random', 'discover.gems', 'gamelist.list', 'gamelist.get'];
export const DISCOVER_COSTLY = { 'gamelist.make': [20, 60, 3600], 'gamelist.edit': [120, 360, 3600], 'gamelist.add': [120, 360, 3600] };

const okay = (extra) => Object.assign({ ok: true }, extra || {});
const fail = (error) => ({ ok: false, error });
const str = (args, k) => (typeof args[k] === 'string' ? args[k] : typeof args[k] === 'number' ? String(args[k]) : '');
const int = (args, k) => (typeof args[k] === 'number' && isFinite(args[k]) ? Math.trunc(args[k]) : 0);
const now = () => Math.floor(Date.now() / 1000);
const hex = (n) => Array.from(crypto.getRandomValues(new Uint8Array(n)), (b) => b.toString(16).padStart(2, '0')).join('');
const clampN = (v, lo, hi) => Math.min(hi, Math.max(lo, v));

// How well liked a game is: likes out of votes, pulled towards 50% while there are few votes
// (the same as worker/server.js ratingOf and ServerUtil.h gameRating).
export const likedOf = (a) => ((a.likes || 0) + 1) / ((a.likes || 0) + (a.dislikes || 0) + 2);
const votesOf = (a) => (a.likes || 0) + (a.dislikes || 0);

// FNV-1a over the text, 32 bits (ServerDiscover.cpp has the same), so both servers pick alike.
export function dayHash(text) {
  let h = 0x811c9dc5;
  for (let i = 0; i < text.length; i++) { h ^= text.charCodeAt(i) & 0xff; h = Math.imul(h, 0x01000193) >>> 0; }
  return h >>> 0;
}

// Can everybody see this game (guests, and people with the lowest content level)?
export function openToAll(a) {
  return !!a && a.kind === 'game' && !a.review && (!a.access || a.access === 'public') && !a.exclusive && !a.promoOnly &&
    (!a.rating || a.rating === 'mild');
}
// Good enough to be the Game of the Day?
export const dayWorthy = (a) => (votesOf(a) >= kDayVotes && likedOf(a) >= kDayLiked) || (a.plays || 0) >= kDayPlays;
// A hidden gem?
export const isGem = (a) => !!a && a.kind === 'game' && votesOf(a) >= kGemVotes && likedOf(a) >= kGemLiked &&
  (a.plays || 0) <= kGemPlays && !(a.featured > 0);

// The Game of the Day for `day`, out of `games` (all the games), skipping the ids in `recent`.
// '' when there are no games to pick from.
export function pickForDay(games, day, recent) {
  const open = games.filter(openToAll).sort((x, y) => (x.id < y.id ? -1 : x.id > y.id ? 1 : 0));
  const skip = new Set(recent);
  const tiers = [open.filter((a) => dayWorthy(a) && !skip.has(a.id)), open.filter((a) => !skip.has(a.id)), open];
  const pool = tiers.find((x) => x.length);
  if (!pool) return '';
  return pool[dayHash('gotd-' + day) % pool.length].id;
}

export function installDiscover(Cls) {
  const P = Cls.prototype;

  P.discoverInit = function () {
    if (this.gameDays) return;
    this.sql.exec('CREATE TABLE IF NOT EXISTS game_days (day INTEGER PRIMARY KEY, game TEXT NOT NULL, staff INTEGER NOT NULL DEFAULT 0)');
    this.sql.exec('CREATE TABLE IF NOT EXISTS game_lists (id TEXT PRIMARY KEY, data TEXT NOT NULL)');
    this.gameDays = new Map();
    for (const r of this.sql.exec('SELECT day, game, staff FROM game_days')) this.gameDays.set(Number(r.day), { game: r.game, staff: !!r.staff });
    this.gameLists = new Map();
    for (const r of this.sql.exec('SELECT id, data FROM game_lists')) this.gameLists.set(r.id, JSON.parse(r.data));
  };
  P.gameDaySave = function (day, game, staff) {
    this.gameDays.set(day, { game, staff: !!staff });
    this.sql.exec('INSERT OR REPLACE INTO game_days (day, game, staff) VALUES (?, ?, ?)', day, game, staff ? 1 : 0);
    for (const d of [...this.gameDays.keys()]) if (d < day - kDaysKept) { this.gameDays.delete(d); this.sql.exec('DELETE FROM game_days WHERE day = ?', d); }
  };
  P.gameListSave = function (l) { this.sql.exec('INSERT OR REPLACE INTO game_lists (id, data) VALUES (?, ?)', l.id, JSON.stringify(l)); };
  P.gameListDrop = function (l) { this.gameLists.delete(l.id); this.sql.exec('DELETE FROM game_lists WHERE id = ?', l.id); };

  // Today's Game of the Day ({game: id, staff} or null), picking it first if nobody has yet.
  P.gameOfDay = function (day) {
    this.discoverInit();
    const kept = this.gameDays.get(day);
    if (kept && openToAll(this.assets.get(kept.game))) return kept;
    const recent = [];
    for (let d = day - kNoRepeat; d < day; d++) { const x = this.gameDays.get(d); if (x) recent.push(x.game); }
    const id = pickForDay([...this.assets.values()], day, recent);
    if (!id) return null;
    this.gameDaySave(day, id, false);
    return this.gameDays.get(day);
  };

  // Games `me` may be shown: ones they can play and that aren't above their content level.
  const showable = (s, a, me) => !!a && a.kind === 'game' && !a.exclusive && !a.promoOnly && s.canPlay(a, me) && ratingAllowed(a, me);

  P.gameListJson = function (l, me, full = false) {
    const u = this.users.get(l.by);
    const games = l.games.map((id) => this.assets.get(id)).filter((a) => showable(this, a, me));
    const out = { id: l.id, title: l.title, text: l.text, visibility: l.visibility, at: l.at, updated: l.updated, views: l.views || 0,
      count: games.length, hidden: l.games.length - games.length,
      by: u ? { id: u.id, name: u.name, userId: u.userId, verified: this.isVerified(u) } : { id: l.by, name: '?', userId: 0, verified: false },
      // the first few games' pictures for the list's card
      peek: games.slice(0, 4).map((a) => ({ id: a.id, name: a.name, thumb: a.thumb || 0, icon: a.icon || 0 })) };
    if (full) Object.assign(out, { games: games.map((a) => this.publicAsset(a, me)), mine: !!me && l.by === me.id,
      canDelete: !!me && (l.by === me.id || this.isStaff(me)), ids: !!me && l.by === me.id ? l.games.slice() : undefined });
    return out;
  };
  // Can `me` see this list at all? (Its maker gone or banned: only staff.)
  P.gameListVisible = function (l, me) {
    const u = this.users.get(l.by);
    if (me && (l.by === me.id || this.isStaff(me))) return true;
    return !!u && !u.deleted && !u.banned && !(me && this.blocks(me, u));
  };

  // The game ids out of `list`: real games `me` can play, no repeats, at most kListGames.
  // Games already in the list (`had`) stay even if they went private since. { ids } or { error }.
  P.gameListGames = function (list, me, had = []) {
    if (!Array.isArray(list)) return { error: 'Send the games as a list.' };
    const ids = [];
    for (const x of list) {
      if (typeof x !== 'string' || ids.includes(x)) continue;
      const a = this.assets.get(x);
      if (had.includes(x) && a) { ids.push(x); continue; }
      if (!a || a.kind !== 'game' || !this.canPlay(a, me)) return { error: 'One of those games doesn\'t exist (or it\'s private).' };
      ids.push(x);
    }
    if (ids.length > kListGames) return { error: 'A list can have up to ' + kListGames + ' games.' };
    return { ids };
  };

  P.discoverOp = function (name, me, args) {
    args = args || {};
    const t = now(), day = Math.floor(t / 86400);
    this.discoverInit();

    if (name === 'discover.today') {
      const g = this.gameOfDay(day);
      const a = g && this.assets.get(g.game);
      return okay({ day, next: (day + 1) * 86400, staffPick: !!(g && g.staff),
        game: a && showable(this, a, me) ? this.publicAsset(a, me) : null });
    }
    if (name === 'discover.pick') {
      if (!me || me.userId === 0 || !this.isStaff(me)) return fail('Only staff can pick the Game of the Day.');
      const when = str(args, 'when') === 'tomorrow' ? day + 1 : day, id = str(args, 'game').trim().replace(/^gb:/, '');
      if (!id) {   // let it pick by itself again
        if (this.gameDays.has(when)) { this.gameDays.delete(when); this.sql.exec('DELETE FROM game_days WHERE day = ?', when); }
        const g = when === day ? this.gameOfDay(day) : null;
        return okay({ day: when, game: g ? this.publicAsset(this.assets.get(g.game), me) : null });
      }
      const a = this.assets.get(id);
      if (!a || a.kind !== 'game') return fail('There\'s no game with that ID.');
      if (!openToAll(a)) return fail('Pick a public game that everybody can see (rated Mild or not rated, not waiting for a check).');
      this.gameDaySave(when, a.id, true);
      this.staffDid(me, 'review', 'Picked "' + a.name + '" as the Game of the Day for ' + (when === day ? 'today' : 'tomorrow'), a.creator);
      return okay({ day: when, game: this.publicAsset(a, me) });
    }
    if (name === 'discover.random') {
      const pool = [...this.assets.values()].filter((a) => showable(this, a, me) && (!a.access || a.access === 'public') && !a.review &&
        a.creator !== (me && me.id) && (args.gem !== true || isGem(a)));
      if (!pool.length) return fail(args.gem === true ? 'No hidden gems yet. Check back soon!' : 'There are no games to pick from yet.');
      return okay({ game: this.publicAsset(pool[Math.floor(Math.random() * pool.length)], me) });
    }
    if (name === 'discover.gems') {
      const limit = clampN(int(args, 'limit') || 8, 1, 50);
      const gems = [...this.assets.values()].filter((a) => isGem(a) && showable(this, a, me) && (!a.access || a.access === 'public'))
        .sort((x, y) => likedOf(y) - likedOf(x) || (x.plays || 0) - (y.plays || 0) || (x.id < y.id ? -1 : 1));
      return okay({ assets: gems.slice(0, limit).map((a) => this.publicAsset(a, me)) });
    }
    if (name === 'discover.friends') {
      if (!me || me.userId === 0) return okay({ games: [] });
      const limit = clampN(int(args, 'limit') || 8, 1, 30);
      const tally = new Map();   // game id -> {friends: [user], score}
      for (const fid of me.friends || []) {
        const u = this.users.get(fid);
        if (!u || u.deleted || u.banned || this.blocks(me, u) || !this.allows(this.privacyOf(u).status, me, u)) continue;
        const seen = new Set();
        const add = (id, w) => {
          let e = tally.get(id);
          if (!e) tally.set(id, e = { friends: [], score: 0 });
          if (!seen.has(id)) { seen.add(id); e.friends.push(u); }
          e.score += w;
        };
        for (const id of (u.recent || []).slice(0, kFriendRecent)) add(id, 1);
        for (const id of (u.favorites || []).slice(0, kFriendFavs)) add(id, 2);
      }
      const games = [...tally.entries()].map(([id, e]) => ({ a: this.assets.get(id), e })).filter((x) => showable(this, x.a, me))
        .sort((x, y) => y.e.friends.length - x.e.friends.length || y.e.score - x.e.score || likedOf(y.a) - likedOf(x.a) || (x.a.id < y.a.id ? -1 : 1))
        .slice(0, limit)
        .map((x) => Object.assign(this.publicAsset(x.a, me), { friendCount: x.e.friends.length,
          friends: x.e.friends.slice(0, 3).map((u) => ({ id: u.id, name: u.name, userId: u.userId })) }));
      return okay({ games });
    }

    // --- Game lists ---
    if (name === 'gamelist.list') {
      let by = '';
      if (str(args, 'by')) {
        const u = this.users.get(str(args, 'by'));
        if (!u) return fail('There\'s nobody with that account.');
        by = u.id;
      }
      const page = clampN(int(args, 'page') || 1, 1, 1000);
      const all = [...this.gameLists.values()].filter((l) => l.visibility === 'public' && (!by || l.by === by) && l.games.length && this.gameListVisible(l, me))
        .sort((x, y) => y.updated - x.updated);
      const slice = all.slice((page - 1) * kListPage, page * kListPage);
      return okay({ lists: slice.map((l) => this.gameListJson(l, me)), more: all.length > page * kListPage });
    }
    if (name === 'gamelist.get') {
      const l = this.gameLists.get(str(args, 'id'));
      if (!l || !this.gameListVisible(l, me)) return fail('That list isn\'t there any more.');
      if (!me || l.by !== me.id) { l.views = (l.views || 0) + 1; this.gameListSave(l); }
      return okay({ list: this.gameListJson(l, me, true) });
    }

    if (!me || me.userId === 0) return fail('Sign up to make game lists.');
    const mineCount = () => [...this.gameLists.values()].filter((l) => l.by === me.id).length;
    if (name === 'gamelist.mine') {
      const game = str(args, 'game');
      const lists = [...this.gameLists.values()].filter((l) => l.by === me.id).sort((x, y) => y.updated - x.updated)
        .map((l) => Object.assign(this.gameListJson(l, me), game ? { has: l.games.includes(game) } : {}));
      return okay({ lists });
    }
    if (name === 'gamelist.make') {
      if (mineCount() >= kListsEach) return fail('You have ' + kListsEach + ' lists. Delete one first.');
      const title = clean(str(args, 'title'), kListTitle);
      if (!title) return fail('Give your list a name.');
      const g = this.gameListGames(Array.isArray(args.games) ? args.games : [], me);
      if (g.error) return fail(g.error);
      const l = { id: hex(8), by: me.id, title, text: clean(str(args, 'text'), kListText, true),
        visibility: str(args, 'visibility') === 'unlisted' ? 'unlisted' : 'public', games: g.ids, at: t, updated: t, views: 0 };
      this.gameLists.set(l.id, l);
      this.gameListSave(l);
      return okay({ list: this.gameListJson(l, me, true) });
    }
    const l = this.gameLists.get(str(args, 'id'));
    if (!l || !this.gameListVisible(l, me)) return fail('That list isn\'t there any more.');
    if (name === 'gamelist.delete') {
      if (l.by !== me.id && !this.isStaff(me)) return fail('Only the person who made it, or staff, can delete it.');
      if (l.by !== me.id) this.staffDid(me, 'delete', 'Deleted the game list "' + l.title + '"', l.by);
      this.gameListDrop(l);
      return okay();
    }
    if (l.by !== me.id) return fail('Only the person who made this list can change it.');
    if (name === 'gamelist.edit') {
      if ('title' in args) {
        const title = clean(str(args, 'title'), kListTitle);
        if (!title) return fail('Give your list a name.');
        l.title = title;
      }
      if ('text' in args) l.text = clean(str(args, 'text'), kListText, true);
      if ('visibility' in args) l.visibility = str(args, 'visibility') === 'unlisted' ? 'unlisted' : 'public';
      if ('games' in args) {
        const g = this.gameListGames(args.games, me, l.games);
        if (g.error) return fail(g.error);
        l.games = g.ids;
      }
    } else if (name === 'gamelist.add') {
      const id = str(args, 'game');
      if (!l.games.includes(id)) {
        const g = this.gameListGames([...l.games, id], me, l.games);
        if (g.error) return fail(g.error);
        l.games = g.ids;
      }
    } else if (name === 'gamelist.remove') {
      l.games = l.games.filter((x) => x !== str(args, 'game'));
    } else return fail('Unknown request.');
    l.updated = t;
    this.gameListSave(l);
    return okay({ list: this.gameListJson(l, me, true) });
  };
}
