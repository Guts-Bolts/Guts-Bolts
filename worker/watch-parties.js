// Watch parties: watch a video (or a live stream) together with friends, in sync, with a little
// chat on the side. src/server/ServerWatchParties.cpp has the same rules.
//
// How the sync works (no extra servers, so it stays free):
//   - The host's player sends watch.sync {playing, pos} when they press play or pause, or jump.
//     The server keeps it with the time it heard it (in milliseconds).
//   - Everyone's page asks watch.get every few seconds. From {playing, pos, at, now} a page works
//     out where the video should be right now (pos + time since `at`, when it's playing) and jumps
//     there when it's more than a second or so off. Live streams are live already, so a party for a
//     stream is everyone in the same place with the same chat.
//   - The host can let everyone control the video ("anyone": true).
//
// Who can come: the host's friends, and anyone the host invited (watch.invite sends a bell note).
// Blocked people can't join. A party holds up to kMost people and ends after kIdle with nothing
// happening, or when the host ends it.
//
// Requests (signed-up accounts):
//   watch.make   {kind: "video"|"stream", what}   -> {party}
//   watch.get    {id, after}     -> {party, chat: [{n, by, text, at}], now}   (members, and people who can join)
//   watch.join   {id}            -> {party}
//   watch.leave  {id}            -> {}
//   watch.sync   {id, playing, pos}  -> {party}   host (or anyone, if the host allows it)
//   watch.say    {id, text}      -> {party}
//   watch.invite {id, who: [user numbers]}  -> {party, invited}
//   watch.set    {id, anyone}    -> {party}   host
//   watch.end    {id}            -> {}        host or staff
//   watch.mine   {}              -> {parties}  yours, ones you're invited to, and your friends' open ones
import { clean } from './banlists.js';

export const kMost = 30, kIdle = 6 * 3600, kChatKept = 100, kSay = 300, kHere = 20, kInvitesAtOnce = 20, kOpenPerHost = 3;
export const WATCH_COSTLY = { 'watch.make': [10, 30, 3600], 'watch.say': [40, 120, 60], 'watch.invite': [10, 30, 3600] };

const okay = (extra) => Object.assign({ ok: true }, extra || {});
const fail = (error) => ({ ok: false, error });
const str = (args, k) => (typeof args[k] === 'string' ? args[k] : typeof args[k] === 'number' ? String(args[k]) : '');
const now = () => Math.floor(Date.now() / 1000);
const hex = (n) => Array.from(crypto.getRandomValues(new Uint8Array(n)), (b) => b.toString(16).padStart(2, '0')).join('');

// Where the video should be at time `ms` (milliseconds).
export function partyPosition(state, ms) {
  if (!state.playing) return state.pos;
  return state.pos + Math.max(0, ms - state.at) / 1000;
}

