// Keeps the Guts&Bolts Discord bot showing as online (the green dot, "Playing gutsandbolts.net").
//
// Discord only shows a bot as online while it holds a live connection to Discord's "gateway".
// Everything the bot DOES (roles, /verify, Discord -> Press) works without it, over plain
// requests (discord-link.js, discord-press.js). This file is only for looking online.
//
// How: one small Durable Object (DiscordGatewayObject, a single copy named "bot") opens the
// gateway connection, says hello as the bot, and sends Discord's heartbeat every ~40 seconds.
// An alarm every minute keeps it awake and reconnects if the line dropped, and the Worker's
// 5-minute timer starts it again if Cloudflare ever restarted it. It asks Discord for no
// events at all (intents 0): it reads no messages and needs no special permissions.
//
// It costs: Cloudflare bills a Durable Object for every second it stays awake. Awake all month
// is about 330,000 GB-seconds. On the Workers Paid plan 400,000 a month are included (shared
// with the game server), after that $12.50 per million; on the free plan the daily allowance
// (13,000 a day) would be almost used up by this alone. So it's OFF until the setting
//   DISCORD_ALWAYS_ONLINE = on
// is added (with DISCORD_BOT_TOKEN). Remove the setting and it disconnects within a minute.
//
// Cloudflare only (src/server has no copy), like the rest of the bot.

import { DurableObject } from 'cloudflare:workers';

export const kGatewayUrl = 'https://gateway.discord.gg/?v=10&encoding=json';
export const kAlarmEvery = 60 * 1000;
export const kActivity = 'gutsandbolts.net';
// Close codes that mean "don't try again until someone fixes a setting" (Discord's list).
const kFatal = new Set([4004, 4010, 4011, 4012, 4013, 4014]);

export const alwaysOnline = (env) => String(env && env.DISCORD_ALWAYS_ONLINE || '').trim().toLowerCase() === 'on' && !!String(env.DISCORD_BOT_TOKEN || '').trim();

// What we send Discord to say hello as the bot.
export function identifyPayload(token) {
  return { op: 2, d: { token, intents: 0, properties: { os: 'linux', browser: 'guts-and-bolts', device: 'guts-and-bolts' },
    presence: { status: 'online', since: null, afk: false, activities: [{ name: kActivity, type: 0 }] } } };
}

// The Worker's 5-minute timer: wake the bot up (or tell it to stop) by setting.
export async function keepDiscordOnline(env) {
  if (!env.DISCORD_GATEWAY) return { off: true };
  const stub = env.DISCORD_GATEWAY.get(env.DISCORD_GATEWAY.idFromName('bot'));
  return stub.wake();
}

export class DiscordGatewayObject extends DurableObject {
  constructor(ctx, env, connectFn) {
    super(ctx, env);
    // connectFn(url) -> a WebSocket that's accepted (tests swap it for a fake one).
    this.connectFn = connectFn || (async (url) => {
      const res = await fetch(url, { headers: { Upgrade: 'websocket' } });
      if (!res.webSocket) throw new Error('Discord didn\'t open the connection (' + res.status + ').');
      res.webSocket.accept();
      return res.webSocket;
    });
    this.ws = null; this.seq = null; this.session = ''; this.resumeUrl = '';
    this.beat = null; this.acked = true; this.lastError = ''; this.stopped = ''; this.stoppedAt = 0;
    this.since = 0; this.ready = false; this.connecting = null;
  }

  status() {
    return { on: alwaysOnline(this.env), connected: !!this.ws && this.ready, since: this.since, lastError: this.lastError, stopped: this.stopped };
  }

  async wake() {
    if (!alwaysOnline(this.env)) { this.close(1000); await this.ctx.storage.deleteAlarm?.(); return this.status(); }
    if (!(await this.ctx.storage.getAlarm?.())) await this.ctx.storage.setAlarm?.(Date.now() + kAlarmEvery);
    if (this.stopped && Date.now() - this.stoppedAt > 30 * 60 * 1000) this.stopped = '';   // (try again now and then: a setting may have been fixed)
    if (!this.ws && !this.stopped) await this.connect();
    return this.status();
  }

