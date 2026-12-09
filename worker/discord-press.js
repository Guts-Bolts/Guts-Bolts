// Discord -> Press: what staff post in chosen Discord channels (a dev log, announcements)
// shows up on the Guts&Bolts Press page by itself (worker/press.js).
//
// How it works (all free):
//   - A Discord bot that belongs to Guts&Bolts sits in the server and can read those channels.
//   - Every 5 minutes the Worker's timer (wrangler.jsonc "triggers") asks Discord for new
//     messages in each channel (one small request per channel), and turns each new message
//     into a published Press post, written by the official Guts&Bolts account.
//   - The first line of the message is the post's title, the rest is its text. A message
//     that's one line only becomes a post whose title and text are the same line.
//   - The very first check of a channel only remembers where it is: old messages are never
//     copied over, only ones posted after the bot was set up.
//   - Each message is copied once (the newest message seen is kept per channel).
//
// Settings (Cloudflare dashboard > Workers > the site > Settings > Variables and Secrets):
//   DISCORD_BOT_TOKEN       (secret) the bot's token
//   DISCORD_PRESS_CHANNELS  which channels, and which kind of Press post each makes:
//                           "<channel id>=devlog,<channel id>=news"   (kinds: news, devlog, spotlight)
//   DISCORD_PRESS_AUTHORS   optional: Discord user IDs whose messages count, split by commas.
//                           Without it, any person who can post in those channels counts
//                           (bots never do, unless listed here).
// It's off until both of the first two are set.
//
// Cloudflare only: when the server runs on a computer (GB_SERVER) the Worker has no timer
// store for it, so src/server has no copy of this (like voice calls, chat-panel gateway).

import { PRESS_KINDS, kTitle } from './press.js';

export const kDiscordApi = 'https://discord.com/api/v10';
export const kDiscordCron = '*/5 * * * *';   // (wrangler.jsonc triggers)
export const kMostPerCheck = 50;            // messages read per channel per check (Discord's most)
export const kShortest = 3;                 // messages with fewer letters than this are skipped

// "123=devlog, 456=news" -> [{ id: '123', kind: 'devlog' }, { id: '456', kind: 'news' }]
export function parseChannels(text) {
  const out = [];
  for (const part of String(text || '').split(/[\s,;]+/)) {
    const m = /^(\d{5,25})(?:[=:](\w+))?$/.exec(part.trim());
    if (!m || out.some((c) => c.id === m[1])) continue;
    out.push({ id: m[1], kind: Object.hasOwn(PRESS_KINDS, (m[2] || '').toLowerCase()) ? m[2].toLowerCase() : 'news' });
  }
  return out;
}
export const parseAuthors = (text) => String(text || '').split(/[\s,;]+/).filter((s) => /^\d{5,25}$/.test(s));

