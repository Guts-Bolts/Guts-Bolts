// One-use "recover my account" challenges (src/server/ServerAccounts.cpp keeps the same in memory).
// A challenge is bound to the account, the device that asked, the purpose and a 5-minute expiry,
// and is deleted the moment it is used (right or wrong), so it can't be replayed or retried.
// Only random nonces and ids are stored here: never a key or a proof.
import { RECOVERY_CHALLENGE_TTL_SECONDS, RECOVERY_PURPOSES } from './recovery-key.js';

const ID = /^[0-9a-f]{64}$/;
const hex = (bytes) => Array.from(bytes, (b) => b.toString(16).padStart(2, '0')).join('');

export function installRecoveryChallengeStore(storage) {
  storage.sql.exec(`CREATE TABLE IF NOT EXISTS gb_recovery_challenges (
    nonce TEXT PRIMARY KEY,
    account_id TEXT NOT NULL,
    device_id TEXT NOT NULL,
    purpose TEXT NOT NULL,
    issued_at INTEGER NOT NULL,
    expires_at INTEGER NOT NULL
  )`);
  const okArgs = (account, device, purpose, now) => typeof account === 'string' && ID.test(account) && typeof device === 'string'
    && ID.test(device) && RECOVERY_PURPOSES.includes(purpose) && Number.isSafeInteger(now) && now >= 0;
  return {
    // A new challenge. The device's older challenges for this account stop working.
    issue(account, device, purpose, now = Math.floor(Date.now() / 1000)) {
      if (!okArgs(account, device, purpose, now)) throw new TypeError('Invalid recovery challenge request');
      const nonce = hex(crypto.getRandomValues(new Uint8Array(32)));
      const c = { nonce, account, device, purpose, issuedAt: now, expiresAt: now + RECOVERY_CHALLENGE_TTL_SECONDS };
      storage.transactionSync(() => {
        storage.sql.exec('DELETE FROM gb_recovery_challenges WHERE expires_at <= ? OR (account_id = ? AND device_id = ?)', now, account, device);
        storage.sql.exec('INSERT INTO gb_recovery_challenges (nonce, account_id, device_id, purpose, issued_at, expires_at) VALUES (?, ?, ?, ?, ?, ?)',
          nonce, account, device, purpose, c.issuedAt, c.expiresAt);
      });
      return c;
    },
    // Take a challenge out (it's gone after this, whatever happens next). null if it doesn't match.
    take(nonce, account, device, purpose, now = Math.floor(Date.now() / 1000)) {
      if (typeof nonce !== 'string' || !ID.test(nonce) || !okArgs(account, device, purpose, now)) return null;
      let out = null;
      storage.transactionSync(() => {
        const rows = storage.sql.exec('SELECT nonce, account_id, device_id, purpose, issued_at, expires_at FROM gb_recovery_challenges WHERE nonce = ?', nonce);
        const row = rows && (rows.toArray ? rows.toArray()[0] : rows[0]);
        if (!row) return;
        storage.sql.exec('DELETE FROM gb_recovery_challenges WHERE nonce = ?', nonce);
        if (row.account_id !== account || row.device_id !== device || row.purpose !== purpose || row.expires_at <= now
          || row.expires_at - row.issued_at > RECOVERY_CHALLENGE_TTL_SECONDS) return;
        out = { nonce: row.nonce, account, device, purpose, issuedAt: row.issued_at, expiresAt: row.expires_at };
      });
      return out;
    },
  };
}
