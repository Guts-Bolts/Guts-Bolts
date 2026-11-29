import test from 'node:test';
import assert from 'node:assert/strict';
import { installRecoveryChallengeStore } from '../recovery-challenges.js';

// Small SQL behavior mock to verify store logic and transaction boundaries.
function storageMock() {
  const rows = new Map();
  let transactions = 0;
  return {
    rows, get transactions(){ return transactions; },
    sql: { exec(sql, ...args) {
      if (sql.startsWith('INSERT')) { const [nonce, account_id, purpose, issued_at, expires_at, message] = args; rows.set(nonce,{nonce,account_id,purpose,issued_at,expires_at,message}); return []; }
      if (sql.startsWith('DELETE')) { if (sql.includes('expires_at')) { for (const [n,r] of rows) if (r.expires_at <= args[0]) rows.delete(n); } else rows.delete(args[0]); return []; }
      if (sql.startsWith('SELECT')) return rows.has(args[0]) ? [rows.get(args[0])] : [];
      return [];
    } },
    transactionSync(fn){ transactions++; return fn(); },
  };
}

test('challenge store issues, binds and consumes a challenge once', () => {
  const storage = storageMock();
  const store = installRecoveryChallengeStore(storage);
  const challenge = store.issue('a'.repeat(64), 'signup', 100);
  assert.equal(store.consume(challenge.nonce, 'a'.repeat(64), 'signup', 101)?.nonce, challenge.nonce);
  assert.equal(store.consume(challenge.nonce, 'a'.repeat(64), 'signup', 101), null);
  assert.equal(storage.transactions, 2);
});

test('challenge consumption rejects wrong account, purpose and expiry without deleting it', () => {
  const storage = storageMock();
  const store = installRecoveryChallengeStore(storage);
  const challenge = store.issue('b'.repeat(64), 'recover', 200);
  assert.equal(store.consume(challenge.nonce, 'a'.repeat(64), 'recover', 201), null);
  assert.equal(store.consume(challenge.nonce, 'b'.repeat(64), 'signup', 201), null);
  assert.equal(store.consume(challenge.nonce, 'b'.repeat(64), 'recover', 501), null);
  assert.equal(store.consume(challenge.nonce, 'b'.repeat(64), 'recover', 201)?.nonce, challenge.nonce);
});
