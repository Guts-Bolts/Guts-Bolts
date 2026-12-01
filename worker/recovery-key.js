// Recovery keys on the Cloudflare server (src/server/ServerAccounts.cpp has the same rules).
// The player keeps the recovery key; the server only ever gets its PUBLIC half, and checks
// proofs signed with it using the same Monocypher signatures as account keys (so the check
// is instant and runs inside the normal request path: bot check, rate limits, Farm Guard).
// The text format and the signed message live in website/app/recoverykey.js, shared with
// the website so both sides build byte-for-byte the same message.
import { recoveryProofMessage, RECOVERY_PURPOSES } from '../website/app/recoverykey.js';

export { recoveryProofMessage, RECOVERY_PURPOSES };
export const RECOVERY_CHALLENGE_TTL_SECONDS = 300;   // a "recover my account" challenge lasts 5 minutes

const hex64 = /^[0-9a-f]{64}$/, hex128 = /^[0-9a-f]{128}$/;
export const isRecoveryPublicKey = (v) => typeof v === 'string' && hex64.test(v);
export const isRecoverySignature = (v) => typeof v === 'string' && hex128.test(v);

// verify(publicKeyHex, message, signatureHex) is server.js's Monocypher check.
// Never throws; anything malformed is simply "no".
export function recoveryProofOk(verify, fields, signature) {
  if (!isRecoveryPublicKey(fields && fields.key) || !isRecoverySignature(signature)) return false;
  let message;
  try { message = recoveryProofMessage(fields); } catch { return false; }
  return verify(fields.key, message, signature) === true;
}
