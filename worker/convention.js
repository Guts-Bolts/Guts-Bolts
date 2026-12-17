// G&B Convention: a virtual event with booths for games, creator talks and community hangouts.
// Staff put a convention on the calendar (calendar.js, kind "con"); its own bits live on the event
// (event.con). src/server/ServerConvention.cpp has the same rules.
//
//   Booths    creators ask for a booth for one of their public games, with a short pitch (and a
//             video of theirs, if they like). Staff say yes or no; only accepted booths show.
//             You can ask until the convention ends; one booth per account.
//   Talks     staff add the schedule: a title, who's speaking, when, and where to watch (a link
//             somewhere on G&B, like a Live stream "#/live/<id>").
//   Hangouts  staff add places to hang out: a group's channels, a game server, the forum...
//   Passport  while the convention is on, visiting a booth gets you its stamp. Collect kPassport
//             stamps for kPassportXp XP (once per convention). Booths see how many people came by.
//
// Requests:
//   con.list    {when}     -> {cons}     when: "active" (not over, soonest first) or "past"
//   con.get     {id}       -> {con}      accepted booths, talks, hangouts, your booth and stamps
//   con.make    {title, text, start, end}             -> {con}   staff
//   con.apply   {id, game, pitch, video}              -> {con}   ask for (or change) your booth
//   con.leave   {id}                                  -> {con}   take your booth out
//   con.review  {id, booth, ok, note}                 -> {con}   staff
//   con.talk    {id, title, speaker, start, minutes, link}  -> {con}   staff
//   con.hangout {id, title, link}                     -> {con}   staff
//   con.drop    {id, what: "talk"|"hangout", item}    -> {con}   staff
//   con.stamp   {id, booth}                           -> {con, got}
//   con.edit    {id, title, text, start, end}         -> {con}   staff (calendar.edit won't change a convention)
// Deleting a convention is calendar.delete (staff).
import { clean } from './banlists.js';
import { calendarLink } from './calendar.js';

export const kPitch = 300, kTalkTitle = 100, kSpeaker = 60, kMostBooths = 300, kMostTalks = 60, kMostHangouts = 30, kPassport = 5, kPassportXp = 50, kNote = 200;
export const CON_LOOK_ONLY = ['con.list', 'con.get'];
export const CON_COSTLY = { 'con.apply': [10, 30, 3600], 'con.stamp': [120, 360, 600] };

const okay = (extra) => Object.assign({ ok: true }, extra || {});
const fail = (error) => ({ ok: false, error });
const str = (args, k) => (typeof args[k] === 'string' ? args[k] : typeof args[k] === 'number' ? String(args[k]) : '');
const int = (args, k) => (typeof args[k] === 'number' && isFinite(args[k]) ? Math.trunc(args[k]) : 0);
const now = () => Math.floor(Date.now() / 1000);
const hex = (n) => Array.from(crypto.getRandomValues(new Uint8Array(n)), (b) => b.toString(16).padStart(2, '0')).join('');

export const conStage = (e, t) => (t < e.start ? 'soon' : t < e.end ? 'on' : 'over');

