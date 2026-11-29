import test from 'node:test';
import assert from 'node:assert/strict';
import { webcrypto } from 'node:crypto';
import { createRecoveryChallenge, recoveryChallengeMessage, verifyRecoveryProof, isRecoveryPublicKey, isRecoverySignature } from '../recovery-key.js';

const hex = (bytes) => Array.from(bytes, (b) => b.toString(16).padStart(2, '0')).join('');
const accountId = '1'.repeat(64);

test('challenge binds account, purpose, expiry and nonce', () => {
  const c = createRecoveryChallenge(accountId, 'signup', 1000);
  assert.equal(c.accountId, accountId);
  assert.equal(c.purpose, 'signup');
  assert.equal(c.issuedAt, 1000);
  assert.equal(c.expiresAt, 1300);
  assert.match(c.message, /purpose:signup/);
  assert.equal(isRecoveryPublicKey(c.nonce), true);
});

test('malformed public key/signature, purpose and timestamp rejected', () => {
  assert.equal(isRecoveryPublicKey('abc'), false);
  assert.equal(isRecoverySignature('00'), false);
  assert.throws(() => recoveryChallengeMessage({ accountId, nonce: '00', purpose: 'signup', issuedAt: 1, expiresAt: 2 }));
  assert.throws(() => createRecoveryChallenge(accountId, 'email', 1000));
  assert.throws(() => createRecoveryChallenge(accountId, 'signup', -1));
  assert.throws(() => recoveryChallengeMessage({ accountId, nonce: '1'.repeat(64), purpose: 'signup', issuedAt: 1, expiresAt: 302 }));
});

test('correct signature accepted; purpose tampering and expiration rejected', async () => {
  const pair = await webcrypto.subtle.generateKey({ name: 'Ed25519' }, true, ['sign', 'verify']);
  const pub = hex(new Uint8Array(await webcrypto.subtle.exportKey('raw', pair.publicKey)));
  const c = createRecoveryChallenge(accountId, 'signup', 1000);
  const sig = hex(new Uint8Array(await webcrypto.subtle.sign({ name: 'Ed25519' }, pair.privateKey, new TextEncoder().encode(c.message))));
  assert.equal(isRecoverySignature(sig), true);
  assert.equal(await verifyRecoveryProof(pub, sig, c, 1001), true);
  assert.equal(await verifyRecoveryProof(pub, sig, { ...c, purpose: 'recover' }, 1001), false);
  assert.equal(await verifyRecoveryProof(pub, sig, c, 1301), false);
  assert.equal(await verifyRecoveryProof(pub, '00', c, 1001), false);
  assert.equal(await verifyRecoveryProof(pub, sig, { ...c, accountId: '2'.repeat(64) }, 1001), false);
  assert.equal(await verifyRecoveryProof(pub, sig, { ...c, nonce: '2'.repeat(64) }, 1001), false);
  assert.equal(await verifyRecoveryProof(pub, sig, c, 1031), false); // issued more than 30 seconds in the future
  assert.equal(await verifyRecoveryProof(pub, sig, { ...c, expiresAt: 1400 }, 1001), false); // lifetime over limit
});