  async alarm() {
    if (!alwaysOnline(this.env)) { this.close(1000); return; }
    if (this.ws && !this.acked) this.close(4000, true);   // Discord stopped answering heartbeats: start again
    if (!this.ws && !this.stopped) await this.connect().catch(() => {});
    await this.ctx.storage.setAlarm?.(Date.now() + kAlarmEvery);
  }

  async connect() {
    if (this.connecting) return this.connecting;
    this.connecting = (async () => {
      try {
        const url = this.resumeUrl && this.session ? this.resumeUrl.replace(/^wss:/, 'https:').replace(/\/?(\?.*)?$/, '/?v=10&encoding=json') : kGatewayUrl;
        const ws = await this.connectFn(url);
        this.ws = ws; this.ready = false; this.acked = true;
        ws.addEventListener('message', (e) => this.onMessage(ws, e.data));
        ws.addEventListener('close', (e) => this.onClose(ws, e.code));
        ws.addEventListener('error', () => this.onClose(ws, 1006));
      } catch (e) {
        this.lastError = String(e && e.message || e);
      } finally {
        this.connecting = null;
      }
    })();
    return this.connecting;
  }

  send(obj) { try { this.ws && this.ws.send(JSON.stringify(obj)); } catch { /* the close handler tidies up */ } }

  onMessage(ws, data) {
    if (ws !== this.ws) return;
    let m;
    try { m = JSON.parse(typeof data === 'string' ? data : new TextDecoder().decode(data)); } catch { return; }
    if (m.s != null) this.seq = m.s;
    if (m.op === 10) {   // Hello: start the heartbeat, then say who we are (or carry on where we were)
      const every = Math.max(5000, Number(m.d && m.d.heartbeat_interval) || 41250);
      clearInterval(this.beat);
      this.beat = setInterval(() => this.heartbeat(), every);
      if (this.session && this.seq != null) this.send({ op: 6, d: { token: String(this.env.DISCORD_BOT_TOKEN).trim(), session_id: this.session, seq: this.seq } });
      else this.send(identifyPayload(String(this.env.DISCORD_BOT_TOKEN).trim()));
    } else if (m.op === 11) this.acked = true;
    else if (m.op === 1) this.heartbeat();
    else if (m.op === 7) this.close(4000, true);   // Discord asks us to reconnect
    else if (m.op === 9) { if (!m.d) { this.session = ''; this.seq = null; } this.close(4000, true); }
    else if (m.op === 0 && (m.t === 'READY' || m.t === 'RESUMED')) {
      if (m.t === 'READY') { this.session = String(m.d && m.d.session_id || ''); this.resumeUrl = String(m.d && m.d.resume_gateway_url || ''); }
      this.ready = true; this.since = Math.floor(Date.now() / 1000); this.lastError = '';
    }
  }

  heartbeat() {
    if (!this.acked) { this.close(4000, true); return; }
    this.acked = false;
    this.send({ op: 1, d: this.seq });
  }

  onClose(ws, code) {
    if (ws !== this.ws) return;
    this.dropLine();
    if (kFatal.has(code)) { this.stoppedAt = Date.now(); this.stopped = 'Discord closed the connection (' + code + (code === 4004 ? ': wrong bot token' : '') + ').'; this.session = ''; }
  }

  dropLine() { clearInterval(this.beat); this.beat = null; this.ws = null; this.ready = false; }

  // keepSession: reconnect and resume (true) or stop for good (false, the setting was removed).
  close(code = 1000, keepSession = false) {
    const ws = this.ws;
    this.dropLine();
    if (!keepSession) { this.session = ''; this.seq = null; this.resumeUrl = ''; }
    try { ws && ws.close(code === 4000 ? 4000 : 1000); } catch { /* already closed */ }
  }
}
