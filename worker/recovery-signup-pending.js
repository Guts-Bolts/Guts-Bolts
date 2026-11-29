// Short-lived pending signup records. These are not public user accounts.
// Finalization must re-check username availability and consume this record without
// yielding between proof verification and account creation.
const ACCOUNT_ID = /^[a-f0-9]{64}$/i;
const PENDING_TTL_SECONDS = 900;
const hex = (bytes) => Array.from(bytes, (b) => b.toString(16).padStart(2, '0')).join('');

function validRecord(record) {
  return record && typeof record === 'object' && !Array.isArray(record)
    && typeof record.username === 'string' && typeof record.salt === 'string'
    && typeof record.pwHash === 'string' && typeof record.keyBlob === 'string'
    && typeof record.recoveryPublicKey === 'string';
}

export function installPendingSignupStore(storage) {
  storage.sql.exec(`CREATE TABLE IF NOT EXISTS gb_pending_signups (
    pending_id TEXT PRIMARY PRIMARY KEY,
    device_account TEXT NOT NULL,
    created_at INTEGER NOT NULL,
    expires_at INTEGER NOT NULL,
    payload TEXT NOT NULL
  )`.replace('PRIMARY PRIMARY KEY', 'PRIMARY KEY'));
  return {
    create(deviceAccount, record, now = Math.floor(Date.now() / 1000)) {
      if (typeof deviceAccount !== 'string' || !ACCOUNT_ID.test(deviceAccount) || !validRecord(record)
          || !Number.isSafeInteger(now) || now < 0) throw new TypeError('Invalid pending signup');
      const pendingId = hex(crypto.getRandomValues(new Uint8Array(32)));
      storage.transactionSync(() => {
        storage.sql.exec('DELETE FROM gb_pending_signups WHERE expires_at <= ?', now);
        storage.sql.exec('INSERT INTO gb_pending_signups (pending_id, device_account, created_at, expires_at, payload) VALUES (?, ?, ?, ?, ?)',
          pendingId, deviceAccount.toLowerCase(), now, now + PENDING_TTL_SECONDS, JSON.stringify(record));
      });
      return { pendingId, createdAt: now, expiresAt: now + PENDING_TTL_SECONDS };
    },
    get(pendingId, deviceAccount, now = Math.floor(Date.now() / 1000)) {
      if (typeof pendingId !== 'string' || !ACCOUNT_ID.test(pendingId) || typeof deviceAccount !== 'string'
          || !ACCOUNT_ID.test(deviceAccount) || !Number.isSafeInteger(now) || now < 0) return null;
      const rows = storage.sql.exec('SELECT pending_id, device_account, created_at, expires_at, payload FROM gb_pending_signups WHERE pending_id = ?', pendingId);
      const row = rows && rows[0];
      if (!row || row.device_account !== deviceAccount.toLowerCase() || row.expires_at <= now || row.created_at > now + 30
          || row.expires_at - row.created_at > PENDING_TTL_SECONDS) return null;
      let record;
      try { record = JSON.parse(row.payload); } catch { return null; }
      if (!validRecord(record)) return null;
      return { pendingId: row.pending_id, deviceAccount: row.device_account, createdAt: row.created_at, expiresAt: row.expires_at, ...record };
    },
    consume(pendingId, deviceAccount, now = Math.floor(Date.now() / 1000)) {
      let consumed = null;
      storage.transactionSync(() => {
        const record = this.get(pendingId, deviceAccount, now);
        if (!record) return;
        storage.sql.exec('DELETE FROM gb_pending_signups WHERE pending_id = ?', pendingId);
        consumed = record;
      });
      return consumed;
    },
    cleanup(now = Math.floor(Date.now() / 1000)) {
      const result = storage.sql.exec('DELETE FROM gb_pending_signups WHERE expires_at <= ?', now);
      return result;
    },
  };
}

export { PENDING_TTL_SECONDS };
