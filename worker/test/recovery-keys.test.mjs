// Recovery keys: the key text, signing up with one, adding one later, and "recover my account".
// src/server (ServerRecoveryKeyTests.cpp) checks the C++ server does the same.
import test from 'node:test';
import assert from 'node:assert/strict';
import { createHmac } from 'node:crypto';
import wasmModule from '../../website/app/gbcrypto.wasm';
import { makeServer, device } from './helpers.mjs';
import * as RK from '../../website/app/recoverykey.js';
import { installRecoveryChallengeStore } from '../recovery-challenges.js';

// --- the same crypto the website uses (gb.js), straight from the WebAssembly ----------
const w = new WebAssembly.Instance(wasmModule, {}).exports;
const io = () => new Uint8Array(w.memory.buffer, w.buf(), w.bufSize());
const hexOf = (b) => Array.from(b, (x) => x.toString(16).padStart(2, '0')).join('');
function blake(data) { io().set(data, 128); w.hash(data.length); return io().slice(64, 96); }
function pairFromEntropy(entropy) {
  io().set(blake(RK.recoverySeedInput(entropy)), 0);
  w.keyPair();
  return { secret: io().slice(32, 96), pubBytes: io().slice(96, 128) };
}
let fill = 1;
function newRecoveryKey() {
  const entropy = new Uint8Array(20).fill(fill++);
  const p = pairFromEntropy(entropy);
  return { text: RK.formatRecoveryKey(entropy, p.pubBytes), pub: hexOf(p.pubBytes), secret: p.secret };
}
function readKey(text) {
  const parsed = RK.parseRecoveryKey(text);
  if (!parsed) return null;
  const p = pairFromEntropy(parsed.entropy);
  return RK.recoveryCheckMatches(parsed.check, p.pubBytes) ? { pub: hexOf(p.pubBytes), secret: p.secret } : null;
}
function signWith(secret, fields) {
  const msg = new TextEncoder().encode(RK.recoveryProofMessage(fields));
  io().set(secret, 0); io().set(msg, 128); w.sign(msg.length);
  return hexOf(io().slice(64, 128));
}
const pw = (n) => ({ salt: String(n).repeat(32).slice(0, 32), auth: String(n).repeat(64).slice(0, 64), key: String(n).repeat(208).slice(0, 208) });

function signUpWithKey(s, d, username, rk, extra = {}) {
  return d.call('account.signup', Object.assign({ username, ...pw(1), recoveryKey: rk.pub,
    recoveryProof: signWith(rk.secret, { purpose: 'signup', account: d.account, device: d.account, username, key: rk.pub }) }, extra));
}
function recover(s, d, username, rk, password = pw(7)) {
  const start = d.call('account.recover.start', { username });
  if (!start.ok) return start;
  const proof = signWith(rk.secret, { purpose: 'recover', account: start.account, device: d.account, key: rk.pub, nonce: start.nonce, expires: start.expires });
  return d.call('account.recover.finish', { username, nonce: start.nonce, proof, ...password });
}
function totpNow(secret) {
  const A = 'ABCDEFGHIJKLMNOPQRSTUVWXYZ234567';
  let bits = '', bytes = [];
  for (const c of secret) bits += A.indexOf(c).toString(2).padStart(5, '0');
  for (let i = 0; i + 8 <= bits.length; i += 8) bytes.push(parseInt(bits.slice(i, i + 8), 2));
  const msg = Buffer.alloc(8); msg.writeBigUInt64BE(BigInt(Math.floor(Date.now() / 1000 / 30)));
  const h = createHmac('sha1', Buffer.from(bytes)).update(msg).digest(), o = h[19] & 15;
  return String((((h[o] & 127) << 24) | (h[o + 1] << 16) | (h[o + 2] << 8) | h[o + 3]) % 1000000).padStart(6, '0');
}

