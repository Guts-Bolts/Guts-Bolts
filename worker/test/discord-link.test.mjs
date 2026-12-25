// Linking Discord accounts and the bot's roles (worker/discord-link.js).
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { generateKeyPairSync, sign as edSign } from 'node:crypto';
import { parseRoles, discordConfig, wantedKeys, keyOf, makeState, readState, verifyInteraction, syncMember, syncDiscordRoles,
  handleDiscord, kStateLife, kAbsentWait, kCommandsVersion } from '../discord-link.js';
import { makeServer, signUp } from './helpers.mjs';

const read = (p) => readFileSync(new URL('../../' + p, import.meta.url), 'utf8');
const ROLES = 'linked=1000001,verified=1000002,staff=1000003,bwc=1000004,tbc=1000005,obc=1000006';
const env = { DISCORD_BOT_TOKEN: 'tok', DISCORD_CLIENT_ID: '555555', DISCORD_CLIENT_SECRET: 'shh', DISCORD_GUILD_ID: '777777', DISCORD_ROLES: ROLES };
const NOW = 1800000000;

// A pretend Discord: members and their roles, and a log of what the bot asked for.
function fakeDiscord(members = {}) {
  const log = [];
  const fetchFn = async (url, init = {}) => {
    const u = new URL(url), method = init.method || 'GET';
    log.push(method + ' ' + u.pathname);
    let m;
    if ((m = /\/guilds\/777777\/members\/(\d+)$/.exec(u.pathname)) && method === 'GET')
      return members[m[1]] ? Response.json({ roles: [...members[m[1]]] }) : new Response('{}', { status: 404 });
    if ((m = /\/guilds\/777777\/members\/(\d+)\/roles\/(\d+)$/.exec(u.pathname))) {
      if (!members[m[1]]) return new Response('{}', { status: 404 });
      if (method === 'PUT') members[m[1]].add(m[2]); else members[m[1]].delete(m[2]);
      return new Response(null, { status: 204 });
    }
    if (/\/commands$/.test(u.pathname)) return Response.json([]);
    if (u.pathname.endsWith('/oauth2/token')) return Response.json({ access_token: 'at_123', token_type: 'Bearer' });
    if (u.pathname.endsWith('/oauth2/token/revoke')) return new Response(null, { status: 200 });
    if (u.pathname.endsWith('/users/@me')) return Response.json({ id: '424242', username: 'boltfan', global_name: 'Bolt Fan' });
    return new Response('{}', { status: 404 });
  };
  return { fetchFn, log, members };
}

test('settings are read carefully, and each part stays off until its settings are there', () => {
  assert.deepEqual(parseRoles('linked=123456, obc:654321 bogus=999999 tbc=abc'), { linked: '123456', obc: '654321' });
  const c = discordConfig(env);
  assert.ok(c.linkOn && c.rolesOn && !c.commandsOn, '/verify needs the public key');
  assert.ok(!discordConfig({}).linkOn && !discordConfig({}).rolesOn);
  assert.ok(!discordConfig({ DISCORD_BOT_TOKEN: 't', DISCORD_GUILD_ID: '777777' }).rolesOn, 'no roles listed, nothing to give');
  assert.ok(discordConfig(Object.assign({ DISCORD_PUBLIC_KEY: 'a'.repeat(64) }, env)).commandsOn);
  for (const k of ['DISCORD_CLIENT_SECRET', 'DISCORD_BOT_TOKEN'])
    assert.ok(!new RegExp(k + '"\\s*:').test(read('wrangler.jsonc')), k + ' is a secret, never in the config');
});

test('who gets which roles: one club tier, and nothing for banned accounts', () => {
  assert.deepEqual(wantedKeys({ club: 'obc', verified: true }), ['linked', 'verified', 'obc']);
  assert.deepEqual(wantedKeys({ club: '' }), ['linked']);
  assert.deepEqual(wantedKeys({ club: 'obc', staff: true, banned: true }), []);
  assert.equal(keyOf(['obc', 'linked']), 'linked,obc');
});

test('the "Link Discord" note is signed, expires, and can\'t be changed', async () => {
  const acc = 'c'.repeat(64);
  const s = await makeState('shh', acc, NOW, 'n'.repeat(24));
  assert.deepEqual(await readState('shh', s, NOW + 10), { account: acc, nonce: 'n'.repeat(24) });
  assert.equal(await readState('shh', s, NOW + kStateLife + 1), null, 'too old');
  assert.equal(await readState('other', s, NOW), null, 'another secret');
  assert.equal(await readState('shh', s.replace(acc, 'd'.repeat(64)), NOW), null, 'another account');
  assert.equal(await readState('shh', 'junk', NOW), null);
});

