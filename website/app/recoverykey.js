// Recovery keys: the text a player saves at sign-up, and the messages it signs.
// Shared by the website (gb.js), the Cloudflare server (worker/recovery-key.js) and its
// tests. src/core/RecoveryKey.h does exactly the same for the apps and the C++ server.
//
// A recovery key is 20 random bytes (160 bits), written as 36 letters and digits in
// 9 groups of 4, like  7K3M-Q9XA-...  The last group is a check, so a typo is caught
// on the device before anything is sent. The bytes are turned into a separate Ed25519
// key pair (BLAKE2b of a fixed label + the bytes is the seed). Only the public half ever
// goes to the server. It is NOT the account key and NOT the password.
//
// Nothing here touches the network or storage: the key only lives in the page's memory.

export const RECOVERY_KEY_VERSION = 1;
export const RECOVERY_ENTROPY_BYTES = 20;
export const RECOVERY_GROUPS = 9;          // 8 groups of key + 1 group of check
export const RECOVERY_PURPOSES = Object.freeze(['signup', 'recover', 'rotate']);
// Crockford's base32: no I, L, O or U, so it is hard to misread.
const ALPHABET = '0123456789ABCDEFGHJKMNPQRSTVWXYZ';
const SEED_LABEL = 'gutsandbolts:recovery-key:v1';

const enc = new TextEncoder();
const isHex = (s, n) => typeof s === 'string' && s.length === n && /^[0-9a-f]+$/.test(s);

// The bytes the seed is hashed from: label + entropy. (seed = BLAKE2b-256 of these)
export function recoverySeedInput(entropy) {
  const label = enc.encode(SEED_LABEL), out = new Uint8Array(label.length + entropy.length);
  out.set(label, 0); out.set(entropy, label.length);
  return out;
}

function toBase32(bytes) {
  let bits = 0, value = 0, out = '';
  for (const b of bytes) {
    value = (value << 8) | b; bits += 8;
    while (bits >= 5) { out += ALPHABET[(value >>> (bits - 5)) & 31]; bits -= 5; }
  }
  if (bits > 0) out += ALPHABET[(value << (5 - bits)) & 31];
  return out;
}
function fromBase32(text) {
  const out = [];
  let bits = 0, value = 0;
  for (const ch of text) {
    const v = ALPHABET.indexOf(ch);
    if (v < 0) return null;
    value = ((value << 5) | v) & 0xffff; bits += 5;
    if (bits >= 8) { out.push((value >>> (bits - 8)) & 255); bits -= 8; }
  }
  return new Uint8Array(out);
}

// The check group: the first 20 bits of the public key, as 4 letters.
function checkGroup(pub) {
  const v = (pub[0] << 12) | (pub[1] << 4) | (pub[2] >>> 4);
  let s = '';
  for (let i = 3; i >= 0; i--) s += ALPHABET[(v >>> (i * 5)) & 31];
  return s;
}

// 20 bytes + its public key -> "XXXX-XXXX-...-XXXX" (9 groups).
export function formatRecoveryKey(entropy, pub) {
  if (!(entropy instanceof Uint8Array) || entropy.length !== RECOVERY_ENTROPY_BYTES) throw new TypeError('Bad recovery key');
  const text = toBase32(entropy) + checkGroup(pub);
  return text.match(/.{4}/g).join('-');
}

// What someone typed (any case, spaces or dashes, O for 0, I/L for 1) -> the 36 letters, or null.
export function cleanRecoveryText(text) {
  const s = String(text || '').toUpperCase().replace(/[\s-]/g, '').replace(/O/g, '0').replace(/[IL]/g, '1');
  return s.length === RECOVERY_GROUPS * 4 && [...s].every((c) => ALPHABET.includes(c)) ? s : null;
}