// --- the key text -------------------------------------------------------------------
test('a recovery key is 9 groups of 4, reads back, and catches typos', () => {
  const rk = newRecoveryKey();
  assert.match(rk.text, /^([0-9A-HJKMNP-TV-Z]{4}-){8}[0-9A-HJKMNP-TV-Z]{4}$/);
  assert.equal(readKey(rk.text).pub, rk.pub);
  assert.equal(readKey(rk.text.toLowerCase().replace(/-/g, ' ')).pub, rk.pub, 'lower case and spaces are fine');
  const typo = rk.text.slice(0, 5) + (rk.text[5] === 'A' ? 'B' : 'A') + rk.text.slice(6);
  assert.equal(readKey(typo), null, 'one wrong letter is caught by the check group');
  assert.equal(readKey(rk.text.slice(0, -5)), null, 'too short');
  assert.equal(RK.parseRecoveryKey('hello'), null);
  // O is read as 0 and I/L as 1 (they are never in a key)
  assert.equal(RK.cleanRecoveryText(rk.text.replace(/0/g, 'O').replace(/1/g, 'l')), rk.text.replace(/-/g, ''));
});

test('the key text, public key and signature match the apps (src/core/RecoveryKey.h) byte for byte', () => {
  const entropy = Uint8Array.from({ length: 20 }, (_, i) => i * 13 + 7);
  const p = pairFromEntropy(entropy), pub = hexOf(p.pubBytes);
  assert.equal(RK.formatRecoveryKey(entropy, p.pubBytes), '0WA2-2BHV-91AP-4VVW-H6BA-7C5X-SBBY-9WFY-50EA');
  assert.equal(pub, '281cad80c657002819d96d532b1e3d33e31892a69987022937ed9a857c94ab68');
  assert.equal(signWith(p.secret, { purpose: 'signup', account: 'a'.repeat(64), device: 'a'.repeat(64), username: 'Sam', key: pub }),
    '3c34e4b490a2ecfd7138fa84d385cd1e2143b66e5007db1e97a024df5209d88fb93c8b221b2b2eea00de199ef86f8df93e05c7c650e1e1d3b3bb77dcc85af40f');
});

test('the "I saved it" check asks for 3 groups and needs every one right', () => {
  const rk = newRecoveryKey(), groups = rk.text.split('-');
  for (let i = 0; i < 50; i++) {
    const ask = RK.pickGroupsToAsk();
    assert.equal(new Set(ask).size, 3);
    assert.ok(ask.every((g) => g >= 1 && g <= 8), 'never the check group');
  }
  assert.equal(RK.groupsMatch(rk.text, { 2: groups[1], 5: groups[4].toLowerCase(), 8: groups[7] }), true);
  assert.equal(RK.groupsMatch(rk.text, { 2: groups[1], 5: groups[4], 8: 'ZZZZ' === groups[7] ? 'YYYY' : 'ZZZZ' }), false);
  assert.equal(RK.groupsMatch(rk.text, {}), false, 'typing nothing is not a pass');
});

test('the saved file reads back, and says plainly what it is', () => {
  const rk = newRecoveryKey();
  const file = RK.recoveryFileText('Sam', rk.text);
  assert.match(file, /Anyone who has this key can take over your account/);
  assert.match(file, /staff can NOT/);
  assert.equal(RK.recoveryKeyFromFile(file), rk.text);
  assert.equal(RK.recoveryKeyFromFile('Recovery key: nope'), null);
});

test('proof messages bind purpose, account, device, username, key and challenge', () => {
  const base = { purpose: 'recover', account: 'a'.repeat(64), device: 'b'.repeat(64), key: 'c'.repeat(64), nonce: 'd'.repeat(64), expires: 99 };
  const m = RK.recoveryProofMessage(base);
  for (const [k, v] of [['purpose', 'rotate'], ['account', 'e'.repeat(64)], ['device', 'f'.repeat(64)], ['key', '1'.repeat(64)], ['nonce', '2'.repeat(64)], ['expires', 100]])
    assert.notEqual(RK.recoveryProofMessage({ ...base, [k]: v }), m, k + ' changes the message');
  assert.throws(() => RK.recoveryProofMessage({ ...base, purpose: 'email' }));
  assert.throws(() => RK.recoveryProofMessage({ ...base, account: 'nope' }));
});

