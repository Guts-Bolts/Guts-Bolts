import test from 'node:test';
import assert from 'node:assert/strict';
import { makeServer, device } from './helpers.mjs';

const hex = (bytes) => Array.from(bytes, (b) => b.toString(16).padStart(2, '0')).join('');

async function recoveryKey() {
  const pair = await crypto.subtle.generateKey({ name: 'Ed25519' }, true, ['sign', 'verify']);
  const publicKey = hex(new Uint8Array(await crypto.subtle.exportKey('raw', pair.publicKey)));
  const privateKey = await crypto.subtle.exportKey('pkcs8', pair.privateKey);
  return { publicKey, privateKey };
}
async function sign(privateKeyBytes, message) {
  const key = await crypto.subtle.importKey('pkcs8', privateKeyBytes, { name: 'Ed25519' }, false, ['sign']);
  return hex(new Uint8Array(await crypto.subtle.sign('Ed25519', key, new TextEncoder().encode(message))));
}

test('recovery signup does not create an account until proof is valid and finalize succeeds once', async () => {
  const s = makeServer();
  const client = device(s, 91);
  const rk = await recoveryKey();
  const salt = '11'.repeat(16), auth = '22'.repeat(32), keyBlob = '33'.repeat(104);

  const prepareReq = client.request('account.signup.prepareRecovery', {
    username: 'ProofSignupTest', salt, auth, key: keyBlob, recoveryPublicKey: rk.publicKey,
  });
  const prepared = await s.handleRecoverySignup(prepareReq, { ip: 'test' });
  assert.equal(prepared.ok, true, prepared.error);
  assert.equal(prepared.pendingId.length, 64);
  assert.equal([...s.users.values()].some((u) => u.username === 'ProofSignupTest'), false);

  const challenge = prepared.challenge;
  const wrongProof = '00'.repeat(64);
  const invalid = await s.handleRecoverySignup(client.request('account.signup.finalizeRecovery', {
    pendingId: prepared.pendingId, nonce: challenge.nonce, proof: wrongProof,
  }), { ip: 'test' });
  assert.equal(invalid.ok, false);
  assert.equal([...s.users.values()].some((u) => u.username === 'ProofSignupTest'), false);

  const proof = await sign(rk.privateKey, challenge.message);
  const finalized = await s.handleRecoverySignup(client.request('account.signup.finalizeRecovery', {
    pendingId: prepared.pendingId, nonce: challenge.nonce, proof,
  }), { ip: 'test' });
  assert.equal(finalized.ok, true, finalized.error);
  assert.equal(finalized.me.username, 'ProofSignupTest');
  assert.equal(finalized.me.userId > 0, true);
  assert.equal([...s.users.values()].some((u) => u.username === 'ProofSignupTest'), true);

  const replay = await s.handleRecoverySignup(client.request('account.signup.finalizeRecovery', {
    pendingId: prepared.pendingId, nonce: challenge.nonce, proof,
  }), { ip: 'test' });
  assert.equal(replay.ok, false);
});