// Discord's own markup -> plain words the Press page shows well.
export function plainText(s, mentions = []) {
  const names = new Map(mentions.map((u) => [u.id, u.global_name || u.username || 'someone']));
  return String(s || '')
    .replace(/<@!?(\d+)>/g, (_, id) => '@' + (names.get(id) || 'someone'))   // people
    .replace(/<@&\d+>/g, '').replace(/@(everyone|here)\b/g, '')               // role and everyone pings
    .replace(/<#\d+>/g, '#channel')                                          // channels
    .replace(/<a?:(\w+):\d+>/g, ':$1:')                                      // custom emoji
    .replace(/<t:(\d+)(?::\w)?>/g, (_, t) => new Date(Number(t) * 1000).toUTCString().replace(/:\d\d GMT$/, ' UTC'))   // timestamps
    .replace(/\|\|(.+?)\|\|/g, '$1')                                         // spoilers
    .replace(/```\w*\n?/g, '')                                               // code blocks (keep the code)
    .replace(/[ \t]+\n/g, '\n').trim();
}

// One Discord message -> { title, text, kind } for press.write, or null to skip it.
export function messageToPost(msg, kind = 'news') {
  if (!msg || typeof msg !== 'object' || (msg.type !== 0 && msg.type !== 19)) return null;   // normal messages and replies only
  const body = plainText(msg.content, msg.mentions || []);
  if (body.replace(/\s/g, '').length < kShortest) return null;
  const lines = body.split('\n');
  const strip = (l) => l.replace(/^#{1,3}\s+/, '').replace(/\*\*|__|~~/g, '').replace(/^\*+|\*+$/g, '').trim();
  const title = strip(lines[0]).slice(0, kTitle) || 'News from Guts&Bolts';
  let text = lines.slice(1).join('\n').trim() || body;
  // Discord headings ("# Big news") become Press headings ("## Big news"); bold markers go.
  text = text.split('\n').map((l) => (/^#{1,3}\s+/.test(l) ? '## ' + strip(l) : l.replace(/\*\*|__/g, ''))).join('\n');
  // Headings need an empty line around them to be their own block (press.js pressBlocks).
  text = text.replace(/\n?(## [^\n]*)\n?/g, '\n\n$1\n').replace(/\n{3,}/g, '\n\n').trim();
  const pics = (msg.attachments || []).filter((a) => /^image\//.test(a.content_type || '')).length;
  if (pics) text += '\n\n(' + (pics === 1 ? 'This post had a picture' : 'This post had ' + pics + ' pictures') + ' on our Discord.)';
  return { title, text, kind: Object.hasOwn(PRESS_KINDS, kind) ? kind : 'news', discordId: String(msg.id) };
}

// Discord IDs are numbers too big for JavaScript numbers: compare them as BigInt.
export const idCompare = (a, b) => { const x = BigInt(a), y = BigInt(b); return x < y ? -1 : x > y ? 1 : 0; };

// The timer's job. `server` is the Durable Object (discordPressState / pressFromDiscord below).
export async function checkDiscordPress(env, server, fetchFn = fetch) {
  const token = env.DISCORD_BOT_TOKEN, channels = parseChannels(env.DISCORD_PRESS_CHANNELS);
  if (!token || !channels.length) return { off: true };
  const authors = parseAuthors(env.DISCORD_PRESS_AUTHORS);
  const headers = { authorization: 'Bot ' + token, 'user-agent': 'DiscordBot (https://gutsandbolts.net, 1.0)' };
  const report = [];
  for (const ch of channels) {
    try {
      const last = await server.discordPressState(ch.id);
      const q = last ? '?limit=' + kMostPerCheck + '&after=' + last : '?limit=1';
      const res = await fetchFn(kDiscordApi + '/channels/' + ch.id + '/messages' + q, { headers });
      if (!res.ok) { report.push({ channel: ch.id, error: 'Discord said ' + res.status + (res.status === 403 ? ' (the bot can\'t see that channel)' : res.status === 401 ? ' (wrong bot token)' : '') }); continue; }
      const list = (await res.json()).filter((m) => m && m.id).sort((a, b) => idCompare(a.id, b.id));   // oldest first
      if (!list.length) { report.push({ channel: ch.id, made: 0 }); continue; }
      const newest = list[list.length - 1].id;
      if (!last) { await server.pressFromDiscord(ch.id, newest, []); report.push({ channel: ch.id, made: 0, started: true }); continue; }
      const posts = list.filter((m) => m.author && (authors.length ? authors.includes(String(m.author.id)) : !m.author.bot && !m.webhook_id))
        .map((m) => messageToPost(m, ch.kind)).filter(Boolean);
      report.push(Object.assign({ channel: ch.id }, await server.pressFromDiscord(ch.id, newest, posts)));
    } catch (e) {
      report.push({ channel: ch.id, error: String(e && e.message || e) });
    }
  }
  return { report };
}

// The Durable Object's side: where each channel is up to, and writing the posts.
export function installDiscordPress(Cls) {
  const P = Cls.prototype;
  P.discordPressInit = function () {
    if (this.discordPressReady) return;
    this.sql.exec('CREATE TABLE IF NOT EXISTS discordpress (channel TEXT PRIMARY KEY, last TEXT NOT NULL)');
    this.discordPressReady = true;
  };
  P.discordPressState = function (channel) {
    this.discordPressInit();
    const row = this.sql.exec('SELECT last FROM discordpress WHERE channel = ?', String(channel)).toArray()[0];
    return row ? row.last : '';
  };
  // Publishes the posts as the official account, then remembers `last`. -> { made, errors }
  P.pressFromDiscord = function (channel, last, posts) {
    this.discordPressInit();
    const me = this.official ? this.users.get(this.official) : null;
    const out = { made: 0, errors: [] };
    try {
      for (const p of posts || []) {
        if (!me) { out.errors.push('No official account (OFFICIAL) to post as.'); break; }
        const r = this.op('press.write', me, { title: p.title, text: p.text, kind: p.kind, published: true });
        if (r && r.ok) {
          out.made++;
          this.pressInit();
          const post = this.press.get(r.post.id);
          if (post) { post.discord = p.discordId; this.pressSave(post); }
        } else out.errors.push((r && r.error) || 'Couldn\'t make the post.');
      }
      if (me || !(posts || []).length) this.sql.exec('INSERT OR REPLACE INTO discordpress (channel, last) VALUES (?, ?)', String(channel), String(last));
    } finally {
      this.flush();
    }
    return out;
  };
}