// --- signing up ------------------------------------------------------------------------
test('signing up with a recovery key keeps only its public half', () => {
  const s = makeServer(), d = device(s, 41), rk = newRecoveryKey();
  const r = signUpWithKey(s, d, 'KeyKeeper', rk);
  assert.equal(r.ok, true, r.error);
  assert.equal(r.me.recoveryKey, true);
  const u = s.users.get(d.account);
  assert.equal(u.recoveryPublicKey, rk.pub);
  const stored = JSON.stringify(u);
  assert.ok(!stored.includes(rk.text.replace(/-/g, '')) && !stored.includes(hexOf(rk.secret)), 'never the key itself');
  for (const row of s.sql.exec('SELECT data FROM users')) assert.ok(!String(row.data).includes(hexOf(rk.secret.slice(0, 32))));
});

test('a wrong recovery proof signs nobody up (wrong key, other username, other device)', () => {
  const s = makeServer(), d = device(s, 42), other = device(s, 43), rk = newRecoveryKey(), rk2 = newRecoveryKey();
  const wrongKey = d.call('account.signup', { username: 'Proofy', ...pw(1), recoveryKey: rk.pub,
    recoveryProof: signWith(rk2.secret, { purpose: 'signup', account: d.account, device: d.account, username: 'Proofy', key: rk.pub }) });
  assert.equal(wrongKey.ok, false);
  const otherName = d.call('account.signup', { username: 'Proofy', ...pw(1), recoveryKey: rk.pub,
    recoveryProof: signWith(rk.secret, { purpose: 'signup', account: d.account, device: d.account, username: 'SomeoneElse', key: rk.pub }) });
  assert.equal(otherName.ok, false);
  const otherDevice = d.call('account.signup', { username: 'Proofy', ...pw(1), recoveryKey: rk.pub,
    recoveryProof: signWith(rk.secret, { purpose: 'signup', account: other.account, device: other.account, username: 'Proofy', key: rk.pub }) });
  assert.equal(otherDevice.ok, false);
  const halfMissing = d.call('account.signup', { username: 'Proofy', ...pw(1), recoveryKey: rk.pub });
  assert.equal(halfMissing.ok, false);
  assert.equal(s.findUsername('Proofy'), null, 'no account was made');
  assert.equal(signUpWithKey(s, d, 'Proofy', rk).ok, true, 'the right proof still works after all that');
});

test('older apps can sign up without a key until RECOVERY_KEY_REQUIRED is on', () => {
  const s = makeServer();
  assert.equal(device(s, 44).call('account.signup', { username: 'OldApp', ...pw(1) }).ok, true);
  const strict = makeServer({ RECOVERY_KEY_REQUIRED: '1' });
  const r = device(strict, 45).call('account.signup', { username: 'OldApp2', ...pw(1) });
  assert.equal(r.ok, false);
  assert.match(r.error, /recovery key/);
  assert.equal(signUpWithKey(strict, device(strict, 46), 'NewApp', newRecoveryKey()).ok, true);
});

test('website signups and recoveries need the "are you a person" check; recovery tries are rate limited', () => {
  const s = makeServer(), d = device(s, 47);
  const web = { web: true, sitekey: 'site', human: false, ip: '1.2.3.4' };
  assert.equal(s.handle(d.request('account.signup', { username: 'Botty', ...pw(1) }), web).challenge, true);
  assert.equal(s.handle(d.request('account.recover.start', { username: 'Botty' }), web).challenge, true);
  const ip = { ip: '5.6.7.8' };
  let last;
  for (let i = 0; i < 12; i++) last = s.handle(d.request('account.recover.start', { username: 'nobody-here' }), ip);
  assert.equal(last.slowDown, true, 'wrong tries count, then "doing that too often"');
});

