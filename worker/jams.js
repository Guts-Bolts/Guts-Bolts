// Game Jams: staff set a theme and dates, creators make a game and enter it, players vote, and a
// results page shows who won. A jam is an "Official" Game jam event on the calendar (calendar.js)
// with the jam's own bits kept on it (event.jam). src/server/ServerJams.cpp has the same rules.
//
// A jam goes through four steps, by the clock:
//   soon     before it starts. Only staff see the theme (it's a surprise until the start).
//   making   from the event's start to its end: make a game and enter it.
//   voting   from the end to voteEnd: players vote for their favourite.
//   over     after voteEnd: the results are worked out once, kept, and everyone who entered hears
//            where they came.
//
// Entering:
//   - one game per account per jam. It has to be your own published game, public, not waiting for
//     (or failed) a staff check, and made or updated since the jam started.
//   - you can swap it or take it out until the making part ends. Staff can take an entry out
//     (with a reason, which the maker is told) any time before the results.
//
// Voting (kept fair, because a vote is easy to fake with spare accounts):
//   - ONE vote per account per jam, for the entry you liked best. You can change it or take it back
//     until voting ends. Not for your own game, and only for a game you've played.
//   - accounts younger than kVoteAge days can't vote, and neither can guests.
//   - Farm Guard (farmguard.js): an account whose free Bolts would be held (lots of accounts on one
//     device or network) can still press Vote, but its vote doesn't count.
//   - one counted vote per device: when several accounts on the same device vote, only the first
//     one counts (staff, and accounts staff marked "fine", always count).
//   - nobody sees the counts until voting ends, so there's no piling on. The results say how many
//     votes didn't count, never whose.
//
// Requests:
//   jam.list    {when}  -> {jams}       when: "active" (not over, soonest first) or "past" (newest first)
//   jam.get     {id}    -> {jam}        with the entries, your entry and vote, and the results once over
//   jam.make    {title, text, theme, start, end, voteEnd}  -> {jam}   staff only
//   jam.edit    {id, ...the same}                          -> {jam}   staff only
//   jam.submit  {id, game}   -> {jam}   enter (or swap) your game
//   jam.withdraw {id}        -> {jam}   take your game out
//   jam.vote    {id, game}   -> {jam}   game '' takes your vote back
//   jam.remove  {id, game, reason} -> {jam}   staff: take an entry out
// Deleting a jam is calendar.delete (staff). The calendar won't change a jam's times (use jam.edit).
import { clean } from './banlists.js';

export const kTheme = 60, kMostEntries = 500, kVoteAge = 3, kShortestVote = 3600, kLongestVote = 14 * 86400, kReason = 200;
export const JAM_LOOK_ONLY = ['jam.list', 'jam.get'];
export const JAM_COSTLY = { 'jam.submit': [30, 90, 3600], 'jam.vote': [60, 180, 600], 'jam.withdraw': [30, 90, 3600] };

const okay = (extra) => Object.assign({ ok: true }, extra || {});
const fail = (error) => ({ ok: false, error });
const str = (args, k) => (typeof args[k] === 'string' ? args[k] : typeof args[k] === 'number' ? String(args[k]) : '');
const int = (args, k) => (typeof args[k] === 'number' && isFinite(args[k]) ? Math.trunc(args[k]) : 0);
const now = () => Math.floor(Date.now() / 1000);

// Which step a jam is on at time t.
export function jamStage(e, t) {
  if (t < e.start) return 'soon';
  if (t < e.end) return 'making';
  if (t < e.jam.voteEnd) return 'voting';
  return 'over';
}

// What's wrong with when voting ends ('' when it's fine).
export function jamVoteProblem(end, voteEnd) {
  if (!voteEnd) return 'Pick when voting ends.';
  if (voteEnd - end < kShortestVote) return 'Voting lasts at least an hour after the making part ends.';
  if (voteEnd - end > kLongestVote) return 'Voting can last at most 14 days.';
  return '';
}

