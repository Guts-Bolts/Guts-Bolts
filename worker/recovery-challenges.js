// Durable, single-use recovery challenges. The nonce is also the challenge ID.
// Challenges are account- and purpose-bound and consumed inside a storage transaction.
import { createRecoveryChallenge, RECOVERY_CHALLENGE_TTL_SECONDS, RECOVERY_PURPOSES } from './recovery-key.js';

export function installRecoveryChallengeStore(storage) {
  storage.sql.exec(`CREATE TABLE IF NOT EXISTS gb_recovery_challenges (
    nonce TEXT PRIMARY KEY,
    account_id TEXT NOT NULL,
    purpose TEXT NOT NULL,
    issued_at INTEGER NOT NULL,
    expires_at INTEGER NOT NULL,
    message TEXT NOT NULL
  )`);
  return {
    issue(accountId, purpose, now = Math.floor(Date.now() / 1000)) {
      if (!RECOVERY_PURPOSES.includes(purpose)) throw new TypeError('Invalid recovery purpose');
      const challenge = createRecoveryChallenge(accountId, purpose, now);
      storage.sql.exec('DELETE FROM gb_recovery_challenges WHERE expires_at <= ?', now);
      storage.sql.exec('INSERT INTO gb_recovery_challenges (nonce, account_id, purpose, issued_at, expires_at, message) VALUES (?, ?, ?, ?, ?, ?)',
        challenge.nonce, challenge.accountId, challenge.purpose, challenge.issuedAt, challenge.expiresAt, challenge.message);
      return challenge;
    },
    consume(nonce, accountId, purpose, now = Math.floor(Date.now() / 1000)) {
      if (typeof nonce !== 'string' || typeof accountId !== 'string' || !RECOVERY_PURPOSES.includes(purpose) || !Number.isSafeInteger(now)) return null;
      let consumed = null;
      storage.transactionSync(() => {
        const rows = storage.sql.exec('SELECT nonce, account_id, purpose, issued_at, expires_at, message FROM gb_recovery_challenges WHERE nonce = ?', nonce);
        const row = rows && rows[0];
        if (!row || row.account_id !== accountId.toLowerCase() || row.purpose !== purpose || row.expires_at <= now || row.issued_at > now + 30 || row.expires_at - row.issued_at > RECOVERY_CHALLENGE_TTL_SECONDS) return;
        storage.sql.exec('DELETE FROM gb_recovery_challenges WHERE nonce = ?', nonce);
        consumed = { accountId: row.account_id, nonce: row.nonce, purpose: row.purpose, issuedAt: row.issued_at, expiresAt: row.expires_at, message: row.message };
      });
      return consumed;
    },
  };
}