// --- recovering ------------------------------------------------------------------------
test('recovering with the key: same account, new password, every other device logged out', () => {
  const s = makeServer(), home = device(s, 51), newPc = device(s, 52), rk = newRecoveryKey();
  assert.equal(signUpWithKey(s, home, 'LostIt', rk).ok, true);
  const u = s.users.get(home.account), number = u.userId, bolts = s.balance(u);
  const r = recover(s, newPc, 'LostIt', readKey(rk.text));
  assert.equal(r.ok, true, r.error);
  assert.equal(r.me.userId, number, 'the same account (number, name, Bolts)');
  assert.equal(s.balance(u), bolts);
  assert.equal(u.pwHash.length, 64);
  assert.deepEqual(u.keys, [newPc.account]);
  assert.match(home.call('hello', {}).error || '', /logged out/, 'the old device is logged out');
  assert.equal(newPc.call('hello', {}).ok, true);
  assert.ok((u.notes || []).some((n) => /recovered/.test(n.text)));
  assert.equal(u.recoveryPublicKey, rk.pub, 'the recovery key keeps working');
});

test('recovering fails closed: wrong key, replay, other device, expired, wrong purpose', () => {
  const s = makeServer(), home = device(s, 53), thief = device(s, 54), thief2 = device(s, 55), rk = newRecoveryKey(), wrong = newRecoveryKey();
  assert.equal(signUpWithKey(s, home, 'Guarded', rk).ok, true);
  // wrong key
  assert.equal(recover(s, thief, 'Guarded', { pub: rk.pub, secret: wrong.secret }).ok, false);
  // a challenge is used up even when the proof is wrong
  const start = thief.call('account.recover.start', { username: 'Guarded' });
  const bad = thief.call('account.recover.finish', { username: 'Guarded', nonce: start.nonce, proof: '0'.repeat(128), ...pw(7) });
  assert.equal(bad.ok, false);
  const goodAfter = thief.call('account.recover.finish', { username: 'Guarded', nonce: start.nonce, ...pw(7),
    proof: signWith(rk.secret, { purpose: 'recover', account: start.account, device: thief.account, key: rk.pub, nonce: start.nonce, expires: start.expires }) });
  assert.equal(goodAfter.ok, false, 'no second try on one challenge');
  // a challenge from one device doesn't work on another
  const s2 = thief.call('account.recover.start', { username: 'Guarded' });
  const moved = thief2.call('account.recover.finish', { username: 'Guarded', nonce: s2.nonce, ...pw(7),
    proof: signWith(rk.secret, { purpose: 'recover', account: s2.account, device: thief2.account, key: rk.pub, nonce: s2.nonce, expires: s2.expires }) });
  assert.equal(moved.ok, false);
  // a proof for another purpose doesn't work
  const s3 = thief.call('account.recover.start', { username: 'Guarded' });
  const purpose = thief.call('account.recover.finish', { username: 'Guarded', nonce: s3.nonce, ...pw(7),
    proof: signWith(rk.secret, { purpose: 'rotate', account: s3.account, device: thief.account, key: rk.pub, nonce: s3.nonce, expires: s3.expires }) });
  assert.equal(purpose.ok, false);
  // replaying a finished recovery
  const okRun = thief.call('account.recover.start', { username: 'Guarded' });
  const args = { username: 'Guarded', nonce: okRun.nonce, ...pw(7),
    proof: signWith(rk.secret, { purpose: 'recover', account: okRun.account, device: thief.account, key: rk.pub, nonce: okRun.nonce, expires: okRun.expires }) };
  assert.equal(thief.call('account.recover.finish', args).ok, true);
  assert.equal(thief2.call('account.recover.finish', args).ok, false, 'replayed');
  assert.equal(s.users.get(home.account).keys[0], thief.account);
});

