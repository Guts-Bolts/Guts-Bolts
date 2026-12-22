// Tournaments and ranked play: a game's maker (or staff) runs a knockout bracket for their game,
// players sign up, the host starts it and reports who won each match, and every match between two
// players moves their ranked rating for that game this season. src/server/ServerTournaments.cpp has
// the same rules.
//
// A tournament:
//   signup   players join (up to its size: 4, 8, 16 or 32) until the host starts it
//   running  a single-elimination bracket. Seats are shuffled at the start; when there are fewer
//            players than seats, some get a free pass (a "bye") to round 2. The host (or staff)
//            reports each match's winner; the next round fills in by itself.
//   done     the final is reported: there's a champion, and everyone who played hears about it
//   (cancelled: the host or staff called it off before the end)
//
// Ranked seasons: each reported match (not byes) is an Elo update (start kStartRating, K = kK) on the
// game's ladder for this season. A season is a calendar quarter (UTC), like "2026-Q4", so ladders
// start fresh four times a year and old seasons stay to look at.
//
// Keeping it fair: only the host or staff report results, a result can't be changed once the next
// round has started (so a mistake gets one fix), hosts can run kMostOpen tournaments at once, and
// people the host blocked (or who blocked the host) can't join.
//
// Requests:
//   tourney.list   {game, when}           -> {tournaments}   when: "open" (signup or running) or "done"
//   tourney.get    {id}                   -> {tournament}
//   tourney.make   {game, title, text, size, start}  -> {tournament}   start: when you plan to start (a time)
//   tourney.join   {id}  tourney.leave {id}           -> {tournament}
//   tourney.begin  {id}                   -> {tournament}   host / staff
//   tourney.report {id, round, match, win}-> {tournament}   host / staff; win: the winner's account id
//   tourney.cancel {id}                   -> {tournament}   host / staff
//   tourney.ranks  {game, season}         -> {season, seasons, list: [{user, rating, wins, losses}]}
import { clean } from './banlists.js';

export const SIZES = [4, 8, 16, 32];
export const kTitle = 80, kText = 1000, kMostOpen = 3, kStartRating = 1000, kK = 32, kRanksShown = 50;
export const TOURNEY_LOOK_ONLY = ['tourney.list', 'tourney.get', 'tourney.ranks'];
export const TOURNEY_COSTLY = { 'tourney.make': [5, 15, 3600], 'tourney.join': [30, 90, 600] };

const okay = (extra) => Object.assign({ ok: true }, extra || {});
const fail = (error) => ({ ok: false, error });
const str = (args, k) => (typeof args[k] === 'string' ? args[k] : typeof args[k] === 'number' ? String(args[k]) : '');
const int = (args, k) => (typeof args[k] === 'number' && isFinite(args[k]) ? Math.trunc(args[k]) : 0);
const now = () => Math.floor(Date.now() / 1000);
const hex = (n) => Array.from(crypto.getRandomValues(new Uint8Array(n)), (b) => b.toString(16).padStart(2, '0')).join('');

// The ranked season t is in: "YYYY-Qn" (UTC).
export function seasonOf(t) {
  const d = new Date(t * 1000);
  return d.getUTCFullYear() + '-Q' + (Math.floor(d.getUTCMonth() / 3) + 1);
}
// Elo: the new ratings after `a` beat `b`.
export function elo(a, b) {
  const expect = 1 / (1 + Math.pow(10, (b - a) / 400));
  const move = Math.round(kK * (1 - expect));
  return [a + move, b - move];
}
// The first round for these players (already shuffled) in a bracket of `seats` seats. Byes go to
// the first players, so no match is two byes. Each match: {a, b, win} (b '' = a bye, a wins).
export function firstRound(players, seats) {
  const byes = seats - players.length;
  const out = [];
  let i = 0;
  for (let m = 0; m < seats / 2; m++) {
    if (m < byes) { out.push({ a: players[i], b: '', win: players[i] }); i++; }
    else { out.push({ a: players[i], b: players[i + 1], win: '' }); i += 2; }
  }
  return out;
}
// The smallest bracket (a power of two, at least 2) that seats n players.
export const seatsFor = (n) => { let s = 2; while (s < n) s *= 2; return s; };