// Typed text -> { entropy, check } (the check is compared once the key pair is made), or null.
export function parseRecoveryKey(text) {
  const s = cleanRecoveryText(text);
  if (!s) return null;
  const entropy = fromBase32(s.slice(0, 32));
  if (!entropy || entropy.length !== RECOVERY_ENTROPY_BYTES) return null;
  return { entropy, check: s.slice(32) };
}
export const recoveryCheckMatches = (check, pub) => check === checkGroup(pub);

// The groups of a key (1-based), for "type groups 2, 5 and 8".
export function recoveryGroups(text) {
  const s = cleanRecoveryText(text);
  return s ? s.match(/.{4}/g) : [];
}
// Three different groups to ask for (never the check group, so it is about the key itself).
export function pickGroupsToAsk(random = Math.random) {
  const picks = new Set();
  while (picks.size < 3) picks.add(1 + Math.floor(random() * (RECOVERY_GROUPS - 1)));
  return [...picks].sort((a, b) => a - b);
}
// Do the typed groups match? (typed: { 2: 'ABCD', ... })
export function groupsMatch(text, typed) {
  const groups = recoveryGroups(text);
  const keys = Object.keys(typed || {});
  return groups.length > 0 && keys.length > 0 && keys.every((k) => {
    const want = groups[Number(k) - 1], got = cleanGroup(typed[k]);
    return !!want && got === want;
  });
}
function cleanGroup(s) {
  return String(s || '').toUpperCase().replace(/[\s-]/g, '').replace(/O/g, '0').replace(/[IL]/g, '1');
}

// The text a recovery key signs. Every field is bound, so a proof can't be moved to another
// account, device, username, purpose or challenge.
//   signup:  account = device = the new account's id, username = the name being signed up
//   rotate:  account = the account, device = '-', key = the NEW public key
//   recover: account = the account, device = the device asking, nonce/expires = the challenge
export function recoveryProofMessage({ purpose, account, device = '-', username = '-', key, nonce = '-', expires = 0 }) {
  if (!RECOVERY_PURPOSES.includes(purpose)) throw new TypeError('Bad recovery purpose');
  if (!isHex(account, 64) || !isHex(key, 64)) throw new TypeError('Bad recovery account or key');
  if (device !== '-' && !isHex(device, 64)) throw new TypeError('Bad recovery device');
  if (nonce !== '-' && !isHex(nonce, 64)) throw new TypeError('Bad recovery nonce');
  if (!Number.isSafeInteger(expires) || expires < 0) throw new TypeError('Bad recovery expiry');
  return 'gutsandbolts:recovery:v' + RECOVERY_KEY_VERSION + '\npurpose:' + purpose + '\naccount:' + account + '\ndevice:' + device
    + '\nusername:' + (username === '-' ? '-' : String(username).toLowerCase()) + '\nkey:' + key + '\nnonce:' + nonce + '\nexpires:' + expires;
}

// The file the website offers to save. It holds the key itself (that's the point: it works
// without the password), so it says so in plain words.
export function recoveryFileText(username, keyText) {
  return 'Guts&Bolts recovery key\n'
    + '=======================\n\n'
    + 'Username: ' + username + '\n'
    + 'Recovery key: ' + keyText + '\n'
    + 'Made: ' + new Date().toISOString().slice(0, 10) + '\n\n'
    + 'Keep this file private. Anyone who has this key can take over your account.\n'
    + 'Guts&Bolts staff can NOT see it, and can NOT get it back for you if you lose it.\n'
    + 'Use it at gutsandbolts.net/app/#/recover if you lose your password.\n'
    + 'Format: GutsAndBoltsRecoveryKey v1\n';
}
// Find a recovery key inside a saved file (or anything pasted).
export function recoveryKeyFromFile(text) {
  const m = /Recovery key:\s*([0-9A-Za-z][0-9A-Za-z -]{34,60})/.exec(String(text || ''));
  const s = cleanRecoveryText(m ? m[1].trim().split(/\s{2,}|\r|\n/)[0] : text);
  return s ? s.match(/.{4}/g).join('-') : null;
}
