// Account safety fixes (docs/security/account-security-audit.md, PR 1):
// - "forgot password" needs the authenticator app's code when it's on;
// - changing or removing the email always needs the password (and the app's code when it's on);
// - support-ticket resets keep no code, and staff can't OK one for accounts with a safer way back.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { createHmac } from 'node:crypto';
import { makeServer } from './helpers.mjs';

const AUTH = '1'.repeat(64), SALT = '2'.repeat(32), KEY = '3'.repeat(208);
const newPw = { salt: '4'.repeat(32), auth: '5'.repeat(64), key: '6'.repeat(208) };
let nextDevice = 1;
const device = (s) => s.user((nextDevice++).toString(16).padStart(64, 'e'));

// A real sign-up (so the password check works), from a fresh device.
function signUpWithPassword(s, username) {
  const me = device(s);
  const r = s.call(me, 'account.signup', { username, salt: SALT, auth: AUTH, key: KEY });
  assert.ok(r.ok, r.error);
  return me;
}

// RFC 6238, like totpCode in worker/server.js.
function unbase32(text) {
  const abc = 'ABCDEFGHIJKLMNOPQRSTUVWXYZ234567';
  let bits = 0, value = 0;
  const out = [];
  for (const ch of text.replace(/=+$/, '').toUpperCase()) {
    value = (value << 5) | abc.indexOf(ch); bits += 5;
    if (bits >= 8) { out.push((value >>> (bits - 8)) & 255); bits -= 8; }
  }
  return Buffer.from(out);
}
function appCode(secret, offset = 0) {
  const step = Math.floor(Date.now() / 1000 / 30) + offset;
  const msg = Buffer.alloc(8);
  msg.writeBigUInt64BE(BigInt(step));
  const h = createHmac('sha1', unbase32(secret)).update(msg).digest();
  const o = h[19] & 15;
  return String((((h[o] & 127) << 24) | (h[o + 1] << 16) | (h[o + 2] << 8) | h[o + 3]) % 1000000).padStart(6, '0');
}
function turnOnApp(s, me) {
  const setup = s.call(me, 'account.authAppSetup', { auth: AUTH });
  assert.ok(setup.ok, setup.error);
  const on = s.call(me, 'account.authAppEnable', { code: appCode(setup.secret, -1) });
  assert.ok(on.ok, on.error);
  return setup.secret;
}
function addEmail(s, me, email) {
  const r = s.call(me, 'account.email', { email, auth: AUTH, appCode: me.totpSecret ? appCode(me.totpSecret) : undefined });
  assert.ok(r.ok, r.error);
  const code = s.outbox.at(-1).code;
  assert.ok(s.call(me, 'account.emailVerify', { code }).ok);
}
const lastCode = (s) => s.outbox.at(-1).code;

test('forgot password works as before for accounts without an authenticator app', () => {
  const s = makeServer({ MAIL_DEBUG: '1' });
  const bob = signUpWithPassword(s, 'bob');
  addEmail(s, bob, 'bob@example.com');
  const other = device(s);
  assert.ok(s.call(other, 'account.forgot', { username: 'bob' }).ok);
  const r = s.call(other, 'account.reset', { username: 'bob', code: lastCode(s), ...newPw });
  assert.ok(r.ok, r.error);
});

test('forgot password needs the authenticator code when the app is on', () => {
  const s = makeServer({ MAIL_DEBUG: '1' });
  const bob = signUpWithPassword(s, 'bob');
  const secret = turnOnApp(s, bob);
  addEmail(s, bob, 'bob@example.com');
  const thief = device(s);   // got into bob's email, but not his phone
  assert.ok(s.call(thief, 'account.forgot', { username: 'bob' }).ok);
  const code = lastCode(s);
  const noApp = s.call(thief, 'account.reset', { username: 'bob', code, ...newPw });
  assert.equal(noApp.ok, false);
  assert.equal(noApp.needAppCode, true);
  const wrong = s.call(thief, 'account.reset', { username: 'bob', code, appCode: '000000', ...newPw });
  assert.equal(wrong.ok, false);
  assert.equal(bob.keys, undefined, 'the account wasn\'t taken over');
  // The real owner, with the code from the app: it works (the email code wasn't used up).
  const r = s.call(thief, 'account.reset', { username: 'bob', code, appCode: appCode(secret, 1), ...newPw });
  assert.ok(r.ok, r.error);
});