test('challenges expire after 5 minutes', () => {
  const s = makeServer();
  const store = installRecoveryChallengeStore({ sql: s.sql, transactionSync: (fn) => fn() });
  const c = store.issue('a'.repeat(64), 'b'.repeat(64), 'recover', 1000);
  assert.equal(store.take(c.nonce, 'a'.repeat(64), 'b'.repeat(64), 'recover', 1300), null);
  const c2 = store.issue('a'.repeat(64), 'b'.repeat(64), 'recover', 2000);
  assert.ok(store.take(c2.nonce, 'a'.repeat(64), 'b'.repeat(64), 'recover', 2299));
});

test('no recovery for accounts without a key, the Guts account, or a signed-in device', () => {
  const s = makeServer(), d = device(s, 56), rk = newRecoveryKey();
  device(s, 57).call('account.signup', { username: 'NoKey', ...pw(1) });
  assert.match(d.call('account.recover.start', { username: 'NoKey' }).error, /doesn't have a recovery key/);
  assert.equal(d.call('account.recover.start', { username: 'Guts' }).ok, false);
  assert.equal(signUpWithKey(s, d, 'SignedIn', rk).ok, true);
  assert.match(d.call('account.recover.start', { username: 'SignedIn' }).error, /Log out first/);
});

// --- adding or replacing a key later --------------------------------------------------
test('players who signed up before can add a key with their password, and replacing one kills the old', () => {
  const s = makeServer(), d = device(s, 61), newPc = device(s, 62);
  assert.equal(d.call('account.signup', { username: 'Veteran', ...pw(1) }).ok, true);
  const u = s.users.get(d.account), first = newRecoveryKey(), second = newRecoveryKey();
  u.created -= 2 * 86400;   // (brand-new accounts get half the tries: this one signed up long ago)
  const set = (rk, auth = pw(1).auth, code) => d.call('account.recoveryKey.set', Object.assign({ auth, recoveryKey: rk.pub,
    recoveryProof: signWith(rk.secret, { purpose: 'rotate', account: u.id, key: rk.pub }) }, code ? { code } : {}));
  assert.equal(set(first, pw(2).auth).ok, false, 'wrong password');
  assert.equal(u.recoveryPublicKey, undefined);
  const forged = d.call('account.recoveryKey.set', { auth: pw(1).auth, recoveryKey: first.pub,
    recoveryProof: signWith(second.secret, { purpose: 'rotate', account: u.id, key: first.pub }) });
  assert.equal(forged.ok, false, 'must hold the key it adds');
  const r = set(first);
  assert.equal(r.ok, true, r.error);
  assert.equal(r.replaced, false);
  assert.equal(r.me.recoveryKey, true);
  assert.equal(set(second).replaced, true);
  assert.equal(recover(s, newPc, 'Veteran', first).ok, false, 'the old key stopped working');
  assert.equal(recover(s, newPc, 'Veteran', second).ok, true);
});

test('with the authenticator app on, adding a key also needs its code', () => {
  const s = makeServer(), d = device(s, 63);
  assert.equal(d.call('account.signup', { username: 'Totpy', ...pw(1) }).ok, true);
  const u = s.users.get(d.account);
  u.totpSecret = 'JBSWY3DPEHPK3PXP';
  const rk = newRecoveryKey();
  const args = { auth: pw(1).auth, recoveryKey: rk.pub, recoveryProof: signWith(rk.secret, { purpose: 'rotate', account: u.id, key: rk.pub }) };
  const noCode = d.call('account.recoveryKey.set', args);
  assert.equal(noCode.ok, false);
  assert.equal(noCode.needCode, true);
  assert.equal(d.call('account.recoveryKey.set', { ...args, code: totpNow(u.totpSecret) }).ok, true);
});

test('deleting the account removes its recovery key', () => {
  const s = makeServer(), d = device(s, 64), rk = newRecoveryKey();
  assert.equal(signUpWithKey(s, d, 'Leaving', rk).ok, true);
  assert.equal(d.call('account.delete', { auth: pw(1).auth }).ok, true);
  assert.equal(s.users.get(d.account).recoveryPublicKey, undefined);
});
