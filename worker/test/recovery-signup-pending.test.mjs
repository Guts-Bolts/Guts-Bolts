import test from 'node:test';
import assert from 'node:assert/strict';
import { DatabaseSync } from 'node:sqlite';
import { installPendingSignupStore, PENDING_TTL_SECONDS } from '../recovery-signup-pending.js';

function storageForTest() {
  const db = new DatabaseSync(':memory:');
  return {
    sql: { exec(query, ...args) {
      if (!args.length && query.includes(';')) { db.exec(query); return []; }
      const stmt = db.prepare(query);
      if (/^\s*select/i.test(query)) return stmt.all(...args);
      return stmt.run(...args);
    } },
    transactionSync(fn) {
      db.exec('BEGIN IMMEDIATE');
      try { const out = fn(); db.exec('COMMIT'); return out; }
      catch (error) { db.exec('ROLLBACK'); throw error; }
    },
    close() { db.close(); },
  };
}
const account = 'a'.repeat(64);
const record = { username: 'TestPlayer', salt: 'b'.repeat(64), pwHash: 'c'.repeat(64), keyBlob: 'd'.repeat(208), recoveryPublicKey: 'e'.repeat(64) };

test('pending signup is bound to originating device and expires', () => {
  const storage = storageForTest();
  try {
    const pending = installPendingSignupStore(storage);
    const created = pending.create(account, record, 100);
    assert.equal(created.expiresAt, 100 + PENDING_TTL_SECONDS);
    assert.equal(pending.get(created.pendingId, account, 101)?.username, record.username);
    assert.equal(pending.get(created.pendingId, 'f'.repeat(64), 101), null);
    assert.equal(pending.get(created.pendingId, account, created.expiresAt), null);
  } finally { storage.close(); }
});

test('consume removes pending record exactly once', () => {
  const storage = storageForTest();
  try {
    const pending = installPendingSignupStore(storage);
    const created = pending.create(account, record, 500);
    assert.equal(pending.consume(created.pendingId, account, 501)?.username, record.username);
    assert.equal(pending.consume(created.pendingId, account, 501), null);
    assert.equal(pending.get(created.pendingId, account, 501), null);
  } finally { storage.close(); }
});

test('invalid record inputs rejected and expired records cleaned on creation', () => {
  const storage = storageForTest();
  try {
    const pending = installPendingSignupStore(storage);
    assert.throws(() => pending.create('invalid', record, 10), TypeError);
    assert.throws(() => pending.create(account, {}, 10), TypeError);
    const expired = pending.create(account, record, 10);
    const fresh = pending.create(account, record, expired.expiresAt);
    assert.equal(pending.get(expired.pendingId, account, expired.expiresAt), null);
    assert.ok(pending.get(fresh.pendingId, account, fresh.createdAt));
  } finally { storage.close(); }
});