test('changing or removing the email always needs the password', () => {
  const s = makeServer({ MAIL_DEBUG: '1' });
  const bob = signUpWithPassword(s, 'bob');
  assert.equal(s.call(bob, 'account.email', { email: 'evil@example.com' }).ok, false, 'no password');
  assert.equal(s.call(bob, 'account.email', { email: 'evil@example.com', auth: '9'.repeat(64) }).ok, false, 'wrong password');
  addEmail(s, bob, 'bob@example.com');
  assert.equal(s.call(bob, 'account.emailRemove', {}).ok, false);
  assert.equal(bob.email, 'bob@example.com');
  assert.ok(s.call(bob, 'account.emailRemove', { auth: AUTH }).ok);
  assert.equal(bob.email, '');
});

test('with the authenticator app on, the email also needs its code', () => {
  const s = makeServer({ MAIL_DEBUG: '1' });
  const bob = signUpWithPassword(s, 'bob');
  const secret = turnOnApp(s, bob);
  const r = s.call(bob, 'account.email', { email: 'bob@example.com', auth: AUTH });
  assert.equal(r.ok, false);
  assert.equal(r.needAppCode, true);
  assert.ok(s.call(bob, 'account.email', { email: 'bob@example.com', auth: AUTH, appCode: appCode(secret, 1) }).ok);
});

test('accounts made in the app without a password can still add an email', () => {
  const s = makeServer({ MAIL_DEBUG: '1' });
  const amy = s.signUp('amy');   // no keyBlob: no password to type
  assert.ok(s.call(amy, 'account.email', { email: 'amy@example.com' }).ok);
});

test('ticket resets keep no code, and work only from the ticket\'s device', () => {
  const s = makeServer();
  const bob = s.signUp('bob'), sender = device(s), other = device(s);
  const id = s.call(sender, 'support.send', { topic: 'password', username: 'bob', message: 'I forgot my password, sorry!' }).ticket.id;
  assert.equal(s.call(s.staff, 'admin.ticketReset', { id }).ok, false, 'staff must say why');
  assert.ok(s.call(s.staff, 'admin.ticketReset', { id, reason: 'They told me their first game\'s secret name' }).ok);
  assert.ok(s.staffLog.at(-1).text.includes('first game'), 'the reason goes in the staff log');
  const ticketText = JSON.stringify(s.tickets);
  assert.ok(!/"code"/.test(ticketText), 'no code kept in the ticket');
  assert.ok(!bob.codes.reset.hash, 'no code at all');
  const mine = s.call(sender, 'support.mine').tickets[0];
  assert.equal(mine.resetReady, true);
  assert.equal(mine.resetCode, undefined);
  const reset = (who, extra) => s.call(who, 'account.reset', { username: 'bob', ...newPw, ...extra });
  assert.equal(reset(other, { ticket: id }).ok, false, 'another device can\'t use it');
  assert.equal(reset(sender, { ticket: 'tk-nope' }).ok, false, 'needs the right ticket');
  const r = reset(sender, { ticket: id });
  assert.ok(r.ok, r.error);
  assert.equal(bob.keys[0], sender.id);
  assert.equal(reset(sender, { ticket: id }).ok, false, 'used up');
});

test('staff can\'t OK a ticket reset for accounts with a safer way back', () => {
  const s = makeServer({ MAIL_DEBUG: '1' });
  const withApp = signUpWithPassword(s, 'appy');
  turnOnApp(s, withApp);
  const withEmail = signUpWithPassword(s, 'mailer');
  addEmail(s, withEmail, 'mailer@example.com');
  for (const name of ['appy', 'mailer']) {
    const id = s.call(device(s), 'support.send', { topic: 'password', username: name, message: 'I forgot my password, sorry!' }).ticket.id;
    const r = s.call(s.staff, 'admin.ticketReset', { id, reason: 'They seem like the real owner' });
    assert.equal(r.ok, false, name);
    const row = s.call(s.staff, 'admin.tickets').tickets.find((x) => x.id === id);
    assert.ok(row.resetBlocked, 'the Staff page says why');
  }
});

test('codes left in old tickets are wiped when the server starts', () => {
  const s = makeServer();
  s.tickets.push({ id: 'tk-old', from: 'f'.repeat(64), topic: 'password', about: '', message: 'old one', at: 1, status: 'open', replies: [], code: '123456' });
  s.dirty.tickets = true;
  s.flush();
  const again = new s.constructor(s.ctx, s.env);
  assert.equal(again.tickets.find((x) => x.id === 'tk-old').code, undefined);
});
