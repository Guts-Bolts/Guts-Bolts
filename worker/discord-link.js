// Discord roles and account linking: people link their Guts&Bolts account to their Discord
// account, and the Guts&Bolts bot gives them roles in the Guts&Bolts Discord server by itself.
//
// What it does (all free, no always-on computer needed):
//   - Settings > Discord on the website has a "Link Discord" button. It sends the person to
//     Discord's own page (OAuth, only the "identify" permission: their Discord name and ID),
//     and Discord sends them back to /api/discord/callback. That proves both accounts are
//     theirs, and the link is saved on their Guts&Bolts account (u.discord).
//   - The bot then gives them roles in the server (only roles listed in DISCORD_ROLES):
//       linked    everyone with a linked Guts&Bolts account ("account verified")
//       verified  the Guts&Bolts Verified badge
//       staff     Guts&Bolts staff
//       bwc / tbc / obc   Boltworks Club / Turbo Boltworks Club / Overclocked Boltworks Club
//                 (only the tier they have now, so one club role at a time)
//     Banned accounts get none. Roles that aren't in DISCORD_ROLES are never touched.
//   - Every 5 minutes (the Worker's timer, like discord-press.js) the server checks who needs
//     new roles (a tier bought or ended, a badge given, an account banned or unlinked) and the
//     bot fixes those, a few at a time. Nobody has to do anything.
//   - /verify in Discord (a slash command, answered over HTTP at /api/discord/interactions):
//     a linked person gets their roles checked right away; anyone else gets a button to the
//     website to link their account. The command is registered by itself.
//
// Settings (Cloudflare dashboard > Workers > the site > Settings > Variables and Secrets;
// docs/discord-bot.md says where each one comes from in Discord):
//   DISCORD_BOT_TOKEN      (secret) the bot's token (also used by discord-press.js)
//   DISCORD_CLIENT_ID      the Discord application's ID (public)
//   DISCORD_CLIENT_SECRET  (secret) the application's OAuth2 client secret
//   DISCORD_PUBLIC_KEY     the application's public key (public; checks /verify really came from Discord)
//   DISCORD_GUILD_ID       the Guts&Bolts Discord server's ID
//   DISCORD_ROLES          which Discord role each kind is: "linked=<role id>,obc=<role id>,..."
// Linking is off until DISCORD_CLIENT_ID and DISCORD_CLIENT_SECRET are set; roles are off until
// DISCORD_BOT_TOKEN, DISCORD_GUILD_ID and DISCORD_ROLES are set; /verify is off without
// DISCORD_PUBLIC_KEY. The bot's role must be above the roles it gives (Discord's rule).
//
// Cloudflare only: it needs the Worker's address for Discord to send people back to and its
// timer, so src/server (a server on a computer) has no copy, like discord-press.js. There the
// discord.* requests answer "only on the main server" (Server.cpp) and the website hides the Discord box.

export const kDiscordApi = 'https://discord.com/api/v10';
export const ROLE_KEYS = ['linked', 'verified', 'staff', 'bwc', 'tbc', 'obc'];
export const ROLE_NAMES = { linked: 'Linked account', verified: 'Verified', staff: 'Staff',
  bwc: 'Boltworks Club', tbc: 'Turbo Boltworks Club', obc: 'Overclocked Boltworks Club' };
export const kStateLife = 600;          // seconds a "Link Discord" press stays good
export const kPerSweep = 25;            // people whose roles are fixed per 5-minute check
export const kAbsentWait = 6 * 3600;    // someone not in the server is checked again after this
export const kCookie = 'gb_dlink';
export const kSite = 'https://gutsandbolts.net';
const kAgent = 'DiscordBot (https://gutsandbolts.net, 1.0)';
// The slash commands the bot has (registered by itself when this changes).
export const COMMANDS = [
  { name: 'verify', type: 1, description: 'Link your Guts&Bolts account, or update your roles if it\'s linked', dm_permission: false },
];
export const kCommandsVersion = 'v1:' + COMMANDS.map((c) => c.name).join(',');

const isId = (s) => /^\d{5,25}$/.test(String(s || ''));

// "linked=123, obc=456 bogus=7" -> { linked: '123', obc: '456' }
export function parseRoles(text) {
  const out = {};
  for (const part of String(text || '').split(/[\s,;]+/)) {
    const m = /^(\w+)[=:](\d{5,25})$/.exec(part.trim());
    if (m && ROLE_KEYS.includes(m[1].toLowerCase())) out[m[1].toLowerCase()] = m[2];
  }
  return out;
}

