import test from 'node:test';
import assert from 'node:assert/strict';
import { DatabaseSync } from 'node:sqlite';
import { installRecoveryChallengeStore } from '../recovery-challenges.js';
import { makeServer } from './helpers.mjs';

function storageForTest() {
  const db = new DatabaseSync(':memory:');
  return {
    sql: {
      exec(query, ...args) {
        if (!args.length && query.includes(';')) { db.exec(query); return []; }
        const statement = db.prepare(query);
        if (/^\s*select/i.test(query)) return statement.all(...args);
        statement.run(...args);
        return [];
      },
    },
    transactionSync(fn) {
      db.exec('BEGIN IMMEDIATE');
      try { const result = fn(); db.exec('COMMIT'); return result; }
      catch (error) { db.exec('ROLLBACK'); throw error; }
    },
    close() { db.close(); },
  };
}

test('challenge lookup is non-consuming so proof can be checked before atomic consumption', () => {
  const storage = storageForTest();
  try {
    const store = installRecoveryChallengeStore(storage);
    const challenge = store.issue('f'.repeat(64), 'signup', 1000);
    assert.equal(store.get(challenge.nonce, 'f'.repeat(64), 'signup', 1001)?.nonce, challenge.nonce);
    assert.equal(store.get(challenge.nonce, 'a'.repeat(64), 'signup', 1001), null);
    assert.equal(store.get(challenge.nonce, 'f'.repeat(64), 'recover', 1001), null);
    assert.equal(store.get(challenge.nonce, 'f'.repeat(64), 'signup', 1301), null);
    assert.equal(store.consume(challenge.nonce, 'f'.repeat(64), 'signup', 1001)?.nonce, challenge.nonce);
  } finally { storage.close(); }
});

test('issues, binds, and consumes a challenge once using SQLite', () => {
  const storage = storageForTest();
  try {
    const store = installRecoveryChallengeStore(storage);
    const challenge = store.issue('a'.repeat(64), 'signup', 100);
    assert.equal(store.consume(challenge.nonce, 'a'.repeat(64), 'signup', 101)?.nonce, challenge.nonce);
    assert.equal(store.consume(challenge.nonce, 'a'.repeat(64), 'signup', 101), null);
  } finally { storage.close(); }
});

test('rejects wrong account, purpose and expired challenge without consuming valid row', () => {
  const storage = storageForTest();
  try {
    const store = installRecoveryChallengeStore(storage);
    const challenge = store.issue('b'.repeat(64), 'recover', 200);
    assert.equal(store.consume(challenge.nonce, 'a'.repeat(64), 'recover', 201), null);
    assert.equal(store.consume(challenge.nonce, 'b'.repeat(64), 'signup', 201), null);
    assert.equal(store.consume(challenge.nonce, 'b'.repeat(64), 'recover', 501), null);
    assert.equal(store.consume(challenge.nonce, 'b'.repeat(64), 'recover', 201)?.nonce, challenge.nonce);
  } finally { storage.close(); }
});

test('invalid requests rejected and expired rows cleaned during issuance', () => {
  const storage = storageForTest();
  try {
    const store = installRecoveryChallengeStore(storage);
    assert.throws(() => store.issue('invalid', 'signup', 10), TypeError);
    assert.throws(() => store.issue('c'.repeat(64), 'email', 10), TypeError);
    const expired = store.issue('d'.repeat(64), 'rotate', 100);
    const next = store.issue('d'.repeat(64), 'rotate', 401);
    assert.equal(store.consume(expired.nonce, 'd'.repeat(64), 'rotate', 401), null);
    assert.ok(store.consume(next.nonce, 'd'.repeat(64), 'rotate', 402));
  } finally { storage.close(); }
});

test('Durable Object installs challenge storage at startup', () => {
  const server = makeServer();
  const challenge = server.recoveryChallenges.issue('e'.repeat(64), 'signup');
  assert.equal(server.recoveryChallenges.consume(challenge.nonce, 'e'.repeat(64), 'signup')?.nonce, challenge.nonce);
  assert.equal(server.recoveryChallenges.consume(challenge.nonce, 'e'.repeat(64), 'signup'), null);
});
