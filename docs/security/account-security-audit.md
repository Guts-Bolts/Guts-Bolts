# Account security audit (Phase 0)

**Date:** 2026-12-01 · **Code checked:** `main` at `450db7a`, plus open PRs #454 and #458
**Plan:** Account Security, Recovery, Account Switching & Signup Modernization Plan (Phase 0)
**What this is:** a map of how accounts work today, what is risky, how to move existing
players over safely, and the order to build things in. **No login, password, key or
database code was changed** to write this.

---

## 1. The short version

Guts&Bolts accounts are built on a good idea: **your account is a cryptographic key**, and
your password never leaves your device. That part is solid and should be kept.

The weak spots are around it:

1. **You can't log other devices out.** Every browser or app that ever logs in gets a copy
   of the same account key, and keeps it forever. Changing your password does not kick them
   out. Only a full "forgot password" reset does.
2. **"Forgot password" skips the authenticator app.** If someone gets into your email, they
   can take your account even if you turned on the authenticator app.
3. **Support-ticket resets run on trust.** Staff press a button when they "feel sure" the
   person owns the account. The reset code is also kept in the ticket in plain text.
4. **Changing your email doesn't need your password** (unless email two-step is on). Someone
   with a stolen device key can swap the email and lock the real owner out for good.
5. **Ad and payment scripts run on the same pages as login.** If one of them went bad, it
   could ask the page to act as you.
6. **Nothing tells you when something important changes** (new password, email removed,
   authenticator turned off), and there is no "recent security activity" list.
7. **PR #454 (recovery keys) is a good start but not finished.** Details in section 5.

None of these needs a protocol change to start fixing. Section 7 lists the order.

---

## 2. How accounts work today

### 2.1 The pieces