export function installConvention(Cls) {
  const P = Cls.prototype;

  // The calendar shows a convention as one, and won't change it itself.
  const calendarJson = P.calendarJson;
  P.calendarJson = function (e, me, t, full = false) {
    const out = calendarJson.call(this, e, me, t, full);
    if (e.con) out.con = true;
    return out;
  };
  const calendarOp = P.calendarOp;
  P.calendarOp = function (name, me, args) {
    if (name === 'calendar.edit') {
      this.calendarInit();
      const e = this.calendar.get(str(args || {}, 'id'));
      if (e && e.con && !this.conEditing) return fail('Change a convention on its own page.');
    }
    if (name === 'calendar.make' && str(args || {}, 'kind') === 'con' && !this.conMaking) return fail('Conventions are put on by staff, on the Convention page.');
    return calendarOp.call(this, name, me, args);
  };

  const gameCard = (s, id) => {
    const a = s.assets.get(id);
    if (!a) return { id, name: '(gone)', creatorName: '?', thumb: 0, icon: 0 };
    const c = s.users.get(a.creator);
    return { id: a.id, name: a.name, creator: a.creator, creatorName: c ? c.username || c.name : '?', thumb: a.thumb || 0, icon: a.icon || 0 };
  };

  P.conJson = function (e, me, t, full = false) {
    const c = e.con, staff = !!me && me.userId !== 0 && this.isStaff(me);
    const ok = c.booths.filter((b) => b.state === 'ok');
    const out = { id: e.id, title: e.title, start: e.start, end: e.end, stage: conStage(e, t), booths: ok.length, talks: c.talks.length, at: e.at };
    if (!full) return out;
    const signed = !!me && me.userId !== 0;
    const stamps = signed ? (c.stamps[me.id] || []) : [];
    const booth = (b) => Object.assign(gameCard(this, b.game), { booth: b.id, pitch: b.pitch, video: b.video || '', visits: b.visits || 0,
      stamped: stamps.includes(b.id), state: b.state, note: b.note || '' });
    const mine = signed ? c.booths.find((b) => b.by === me.id) : null;
    Object.assign(out, { text: e.text, canEdit: staff, going: (e.going || []).length, amGoing: signed && (e.going || []).includes(me.id),
      list: ok.map(booth), mine: mine ? booth(mine) : null,
      pending: staff ? c.booths.filter((b) => b.state === 'pending').map(booth) : undefined,
      talks: [...c.talks].sort((a, b) => a.start - b.start), hangouts: c.hangouts,
      stamps: stamps.length, passport: kPassport, passportDone: signed && (c.passport || []).includes(me.id) });
    return out;
  };

  P.conOp = function (name, me, args) {
    this.calendarInit();
    const t = now();
    const all = () => [...this.calendar.values()].filter((e) => e.con);
    if (name === 'con.list') {
      const past = str(args, 'when') === 'past';
      const list = past ? all().filter((e) => t >= e.end).sort((x, y) => y.end - x.end) : all().filter((e) => t < e.end).sort((x, y) => x.start - y.start);
      return okay({ cons: list.slice(0, 50).map((e) => this.conJson(e, me, t)) });
    }
    const staff = !!me && me.userId !== 0 && this.isStaff(me);
    if (name === 'con.make') {
      if (!staff) return fail('Only staff can put on a convention.');
      this.conMaking = true;
      let r;
      try {
        r = this.calendarOp('calendar.make', me, { title: str(args, 'title'), text: str(args, 'text'), kind: 'con', start: int(args, 'start'), end: int(args, 'end'), link: '', group: '' });
      } finally { this.conMaking = false; }
      if (!r.ok) return r;
      const e = this.calendar.get(r.event.id);
      e.con = { booths: [], talks: [], hangouts: [], stamps: {}, passport: [] };
      this.calendarSave(e);
      return okay({ con: this.conJson(e, me, t, true) });
    }
    const e = this.calendar.get(str(args, 'id'));
    if (!e || !e.con) return fail('That convention doesn\'t exist (any more).');
    const c = e.con, st = conStage(e, t);
    const answer = (extra) => okay(Object.assign({ con: this.conJson(e, me, t, true) }, extra || {}));
    if (name === 'con.get') return answer();
    if (!me || me.userId === 0) return fail('Sign up to take part in the convention.');
    if (name === 'con.apply') {
      if (me.banned) return fail('Banned accounts can\'t have a booth.');
      if (st === 'over') return fail('This convention is over.');
      const a = this.assets.get(str(args, 'game'));
      if (!a || a.kind !== 'game' || a.creator !== me.id) return fail('Pick one of your own published games.');
      if (a.review || (a.access || 'public') !== 'public') return fail('The game has to be public, so visitors can play it.');
      const pitch = clean(str(args, 'pitch'), kPitch, true);
      if (!pitch) return fail('Write a short pitch: what\'s your game about?');
      let video = str(args, 'video');
      if (video) {
        this.videoInit();
        const v = this.videos.get(video);
        if (!v || v.by !== me.id || !this.videoPublic(v)) return fail('The video has to be one of your own public videos.');
      }
      const taken = c.booths.find((b) => b.game === a.id && b.by !== me.id);
      if (taken) return fail('That game already has a booth.');
      const old = c.booths.find((b) => b.by === me.id);
      if (old) Object.assign(old, { game: a.id, pitch, video, state: staff ? 'ok' : 'pending', note: '', at: t });
      else {
        if (c.booths.length >= kMostBooths) return fail('All the booths are taken.');
        c.booths.push({ id: 'b' + hex(4), by: me.id, game: a.id, pitch, video, state: staff ? 'ok' : 'pending', note: '', at: t, visits: 0 });
      }
      this.calendarSave(e);
      return answer();
    }
    if (name === 'con.leave') {
      const i = c.booths.findIndex((b) => b.by === me.id);
      if (i < 0) return fail('You don\'t have a booth here.');
      c.booths.splice(i, 1);
      this.calendarSave(e);
      return answer();
    }
    if (name === 'con.stamp') {
      if (st !== 'on') return fail(st === 'soon' ? 'The convention hasn\'t started yet.' : 'The convention is over.');
      const b = c.booths.find((x) => x.id === str(args, 'booth') && x.state === 'ok');
      if (!b) return fail('That booth isn\'t here.');
      const mine = c.stamps[me.id] || (c.stamps[me.id] = []);
      let got = 0;
      if (!mine.includes(b.id) && b.by !== me.id) {
        mine.push(b.id);
        b.visits = (b.visits || 0) + 1;
        if (mine.length >= kPassport && !c.passport.includes(me.id) && !me.banned) {
          c.passport.push(me.id);
          got = this.giveXp(me, kPassportXp, 'convention');
        }
        this.calendarSave(e);
      }
      return answer({ got });
    }
    if (!staff) return fail('Only staff can do that.');
    if (name === 'con.edit') {
      this.conEditing = true;
      let r;
      try { r = this.calendarOp('calendar.edit', me, { id: e.id, title: str(args, 'title'), text: str(args, 'text'), kind: 'con', start: int(args, 'start'), end: int(args, 'end'), link: '', group: '' }); }
      finally { this.conEditing = false; }
      if (!r.ok) return r;
      return answer();
    }
    if (name === 'con.review') {
      const b = c.booths.find((x) => x.id === str(args, 'booth'));
      if (!b) return fail('That booth isn\'t here.');
      b.state = args.ok === true ? 'ok' : 'no';
      b.note = clean(str(args, 'note'), kNote);
      this.calendarSave(e);
      this.notify(this.users.get(b.by), 'convention', b.state === 'ok' ? 'Your booth at "' + e.title.slice(0, 60) + '" is in!'
        : 'Your booth at "' + e.title.slice(0, 60) + '" wasn\'t accepted' + (b.note ? ': ' + b.note : '.'), e.id);
      return answer();
    }
    if (name === 'con.talk') {
      if (c.talks.length >= kMostTalks) return fail('That\'s a full schedule.');
      const title = clean(str(args, 'title'), kTalkTitle), speaker = clean(str(args, 'speaker'), kSpeaker);
      if (!title || !speaker) return fail('A talk needs a title and a speaker.');
      const start = int(args, 'start'), minutes = Math.max(5, Math.min(240, int(args, 'minutes') || 30));
      if (start < e.start || start >= e.end) return fail('The talk has to be during the convention.');
      const link = calendarLink(str(args, 'link'));
      if (link === null) return fail('Links can only go somewhere on Guts&Bolts (like #/live/...).');
      c.talks.push({ id: 'k' + hex(4), title, speaker, start, minutes, link });
      this.calendarSave(e);
      return answer();
    }
    if (name === 'con.hangout') {
      if (c.hangouts.length >= kMostHangouts) return fail('That\'s plenty of hangouts.');
      const title = clean(str(args, 'title'), kTalkTitle);
      const link = calendarLink(str(args, 'link'));
      if (!title || !link) return fail('A hangout needs a name and a link somewhere on Guts&Bolts.');
      c.hangouts.push({ id: 'h' + hex(4), title, link });
      this.calendarSave(e);
      return answer();
    }
    if (name === 'con.drop') {
      const list = str(args, 'what') === 'talk' ? c.talks : c.hangouts;
      const i = list.findIndex((x) => x.id === str(args, 'item'));
      if (i < 0) return fail('That isn\'t on the list.');
      list.splice(i, 1);
      this.calendarSave(e);
      return answer();
    }
    return fail('Unknown request.');
  };
}