export function discordConfig(env = {}) {
  const t = (k) => String(env[k] || '').trim();
  const cfg = { clientId: t('DISCORD_CLIENT_ID'), secret: t('DISCORD_CLIENT_SECRET'), token: t('DISCORD_BOT_TOKEN'),
    guild: t('DISCORD_GUILD_ID'), publicKey: t('DISCORD_PUBLIC_KEY').toLowerCase(), roles: parseRoles(env.DISCORD_ROLES) };
  cfg.linkOn = isId(cfg.clientId) && !!cfg.secret;
  cfg.rolesOn = !!cfg.token && isId(cfg.guild) && Object.keys(cfg.roles).length > 0;
  cfg.commandsOn = cfg.rolesOn && isId(cfg.clientId) && /^[0-9a-f]{64}$/.test(cfg.publicKey);
  return cfg;
}

// Which kinds of role someone should have. info: { banned, verified, staff, club }
export function wantedKeys(info) {
  if (!info || info.banned) return [];
  const keys = ['linked'];
  if (info.verified) keys.push('verified');
  if (info.staff) keys.push('staff');
  if (['bwc', 'tbc', 'obc'].includes(info.club)) keys.push(info.club);
  return keys;
}
export const keyOf = (keys) => keys.slice().sort().join(',');

