// Group channels, like a Discord server: every group has its own chat pages (#general,
// #announcements, and any others its admins make). website/app/channels.js draws them, and
// src/server/ServerGroupChannels.cpp has the same rules.
//
// A channel: {id, name, kind, topic, category, see, talk, slow}
//   kind      'text' (anyone allowed can talk) or 'news' (only ranks that can Shout post: announcements)
//   category  the heading it sits under in the side list ('' = "Text channels")
//   see       the lowest rank level that can see it (1 = every member)
//   talk      the lowest rank level that can talk in it (text channels)
//   slow      slow mode: seconds between someone's messages (0 = off; admins skip it)
// A group with no channels saved yet has #general and #announcements.
//
// Who can do what:
//   - Members see the channels their rank reaches. Staff can look at every channel (to moderate).
//   - Ranks with "Manage channels" (or "manage") make, change, move and delete channels,
//     delete anyone's message, and mute people below them (they can't talk for a while).
//   - Everyone can edit or delete their own messages, and react with emoji.
//   - Banned accounts never get this far (server.js), messages go through the chat filter and
//     the AI check like every other chat, and you never see messages from people you blocked.
//
// Messages live in their own table (groupchat), so a busy channel never makes the group
// itself big. The newest kChannelKept stay in each channel. Read markers are kept per person
// (me.chanRead[group][channel] = the last message number they've seen), which gives the
// unread counts. When someone joins, everything already there counts as read.
//
// Requests (all with {id: group}):
//   groups.channels      {}                                   -> {channels, canManage, muted}
//   groups.channelRead   {channel, before?, after?}           -> {channel, messages, people, more, canTalk, why}
//   groups.channelSend   {channel, text, reply?}              -> {messages: [new one], people}
//   groups.channelEditMessage   {channel, message, text}      -> {message}
//   groups.channelDeleteMessage {channel, message}            -> {}
//   groups.channelReact  {channel, message, emoji}            -> {message}
//   groups.channelSave   {channel ('' = new), name, kind, topic, category, see, talk, slow} -> {channels, channel}
//   groups.channelRemove {channel}                            -> {channels}
//   groups.channelOrder  {order: [channel ids]}               -> {channels}
//   groups.channelMute   {user, minutes (0 = unmute)}         -> {until}
import { toggleReaction } from './server.js';

export const kMaxChannels = 30, kChannelKept = 1000, kChanText = 2000, kChanPage = 50, kChanName = 30, kChanTopic = 200,
  kChanCategory = 24, kMaxSlow = 600, kMaxMuteMinutes = 10080, kMentionMost = 10, kPingMost = 100;
export const CHANNEL_OPS = new Set(['groups.channels', 'groups.channelRead', 'groups.channelSend', 'groups.channelEditMessage',
  'groups.channelDeleteMessage', 'groups.channelReact', 'groups.channelSave', 'groups.channelRemove', 'groups.channelOrder', 'groups.channelMute']);
export const CHANNEL_COSTLY = {
  'groups.channelSend': [120, 360, 600], 'groups.channelEditMessage': [60, 180, 600], 'groups.channelReact': [240, 720, 600],
  'groups.channelSave': [30, 90, 3600], 'groups.channelMute': [30, 90, 3600],
};
export const CHANNEL_KINDS = ['text', 'news'];
export const defaultChannels = () => [
  { id: 'general', name: 'general', kind: 'text', topic: '', category: '', see: 1, talk: 1, slow: 0 },
  { id: 'announcements', name: 'announcements', kind: 'news', topic: '', category: '', see: 1, talk: 1, slow: 0 },
];

const okay = (extra) => Object.assign({ ok: true }, extra || {});
const fail = (error) => ({ ok: false, error });
const str = (args, k) => (typeof args[k] === 'string' ? args[k] : '');
const int = (args, k) => (typeof args[k] === 'number' && isFinite(args[k]) ? Math.trunc(args[k]) : 0);
const now = () => Math.floor(Date.now() / 1000);
const hex = (n) => Array.from(crypto.getRandomValues(new Uint8Array(n)), (b) => b.toString(16).padStart(2, '0')).join('');
const clamp = (v, lo, hi) => Math.max(lo, Math.min(hi, v));
const rows = (cursor) => (Array.isArray(cursor) ? cursor : [...cursor]);