test('/verify only answers requests Discord really signed', async () => {
  const { publicKey, privateKey } = generateKeyPairSync('ed25519');
  const pub = publicKey.export({ format: 'der', type: 'spki' }).subarray(-32).toString('hex');
  const body = JSON.stringify({ type: 1 }), ts = '1800000000';
  const sig = edSign(null, Buffer.from(ts + body), privateKey).toString('hex');
  assert.equal(await verifyInteraction(pub, sig, ts, body), true);
  assert.equal(await verifyInteraction(pub, sig, ts, body + ' '), false);
  assert.equal(await verifyInteraction(pub, 'ab', ts, body), false);
  assert.equal(await verifyInteraction('', sig, ts, body), false);
});

test('the bot gives exactly the right roles and leaves other roles alone', async () => {
  const d = fakeDiscord({ 424242: new Set(['999', '1000004']) });   // has an unrelated role, and an old Boltworks Club role
  const cfg = discordConfig(env);
  const r = await syncMember(cfg, '424242', ['linked', 'obc'], d.fetchFn);
  assert.deepEqual(r, { ok: true, added: 2, removed: 1 });
  assert.deepEqual([...d.members[424242]].sort(), ['1000001', '1000006', '999']);
  assert.deepEqual(await syncMember(cfg, '111111', ['linked'], d.fetchFn), { ok: true, absent: true }, 'not in the server');
});

// Signs someone in, presses "Link Discord", goes through Discord, comes back.
async function linkThrough(s, me, d, cookieOverride) {
  const r = s.call(me, 'discord.link', { origin: 'https://gutsandbolts.net' });
  assert.ok(r.ok && r.discordStart, r.error);
  const answered = await s.discordStartAnswer(r);
  assert.match(answered.url, /^https:\/\/gutsandbolts\.net\/api\/discord\/start\?s=/);
  const start = await handleDiscord(new Request(answered.url), s.env, new URL(answered.url), null, s, d.fetchFn);
  assert.equal(start.status, 302);
  const to = new URL(start.headers.get('location'));
  assert.equal(to.origin + to.pathname, 'https://discord.com/oauth2/authorize');
  assert.equal(to.searchParams.get('scope'), 'identify');
  const cookie = start.headers.get('set-cookie').split(';')[0];
  const cb = 'https://gutsandbolts.net/api/discord/callback?code=abcdefghijkl&state=' + encodeURIComponent(to.searchParams.get('state'));
  const res = await handleDiscord(new Request(cb, { headers: { cookie: cookieOverride ?? cookie } }), s.env, new URL(cb), null, s, d.fetchFn);
  return new URL(res.headers.get('location')).hash;
}

test('linking: Discord proves the account, the link is saved and the roles are given', async () => {
  const s = makeServer(env);
  const me = signUp(s, 'BoltFan');
  me.subs = { sub_1: { tier: 'tbc', at: 1 } }; s.saveUser(me); s.flush();
  const d = fakeDiscord({ 424242: new Set() });
  assert.equal(await linkThrough(s, me, d), '#/settings?discord=linked');
  assert.equal(me.discord.id, '424242');
  assert.equal(me.discord.name, 'Bolt Fan');
  assert.deepEqual([...d.members[424242]].sort(), ['1000001', '1000005']);
  assert.ok(d.log.includes('POST /api/v10/oauth2/token/revoke'), 'the Discord access is handed back');
  const st = s.call(me, 'discord.status');
  assert.deepEqual(st.gets, ['Linked account', 'Turbo Boltworks Club']);
  assert.equal(st.linked.name, 'Bolt Fan');
  // Nothing to fix now.
  assert.deepEqual(s.discordRolePlan(25, NOW), { removals: [], members: [] });
});

test('a link press from another browser (no cookie) is refused, and one Discord account links one G&B account', async () => {
  const s = makeServer(env);
  const a = signUp(s, 'Alpha'), b = signUp(s, 'Beta');
  const d = fakeDiscord({ 424242: new Set() });
  assert.equal(await linkThrough(s, a, d, ''), '#/settings?discord=expired');
  assert.equal(a.discord, undefined);
  assert.equal(await linkThrough(s, a, d), '#/settings?discord=linked');
  assert.equal(await linkThrough(s, b, d), '#/settings?discord=taken');
  assert.equal(b.discord, undefined);
  assert.equal(s.call(s.user('e'.repeat(64)), 'discord.status').ok, false, 'guests can\'t');
});

