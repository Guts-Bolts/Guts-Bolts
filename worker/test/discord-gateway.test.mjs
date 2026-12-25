// The Discord bot's "online" dot (worker/discord-gateway.js): off unless DISCORD_ALWAYS_ONLINE=on,
// says hello as the bot, keeps the heartbeat, resumes after a drop, stops on a wrong token.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { DiscordGatewayObject, alwaysOnline, identifyPayload, kGatewayUrl } from '../discord-gateway.js';

const read = (p) => readFileSync(new URL('../../' + p, import.meta.url), 'utf8');

// A pretend Discord gateway connection.
function fakeSocket() {
  const ls = {};
  const ws = { sent: [], closed: null,
    addEventListener: (t, f) => { (ls[t] = ls[t] || []).push(f); },
    send: (s) => ws.sent.push(JSON.parse(s)),
    close: (code) => { ws.closed = code; },
    fire: (t, e) => (ls[t] || []).forEach((f) => f(e)),
    discord: (m) => ws.fire('message', { data: JSON.stringify(m) }) };
  return ws;
}
function world(env = { DISCORD_ALWAYS_ONLINE: 'on', DISCORD_BOT_TOKEN: 'tok' }) {
  const sockets = [], urls = [];
  let alarm = null;
  const storage = { getAlarm: async () => alarm, setAlarm: async (t) => { alarm = t; }, deleteAlarm: async () => { alarm = null; } };
  const o = new DiscordGatewayObject({ storage }, env, async (url) => { urls.push(url); const ws = fakeSocket(); sockets.push(ws); return ws; });
  return { o, sockets, urls, alarm: () => alarm };
}

test('off unless DISCORD_ALWAYS_ONLINE=on and a token are both set', async () => {
  assert.equal(alwaysOnline({ DISCORD_BOT_TOKEN: 'tok' }), false);
  assert.equal(alwaysOnline({ DISCORD_ALWAYS_ONLINE: 'on' }), false);
  assert.equal(alwaysOnline({ DISCORD_ALWAYS_ONLINE: ' ON ', DISCORD_BOT_TOKEN: 'tok' }), true);
  const w = world({ DISCORD_BOT_TOKEN: 'tok' });
  const st = await w.o.wake();
  assert.equal(st.connected, false);
  assert.equal(w.sockets.length, 0, 'never connects while off');
  assert.equal(w.alarm(), null);
});

test('connects, says hello as the bot with no events asked for, and looks online', async () => {
  const w = world();
  await w.o.wake();
  assert.equal(w.urls[0], kGatewayUrl);
  assert.ok(w.alarm(), 'an alarm keeps it awake');
  const ws = w.sockets[0];
  ws.discord({ op: 10, d: { heartbeat_interval: 41250 } });
  assert.deepEqual(ws.sent[0], identifyPayload('tok'));
  assert.equal(ws.sent[0].d.intents, 0);
  assert.equal(ws.sent[0].d.presence.status, 'online');
  ws.discord({ op: 0, t: 'READY', s: 1, d: { session_id: 'sess', resume_gateway_url: 'wss://resume.discord.gg' } });
  assert.equal(w.o.status().connected, true);
  // Heartbeats carry the last number; a missed answer means start again.
  ws.discord({ op: 1 });
  assert.deepEqual(ws.sent[1], { op: 1, d: 1 });
  ws.discord({ op: 11 });
  w.o.heartbeat();
  assert.deepEqual(ws.sent[2], { op: 1, d: 1 });
  w.o.heartbeat();   // no answer to the last one
  assert.equal(ws.closed, 4000);
  assert.equal(w.o.status().connected, false);
  clearInterval(w.o.beat);
});

test('after a drop it comes back and carries on (resume) instead of starting over', async () => {
  const w = world();
  await w.o.wake();
  let ws = w.sockets[0];
  ws.discord({ op: 10, d: { heartbeat_interval: 41250 } });
  ws.discord({ op: 0, t: 'READY', s: 5, d: { session_id: 'sess', resume_gateway_url: 'wss://resume.discord.gg' } });
  ws.fire('close', { code: 1006 });
  await w.o.alarm();
  assert.equal(w.sockets.length, 2);
  assert.equal(w.urls[1], 'https://resume.discord.gg/?v=10&encoding=json');
  ws = w.sockets[1];
  ws.discord({ op: 10, d: { heartbeat_interval: 41250 } });
  assert.deepEqual(ws.sent[0], { op: 6, d: { token: 'tok', session_id: 'sess', seq: 5 } });
  ws.discord({ op: 0, t: 'RESUMED', s: 6 });
  assert.equal(w.o.status().connected, true);
  w.o.close();
});

test('a wrong token stops it (no hammering Discord), and removing the setting disconnects', async () => {
  const w = world();
  await w.o.wake();
  w.sockets[0].fire('close', { code: 4004 });
  assert.match(w.o.status().stopped, /wrong bot token/);
  await w.o.alarm();
  assert.equal(w.sockets.length, 1, 'doesn\'t retry right away');
  const w2 = world();
  await w2.o.wake();
  w2.o.env = { DISCORD_BOT_TOKEN: 'tok' };   // setting removed
  await w2.o.alarm();
  assert.equal(w2.sockets[0].closed, 1000);
});

test('wired into the Worker and Cloudflare settings', () => {
  const idx = read('worker/index.js'), cfg = read('wrangler.jsonc');
  assert.match(idx, /export \{[^}]*DiscordGatewayObject/);
  assert.match(idx, /if \(alwaysOnline\(env\)\) ctx\.waitUntil\(keepDiscordOnline\(env\)/);
  assert.match(cfg, /"name": "DISCORD_GATEWAY", "class_name": "DiscordGatewayObject"/);
  assert.match(cfg, /"new_sqlite_classes": \["DiscordGatewayObject"\]/);
  assert.ok(!/"DISCORD_ALWAYS_ONLINE"\s*:/.test(cfg), 'off by default: not turned on in the config');
});
