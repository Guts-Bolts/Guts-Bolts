// Recovery-key proof primitives shared by signup and recovery.
// The client keeps the Ed25519 private key; the server stores only the public key.
// Callers must atomically persist/consume challenge IDs, rate-limit requests, and
// reject challenges that have already been used.
const enc = new TextEncoder();
const hex = (bytes) => Array.from(bytes, (b) => b.toString(16).padStart(2, '0')).join('');
const unhex = (value) => {
  if (typeof value !== 'string' || !/^[a-f0-9]+$/i.test(value) || value.length % 2) return null;
  const bytes = new Uint8Array(value.length / 2);
  for (let i = 0; i < bytes.length; i++) bytes[i] = parseInt(value.slice(i * 2, i * 2 + 2), 16);
  return bytes;
};

export const RECOVERY_KEY_VERSION = 1;
export const RECOVERY_PURPOSES = Object.freeze(['signup', 'recover', 'rotate']);
export const RECOVERY_CHALLENGE_TTL_SECONDS = 300;

export function isRecoveryPublicKey(value) { return unhex(value)?.length === 32; }
export function isRecoverySignature(value) { return unhex(value)?.length === 64; }

export function recoveryChallengeMessage({ accountId, nonce, purpose, issuedAt, expiresAt }) {
  if (typeof accountId !== 'string' || !/^[a-f0-9]{64}$/i.test(accountId)) throw new TypeError('Invalid recovery account identifier');
  if (!isRecoveryPublicKey(nonce)) throw new TypeError('Invalid recovery challenge nonce');
  if (!RECOVERY_PURPOSES.includes(purpose)) throw new TypeError('Invalid recovery challenge purpose');
  if (!Number.isSafeInteger(issuedAt) || !Number.isSafeInteger(expiresAt) || expiresAt <= issuedAt || expiresAt - issuedAt > RECOVERY_CHALLENGE_TTL_SECONDS) throw new TypeError('Invalid recovery challenge timestamps');
  return `gutsandbolts:recovery:v${RECOVERY_KEY_VERSION}\naccount:${accountId.toLowerCase()}\npurpose:${purpose}\nissued:${issuedAt}\nexpires:${expiresAt}\nnonce:${nonce.toLowerCase()}`;
}

export function createRecoveryChallenge(accountId, purpose, now = Math.floor(Date.now() / 1000)) {
  if (!RECOVERY_PURPOSES.includes(purpose)) throw new TypeError('Invalid recovery challenge purpose');
  if (!Number.isSafeInteger(now) || now < 0) throw new TypeError('Invalid timestamp');
  const nonce = hex(crypto.getRandomValues(new Uint8Array(32)));
  const challenge = { accountId: accountId.toLowerCase(), nonce, purpose, issuedAt: now, expiresAt: now + RECOVERY_CHALLENGE_TTL_SECONDS };
  return { ...challenge, message: recoveryChallengeMessage(challenge) };
}

export async function verifyRecoveryProof(publicKeyHex, signatureHex, challenge, now = Math.floor(Date.now() / 1000)) {
  if (!isRecoveryPublicKey(publicKeyHex) || !isRecoverySignature(signatureHex) || !challenge || !Number.isSafeInteger(now)) return false;
  if (!RECOVERY_PURPOSES.includes(challenge.purpose) || !Number.isSafeInteger(challenge.issuedAt) || !Number.isSafeInteger(challenge.expiresAt) || challenge.expiresAt <= now || challenge.issuedAt > now + 30 || challenge.expiresAt <= challenge.issuedAt || challenge.expiresAt - challenge.issuedAt > RECOVERY_CHALLENGE_TTL_SECONDS) return false;
  try {
    const key = await crypto.subtle.importKey('raw', unhex(publicKeyHex), { name: 'Ed25519' }, false, ['verify']);
    return await crypto.subtle.verify({ name: 'Ed25519' }, key, unhex(signatureHex), enc.encode(recoveryChallengeMessage(challenge)));
  } catch { return false; }
}
