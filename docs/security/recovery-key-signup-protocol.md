# Recovery keys: how they work

A recovery key gets a player back into their account when they lose their password, even
with no email. This is the "Mandatory Signup Recovery-Key Verification" part of the account
security plan (`docs/security/account-security-audit.md`). The rules every part follows are
in `docs/signup-recovery-key-policy.md`.

**Status:** built for the website, the Cloudflare server, the C++ server and the Player app's
sign-up. Not mandatory yet: older apps can still sign up without a key until
`RECOVERY_KEY_REQUIRED=1` (Cloudflare) / `GB_RECOVERY_KEY_REQUIRED=1` (C++ server) is set.

## The key

- 20 random bytes (160 bits), shown as 36 letters and digits in 9 groups of 4, like
  `0WA2-2BHV-91AP-4VVW-H6BA-7C5X-SBBY-9WFY-50EA`. Crockford's base32 (no I, L, O, U), and
  typing O for 0 or I/L for 1 is fixed up.
- The last group is a check (the first 20 bits of the public key), so a typo is caught on the
  device before anything is sent.
- The bytes become a **separate** Ed25519 key pair: seed = BLAKE2b-256(`gutsandbolts:recovery-key:v1`
  + bytes), then Monocypher's `crypto_eddsa_key_pair`, exactly like account keys. It is not the
  account key, not the password and not the key backup.
- Only the **public half** ever reaches a server (`recoveryPublicKey` in the user record). The key
  itself only lives in the page's / app's memory, and is wiped once it's sent. Never in
  localStorage, IndexedDB, logs, tickets or backups.
- Same code in three places, checked against one fixed test vector in both test suites:
  `website/app/recoverykey.js` (website + Cloudflare server), `src/core/RecoveryKey.h` (apps + C++ server).

## What a key signs

Every proof is a signature over these lines, so it can't be moved to another account, device,
username, purpose or challenge:

```
gutsandbolts:recovery:v1
purpose:<signup | rotate | recover>
account:<the account id>
device:<the device asking, or ->
username:<lower-case username, or ->
key:<the recovery public key>
nonce:<challenge nonce, or ->
expires:<challenge expiry, or 0>
```

## Signing up (`account.signup`)

1. The page/app makes a key and shows it once: download as a file, copy, or write it down, with
   a plain warning and an "I understand nobody can get it back" tick box.
2. The key is hidden and the player types **3 random groups** back (never the check group), or
   opens the saved file. Only then is the account made. Closing the window means no account.
3. `account.signup` gets two more args: `recoveryKey` (public half) and `recoveryProof`
   (purpose `signup`, account = device = this device, username = the name being signed up).
4. Because it's the normal `account.signup`, everything that guards sign-ups still applies:
   the website's "are you a person" check, the rate limits, and Farm Guard (#458).
5. If an error comes back (name taken, bot check closed), the same key is kept in memory for the
   retry, so nobody ends up with two saved keys.

## Adding or replacing a key (`account.recoveryKey.set`)

For players who signed up before recovery keys. Needs the password (and the authenticator code
if it's on), plus a proof from the new key (purpose `rotate`). Replacing kills the old key at once.
The player gets a notification, and an email if they have one. Offered once after logging in on
the website ("Not now" waits a week), and in Account Settings. Never forced.

## Recovering (`account.recover.start` → `account.recover.finish`)

1. `start` (username) gives a one-use challenge bound to the account **and this device**, good
   for 5 minutes. A new `start` replaces the device's older challenge.
2. `finish` (username, nonce, proof, new salt/auth/key backup): the challenge is taken out first,
   so a wrong proof uses it up (no retries on one challenge). The proof must be purpose `recover`
   with the same account, device, key, nonce and expiry.
3. On success it works like a password reset: **the account ID never changes**; this device's
   key becomes the account's signing key (`keys` / aliases), every other device is logged out
   (`keyRevoked`), and the new password is set. The recovery key keeps working.
4. The player gets a notification, and an email if they have one (just to let them know; email
   is never needed to recover).
5. Not for the Guts account, deleted accounts, or a device that's already signed in.

## Limits

| Request | Per account / device | Per IP | Every try counts? |
|---|---|---|---|
| `account.recover.start` | 10 an hour | 30 | yes |
| `account.recover.finish` | 10 an hour | 30 | yes |
| `account.recoveryKey.set` | 6 an hour (3 for new accounts) | 20 | yes |

There's deliberately **no** per-account lock: guessing a 160-bit key is hopeless anyway, and a
lock would let a bully lock someone out of their own recovery. `account.recover.start` also
needs the website's "are you a person" check, like sign-up.

## What staff can do

Nothing that skips the signature. There is no staff button that uses or resets a recovery key,
and the ticket reset (after #460) refuses accounts that have one.

## Not done yet

- The Player app can't add a key to an existing account or recover yet: it points players to
  the website (Account Settings / Recover my account).
- Turning on `RECOVERY_KEY_REQUIRED` once enough players have an app that makes keys.
- Per-device keys and "log out everywhere" (plan PR 5) would let recovery show a device list.
- Security events page (plan PR 2) would list "recovery key made / used".