// Count the votes. votes: {accountId: {game, at, dev, counts}}, entries: [{game, by, at}].
// A vote counts when `counts` is true and it's the first counted vote from its device ('' = no
// device known: it counts on its own). Returns {ranked: [{game, by, votes}], counted, notCounted}.
export function jamTally(entries, votes) {
  const tally = new Map(entries.map((x) => [x.game, 0]));
  const devices = new Set();
  let counted = 0, notCounted = 0;
  const list = Object.values(votes || {}).filter((v) => tally.has(v.game)).sort((a, b) => a.at - b.at);
  for (const v of list) {
    const sameDevice = !v.always && v.dev && devices.has(v.dev);
    if (!v.counts || sameDevice) { notCounted++; continue; }
    if (v.dev && !v.always) devices.add(v.dev);
    tally.set(v.game, tally.get(v.game) + 1);
    counted++;
  }
  // most votes first; a tie goes to whoever entered first
  const ranked = entries.map((x) => ({ game: x.game, by: x.by, votes: tally.get(x.game) })).sort((a, b) =>
    b.votes - a.votes || entries.findIndex((x) => x.game === a.game) - entries.findIndex((x) => x.game === b.game));
  return { ranked, counted, notCounted };
}

export function installJams(Cls) {
  const P = Cls.prototype;

  // The calendar shows a jam as a jam (and won't move its times itself).
  const calendarJson = P.calendarJson;
  P.calendarJson = function (e, me, t, full = false) {
    const out = calendarJson.call(this, e, me, t, full);
    if (e.jam) out.jam = true;
    return out;
  };
  const calendarOp = P.calendarOp;
  P.calendarOp = function (name, me, args) {
    if (name === 'calendar.edit') {
      this.calendarInit();
      const e = this.calendar.get(str(args || {}, 'id'));
      if (e && e.jam) return fail('Change a game jam on its own page.');
    }
    return calendarOp.call(this, name, me, args);
  };

  const gameCard = (s, id) => {
    const a = s.assets.get(id);
    if (!a) return { id, name: '(gone)', creatorName: '?', thumb: 0, icon: 0 };
    const c = s.users.get(a.creator);
    return { id: a.id, name: a.name, creator: a.creator, creatorName: c ? c.name : '?', thumb: a.thumb || 0, icon: a.icon || 0 };
  };

  // Work out the results once a jam is over, keep them, and tell the entrants.
  P.jamFinish = function (e, t) {
    if (e.jam.results || jamStage(e, t) !== 'over') return;
    const { ranked, counted, notCounted } = jamTally(e.jam.entries, e.jam.votes);
    e.jam.results = { ranked, counted, notCounted, at: t };
    this.calendarSave(e);
    ranked.forEach((r, i) => {
      const u = this.users.get(r.by);
      const place = i === 0 ? 'won' : i === 1 ? 'came 2nd in' : i === 2 ? 'came 3rd in' : 'came ' + (i + 1) + ' of ' + ranked.length + ' in';
      if (u) this.notify(u, 'jam', 'Your game ' + place + ' "' + e.title.slice(0, 60) + '"! See the results.', e.id);
    });
  };

  P.jamJson = function (e, me, t, full = false) {
    const st = jamStage(e, t), staff = !!me && this.isStaff(me), j = e.jam;
    const mine = me && me.userId !== 0 ? j.entries.find((x) => x.by === me.id) : null;
    const out = { id: e.id, title: e.title, start: e.start, end: e.end, voteEnd: j.voteEnd, stage: st,
      theme: st === 'soon' && !staff ? '' : j.theme, entries: j.entries.length, at: e.at };
    if (!full) return out;
    const myVote = me && j.votes[me.id] ? j.votes[me.id].game : '';
    Object.assign(out, { text: e.text, canEdit: staff, going: (e.going || []).length,
      mine: mine ? mine.game : '', myVote,
      list: j.entries.map((x) => Object.assign(gameCard(this, x.game), { at: x.at, played: !!me && (me.played || []).includes(x.game) })),
      removed: staff ? (j.removed || []).map((x) => Object.assign(gameCard(this, x.game), { reason: x.reason, at: x.at })) : undefined,
      results: j.results ? { counted: j.results.counted, notCounted: j.results.notCounted,
        ranked: j.results.ranked.map((r, i) => Object.assign(gameCard(this, r.game), { place: i + 1, votes: r.votes })) } : null });
    return out;
  };

  // The fields of jam.make / jam.edit: { fields, jam } or { error }.
  P.jamFields = function (me, args, t, old) {
    const f = this.calendarFields(me, Object.assign({}, args, { kind: 'jam', link: '', group: '' }), t, old);
    if (f.error) return f;
    const theme = clean(str(args, 'theme'), kTheme);
    if (!theme) return { error: 'Give the jam a theme.' };
    const voteEnd = int(args, 'voteEnd');
    const bad = old && voteEnd === old.jam.voteEnd && f.fields.end === old.end ? '' : jamVoteProblem(f.fields.end, voteEnd);
    if (bad) return { error: bad };
    return { fields: f.fields, theme, voteEnd };
  };

  P.jamOp = function (name, me, args) {
    this.calendarInit();
    const t = now();
    const jams = () => [...this.calendar.values()].filter((e) => e.jam);
    if (name === 'jam.list') {
      const past = str(args, 'when') === 'past';
      let list = jams();
      for (const e of list) this.jamFinish(e, t);
      list = past ? list.filter((e) => t >= e.jam.voteEnd).sort((x, y) => y.jam.voteEnd - x.jam.voteEnd)
        : list.filter((e) => t < e.jam.voteEnd).sort((x, y) => x.start - y.start);
      return okay({ jams: list.slice(0, 100).map((e) => this.jamJson(e, me, t)) });
    }
    const staff = !!me && me.userId !== 0 && this.isStaff(me);
    if (name === 'jam.make') {
      if (!staff) return fail('Only staff can start a game jam.');
      const f = this.jamFields(me, args, t, null);
      if (f.error) return fail(f.error);
      const r = this.calendarOp('calendar.make', me, Object.assign({}, f.fields));
      if (!r.ok) return r;
      const e = this.calendar.get(r.event.id);
      e.jam = { theme: f.theme, voteEnd: f.voteEnd, entries: [], votes: {}, removed: [] };
      this.calendarSave(e);
      return okay({ jam: this.jamJson(e, me, t, true) });
    }
    const e = this.calendar.get(str(args, 'id'));
    if (!e || !e.jam) return fail('That game jam doesn\'t exist (any more).');
    const j = e.jam;
    this.jamFinish(e, t);
    const st = jamStage(e, t);
    const answer = () => okay({ jam: this.jamJson(e, me, t, true) });
    if (name === 'jam.get') return answer();
    if (!me || me.userId === 0) return fail('Sign up to join game jams.');
    if (name === 'jam.edit') {
      if (!staff) return fail('Only staff can change a game jam.');
      if (st === 'over') return fail('This jam is over; its results are final.');
      const f = this.jamFields(me, args, t, e);
      if (f.error) return fail(f.error);
      const moved = f.fields.start !== e.start || f.fields.end !== e.end;
      Object.assign(e, f.fields, { edited: t });
      Object.assign(j, { theme: f.theme, voteEnd: f.voteEnd });
      this.calendarSave(e);
      // (like calendar.edit: everyone going, entrants too, hears when it moves)
      if (moved) for (const id of e.going || []) if (id !== me.id) this.notify(this.users.get(id), 'calendar', '"' + e.title.slice(0, 60) + '" moved to a new time.', e.id);
      return answer();
    }
    if (name === 'jam.submit') {
      if (st === 'soon') return fail('This jam hasn\'t started yet.');
      if (st !== 'making') return fail('Entries for this jam are closed.');
      const a = this.assets.get(str(args, 'game'));
      if (!a || a.kind !== 'game' || a.creator !== me.id) return fail('Pick one of your own published games.');
      if (a.review) return fail('That game is waiting for (or didn\'t pass) a staff check.');
      if ((a.access || 'public') !== 'public') return fail('Make the game public first, so people can play it.');
      if ((a.updated || a.created || 0) < e.start) return fail('Your game has to be made (or updated) after the jam started.');
      const other = j.entries.find((x) => x.game === a.id && x.by !== me.id);
      if (other) return fail('That game is already in this jam.');
      const i = j.entries.findIndex((x) => x.by === me.id);
      if (i >= 0) j.entries[i] = { game: a.id, by: me.id, at: t };
      else {
        if (j.entries.length >= kMostEntries) return fail('This jam is full.');
        j.entries.push({ game: a.id, by: me.id, at: t });
        if (!(e.going || []).includes(me.id)) (e.going = e.going || []).push(me.id);
      }
      this.calendarSave(e);
      return answer();
    }
    if (name === 'jam.withdraw') {
      if (st !== 'making') return fail('You can only take your game out while the jam is on.');
      const i = j.entries.findIndex((x) => x.by === me.id);
      if (i < 0) return fail('You haven\'t entered this jam.');
      j.entries.splice(i, 1);
      this.calendarSave(e);
      return answer();
    }
    if (name === 'jam.vote') {
      if (st !== 'voting') return fail(st === 'over' ? 'Voting for this jam has ended.' : 'Voting starts when the making part ends.');
      const game = str(args, 'game');
      if (!game) { delete j.votes[me.id]; this.calendarSave(e); return answer(); }
      const x = j.entries.find((y) => y.game === game);
      if (!x) return fail('That game isn\'t in this jam.');
      if (x.by === me.id) return fail('You can\'t vote for your own game.');
      if (!staff && t - (me.created || t) < kVoteAge * 86400) return fail('New accounts can vote after ' + kVoteAge + ' days. Play the entries in the meantime!');
      if (!(me.played || []).includes(game)) return fail('Play the game first, then you can vote for it.');
      const owner = this.users.get(x.by);
      if (owner && this.blocks(me, owner)) return fail('You can\'t vote for this game.');
      const fine = staff || !!(me.farm && me.farm.ok);
      const dev = me.farm && Array.isArray(me.farm.dev) && me.farm.dev[0] ? me.farm.dev[0] : '';
      const counts = !me.banned && (typeof this.farmHold !== 'function' || this.farmHold(me) === '');
      const keepAt = j.votes[me.id] ? j.votes[me.id].at : t;   // (changing your vote keeps your place in the queue)
      j.votes[me.id] = { game, at: keepAt, dev, counts, always: fine };
      this.calendarSave(e);
      return answer();
    }
    if (name === 'jam.remove') {
      if (!staff) return fail('Only staff can take an entry out.');
      if (st === 'over') return fail('This jam is over; its results are final.');
      const game = str(args, 'game');
      const i = j.entries.findIndex((x) => x.game === game);
      if (i < 0) return fail('That game isn\'t in this jam.');
      const reason = clean(str(args, 'reason'), kReason) || 'It broke the jam\'s rules.';
      const [x] = j.entries.splice(i, 1);
      (j.removed = j.removed || []).push({ game, by: x.by, reason, at: t });
      for (const [id, v] of Object.entries(j.votes)) if (v.game === game) delete j.votes[id];
      this.calendarSave(e);
      this.staffDid(me, 'calendar', 'Took "' + gameCard(this, game).name + '" out of the jam "' + e.title + '": ' + reason, x.by);
      this.notify(this.users.get(x.by), 'jam', 'Staff took your game out of "' + e.title.slice(0, 60) + '": ' + reason, e.id);
      return answer();
    }
    return fail('Unknown request.');
  };
}