// "Game Night!!" -> "game-night" (letters, numbers, - and _ only, like Discord).
export function channelName(s) {
  return String(s || '').toLowerCase().trim().replace(/\s+/g, '-').replace(/[^\p{L}\p{N}_-]/gu, '').replace(/-{2,}/g, '-')
    .replace(/^-+|-+$/g, '').slice(0, kChanName);
}
// "@ann hi @Bob" -> ['ann', 'bob']
export function mentionsIn(text) {
  const out = new Set();
  for (const m of String(text || '').matchAll(/(^|[^\w@])@([A-Za-z0-9_]{3,20})\b/g)) out.add(m[2].toLowerCase());
  return [...out];
}

export function installGroupChannels(Cls, say) {
  const P = Cls.prototype;

  P.channelsInit = function () {
    if (this.chanLast) return;
    this.chanLast = new Map();   // 'group/channel' -> its newest message number
    this.chanSlow = new Map();   // 'group/channel/account' -> when they last talked (slow mode)
    this.sql.exec('CREATE TABLE IF NOT EXISTS groupchat (grp TEXT NOT NULL, chan TEXT NOT NULL, seq INTEGER NOT NULL, data TEXT NOT NULL, PRIMARY KEY (grp, chan, seq))');
    // Each channel's newest message number, kept even when that message is deleted (so numbers are never reused).
    this.sql.exec('CREATE TABLE IF NOT EXISTS groupchatseq (grp TEXT NOT NULL, chan TEXT NOT NULL, last INTEGER NOT NULL, PRIMARY KEY (grp, chan))');
  };
  P.channelsOf = function (g) { return Array.isArray(g.channels) ? g.channels : defaultChannels(); };
  P.chanLastSeq = function (g, c) {
    this.channelsInit();
    const key = g.id + '/' + c.id;
    if (!this.chanLast.has(key)) {
      const r = rows(this.sql.exec('SELECT MAX(seq) AS seq FROM groupchat WHERE grp = ? AND chan = ?', g.id, c.id))[0];
      const k = rows(this.sql.exec('SELECT last FROM groupchatseq WHERE grp = ? AND chan = ?', g.id, c.id))[0];
      this.chanLast.set(key, Math.max(Number(r && r.seq) || 0, Number(k && k.last) || 0));
    }
    return this.chanLast.get(key);
  };
  const myLevel = (s, g, u) => { const r = s.rankIn(g, u.id); return r ? r.level : 0; };
  P.canManageChannels = function (g, u) { return this.groupCan(g, u, 'channels') || this.groupCan(g, u, 'manage'); };
  P.canSeeChannel = function (g, c, u) { const lv = myLevel(this, g, u); return lv > 0 ? lv >= (c.see || 1) : this.isStaff(u); };
  // Why someone can't talk in a channel ('' = they can).
  P.whyNoTalk = function (g, c, u, t = now()) {
    if (!g.members[u.id]) return 'Join the group to talk in its channels.';
    if (!this.canSeeChannel(g, c, u)) return 'That channel is gone.';
    const until = (g.muted || {})[u.id] || 0;
    if (until > t) return 'You\'re muted in this group for ' + Math.max(1, Math.ceil((until - t) / 60)) + ' more minute' + (until - t > 60 ? 's' : '') + '.';
    if (c.kind === 'news') return this.groupCan(g, u, 'shout') ? '' : 'Only ranks that can Shout post in announcement channels.';
    return myLevel(this, g, u) >= (c.talk || 1) ? '' : 'Your rank can only read this channel.';
  };
  // Unread = messages still there, newer than your read marker, written by someone else and not by
  // someone you blocked (a deleted message stops counting).
  const unreadOf = (s, g, c, u) => {
    const last = s.chanLastSeq(g, c), read = ((u.chanRead || {})[g.id] || {})[c.id] || 0;
    if (last <= read) return 0;
    // Walk back in batches (a channel keeps at most kChannelKept), so a run of blocked people's
    // messages can't hide older ones from the count.
    let n = 0, cursor = Number.MAX_SAFE_INTEGER;
    for (;;) {
      const got = rows(s.sql.exec('SELECT seq, data FROM groupchat WHERE grp = ? AND chan = ? AND seq > ? AND seq < ? ORDER BY seq DESC LIMIT 200', g.id, c.id, read, cursor));
      for (const r of got) {
        const by = JSON.parse(r.data).by;
        if (by === u.id) continue;
        const a = s.users.get(by);
        if (a && s.blocks(u, a)) continue;
        if (++n >= 99) return n;
      }
      if (got.length < 200) return n;
      cursor = got[got.length - 1].seq;
    }
  };
  P.channelJson = function (g, c, u) {
    return { id: c.id, name: c.name, kind: c.kind, topic: c.topic || '', category: c.category || '', see: c.see || 1, talk: c.talk || 1,
      slow: c.slow || 0, unread: u ? unreadOf(this, g, c, u) : 0 };
  };
  // The channels someone can see, for the side list.
  P.channelList = function (g, u) { return this.channelsOf(g).filter((c) => this.canSeeChannel(g, c, u)).map((c) => this.channelJson(g, c, u)); };
  // All unread messages in a group's channels (the "Channels" tab's number, and My groups).
  P.channelUnread = function (g, u) {
    if (!u || !g.members[u.id]) return 0;
    let n = 0;
    for (const c of this.channelsOf(g)) if (this.canSeeChannel(g, c, u)) n += unreadOf(this, g, c, u);
    return Math.min(99, n);
  };
  // Someone just joined: what's already there counts as read.
  P.channelsJoined = function (g, u) {
    if (!u) return;
    const read = {};
    for (const c of this.channelsOf(g)) read[c.id] = this.chanLastSeq(g, c);
    u.chanRead = Object.assign(u.chanRead || {}, { [g.id]: read });
    this.saveUser(u);
  };
  P.markChannelRead = function (g, c, u, seq) {
    if (!g.members[u.id]) return;
    u.chanRead = u.chanRead || {};
    const mine = u.chanRead[g.id] || (u.chanRead[g.id] = {});
    if ((mine[c.id] || 0) >= seq) return;
    mine[c.id] = seq;
    this.saveUser(u);
  };
  P.channelsDropGroup = function (gid) {
    this.channelsInit();
    this.sql.exec('DELETE FROM groupchat WHERE grp = ?', gid);
    this.sql.exec('DELETE FROM groupchatseq WHERE grp = ?', gid);
    for (const k of [...this.chanLast.keys()]) if (k.startsWith(gid + '/')) this.chanLast.delete(k);
  };
  const dropChannel = (s, g, cid) => {
    s.channelsInit();
    s.sql.exec('DELETE FROM groupchat WHERE grp = ? AND chan = ?', g.id, cid);
    s.chanLast.delete(g.id + '/' + cid);
  };
  const getMsg = (s, g, c, seq) => {
    const r = rows(s.sql.exec('SELECT data FROM groupchat WHERE grp = ? AND chan = ? AND seq = ?', g.id, c.id, seq))[0];
    return r ? JSON.parse(r.data) : null;
  };
  const putMsg = (s, g, c, m) => s.sql.exec('INSERT OR REPLACE INTO groupchat (grp, chan, seq, data) VALUES (?, ?, ?, ?)', g.id, c.id, m.seq, JSON.stringify(m));

  // Who wrote the messages: name, rank and avatar, once each.
  P.channelPeople = function (g, ids) {
    const out = {};
    for (const id of ids) {
      const u = this.users.get(id);
      if (!u) { out[id] = { name: '?', verified: false, role: '', level: 0, avatar: null, userId: 0 }; continue; }
      const r = this.rankIn(g, id);
      out[id] = { name: u.username || u.name, userId: u.userId, verified: this.isVerified(u), role: r ? r.name : '', level: r ? r.level : 0,
        avatar: u.avatar || null, staff: this.isOfficial(u) };
    }
    return out;
  };
  // A reply to someone you blocked keeps its link but not their words or name.
  const replyFor = (s, m, me) => {
    if (!m.reply) return null;
    const a = s.users.get(m.reply.by);
    return a && s.blocks(me, a) ? { id: m.reply.id, by: '', name: '', text: '', hidden: true } : m.reply;
  };
  const msgJson = (s, m, me) => ({ id: m.seq, by: m.by, text: m.text, at: m.at, edited: m.edited || 0, reply: replyFor(s, m, me), reacts: m.reacts || null, mine: m.by === me.id });

  P.channelOp = function (name, me, args, g) {
    const t = now();
    this.channelsInit();
    const member = !!g.members[me.id], staff = this.isStaff(me), manage = this.canManageChannels(g, me);
    if (!member && !staff) return fail('Join the group to see its channels.');
    if (name === 'groups.channels') {
      const until = (g.muted || {})[me.id] || 0;
      return okay({ channels: this.channelList(g, me), canManage: manage, muted: until > t ? until : 0, categories: [...new Set(this.channelsOf(g).map((c) => c.category || ''))] });
    }

    // Making and changing channels.
    if (name === 'groups.channelSave' || name === 'groups.channelRemove' || name === 'groups.channelOrder') {
      if (!manage && !staff) return fail('Your rank can\'t change this group\'s channels.');
      const list = this.channelsOf(g).map((c) => Object.assign({}, c));
      if (name === 'groups.channelOrder') {
        const order = Array.isArray(args.order) ? args.order.map(String) : [];
        const sorted = [...list].sort((a, b) => {
          const ia = order.indexOf(a.id), ib = order.indexOf(b.id);
          return (ia < 0 ? 1e9 : ia) - (ib < 0 ? 1e9 : ib) || list.indexOf(a) - list.indexOf(b);
        });
        g.channels = sorted;
        this.saveGroup(g);
        return okay({ channels: this.channelList(g, me) });
      }
      if (name === 'groups.channelRemove') {
        const i = list.findIndex((c) => c.id === str(args, 'channel'));
        if (i < 0) return fail('That channel is already gone.');
        if (list.length <= 1) return fail('A group needs at least one channel.');
        const [gone] = list.splice(i, 1);
        g.channels = list;
        dropChannel(this, g, gone.id);
        this.saveGroup(g);
        return okay({ channels: this.channelList(g, me) });
      }
      const id = str(args, 'channel');
      let c = id ? list.find((x) => x.id === id) : null;
      if (id && !c) return fail('That channel is gone.');
      const title = channelName(say(str(args, 'name'), 60));
      if (!title) return fail('Give the channel a name (letters and numbers).');
      if (list.some((x) => x !== c && x.name === title)) return fail('There\'s already a channel called #' + title + '.');
      if (!c) {
        if (list.length >= kMaxChannels) return fail('A group can have up to ' + kMaxChannels + ' channels.');
        c = { id: 'c-' + hex(4) };
        list.push(c);
      }
      const kind = CHANNEL_KINDS.includes(str(args, 'kind')) ? str(args, 'kind') : (c.kind || 'text');
      // Nobody can lock a channel above their own rank (the owner can pick anything).
      const top = this.rankIn(g, me.id) ? this.rankIn(g, me.id).level : 255;
      const lvl = (k, fallback) => ('see' in args || 'talk' in args) && k in args ? clamp(int(args, k), 1, 255) : fallback;
      const see = lvl('see', c.see || 1), talk = lvl('talk', c.talk || 1);
      if (!staff && (see > top || talk > top)) return fail('You can\'t lock a channel above your own rank.');
      Object.assign(c, { name: title, kind, topic: 'topic' in args ? say(str(args, 'topic'), kChanTopic) : (c.topic || ''),
        category: 'category' in args ? say(str(args, 'category'), kChanCategory) : (c.category || ''), see, talk: Math.max(talk, see),
        slow: 'slow' in args ? clamp(int(args, 'slow'), 0, kMaxSlow) : (c.slow || 0) });
      g.channels = list;
      this.saveGroup(g);
      return okay({ channels: this.channelList(g, me), channel: this.channelJson(g, c, me) });
    }
    if (name === 'groups.channelMute') {
      if (!manage && !staff) return fail('Your rank can\'t mute people.');
      const who = this.users.get(str(args, 'user')) || this.findUserId?.(int(args, 'user'));
      if (!who || !g.members[who.id]) return fail('They\'re not in this group.');
      if (who.id === me.id) return fail('You can\'t mute yourself.');
      if (!staff && myLevel(this, g, who) >= myLevel(this, g, me)) return fail('You can only mute people below your rank.');
      const minutes = clamp(int(args, 'minutes'), 0, kMaxMuteMinutes);
      g.muted = Object.fromEntries(Object.entries(g.muted || {}).filter(([, until]) => until > t));
      if (minutes) g.muted[who.id] = t + minutes * 60; else delete g.muted[who.id];
      this.saveGroup(g);
      if (minutes) this.notify(who, 'group', 'You were muted in ' + g.name + '\'s channels for ' + (minutes >= 60 ? Math.round(minutes / 60) + ' hour' + (minutes >= 120 ? 's' : '') : minutes + ' minutes') + '.', g.id);
      return okay({ until: minutes ? g.muted[who.id] : 0 });
    }

    const c = this.channelsOf(g).find((x) => x.id === str(args, 'channel'));
    if (!c || !this.canSeeChannel(g, c, me)) return fail('That channel is gone.');

    if (name === 'groups.channelRead') {
      const before = int(args, 'before'), after = int(args, 'after');
      // Messages from people you blocked are skipped before paging, so a page full of them never
      // stalls "load older" (the cursor walks past them).
      const visible = (m) => { const u = this.users.get(m.by); return !u || !this.blocks(me, u); };
      const up = after > 0;
      let cursor = up ? after : (before > 0 ? before : Number.MAX_SAFE_INTEGER);
      let msgs = [];
      for (let batch = 0; batch < 20 && msgs.length <= kChanPage; batch++) {
        const got = rows(up
          ? this.sql.exec('SELECT data FROM groupchat WHERE grp = ? AND chan = ? AND seq > ? ORDER BY seq LIMIT 100', g.id, c.id, cursor)
          : this.sql.exec('SELECT data FROM groupchat WHERE grp = ? AND chan = ? AND seq < ? ORDER BY seq DESC LIMIT 100', g.id, c.id, cursor)).map((r) => JSON.parse(r.data));
        for (const m of got) if (visible(m)) msgs.push(m);
        if (got.length < 100) break;
        cursor = got[got.length - 1].seq;
      }
      const more = msgs.length > kChanPage;
      msgs = msgs.slice(0, kChanPage);
      if (!up) msgs.reverse();
      const last = this.chanLastSeq(g, c);
      if (!before) this.markChannelRead(g, c, me, after > 0 && more ? (msgs.length ? msgs[msgs.length - 1].seq : after) : last);
      const why = this.whyNoTalk(g, c, me, t);
      return okay({ channel: this.channelJson(g, c, me), messages: msgs.map((m) => msgJson(this, m, me)), people: this.channelPeople(g, [...new Set(msgs.map((m) => m.by))]),
        more, last, canTalk: !why, why, canManage: manage, mod: manage || staff });
    }
    if (name === 'groups.channelSend') {
      const why = this.whyNoTalk(g, c, me, t);
      if (why) return fail(why);
      const text = say(str(args, 'text'), kChanText, true);
      if (!text) return fail('Write a message first.');
      const slowKey = g.id + '/' + c.id + '/' + me.id;
      if (c.slow && !manage && t - (this.chanSlow.get(slowKey) || 0) < c.slow)
        return fail('Slow mode is on: wait ' + (c.slow - (t - this.chanSlow.get(slowKey))) + ' more seconds.');
      this.chanSlow.set(slowKey, t);
      if (this.chanSlow.size > 20000) this.chanSlow.clear();
      const seq = this.chanLastSeq(g, c) + 1;
      const m = { seq, by: me.id, text, at: t };
      const replyTo = int(args, 'reply');
      if (replyTo > 0) {
        const r = getMsg(this, g, c, replyTo);
        const ru = r && this.users.get(r.by);
        if (r) m.reply = { id: r.seq, by: r.by, name: ru ? (ru.username || ru.name) : '?', text: r.text.replace(/\[media:[^\]]*\]/gi, '[GIF]').slice(0, 120) };
      }
      putMsg(this, g, c, m);
      this.chanLast.set(g.id + '/' + c.id, seq);
      this.sql.exec('INSERT INTO groupchatseq (grp, chan, last) VALUES (?, ?, ?) ON CONFLICT (grp, chan) DO UPDATE SET last = excluded.last', g.id, c.id, seq);
      if (seq % 50 === 0) this.sql.exec('DELETE FROM groupchat WHERE grp = ? AND chan = ? AND seq <= ?', g.id, c.id, seq - kChannelKept);
      this.markChannelRead(g, c, me, seq);
      // @mentions ring the people named (if they can see the channel), and open pages hear about it.
      let rung = 0;
      for (const nm of mentionsIn(text)) {
        if (rung >= kMentionMost) break;
        const u = this.findPerson ? this.findPerson(nm) : null;
        if (!u || u.id === me.id || !g.members[u.id] || !this.canSeeChannel(g, c, u) || this.blocks(u, me)) continue;
        this.notify(u, 'group', (me.username || me.name) + ' mentioned you in #' + c.name + ' (' + g.name + ')', g.id);
        rung++;
      }
      let pinged = 0;
      for (const id of Object.keys(g.members)) {
        if (pinged >= kPingMost) break;
        if (id === me.id) continue;
        const u = this.users.get(id);
        if (u && this.canSeeChannel(g, c, u)) { this.livePing(u, 'channels'); pinged++; }
      }
      return okay({ messages: [msgJson(this, m, me)], people: this.channelPeople(g, [me.id]), last: seq });
    }
    const seq = int(args, 'message');
    const m = seq > 0 ? getMsg(this, g, c, seq) : null;
    if (!m) return fail('That message is gone.');
    if (name === 'groups.channelEditMessage') {
      if (m.by !== me.id) return fail('You can only edit your own messages.');
      const why = this.whyNoTalk(g, c, me, t);
      if (why) return fail(why);
      const text = say(str(args, 'text'), kChanText, true);
      if (!text) return fail('Write a message first (or delete it).');
      m.text = text; m.edited = t;
      putMsg(this, g, c, m);
      return okay({ message: msgJson(this, m, me) });
    }
    if (name === 'groups.channelDeleteMessage') {
      if (m.by !== me.id && !manage && !staff) return fail('You can only delete your own messages.');
      if (m.by !== me.id && staff && !manage) this.staffDid(me, 'group', 'Deleted a message in #' + c.name + ' (' + g.name + '): "' + m.text.slice(0, 80) + '"', m.by);
      this.sql.exec('DELETE FROM groupchat WHERE grp = ? AND chan = ? AND seq = ?', g.id, c.id, seq);
      return okay();
    }
    if (name === 'groups.channelReact') {
      if (!member) return fail('Join the group to react.');
      const until = (g.muted || {})[me.id] || 0;
      if (until > t) return fail('You\'re muted in this group.');
      const bad = toggleReaction(m, str(args, 'emoji'), me.id, this.ownsCosmetic(me, str(args, 'emoji')));
      if (bad) return fail(bad);
      putMsg(this, g, c, m);
      return okay({ message: msgJson(this, m, me) });
    }
    return fail('Unknown request.');
  };
}