| Piece | What it is | Where it lives |
|---|---|---|
| **Account key** | An Ed25519 key pair (Monocypher). Its public half *is* the account ID (64 hex). | Browser: `localStorage gb.key`, encrypted with a non-extractable AES key kept in IndexedDB (`website/app/gb.js`). Apps: `account.key` file, plain hex (`src/core/Account.cpp`). |
| **Password** | Never sent anywhere. Turned into two values on the device with **Argon2id (32 MB, 3 passes, 1 lane, 16-byte salt)**. | Device only. |
| **lock** (first half of Argon2 output) | Encrypts the account key into the **key backup** ("keyBlob", XChaCha20-Poly1305). | Device only. |
| **auth** (second half) | Proves you know the password. | Sent to the server at login. Server stores `pwHash = BLAKE2b(auth)`. |
| **keyBlob** | The account key, locked with `lock`. 104 bytes. | Server, in the user record. Handed back only after a correct `auth` (and 2FA). |
| **pwSalt** | Random 16 bytes per account. | Server. Anyone can ask for it (`account.salt`). |
| **Email codes** | 6 digits, 15 minutes, 5 tries, one email a minute, 8 a day. Stored as a hash. | Server (`u.codes`). |
| **Authenticator app** | TOTP, 6 digits, 30 s, ±1 step, a used step can't be reused (`totpLast`). | Server (`u.totpSecret`, plain base32). |
| **Recovery key** (PR #454 only) | A second, separate Ed25519 key pair. Only the public half goes to the server. | Not on `main` yet. |

All user data is one JSON blob per user in the Durable Object's SQLite table `users`
(`worker/server.js`). Supabase only gets activity, leaderboards and stats, **never** account
secrets (checked `supabase/migrations/`).

### 2.2 Every request is signed

There are no cookies or session tokens for logging in. Every request is
`{op, account, time, nonce, args, sig}` signed with the account key (`signedRequest` in
`gb.js`, `checkRequest` in `server.js`). The server checks the signature, refuses a clock
more than 10 minutes off, and refuses a nonce it has already seen. This is strong: there is
no token to steal from the network, and replays don't work.

The flip side: **whoever has the key is you, with no expiry.** "Logging in" just means
"getting a copy of the key". "Logging out" just means the browser forgets it. The server
has no list of logged-in devices.

### 2.3 The flows, step by step

**Sign up** (`account.signup`)
1. The browser/app already has a random account key (visitors get one straight away).
2. It makes a salt, runs Argon2id on the password, locks the key with `lock`.
3. Sends `salt`, `auth`, `keyBlob`, username. Server stores `BLAKE2b(auth)`, the salt and
   the blob, gives 100 welcome Bolts.
4. Website signup needs a Turnstile "are you a person" pass (when the site key is set).
   Rate limit: 3 an hour per device, 20 per IP.

**Log in** (`account.salt` then `account.login`)
1. Ask for the salt by username.
2. Run Argon2id, send `auth`.
3. 5 wrong passwords in 10 minutes locks that **username** for 10 minutes.
4. If the authenticator app is on, a code is needed. Else if email two-step is on, a code
   is emailed.
5. Server returns the keyBlob. The device unlocks it and from now on signs as the account.

**Change password** (`account.password`): needs the old `auth`. The device re-locks the
**same** key with the new password. Other devices keep working.

**Forgot password** (`account.forgot` then `account.reset`)
1. A 6-digit code goes to the verified email.
2. With the code, **the resetting device's own key becomes the account's key.** All older
   keys are cut off (`u.keys = [me.id]`, `keyRevoked`). The account ID stays the same; the
   server maps the new key to it (`aliases`). Login after that returns `keyAccount`, the
   newest key.
3. Authenticator app and email two-step are **not** asked for.

**Support ticket reset** (`support.send`, `admin.ticketReset`)
1. Anyone, even a guest, can open an "I forgot my password" ticket naming any username.
2. Any staff member can press "make a reset code". The code shows up in the ticket for the
   device that sent it, and works for 24 hours, only on that device.
3. The ticket record keeps the code in plain text (`tk.code`) until it is used.
4. The only guard is the comment in the code: "Only press this when you're sure the person
   really owns it."

**Email, two-step, authenticator**: adding an email sends a code to the new address.
Turning on the authenticator needs the password. Turning it off needs the password and a
code. Turning email two-step on/off needs the password.

**Delete account**: needs the password. Personal data goes, the username and number stay
reserved.

**Staff**: the official account (`env.OFFICIAL`, "Guts") plus anyone holding a `staff`
grant signed by it. Staff actions go in the staff log (`staffDid`).

**G&B as a sign-in provider**: G&B already runs its own OAuth-style "Connected apps"
server (`/api/oauth/*`, `CONNECT_APPS`), used by Lyreto's Studio MCP. Codes and tokens are
stored hashed, redirect URIs must match exactly. There is no PKCE. Note this is the
*opposite* direction from the plan's "Continue with Lyreto" (Lyreto signing people into G&B).

### 2.4 The two servers

The C++ server (`src/server/ServerAccounts.cpp`, `ServerSupport.cpp`, `ServerShield.cpp`)
copies these rules. Every fix below has to go in both, per `CLAUDE.md`.

### 2.5 Backups

- Cloudflare's own Durable Object storage (with its point-in-time restore).
- A daily cron (`worker/index.js scheduled`) calls `backupToR2()`: a gzip JSON dump of every
  table, **including `users`**, to the R2 bucket `guts-and-bolts-db-backups`, with a SHA-256
  manifest, kept 35 days.
- It refuses to run when the database is over 16 MB (`DB_BACKUP_MAX_BYTES`), and only logs
  an error.
- There is **no restore code and no record of a restore ever being tested**.

### 2.6 Tests and CI

- Worker tests (`worker/test/*.test.mjs`, run in CI "Tests"): `support.test.mjs`,
  `shield.test.mjs` and `security.test.mjs` touch accounts. There is no test file just for
  login, reset, two-step or lockout.
- CI on `main` right now: everything green except **Linux**, which fails on the WSL runner
  for an unrelated reason (no `glxinfo`). Secret scanning passes.
- PR #454: Tests, Linux, Windows green; app builds skipped.
- PR #458: Tests green; one Android run failed, a later one was skipped.

---

## 3. What is already good (keep it)

- The password never leaves the device. The server can't learn it, even from its own logs.
- Argon2id with a unique random salt per account.
- Signed requests with replay protection. No session cookie to steal.
- Email codes and connected-app tokens stored as hashes, not plain text.
- Wrong guesses count toward limits (`GUESSES`), and expensive requests are rate limited
  per account and per IP.
- Authenticator codes can't be replayed.
- A forgot-password reset really does cut off every old device.
- The browser key is encrypted at rest and never written in plain text.
- A strict-ish Content Security Policy, HSTS, no framing.
- Account deletion is careful about what goes and what stays.
- `docs/signup-recovery-key-policy.md` already states the rule "staff never bypass proof".

---

## 4. Findings, by priority

"Fix effort" is a rough guess. "Protocol change?" means older apps would need updating.

### High

**H1. No way to log out other devices.** Any device that ever logged in keeps the full
account key forever. A password change doesn't stop it. A lost laptop, a shared school
computer, or one moment of malicious script means permanent access until the owner does a
full email reset (which they may not be able to, see H2/H4).
*Fix:* give each device its own key that the account key approves, keep a list of them on
the server, and add "log out this device" and "log out everywhere". The server already has
`u.keys` and `aliases` for this. *Protocol change? Yes, done gradually (section 6).*

**H2. Email reset skips the authenticator app.** `account.reset` only asks for the email
code. Turning on the authenticator gives no extra protection against someone who gets
into your email.
*Fix:* when the authenticator is on, a reset also needs an authenticator code (or the
recovery key, once that exists). *Small, both servers. Protocol change? No.*

**H3. Support-ticket resets depend on staff's gut feeling.** Any staff member can make a
reset code for any account named in a guest ticket. No proof, no second person. It also
works on accounts with the authenticator on. The code sits in plain text in the ticket
store (and in the daily backups).
*Fix now:* only show the code once, store a hash, refuse ticket resets for accounts with
the authenticator or a recovery key on, and require a written reason. *Later:* replace the
button with a real proof flow (section 17 of the plan: signed challenge, verified email).
This matches the policy already written in `docs/signup-recovery-key-policy.md`.

**H4. Changing the email doesn't need the password.** `account.email` only asks for the
password if email two-step is on. Anyone holding the key (see H1) can quietly change the
email, then the real owner can't use "forgot password" any more.
*Fix:* always require the password (and the authenticator code if on) to change or remove
the email, and email the **old** address when it changes. *Small. Protocol change? The app
sends `auth` already for other actions; needs a small app update.*

**H5. Third-party scripts share the login page.** The CSP lets Google ads, Stripe,
Blockonomics and Turnstile scripts run on every page, including login, signup and
settings. Any of them (or any XSS) could read the password as it's typed, or ask the page
to sign requests. `docs/security-hardening.md` already says the key can't be protected
from code running in the page.
*Fix:* a tighter CSP with no ad or payment scripts on the login, signup, account and
recovery pages. *Medium. Protocol change? No.*

### Medium

**M1. No security notifications or activity list.** Nothing is emailed when the password,
email, two-step or authenticator changes, and there's no "recent sign-ins" list.
*Fix:* a small `security_events` table (no secrets in it), an "Account security" page that
shows it, and emails for the big changes.

**M2. Anyone can lock a player out.** 5 wrong passwords lock the *username* for 10
minutes, from anywhere. A bully can keep someone locked out.
*Fix:* count failures per IP and device too, and slow down instead of hard-locking.

**M3. Argon2 settings have no version number.** 32 MB / 3 passes is reasonable today, but
there's nowhere to record "this account uses settings v1", so they can never be raised
safely. *Fix:* add `pwVersion` (default 1) before anything else touches passwords.

**M4. Backups hold secrets and have never been restored.** The R2 dump has password
verifiers, key backups, authenticator secrets, emails, and ticket reset codes, in plain
JSON (R2 encrypts the disk, but anyone with bucket access reads it). It silently stops
past 16 MB. No restore has been tested.
*Fix:* encrypt the dump with a key kept in Worker secrets, alert when it fails, write and
practise a restore into a test copy.

**M5. App key file is plain text.** `account.key` is plain hex on disk. On Windows it has
no permission lock at all. *Fix:* use the OS keychain (Keychain, DPAPI, libsecret) with a
fallback.

**M6. Debug mail mode logs codes.** With no mail service set and `MAIL_DEBUG` on, codes
are printed to the Worker log. *Fix:* refuse `MAIL_DEBUG` on the live site.

**M7. Usernames can be checked for passwords.** `account.salt` and the support form say
whether an account exists and whether it has a password. Usernames are public anyway, so
this is minor, but the recovery flow shouldn't make it worse.

### Low

**L1.** Hash comparisons use `===`, not constant-time. The values are hashes, so the real
risk is tiny, but new code should use a constant-time compare.
**L2.** The "Connected apps" OAuth server has no PKCE. Fine for server-side apps with a
secret; add PKCE before any app without a secret uses it.
**L3.** Accounts made in the app that never set a password can only be used on that one
device. Losing it loses the account. The recovery key fixes this for new accounts.

---

## 5. PR #454 (recovery keys) against the plan

Script confirmed #454 was built for this plan. It covers the **"Mandatory Signup
Recovery-Key Verification"** section. Here is where it stands.

### Done in #454 (and done well)

- The recovery key is a **separate** Ed25519 key, not the account key, not the password,
  not the key backup. Exactly what the plan asks.
- Only the public half goes to the server. The private half is downloaded as a file.
- The account isn't created until the browser proves it has the key: a signed challenge
  bound to the pending signup, the purpose (`signup`), a 5-minute expiry and a one-time
  nonce, used up inside a storage transaction.
- Pending signups are tied to the device and expire in 15 minutes.
- The username is re-checked at the end, and there's no `await` between the proof and
  creating the account, so two requests can't race.
- Legacy signup stays on. Nothing is forced. Its own doc and tests are included.

### Missing or needs fixing before it merges

1. **The "I saved it" step is just a `confirm()` box.** The plan says that isn't enough:
   the user has to prove they saved it (for example, open the file again or type part of
   it). Right now signing the challenge uses the key still in memory, so it proves nothing
   about the saved file.
2. **It skips the "are you a person" check.** `costlyCheck` only asks for Turnstile on the
   exact op `account.signup`, so `account.signup.prepareRecovery` gets no Turnstile.
3. **It skips Farm Guard (PR #458).** #458 wraps `handle()` and `op()` to block signups
   from poison-banned devices and to remember which network an account was made on (for
   welcome Bolts). #454 sends its signup ops to its own `handleRecoverySignup()`, which goes
   around both. Whichever merges second has to route recovery signups through the farm
   check too.
4. **No C++ server version.** `CLAUDE.md` says rules change in both servers.
5. **No Player app support.** The ops are website-only (HTTP `/api`).
6. **Recovery itself isn't built.** The key can be made, but nothing can use it yet to get
   back into an account, and there's no rotate or revoke.
7. **No way for existing accounts to add one.**
8. Small things: the nonce from the client isn't lower-cased before lookup (a mixed-case
   nonce just fails); there's no roadmap file and no update-log file.
9. The recovery file holds the private key in plain base64. That's what makes it work
   without a password, but the page should say so loudly (it does in the file's
   `warning`, not in the UI).

### How it should connect to the rest

- **Recovery should rotate the device key, not the identity.** The account ID stays the
  same; recovery adds a new device key through the existing `u.keys`/`aliases` mechanism,
  exactly like today's reset, and then asks for a new password. That fits the plan's rule
  "never silently replace account identity".
- **The ticket proof flow (plan section 17) can reuse #454's challenge store.** It already
  supports purposes; add `ticket` and bind it to a ticket ID.

---

## 6. Moving existing players over safely

### 6.1 Kinds of accounts that exist today

| Kind | How to spot it | What it needs |
|---|---|---|
| A. App-only, no password | `keyBlob` empty | Nothing forced. Offer "set a password" and a recovery key in the app. |
| B. Password, no email | `keyBlob`, no `emailVerified` | Offer a recovery key on next login. This group has **no** self-service recovery today. |
| C. Password + verified email | `emailVerified` | Offer a recovery key. |
| D. Plus two-step or authenticator | `twoStep` or `totpSecret` | Same, and the H2 fix protects them. |
| E. Was reset before | `u.keys` not empty / `keyRevoked` | Account ID ≠ current key. Every new feature must use `keyAccount`, never assume ID = key. |
| F. The official Guts account | `id === env.OFFICIAL` | Kept out of every automatic migration. |
| G. Deleted / banned | `deleted`, `banned` | Skipped. |

### 6.2 Rules for every migration step

- **Nothing is forced at login.** Existing players log in exactly as now. New things are
  offered on a card after login, never in the way of logging in.
- **Add fields, never rename or remove.** New fields (`pwVersion`, `recoveryPublicKey`,
  `devices`, `securityEvents`) have safe defaults when missing, so old records just work.
- **Every step can run twice.** Adding a recovery key when one exists asks to replace it;
  it never makes a second one.
- **Old apps keep working.** Old requests signed with the shared account key stay valid
  until the player chooses "log out everywhere". Only then is the old shared key retired.
- **Both servers at once.** Every server change lands in `worker/server.js` and
  `src/server/` in the same PR.
- **Backup first.** Before deploying anything that writes new account fields: take a manual
  R2 backup, check its manifest, and know the Cloudflare restore point.

### 6.3 Per-device keys (fixes H1) without breaking anyone

1. Server learns a `devices` list: `{keyId, name, addedAt, lastSeen}`. Existing logins are
   one unnamed device: "the shared key".
2. New logins: the device makes its own key, and the server adds it after the password
   (and 2FA) check. The account key is no longer handed out to new devices once their app
   supports this; older apps keep getting the keyBlob.
3. "Log out everywhere" = remove every device key and retire the shared key. That's what
   reset already does, so the code path is tested.
4. Account signing (badges etc.) that needs *the* account key keeps working on any device
   that still unlocks the keyBlob with the password.

### 6.4 Rollback

- Each step is behind a server flag (`env.*`), off by default, so it can be turned off
  without a redeploy of old code.
- New fields are ignored by older code, so going back a version doesn't break accounts.
- If something goes wrong with stored account data: restore from the Cloudflare restore
  point or the R2 dump (after M4 is done and a restore has been practised).

---

## 7. Suggested order of pull requests

Each one is small, has its own tests (`worker/test/<feature>.test.mjs` and C++ tests), its
own roadmap and update-log file, and goes in both servers.

| # | PR | Fixes | Protocol change? |
|---|---|---|---|
| 0 | **This audit** | - | No |
| 1 | **Quick safety fixes** (H2, H3 part and H4 are done in PR #460; `pwVersion` and `MAIL_DEBUG` still to do): reset needs the authenticator when it's on; email change/removal always needs the password; ticket codes stored hashed and shown once, no ticket reset for authenticator/recovery-key accounts, a reason required; `pwVersion` field; no `MAIL_DEBUG` on the live site | H2, H3 (part), H4, M3, M6 | Tiny (app sends password on email change) |
| 2 | **Security events + emails**: `security_events` table, emails on password/email/2FA changes, "Recent security activity" on the account page | M1 | No |
| 3 | **Finish PR #454**: real "I saved it" check, Turnstile and Farm Guard on the new ops, C++ server, Player support, roadmap file | Plan: signup recovery key | Yes, additive |
| 4 | **Recovery with the recovery key** (+ add one to an existing account, replace it) | L3, plan section 4 | Yes, additive |
| 5 | **Devices list + "log out everywhere"** (section 6.3) | H1 | Yes, gradual |
| 6 | **Login page hardening**: strict CSP with no ad/payment scripts on account pages; softer lockout | H5, M2 | No |
| 7 | **Support ticket proof flow**: signed challenge from the account key or recovery key, verified-email code, staff see the result only, no manual "verified" switch, second approval for big actions | H3 (rest), plan section 17 | Yes, additive |
| 8 | **Backup encryption + restore drill** | M4 | No |
| 9 | **App key in the OS keychain** | M5 | No (local only) |
| 10 | **Account switcher (10 accounts)**: one stored key per account in the browser vault; clear all cached data on switch | Plan section 6 | No |
| 11 | **Sign-in providers groundwork**: `identity_links` table, unique per provider ID, never merge by email | Plan section 10 | No |
| 12 | **Google + Discord sign-in** (Authorization Code + PKCE, state, nonce) | Plan section 8 | Additive |
| 13 | **Lyreto sign-in**, after confirming what Lyreto actually supports | Plan section 9 | Additive |
| 14 | **New signup/login look** | Plan section 7 | No |

PRs 1 and 2 are the best value: small, no risk to existing logins, and they close the
easiest takeovers. PR 3 is mostly done already (#454).

### A thing to decide before PR 11-13

The account **is** a key. Signing in with Google can prove "this is the same person as
last time", but Google can't hand over the account key. So provider sign-in on a new
device must either (a) give that device its own device key (needs PR 5 first), or (b) still
ask for the G&B password once to unlock the key backup. Option (a) is cleaner. This is why
PR 5 comes before the providers.

---

## 8. Test matrix (what each step must prove)

| Check | Old app | New app | Website |
|---|---|---|---|
| Existing password account logs in unchanged | ✓ | ✓ | ✓ |
| Account that was reset before (kind E) logs in | ✓ | ✓ | ✓ |
| App-only account (kind A) still works on its device | ✓ | ✓ | - |
| Reset with authenticator on needs the code | - | ✓ | ✓ |
| Email change without password is refused | - | ✓ | ✓ |
| Ticket reset refused for authenticator accounts | - | - | staff page |
| Recovery-key signup: wrong, expired, reused, other-account proofs fail | - | ✓ | ✓ |
| "Log out everywhere" stops every other device | ✓ (gets "logged out") | ✓ | ✓ |
| Migration runs twice, no duplicates | server test | server test | server test |
| No secrets in logs, staff views, tickets or Supabase | server test | server test | server test |
| Backup restores into a test copy and players can log in | manual drill | | |

---

## 9. Files looked at

`worker/server.js` (accountOp, supportOp, ticketAdminOp, checkRequest, costlyCheck,
mailCode/checkCode, totpCheck, backupToR2, connect/OAuth), `worker/security.js`,
`worker/index.js`, `worker/supabase.js`, `supabase/migrations/`, `website/app/gb.js`,
`src/core/Account.cpp`, `src/server/ServerAccounts.cpp`, `ServerSupport.cpp`,
`tools/webcrypto/gbcrypto.c`, `docs/security-hardening.md`,
`docs/signup-recovery-key-policy.md`, `wrangler.jsonc`, `.github/workflows/`, PR #454 and
PR #458 diffs and checks.

Not checked (needs dashboard access, not the code): Cloudflare account roles, who can read
the R2 backup bucket, Worker secret list, Brevo/Resend account security, GitHub branch
protection.