export function installWatchParties(Cls) {
  const P = Cls.prototype;

  P.watchInit = function () {
    if (this.parties) return;
    this.sql.exec('CREATE TABLE IF NOT EXISTS watchparties (id TEXT PRIMARY KEY, data TEXT NOT NULL)');
    this.parties = new Map();
    for (const r of this.sql.exec('SELECT id, data FROM watchparties')) this.parties.set(r.id, JSON.parse(r.data));
    this.partySeen = new Map();   // party id -> Map(account -> last watch.get): only in memory
  };
  P.watchSave = function (p) { this.sql.exec('INSERT OR REPLACE INTO watchparties (id, data) VALUES (?, ?)', p.id, JSON.stringify(p)); };
  P.watchDrop = function (p) { this.parties.delete(p.id); this.partySeen.delete(p.id); this.sql.exec('DELETE FROM watchparties WHERE id = ?', p.id); };
  // Parties nobody touched for kIdle go away.
  P.watchTidy = function (t) { for (const p of [...this.parties.values()]) if (t - p.last > kIdle) this.watchDrop(p); };

  const person = (s, id) => {
    const u = s.users.get(id);
    return u ? { id: u.id, name: u.username || u.name, userId: u.userId, avatar: u.avatar || null } : { id, name: '?', userId: 0, avatar: null };
  };
  // What's being watched: {title, by, src, poster, live, gone}.
  P.watchWhat = function (p, me) {
    if (p.kind === 'video') {
      this.videoInit();
      const v = this.videos.get(p.what);
      if (!v || !this.videoCanSee(v, me)) return { title: p.title, gone: true };
      const links = v.state === 'ready' ? this.videoLinks(v) : { src: '', poster: '' };
      return { title: v.title, by: person(this, v.by).name, src: links.src, poster: links.poster, live: false, secs: v.secs || 0, gone: false };
    }
    this.streamInit();
    const s = this.streams.get(p.what);
    if (!s) return { title: p.title, gone: true };
    return { title: s.title, by: person(this, s.by).name, live: s.state === 'live', gone: s.state !== 'live' };
  };
  P.watchCanCome = function (p, me) {
    if (!me || me.userId === 0 || me.banned) return false;
    if (p.members.includes(me.id) || p.host === me.id) return true;
    const host = this.users.get(p.host);
    if (!host || this.blocks(me, host)) return false;
    return p.invited.includes(me.id) || host.friends.includes(me.id);
  };
  P.watchJson = function (p, me) {
    const seen = this.partySeen.get(p.id) || new Map(), t = now();
    const ms = Date.now();
    return { id: p.id, kind: p.kind, what: p.what, host: person(this, p.host), at: p.at, anyone: !!p.anyone,
      mine: !!me && p.host === me.id, member: !!me && p.members.includes(me.id),
      canControl: !!me && (p.host === me.id || (!!p.anyone && p.members.includes(me.id))),
      state: { playing: p.state.playing, pos: p.state.pos, at: p.state.at, now: ms, should: partyPosition(p.state, ms) },
      people: p.members.map((id) => Object.assign(person(this, id), { here: t - (seen.get(id) || 0) < kHere })),
      watching: this.watchWhat(p, me) };
  };

  P.watchOp = function (name, me, args) {
    this.watchInit();
    const t = now();
    this.watchTidy(t);
    if (!me || me.userId === 0) return fail('Sign up to watch with friends.');
    if (name === 'watch.mine') {
      const list = [...this.parties.values()].filter((p) => p.host === me.id || p.members.includes(me.id) || p.invited.includes(me.id) ||
        (me.friends.includes(p.host) && this.watchCanCome(p, me)));
      return okay({ parties: list.sort((a, b) => b.last - a.last).slice(0, 20).map((p) => this.watchJson(p, me)) });
    }
    if (name === 'watch.make') {
      if (me.banned) return fail('Banned accounts can\'t start watch parties.');
      const kind = str(args, 'kind') === 'stream' ? 'stream' : 'video', what = str(args, 'what');
      let title = '';
      if (kind === 'video') {
        this.videoInit();
        const v = this.videos.get(what);
        if (!v || !this.videoCanSee(v, me) || v.state !== 'ready') return fail('That video can\'t be watched right now.');
        title = v.title;
      } else {
        this.streamInit();
        const s = this.streams.get(what);
        if (!s || s.state !== 'live') return fail('That stream isn\'t live right now.');
        title = s.title;
      }
      const mine = [...this.parties.values()].filter((p) => p.host === me.id);
      if (mine.length >= kOpenPerHost) this.watchDrop(mine.sort((a, b) => a.last - b.last)[0]);   // (the oldest one makes room)
      const p = { id: 'w' + hex(6), kind, what, title, host: me.id, members: [me.id], invited: [], anyone: false,
        state: { playing: false, pos: 0, at: Date.now() }, chat: [], n: 0, at: t, last: t };
      this.parties.set(p.id, p);
      this.watchSave(p);
      return okay({ party: this.watchJson(p, me) });
    }
    const p = this.parties.get(str(args, 'id'));
    if (!p) return fail('That watch party has ended.');
    const host = p.host === me.id;
    const answer = (extra) => okay(Object.assign({ party: this.watchJson(p, me) }, extra || {}));
    if (name === 'watch.get') {
      if (!this.watchCanCome(p, me)) return fail('This watch party is for the host\'s friends and people they invited.');
      if (p.members.includes(me.id)) {
        if (!this.partySeen.has(p.id)) this.partySeen.set(p.id, new Map());
        this.partySeen.get(p.id).set(me.id, t);
      }
      const after = Number(args.after) || 0;
      const blocked = (id) => { const u = this.users.get(id); return !!u && this.blocks(me, u); };
      const chat = p.chat.filter((c) => c.n > after && !blocked(c.by)).map((c) => ({ n: c.n, by: person(this, c.by), text: c.text, at: c.at }));
      return answer({ chat });
    }
    if (name === 'watch.join') {
      if (!this.watchCanCome(p, me)) return fail('This watch party is for the host\'s friends and people they invited.');
      if (!p.members.includes(me.id)) {
        if (p.members.length >= kMost) return fail('This watch party is full.');
        p.members.push(me.id);
        p.invited = p.invited.filter((id) => id !== me.id);
        p.last = t;
        this.watchSave(p);
      }
      return answer();
    }
    if (name === 'watch.leave') {
      if (host) { this.watchDrop(p); return okay(); }
      p.members = p.members.filter((id) => id !== me.id);
      this.watchSave(p);
      return okay();
    }
    if (name === 'watch.end') {
      if (!host && !this.isStaff(me)) return fail('Only the host can end the party.');
      this.watchDrop(p);
      return okay();
    }
    if (!p.members.includes(me.id)) return fail('Join the party first.');
    if (name === 'watch.sync') {
      if (!host && !p.anyone) return fail('Only the host controls the video in this party.');
      const pos = Number(args.pos);
      if (!isFinite(pos) || pos < 0 || pos > 24 * 3600) return fail('That isn\'t a place in the video.');
      p.state = { playing: args.playing === true, pos, at: Date.now() };
      p.last = t;
      this.watchSave(p);
      return answer();
    }
    if (name === 'watch.say') {
      if (me.banned) return fail('Banned accounts can\'t chat.');
      const text = clean(str(args, 'text'), kSay);
      if (!text) return fail('Write something first.');
      p.n++;
      p.chat.push({ n: p.n, by: me.id, text, at: t });
      if (p.chat.length > kChatKept) p.chat.splice(0, p.chat.length - kChatKept);
      p.last = t;
      this.watchSave(p);
      return answer();
    }
    if (!host) return fail('Only the host can do that.');
    if (name === 'watch.set') {
      p.anyone = args.anyone === true;
      this.watchSave(p);
      return answer();
    }
    if (name === 'watch.invite') {
      const who = Array.isArray(args.who) ? args.who.slice(0, kInvitesAtOnce) : [];
      const invited = [];
      for (const n of who) {
        const u = this.findUserId(Number(n));
        if (!u || u.id === me.id || u.banned || this.blocks(me, u) || !me.friends.includes(u.id)) continue;
        if (p.members.includes(u.id) || p.invited.includes(u.id)) continue;
        p.invited.push(u.id);
        invited.push(u.userId);
        this.notify(u, 'watchparty', (me.username || me.name) + ' invited you to watch "' + String(p.title).slice(0, 60) + '" together.', p.id);
      }
      if (!invited.length) return fail('Pick friends who aren\'t in the party yet.');
      p.last = t;
      this.watchSave(p);
      return answer({ invited });
    }
    return fail('Unknown request.');
  };
}