export function installTournaments(Cls) {
  const P = Cls.prototype;

  P.tourneyInit = function () {
    if (this.tourneys) return;
    this.sql.exec('CREATE TABLE IF NOT EXISTS tournaments (id TEXT PRIMARY KEY, data TEXT NOT NULL)');
    this.sql.exec('CREATE TABLE IF NOT EXISTS ranked (id TEXT PRIMARY KEY, data TEXT NOT NULL)');
    this.tourneys = new Map();
    for (const r of this.sql.exec('SELECT id, data FROM tournaments')) this.tourneys.set(r.id, JSON.parse(r.data));
    this.ranked = new Map();   // "<game>|<season>" -> {account: {r, w, l}}
    for (const r of this.sql.exec('SELECT id, data FROM ranked')) this.ranked.set(r.id, JSON.parse(r.data));
  };
  P.tourneySave = function (x) { this.sql.exec('INSERT OR REPLACE INTO tournaments (id, data) VALUES (?, ?)', x.id, JSON.stringify(x)); };
  P.rankedSave = function (key) { this.sql.exec('INSERT OR REPLACE INTO ranked (id, data) VALUES (?, ?)', key, JSON.stringify(this.ranked.get(key))); };

  const person = (s, id) => {
    const u = s.users.get(id);
    return u ? { id: u.id, name: u.username || u.name, userId: u.userId, verified: s.isVerified(u) } : { id, name: '?', userId: 0, verified: false };
  };
  const gameCard = (s, id) => {
    const a = s.assets.get(id);
    return a ? { id: a.id, name: a.name, thumb: a.thumb || 0, icon: a.icon || 0, creator: a.creator } : { id, name: '(gone)', thumb: 0, icon: 0, creator: '' };
  };

  P.tourneyJson = function (x, me, full = false) {
    const staff = !!me && me.userId !== 0 && this.isStaff(me);
    const out = { id: x.id, title: x.title, game: gameCard(this, x.game), host: person(this, x.host), size: x.size, start: x.start,
      state: x.state, players: x.players.length, at: x.at, season: x.season,
      champ: x.champ ? person(this, x.champ) : null };
    if (!full) return out;
    const mine = !!me && me.userId !== 0 && x.host === me.id;
    Object.assign(out, { text: x.text, canRun: mine || staff, joined: !!me && x.players.includes(me.id),
      list: x.players.map((id) => person(this, id)),
      rounds: x.rounds.map((r) => r.map((m) => ({ a: m.a ? person(this, m.a) : null, b: m.b ? person(this, m.b) : null, win: m.win }))) });
    return out;
  };

  // The ladder for a game this season.
  P.ladder = function (game, season) {
    const key = game + '|' + season;
    if (!this.ranked.has(key)) this.ranked.set(key, {});
    return { key, board: this.ranked.get(key) };
  };
  P.rankMatch = function (x, win, lose) {
    const { key, board } = this.ladder(x.game, x.season);
    const a = board[win] || (board[win] = { r: kStartRating, w: 0, l: 0 });
    const b = board[lose] || (board[lose] = { r: kStartRating, w: 0, l: 0 });
    const before = a.r;
    [a.r, b.r] = elo(a.r, b.r);
    a.w++; b.l++;
    this.rankedSave(key);
    return a.r - before;   // how far it moved (kept on the match, to undo a fixed result)
  };

  P.tourneyOp = function (name, me, args) {
    this.tourneyInit();
    const t = now();
    if (name === 'tourney.list') {
      const game = str(args, 'game'), done = str(args, 'when') === 'done';
      let list = [...this.tourneys.values()].filter((x) => (!game || x.game === game) && (done ? x.state === 'done' : x.state === 'signup' || x.state === 'running'));
      list = done ? list.sort((a, b) => (b.ended || 0) - (a.ended || 0)) : list.sort((a, b) => a.start - b.start);
      return okay({ tournaments: list.slice(0, 100).map((x) => this.tourneyJson(x, me)) });
    }
    if (name === 'tourney.ranks') {
      const game = str(args, 'game'), season = /^\d{4}-Q[1-4]$/.test(str(args, 'season')) ? str(args, 'season') : seasonOf(t);
      const seasons = [...this.ranked.keys()].filter((k) => k.startsWith(game + '|')).map((k) => k.split('|')[1]);
      if (!seasons.includes(seasonOf(t))) seasons.push(seasonOf(t));
      const board = this.ranked.get(game + '|' + season) || {};
      const list = Object.entries(board).filter(([id]) => { const u = this.users.get(id); return u && !u.banned; })
        .sort((a, b) => b[1].r - a[1].r || b[1].w - a[1].w).slice(0, kRanksShown)
        .map(([id, v], i) => ({ place: i + 1, user: person(this, id), rating: v.r, wins: v.w, losses: v.l }));
      return okay({ season, seasons: seasons.sort().reverse(), game: gameCard(this, game), list });
    }
    if (name === 'tourney.make') {
      if (!me || me.userId === 0) return fail('Sign up to run a tournament.');
      if (me.banned) return fail('Banned accounts can\'t run tournaments.');
      const staff = this.isStaff(me);
      const a = this.assets.get(str(args, 'game'));
      if (!a || a.kind !== 'game') return fail('Pick a game for the tournament.');
      if (a.creator !== me.id && !staff) return fail('Only the game\'s maker (or staff) can run a tournament for it.');
      if (a.review || (a.access || 'public') !== 'public') return fail('The game has to be public, so everyone can play.');
      const title = clean(str(args, 'title'), kTitle);
      if (!title) return fail('Give the tournament a name.');
      const size = int(args, 'size');
      if (!SIZES.includes(size)) return fail('Pick how many players: 4, 8, 16 or 32.');
      const start = int(args, 'start');
      if (start < t - 3600 || start > t + 60 * 86400) return fail('Pick a start time in the next 60 days.');
      const open = [...this.tourneys.values()].filter((x) => x.host === me.id && (x.state === 'signup' || x.state === 'running')).length;
      if (!staff && open >= kMostOpen) return fail('You can run ' + kMostOpen + ' tournaments at once. Finish one first.');
      const x = { id: 't' + hex(6), title, text: clean(str(args, 'text'), kText, true), game: a.id, host: me.id, size, start,
        state: 'signup', players: [], rounds: [], champ: '', at: t, season: seasonOf(t) };
      this.tourneys.set(x.id, x);
      this.tourneySave(x);
      return okay({ tournament: this.tourneyJson(x, me, true) });
    }
    const x = this.tourneys.get(str(args, 'id'));
    if (!x) return fail('That tournament doesn\'t exist (any more).');
    const answer = () => okay({ tournament: this.tourneyJson(x, me, true) });
    if (name === 'tourney.get') return answer();
    if (!me || me.userId === 0) return fail('Sign up to play in tournaments.');
    const runner = x.host === me.id || this.isStaff(me);
    const tell = (text) => { for (const id of x.players) if (id !== me.id) this.notify(this.users.get(id), 'tournament', text, x.id); };
    if (name === 'tourney.join') {
      if (me.banned) return fail('Banned accounts can\'t join tournaments.');
      if (x.state !== 'signup') return fail('Sign-ups for this tournament are closed.');
      if (x.players.includes(me.id)) return answer();
      if (x.players.length >= x.size) return fail('This tournament is full.');
      const host = this.users.get(x.host);
      if (host && host.id !== me.id && this.blocks(me, host)) return fail('You can\'t join this tournament.');
      x.players.push(me.id);
      this.tourneySave(x);
      return answer();
    }
    if (name === 'tourney.leave') {
      if (x.state !== 'signup') return fail('You can only leave before it starts.');
      x.players = x.players.filter((id) => id !== me.id);
      this.tourneySave(x);
      return answer();
    }
    if (!runner) return fail('Only the host (or staff) can do that.');
    if (name === 'tourney.begin') {
      if (x.state !== 'signup') return fail('This tournament already started.');
      if (x.players.length < 2) return fail('You need at least 2 players to start.');
      const seats = seatsFor(x.players.length);
      const shuffled = [...x.players];
      for (let i = shuffled.length - 1; i > 0; i--) { const j = crypto.getRandomValues(new Uint32Array(1))[0] % (i + 1); [shuffled[i], shuffled[j]] = [shuffled[j], shuffled[i]]; }
      x.rounds = [firstRound(shuffled, seats)];
      x.state = 'running';
      x.started = t;
      this.tourneyAdvance(x, t);
      this.tourneySave(x);
      tell('"' + x.title.slice(0, 60) + '" has started! See who you play first.');
      return answer();
    }
    if (name === 'tourney.cancel') {
      if (x.state === 'done' || x.state === 'cancelled') return fail('This tournament is already over.');
      x.state = 'cancelled';
      x.ended = t;
      this.tourneySave(x);
      tell('"' + x.title.slice(0, 60) + '" was called off by the host.');
      return answer();
    }
    if (name === 'tourney.report') {
      if (x.state !== 'running') return fail('This tournament isn\'t running.');
      const ri = int(args, 'round'), mi = int(args, 'match');
      const round = x.rounds[ri], m = round && round[mi];
      if (!m || !m.a || !m.b) return fail('That match doesn\'t exist.');
      const win = str(args, 'win');
      if (win !== m.a && win !== m.b) return fail('The winner has to be one of the two players.');
      if (m.win) {
        // One fix is allowed, until the next round has a result that depends on it.
        const next = x.rounds[ri + 1];
        const after = next && next[Math.floor(mi / 2)];
        if (after && after.win && after.b) return fail('The next round already played, so this result is final.');
        if (m.win === win) return answer();
        this.rankUndo(x, m.win, m.win === m.a ? m.b : m.a, m.mv || 0);
        if (after) { if (mi % 2 === 0) after.a = win; else after.b = win; }
      }
      m.win = win;
      m.mv = this.rankMatch(x, win, win === m.a ? m.b : m.a);
      this.tourneyAdvance(x, t);
      this.tourneySave(x);
      return answer();
    }
    return fail('Unknown request.');
  };

  // Take back a match's rating change (when a result is fixed).
  P.rankUndo = function (x, win, lose, move) {
    const { key, board } = this.ladder(x.game, x.season);
    const a = board[win], b = board[lose];
    if (!a || !b) return;
    a.r -= move; b.r += move;
    a.w = Math.max(0, a.w - 1); b.l = Math.max(0, b.l - 1);
    this.rankedSave(key);
  };

  // Fill in the next rounds when a round is finished; finish the tournament after the final.
  P.tourneyAdvance = function (x, t) {
    for (;;) {
      const last = x.rounds[x.rounds.length - 1];
      if (last.some((m) => !m.win)) return;
      if (last.length === 1) {
        x.state = 'done';
        x.champ = last[0].win;
        x.ended = t;
        for (const id of x.players) {
          this.notify(this.users.get(id), 'tournament', id === x.champ ? 'You won "' + x.title.slice(0, 60) + '"! Congratulations, champion!'
            : '"' + x.title.slice(0, 60) + '" is over. See who won.', x.id);
        }
        return;
      }
      const next = [];
      for (let i = 0; i < last.length; i += 2) next.push({ a: last[i].win, b: last[i + 1].win, win: '' });
      x.rounds.push(next);
    }
  };
}