// --- the "Link Discord" press: a signed, short-lived note of whose account it is ---------------
const enc = new TextEncoder();
const b64url = (bytes) => btoa(String.fromCharCode(...new Uint8Array(bytes))).replace(/\+/g, '-').replace(/\//g, '_').replace(/=+$/, '');
async function sign(secret, text) {
  const key = await crypto.subtle.importKey('raw', enc.encode('gb-discord-link:' + secret), { name: 'HMAC', hash: 'SHA-256' }, false, ['sign']);
  return b64url(await crypto.subtle.sign('HMAC', key, enc.encode(text)));
}
const sameText = (a, b) => { if (a.length !== b.length) return false; let d = 0; for (let i = 0; i < a.length; i++) d |= a.charCodeAt(i) ^ b.charCodeAt(i); return d === 0; };

// -> "<account>.<expires>.<nonce>.<signature>"
export async function makeState(secret, account, nowSec, nonce) {
  const body = account + '.' + (nowSec + kStateLife) + '.' + nonce;
  return body + '.' + await sign(secret, body);
}
// -> { account, nonce } or null (wrong signature, expired or badly made)
export async function readState(secret, state, nowSec) {
  const m = /^([0-9a-f]{64})\.(\d{1,12})\.([A-Za-z0-9_-]{16,64})\.([A-Za-z0-9_-]{43})$/.exec(String(state || ''));
  if (!m || !secret) return null;
  if (!sameText(await sign(secret, m[1] + '.' + m[2] + '.' + m[3]), m[4])) return null;
  if (Number(m[2]) < nowSec) return null;
  return { account: m[1], nonce: m[3] };
}
export const newNonce = () => b64url(crypto.getRandomValues(new Uint8Array(18)));

// --- /verify: Discord signs every interaction with Ed25519 -------------------------------------
const hexBytes = (h) => new Uint8Array((String(h).match(/../g) || []).map((x) => parseInt(x, 16)));
export async function verifyInteraction(publicKeyHex, sigHex, timestamp, body) {
  if (!/^[0-9a-f]{64}$/i.test(publicKeyHex || '') || !/^[0-9a-f]{128}$/i.test(sigHex || '') || !/^\d{1,12}$/.test(timestamp || '')) return false;
  try {
    const key = await crypto.subtle.importKey('raw', hexBytes(publicKeyHex), { name: 'Ed25519' }, false, ['verify']);
    return await crypto.subtle.verify('Ed25519', key, hexBytes(sigHex), enc.encode(timestamp + body));
  } catch {
    return false;
  }
}

// --- the bot giving and taking roles -----------------------------------------------------------
async function discordCall(cfg, method, path, fetchFn, reason) {
  const headers = { authorization: 'Bot ' + cfg.token, 'user-agent': kAgent };
  if (reason) headers['x-audit-log-reason'] = encodeURIComponent(reason);
  for (let attempt = 0; ; attempt++) {
    const res = await fetchFn(kDiscordApi + path, { method, headers });
    if (res.status !== 429 || attempt) return res;
    const wait = Number((await res.json().catch(() => ({}))).retry_after) || 1;
    if (wait > 5) return res;   // (the next 5-minute check tries again)
    await new Promise((r) => setTimeout(r, Math.ceil(wait * 1000)));
  }
}

// Gives someone exactly the managed roles they should have.
// -> { ok, added, removed } | { ok: true, absent: true } (not in the server) | { ok: false, error }
export async function syncMember(cfg, discordId, keys, fetchFn = fetch) {
  if (!cfg.rolesOn) return { ok: false, error: 'Roles aren\'t set up.' };
  if (!isId(discordId)) return { ok: false, error: 'Bad Discord ID.' };
  const base = '/guilds/' + cfg.guild + '/members/' + discordId;
  const res = await discordCall(cfg, 'GET', base, fetchFn);
  if (res.status === 404) return { ok: true, absent: true };
  if (!res.ok) return { ok: false, error: 'Discord said ' + res.status + (res.status === 403 ? ' (the bot can\'t see the server)' : res.status === 401 ? ' (wrong bot token)' : '') };
  const have = new Set(((await res.json()).roles || []).map(String));
  const want = new Set(keys.map((k) => cfg.roles[k]).filter(Boolean));
  const managed = new Set(Object.values(cfg.roles));
  const out = { ok: true, added: 0, removed: 0 };
  for (const role of managed) {
    const add = want.has(role) && !have.has(role), drop = !want.has(role) && have.has(role);
    if (!add && !drop) continue;
    const r = await discordCall(cfg, add ? 'PUT' : 'DELETE', base + '/roles/' + role, fetchFn, 'Guts&Bolts account roles');
    if (r.ok || r.status === 204) out[add ? 'added' : 'removed']++;
    else if (r.status === 404 && drop) continue;   // (they left meanwhile)
    else return { ok: false, error: 'Discord said ' + r.status + ' to a role change' + (r.status === 403 ? ' (put the bot\'s role above the roles it gives)' : '') };
  }
  return out;
}

// The 5-minute timer's job. `server` is the Durable Object (installDiscordLink below).
export async function syncDiscordRoles(env, server, fetchFn = fetch, nowSec = Math.floor(Date.now() / 1000)) {
  const cfg = discordConfig(env);
  if (!cfg.rolesOn) return { off: true };
  const report = { fixed: 0, removed: 0, absent: 0, errors: [] };
  if (cfg.commandsOn && (await server.discordCommandsVersion()) !== kCommandsVersion) {
    const r = await fetchFn(kDiscordApi + '/applications/' + cfg.clientId + '/guilds/' + cfg.guild + '/commands', {
      method: 'PUT', headers: { authorization: 'Bot ' + cfg.token, 'user-agent': kAgent, 'content-type': 'application/json' }, body: JSON.stringify(COMMANDS) });
    if (r.ok) await server.discordCommandsSaved(kCommandsVersion);
    else report.errors.push('Couldn\'t add /verify: Discord said ' + r.status);
  }
  const plan = await server.discordRolePlan(kPerSweep, nowSec);
  const done = { removals: [], members: [] };
  for (const id of plan.removals) {
    const r = await syncMember(cfg, id, [], fetchFn).catch((e) => ({ ok: false, error: String(e && e.message || e) }));
    if (r.ok) { done.removals.push(id); if (!r.absent) report.removed++; } else report.errors.push(r.error);
  }
  for (const m of plan.members) {
    const r = await syncMember(cfg, m.discordId, m.keys, fetchFn).catch((e) => ({ ok: false, error: String(e && e.message || e) }));
    if (!r.ok) { report.errors.push(r.error); if (/401|403/.test(r.error)) break; continue; }
    done.members.push({ account: m.account, key: m.key, absent: !!r.absent });
    if (r.absent) report.absent++; else report.fixed++;
  }
  if (done.removals.length || done.members.length) await server.discordRoleSynced(done, nowSec);
  return report;
}

// --- the Worker's /api/discord/... addresses ---------------------------------------------------
const cookieOf = (request, name) => {
  for (const part of String(request.headers.get('cookie') || '').split(';')) {
    const i = part.indexOf('=');
    if (i > 0 && part.slice(0, i).trim() === name) return part.slice(i + 1).trim();
  }
  return '';
};
const back = (origin, result) => new Response(null, { status: 302, headers: {
  location: origin + '/app/#/settings?discord=' + encodeURIComponent(result),
  'set-cookie': kCookie + '=; Path=/api/discord; Max-Age=0; HttpOnly; Secure; SameSite=Lax', 'cache-control': 'no-store' } });
const json = (obj, status = 200) => new Response(JSON.stringify(obj), { status, headers: { 'content-type': 'application/json' } });

// server: the Durable Object, or null when the server runs on a computer (GB_SERVER).
export async function handleDiscord(request, env, url, ctx, server, fetchFn = fetch, nowSec = Math.floor(Date.now() / 1000)) {
  const cfg = discordConfig(env);
  const path = url.pathname;
  if (!server) return json({ ok: false, error: 'Discord linking only works on the Cloudflare server.' }, 404);

  // Step 1: the website's "Link Discord" button lands here (the server made `s` for the signed-in
  // person); remember this browser, then go to Discord's own page.
  if (path === '/api/discord/start' && request.method === 'GET') {
    if (!cfg.linkOn) return back(url.origin, 'off');
    const st = await readState(cfg.secret, url.searchParams.get('s'), nowSec);
    if (!st) return back(url.origin, 'expired');
    const to = new URL('https://discord.com/oauth2/authorize');
    to.search = new URLSearchParams({ response_type: 'code', client_id: cfg.clientId, scope: 'identify',
      redirect_uri: url.origin + '/api/discord/callback', state: url.searchParams.get('s'), prompt: 'consent' }).toString();
    return new Response(null, { status: 302, headers: { location: to.toString(), 'cache-control': 'no-store',
      'set-cookie': kCookie + '=' + st.nonce + '; Path=/api/discord; Max-Age=' + kStateLife + '; HttpOnly; Secure; SameSite=Lax' } });
  }

  // Step 2: Discord sends them back with a one-time code.
  if (path === '/api/discord/callback' && request.method === 'GET') {
    if (!cfg.linkOn) return back(url.origin, 'off');
    if (url.searchParams.get('error')) return back(url.origin, 'cancelled');
    const st = await readState(cfg.secret, url.searchParams.get('state'), nowSec);
    // (The cookie proves this browser pressed "Link Discord", so nobody can link their Discord to someone else's account by a link.)
    if (!st || !sameText(cookieOf(request, kCookie), st.nonce)) return back(url.origin, 'expired');
    const code = url.searchParams.get('code') || '';
    if (!/^[A-Za-z0-9_-]{10,100}$/.test(code)) return back(url.origin, 'failed');
    let who;
    try {
      const tok = await fetchFn(kDiscordApi + '/oauth2/token', { method: 'POST', headers: { 'content-type': 'application/x-www-form-urlencoded', 'user-agent': kAgent },
        body: new URLSearchParams({ grant_type: 'authorization_code', code, redirect_uri: url.origin + '/api/discord/callback',
          client_id: cfg.clientId, client_secret: cfg.secret }).toString() });
      const t = await tok.json().catch(() => ({}));
      if (!tok.ok || typeof t.access_token !== 'string') return back(url.origin, 'failed');
      const me = await fetchFn(kDiscordApi + '/users/@me', { headers: { authorization: 'Bearer ' + t.access_token, 'user-agent': kAgent } });
      who = await me.json().catch(() => ({}));
      // We only needed their name and ID once: hand the access back to Discord.
      const revoke = fetchFn(kDiscordApi + '/oauth2/token/revoke', { method: 'POST', headers: { 'content-type': 'application/x-www-form-urlencoded', 'user-agent': kAgent },
        body: new URLSearchParams({ token: t.access_token, token_type_hint: 'access_token', client_id: cfg.clientId, client_secret: cfg.secret }).toString() }).catch(() => {});
      if (ctx && ctx.waitUntil) ctx.waitUntil(revoke);
      if (!me.ok || !isId(who.id)) return back(url.origin, 'failed');
    } catch {
      return back(url.origin, 'failed');
    }
    const r = await server.discordLinkFinish(st.account, { id: String(who.id), name: String(who.global_name || who.username || '').slice(0, 40) }, nowSec);
    if (!r.ok) return back(url.origin, r.taken ? 'taken' : 'failed');
    if (cfg.rolesOn) {
      const s = await syncMember(cfg, String(who.id), r.keys, fetchFn).catch(() => ({ ok: false }));
      if (s.ok) await server.discordRoleSynced({ removals: [], members: [{ account: st.account, key: r.key, absent: !!s.absent }] }, nowSec);
      return back(url.origin, s.ok && s.absent ? 'linked-join' : 'linked');
    }
    return back(url.origin, 'linked');
  }

  // /verify and Discord's own checks of this address.
  if (path === '/api/discord/interactions' && request.method === 'POST') {
    const body = await request.text();
    if (body.length > 64 * 1024 || !(await verifyInteraction(cfg.publicKey, request.headers.get('x-signature-ed25519'), request.headers.get('x-signature-timestamp'), body)))
      return new Response('Bad signature.', { status: 401 });
    let i;
    try { i = JSON.parse(body); } catch { return new Response('Bad request.', { status: 400 }); }
    if (i.type === 1) return json({ type: 1 });   // Discord checking the address works
    const say = (content, link) => json({ type: 4, data: { content, flags: 64, allowed_mentions: { parse: [] },
      components: link ? [{ type: 1, components: [{ type: 2, style: 5, label: 'Link my account', url: kSite + '/app/#/settings?discord=start' }] }] : [] } });
    if (i.type !== 2 || !i.data || i.data.name !== 'verify') return say('I don\'t know that command.');
    if (String(i.guild_id || '') !== cfg.guild) return say('Use /verify in the Guts&Bolts server.');
    const userId = String((i.member && i.member.user && i.member.user.id) || '');
    const m = await server.discordMember(userId);
    if (!m.linked) return say('Your Discord isn\'t linked to a Guts&Bolts account yet. Sign in on the website, open Settings, and press "Link Discord". You\'ll get your roles a moment later.', true);
    if (cfg.rolesOn) {
      const work = syncMember(cfg, userId, m.keys, fetchFn).then((s) => s.ok && server.discordRoleSynced({ removals: [], members: [{ account: m.account, key: m.key, absent: !!s.absent }] }, nowSec)).catch(() => {});
      if (ctx && ctx.waitUntil) ctx.waitUntil(work); else await work;
    }
    const names = m.keys.map((k) => cfg.roles[k] && ROLE_NAMES[k]).filter(Boolean);
    return say('You\'re linked to **' + m.name.replace(/[*_~`|\\]/g, '') + '** on Guts&Bolts. ' +
      (names.length ? 'Your roles are being updated: ' + names.join(', ') + '.' : 'There are no roles to give right now.'));
  }
  return json({ ok: false, error: 'Unknown Discord address.' }, 404);
}

// --- the Durable Object's side: the link on each account, and who needs their roles fixed -------
export function installDiscordLink(Cls) {
  const P = Cls.prototype;
  const fail = (error, extra) => Object.assign({ ok: false, error }, extra || {});
  const okay = (extra) => Object.assign({ ok: true }, extra || {});
  const setMeta = (s, key, value) => s.sql.exec('INSERT OR REPLACE INTO meta (key, value) VALUES (?, ?)', key, JSON.stringify(value));

  P.discordKeys = function (u) {
    return wantedKeys({ banned: !!u.banned, verified: this.isVerified(u), staff: this.isStaff(u), club: this.clubOf(u) });
  };
  P.discordOwner = function (discordId) {
    for (const u of this.users.values()) if (u.discord && u.discord.id === discordId) return u;
    return null;
  };
  // Roles to take away from Discord accounts that aren't linked any more.
  P.discordQueueRemoval = function (discordId) {
    const list = this.getMeta('discordRemovals', []);
    if (!list.includes(discordId)) { list.push(discordId); setMeta(this, 'discordRemovals', list.slice(-500)); }
  };

  // Website requests: discord.status, discord.link, discord.unlink.
  P.discordOp = function (name, me, args) {
    const cfg = discordConfig(this.env);
    if (!me || me.userId <= 0) return fail('Sign in first.');
    const linked = () => (me.discord ? { name: me.discord.name || '', at: me.discord.at } : null);
    const roles = () => (cfg.rolesOn ? this.discordKeys(me).filter((k) => cfg.roles[k]).map((k) => ROLE_NAMES[k]) : []);
    if (name === 'discord.status') return okay({ on: cfg.linkOn, roles: cfg.rolesOn, linked: linked(), gets: roles() });
    if (name === 'discord.link') {
      if (!cfg.linkOn) return fail('Discord linking isn\'t set up on this server yet.');
      if (me.banned) return fail('Banned accounts can\'t link Discord.');
      const origin = String(args && args.origin || '');
      return okay({ discordStart: { account: me.id, origin: /^https:\/\/([a-z0-9-]+\.)*gutsandbolts\.net$/.test(origin) || /^http:\/\/(localhost|127\.0\.0\.1)(:\d{1,5})?$/.test(origin) ? origin : kSite } });
    }
    if (name === 'discord.unlink') {
      if (!me.discord) return okay({ linked: null, gets: [] });
      this.discordQueueRemoval(me.discord.id);
      delete me.discord;
      this.saveUser(me);
      return okay({ linked: null, gets: [] });
    }
    return fail('Unknown request.');
  };
  // After discord.link's reply: the signed address for the "Link Discord" press (async: it's signed).
  P.discordStartAnswer = async function (answer) {
    const job = answer.discordStart;
    delete answer.discordStart;
    const cfg = discordConfig(this.env);
    const s = await makeState(cfg.secret, job.account, Math.floor(Date.now() / 1000), newNonce());
    return Object.assign(answer, { url: job.origin + '/api/discord/start?s=' + encodeURIComponent(s) });
  };

  // From the Worker (RPC). Discord said `user` is the one who pressed "Link Discord" on `account`.
  P.discordLinkFinish = function (account, user, nowSec) {
    const u = this.users.get(String(account || ''));
    try {
      if (!u || u.userId <= 0) return fail('No such account.');
      if (u.banned) return fail('Banned accounts can\'t link Discord.');
      if (!user || !isId(user.id)) return fail('Bad Discord account.');
      const other = this.discordOwner(user.id);
      if (other && other.id !== u.id) return fail('That Discord account is already linked to another Guts&Bolts account. Unlink it there first.', { taken: true });
      if (u.discord && u.discord.id !== user.id) this.discordQueueRemoval(u.discord.id);
      const list = this.getMeta('discordRemovals', []);
      if (list.includes(user.id)) setMeta(this, 'discordRemovals', list.filter((x) => x !== user.id));
      u.discord = { id: user.id, name: String(user.name || '').slice(0, 40), at: nowSec };
      this.saveUser(u);
      const keys = this.discordKeys(u);
      return okay({ keys, key: keyOf(keys) });
    } finally {
      this.flush();
    }
  };
  // /verify: who this Discord account is on Guts&Bolts.
  P.discordMember = function (discordId) {
    const u = isId(discordId) ? this.discordOwner(String(discordId)) : null;
    if (!u) return { linked: false };
    const keys = this.discordKeys(u);
    return { linked: true, account: u.id, name: u.name || u.username || '', keys, key: keyOf(keys) };
  };
  // The 5-minute check: unlinked Discord accounts, and linked people whose roles changed.
  P.discordRolePlan = function (max, nowSec) {
    const removals = this.getMeta('discordRemovals', []).slice(0, max);
    const members = [];
    for (const u of this.users.values()) {
      if (members.length + removals.length >= max) break;
      const d = u.discord;
      if (!d || !isId(d.id)) continue;
      const keys = this.discordKeys(u), key = keyOf(keys);
      if (d.synced === key) continue;
      if (d.absent === key && nowSec - (d.absentAt || 0) < kAbsentWait) continue;
      members.push({ account: u.id, discordId: d.id, keys, key });
    }
    return { removals, members };
  };
  P.discordRoleSynced = function (done, nowSec) {
    try {
      if (done.removals && done.removals.length) setMeta(this, 'discordRemovals', this.getMeta('discordRemovals', []).filter((x) => !done.removals.includes(x)));
      for (const m of done.members || []) {
        const u = this.users.get(m.account);
        if (!u || !u.discord) continue;
        if (m.absent) { u.discord.absent = m.key; u.discord.absentAt = nowSec; delete u.discord.synced; }
        else { u.discord.synced = m.key; delete u.discord.absent; delete u.discord.absentAt; }
        this.saveUser(u);
      }
    } finally {
      this.flush();
    }
    return { ok: true };
  };
  P.discordCommandsVersion = function () { return this.getMeta('discordCommands', ''); };
  P.discordCommandsSaved = function (v) { setMeta(this, 'discordCommands', String(v)); return true; };

  const op = P.op;
  P.op = function (name, me, args) {
    if (typeof name === 'string' && name.startsWith('discord.')) return this.discordOp(name, me, args || {});
    return op.call(this, name, me, args);
  };
}