test('the 5-minute check: new tier, ban and unlink all reach Discord by themselves', async () => {
  const s = makeServer(Object.assign({ DISCORD_PUBLIC_KEY: 'a'.repeat(64) }, env));
  const me = signUp(s, 'BoltFan');
  const d = fakeDiscord({ 424242: new Set() });
  await linkThrough(s, me, d);
  assert.deepEqual([...d.members[424242]], ['1000001']);
  // They buy Overclocked.
  me.subs = { sub_9: { tier: 'obc', at: 2 } }; s.saveUser(me); s.flush();
  let r = await syncDiscordRoles(s.env, s, d.fetchFn, NOW);
  assert.equal(r.fixed, 1);
  assert.ok(d.log.some((l) => l.startsWith('PUT') && l.endsWith('/commands')), '/verify is registered once');
  assert.equal(await s.discordCommandsVersion(), kCommandsVersion);
  assert.deepEqual([...d.members[424242]].sort(), ['1000001', '1000006']);
  // Banned: every managed role goes.
  me.banned = true; s.saveUser(me); s.flush();
  await syncDiscordRoles(s.env, s, d.fetchFn, NOW);
  assert.deepEqual([...d.members[424242]], []);
  // Unbanned, then unlinked: roles back, then gone again.
  me.banned = false; s.saveUser(me); s.flush();
  await syncDiscordRoles(s.env, s, d.fetchFn, NOW);
  assert.equal(d.members[424242].size, 2);
  assert.ok(s.call(me, 'discord.unlink').ok);
  assert.equal(me.discord, undefined);
  r = await syncDiscordRoles(s.env, s, d.fetchFn, NOW);
  assert.equal(r.removed, 1);
  assert.deepEqual([...d.members[424242]], []);
  assert.deepEqual(s.discordRolePlan(25, NOW), { removals: [], members: [] });
});

test('someone not in the Discord server is checked again later, not every 5 minutes', async () => {
  const s = makeServer(env);
  const me = signUp(s, 'Lurker');
  const d = fakeDiscord({});
  assert.equal(await linkThrough(s, me, d), '#/settings?discord=linked-join');
  const t = Math.floor(Date.now() / 1000);   // (the callback marks them with the real time)
  assert.deepEqual(s.discordRolePlan(25, t + 60).members, []);
  assert.equal(s.discordRolePlan(25, t + kAbsentWait + 5).members.length, 1);
  assert.deepEqual(await syncDiscordRoles({}, s, d.fetchFn, NOW), { off: true }, 'off without settings');
});

test('/verify: linked people get their roles checked, others get a link button', async () => {
  const { publicKey, privateKey } = generateKeyPairSync('ed25519');
  const pub = publicKey.export({ format: 'der', type: 'spki' }).subarray(-32).toString('hex');
  const s = makeServer(Object.assign({ DISCORD_PUBLIC_KEY: pub }, env));
  const me = signUp(s, 'BoltFan');
  const d = fakeDiscord({ 424242: new Set(), 313131: new Set() });
  await linkThrough(s, me, d);
  d.members[424242].clear();   // someone took their role away by hand
  const ask = async (userId, body = { type: 2, guild_id: '777777', data: { name: 'verify' }, member: { user: { id: userId } } }) => {
    const text = JSON.stringify(body), ts = '1800000000';
    const sig = edSign(null, Buffer.from(ts + text), privateKey).toString('hex');
    const req = new Request('https://gutsandbolts.net/api/discord/interactions', { method: 'POST', body: text,
      headers: { 'x-signature-ed25519': sig, 'x-signature-timestamp': ts } });
    return (await handleDiscord(req, s.env, new URL(req.url), null, s, d.fetchFn)).json();
  };
  assert.deepEqual(await ask('0', { type: 1 }), { type: 1 });
  const linked = await ask('424242');
  assert.match(linked.data.content, /linked to \*\*BoltFan\*\*/);
  assert.equal(linked.data.flags, 64, 'only they see it');
  assert.deepEqual([...d.members[424242]], ['1000001'], 'roles put back');
  const other = await ask('313131');
  assert.match(other.data.content, /isn't linked/);
  assert.match(other.data.components[0].components[0].url, /#\/settings\?discord=start$/);
  const bad = new Request('https://gutsandbolts.net/api/discord/interactions', { method: 'POST', body: '{"type":1}',
    headers: { 'x-signature-ed25519': 'ab'.repeat(64), 'x-signature-timestamp': '1' } });
  assert.equal((await handleDiscord(bad, s.env, new URL(bad.url), null, s, d.fetchFn)).status, 401);
});

test('off until set up, and wired into the Worker, the server and Settings', async () => {
  const s = makeServer({});
  const me = signUp(s, 'Someone');
  assert.equal(s.call(me, 'discord.status').on, false);
  assert.equal(s.call(me, 'discord.link').ok, false);
  const req = new Request('https://gutsandbolts.net/api/discord/start?s=x');
  assert.match((await handleDiscord(req, {}, new URL(req.url), null, s)).headers.get('location'), /discord=off$/);
  assert.match(read('worker/index.js'), /handleDiscord\(/);
  assert.match(read('worker/index.js'), /syncDiscordRoles\(env, stub\)/);
  assert.match(read('worker/server.js'), /installDiscordLink\(GbServerObject\)/);
  assert.match(read('website/app/app.js'), /mountDiscordLink\(\$\('#discordLink'\)/);
});
