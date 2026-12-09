// Discord -> Press (worker/discord-press.js): posts in chosen Discord channels become Press posts.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { parseChannels, parseAuthors, plainText, messageToPost, idCompare, checkDiscordPress, kDiscordCron } from '../discord-press.js';

const read = (p) => readFileSync(new URL('../../' + p, import.meta.url), 'utf8');
const msg = (id, content, extra = {}) => Object.assign({ id: String(id), type: 0, content, author: { id: '111', bot: false }, mentions: [], attachments: [] }, extra);

test('settings are read carefully', () => {
  assert.deepEqual(parseChannels('123456=devlog, 654321=news 999999=bogus 123456=news'),
    [{ id: '123456', kind: 'devlog' }, { id: '654321', kind: 'news' }, { id: '999999', kind: 'news' }]);
  assert.deepEqual(parseChannels(''), []);
  assert.deepEqual(parseAuthors('11111, abc 22222'), ['11111', '22222']);
});

test('a Discord message becomes a tidy post', () => {
  const p = messageToPost(msg(5, '# **Devlog 12: Water!**\nWe fixed the spiky pools <@42>.\n## Next\nRadio. @everyone <:bolt:123>', { mentions: [{ id: '42', username: 'Volt' }] }), 'devlog');
  assert.equal(p.title, 'Devlog 12: Water!');
  assert.equal(p.kind, 'devlog');
  assert.match(p.text, /We fixed the spiky pools @Volt\./);
  assert.match(p.text, /\n\n## Next\nRadio\./);
  assert.ok(!/@everyone/.test(p.text));
  assert.match(p.text, /:bolt:/);
  assert.equal(p.discordId, '5');
  assert.equal(messageToPost(msg(6, 'Just one line here')).text, 'Just one line here');
  assert.equal(messageToPost(msg(7, 'ok')), null, 'too short');
  assert.equal(messageToPost(msg(8, 'Someone joined', { type: 7 })), null, 'join messages are skipped');
  assert.match(messageToPost(msg(9, 'Look\nNew map', { attachments: [{ content_type: 'image/png' }] })).text, /picture/);
  assert.equal(plainText('<t:0>'), 'Thu, 01 Jan 1970 00:00 UTC');
});

test('big Discord ids compare right', () => {
  assert.equal(idCompare('1180000000000000001', '1180000000000000002'), -1);
  assert.equal(idCompare('999', '1000'), -1);
});

// A pretend Durable Object and Discord.
function fakes(pages) {
  const state = new Map(), made = [];
  const server = { discordPressState: async (c) => state.get(c) || '', pressFromDiscord: async (c, last, posts) => { state.set(c, last); made.push(...posts); return { made: posts.length, errors: [] }; } };
  const asked = [];
  const fetchFn = async (url, opts) => { asked.push({ url, auth: opts.headers.authorization }); return { ok: true, status: 200, json: async () => pages.shift() || [] }; };
  return { state, made, server, fetchFn, asked };
}

test('first check only remembers the spot; later checks copy new messages, oldest first, once', async () => {
  const env = { DISCORD_BOT_TOKEN: 'tok', DISCORD_PRESS_CHANNELS: '123456=devlog' };
  const f = fakes([[msg(100, 'Old news\nfrom before')], [msg(102, 'Second\nB'), msg(101, 'First\nA'), msg(103, 'Bot\nX', { author: { id: '9', bot: true } })], []]);
  await checkDiscordPress(env, f.server, f.fetchFn);
  assert.equal(f.made.length, 0, 'nothing old is copied');
  assert.equal(f.state.get('123456'), '100');
  await checkDiscordPress(env, f.server, f.fetchFn);
  assert.deepEqual(f.made.map((p) => p.title), ['First', 'Second'], 'bots skipped, oldest first');
  assert.equal(f.state.get('123456'), '103');
  assert.match(f.asked[1].url, /after=100/);
  assert.equal(f.asked[0].auth, 'Bot tok');
  await checkDiscordPress(env, f.server, f.fetchFn);
  assert.equal(f.made.length, 2);
});

test('only listed authors count when DISCORD_PRESS_AUTHORS is set; off without settings', async () => {
  const env = { DISCORD_BOT_TOKEN: 'tok', DISCORD_PRESS_CHANNELS: '123456', DISCORD_PRESS_AUTHORS: '22222' };
  const f = fakes([[msg(2, 'From 111\nno'), msg(3, 'From 222\nyes', { author: { id: '22222' } })]]);
  f.state.set('123456', '1');
  await checkDiscordPress(env, f.server, f.fetchFn);
  assert.deepEqual(f.made.map((p) => p.title), ['From 222']);
  assert.equal(f.made[0].kind, 'news', 'no kind given = news');
  assert.deepEqual(await checkDiscordPress({}, f.server, f.fetchFn), { off: true });
});

test('the timer is wired up and Cloudflare runs it every 5 minutes', () => {
  assert.match(read('wrangler.jsonc'), new RegExp('"crons": \\["0 3 \\* \\* \\*", "' + kDiscordCron.replace(/\*/g, '\\*') + '"\\]'));
  const index = read('worker/index.js');
  assert.match(index, /controller\.cron === kDiscordCron/);
  assert.match(read('worker/server.js'), /installDiscordPress\(GbServerObject\)/);
  assert.ok(!/DISCORD_BOT_TOKEN\s*[:=]\s*['"]/.test(read('wrangler.jsonc')), 'the token is a secret, never in the config');
});
