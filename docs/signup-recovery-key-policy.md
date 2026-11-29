# Signup Recovery Key and Strict Account Recovery Policy

## Status
Implementation proposal for review. This document does not claim the recovery-key flow is implemented.

## User policy
A recovery key is a mandatory, user-held credential generated during signup. It provides a recovery route when the user loses their password and cannot use email verification.

**If a user is locked out, has lost the recovery key, and has no other recovery credential that was explicitly enabled, the account is permanently unrecoverable. Guts & Bolts staff must not bypass this rule.**

Support tickets, screenshots, usernames, display names, purchase history, social familiarity, or email claims must not substitute for cryptographic proof of account control.

## Signup UX (required)
1. After username/password validation and before signup is finalized, generate the recovery credential using cryptographically secure randomness.
2. Display the key once, with copy and recovery-file save options. Make clear that it cannot be retrieved later from G&B.
3. Show a plain-language, high-visibility warning: losing the recovery key while locked out and lacking another enabled recovery method means permanent account loss. Staff cannot reset it or override ownership verification.
4. Require an explicit acknowledgement checkbox of the irreversible-loss policy.
5. Require a verification challenge proving the user retained the key. A checkbox alone is not verification. The challenge must validate possession without revealing the full key to the server.
6. Only finalize signup after the recovery-key challenge and acknowledgement succeed. If the user leaves, clearly indicate signup is incomplete and do not silently finalize a recovery-incomplete account.
7. Provide clear instructions for storing the key offline and separately from the password.

## Cryptographic protocol constraints
- Recovery credential is separate from the password-derived authentication material and Ed25519 account signing key.
- Do not store the plaintext recovery key. Use a cryptographically appropriate verifier (e.g. a server-side keyed verifier or a strong one-way verifier with rate-limiting and abuse controls) and/or a recovery-encrypted key envelope. Final design must be threat-model-reviewed before implementation.
- The recovery protocol must not rely on email being verified or accessible.
- Use account-bound, purpose-bound, short-lived, single-use challenges with cryptographic proof of possession; prevent replay, cross-account use, and cross-purpose reuse.
- Recovery must preserve the account's cryptographic identity/signing key when possible. Never silently replace the identity key. If the existing architecture cannot securely preserve it, recovery/key rotation must be explicit and user-facing, and protocol compatibility must be considered.
- Recovery attempts must be rate-limited, abuse monitored, and secrets excluded from logs, analytics, telemetry, support ticket content, and ordinary browser storage.
- Recovery-key rotation/replacement is allowed only when the user is already authenticated and completes a fresh, strong re-authentication. Replacing the key invalidates the prior key.
- Recovery key formats must include versioning and a safe migration strategy.

## Account recovery UX and procedure
1. User selects **Recover with Recovery Key** and supplies their account identifier.
2. Server returns a recovery challenge tied to the account, recovery purpose, expiry, and one-time nonce.
3. Client proves possession of the recovery key without transmitting it in plaintext.
4. Server validates the challenge and proof, rejects invalid/expired/replayed attempts, and applies rate limits.
5. User establishes a new password using the existing password-derivation protocol, subject to a compatibility-preserving design.
6. User is shown session/device review and can revoke existing sessions where the current session architecture supports revocation.
7. Notify any previously verified contact, if available. Notification is informational, not a recovery prerequisite.
8. Record a minimal security audit event without recording recovery secrets.

Email-based recovery remains a separate, explicitly verified method. The recovery-key path must work when email is absent, unverified, or inaccessible.

## Support and ownership-verification policy
- Support cannot manually reset, reveal, replace, or bypass a recovery key for a locked-out user.
- Staff tools must show whether a request has cryptographic verification, and sensitive actions must be gated server-side.
- No manual staff bypass for account recovery. If the platform has an emergency override for other account actions, it must not apply to recovery-key policy.
- Ticket verification is evidence of control at a point in time, not proof of historical/original ownership or account integrity.

## Signup acceptance criteria
- A recovery key is generated with cryptographically secure entropy and appropriate length/format.
- Save/copy/download controls work and do not place plaintext key in persistent browser storage.
- User must acknowledge the loss policy and complete an actual possession verification.
- Signup is not finalized if either acknowledgement or proof fails.
- Refresh, back, cancellation, and partial-signup behavior is well-defined and tested.
- The server rejects missing, malformed, invalid, or replayed signup verification.
- Tests verify key is not present in logs, analytics, ticket data, or plaintext persistent storage.

## Recovery acceptance criteria
- Recovery works with no email or unverified email when a valid recovery key is provided.
- Invalid, expired, replayed, altered, purpose-mismatched, and account-mismatched proofs fail closed.
- Recovery attempts are rate-limited; lockout behavior is tested for abuse and denial-of-service risks.
- Recovery preserves account identity/signing key where the protocol permits; any rotation is explicit.
- Recovery sets a new password without returning the raw recovery key or secret to server logs.
- After recovery, user can review and revoke sessions/devices if supported.
- Support staff cannot bypass the cryptographic recovery proof.

## Test matrix (required before merge)
- Signup happy path and verification challenge.
- Signup blocked when acknowledgement is unchecked or key challenge is incorrect.
- Cancellation/refresh/retry state.
- Recover with correct key and no email access.
- Wrong key, malformed key, brute-force throttling, expired challenge, replay, tampering, cross-account and cross-purpose attempts.
- Key rotation/revocation from authenticated session; old key rejected.
- Recovery flow compatibility with existing password-derived auth and encrypted account-key backup.
- Regression tests for web signup, native signup, login, password reset, 2FA, support-ticket reset code, and request signing.
- Automated tests plus manual review of user-facing copy and security behavior.

## Implementation sequence
1. Audit signup/login/recovery and password reset across web, native Player, Worker, and standalone server. Identify every signup entry point and protocol contract.
2. Design and threat-model the recovery-key proof/envelope. Review compatibility with current Ed25519 account identity and password-derived lock/auth keys.
3. Implement backend protocol, persistent recovery metadata, rate limiting, audit events, and migration strategy with tests.
4. Implement web signup key-save/acknowledgement/proof UX and recovery UI.
5. Implement native Player signup/recovery behavior (or clearly define parity and release gating).
6. Update support tooling to reflect the no-bypass policy and ownership-verification states.
7. Run full test/build/CI, verify migration and rollback behavior, inspect diffs, and request review. Do not merge until all checks pass.

## Locked-out user policy copy
> **IMPORTANT: SAVE YOUR ACCOUNT RECOVERY KEY**
>
> Your recovery key is an emergency credential. It may be the only way to regain access if you lose your password and cannot access your email.
>
> If you lose this recovery key, are locked out, and have no other recovery method you previously enabled, your account is permanently unrecoverable. Guts & Bolts staff cannot reset your key, bypass account security, or verify ownership through support tickets.
>
> Keep this key private and store it somewhere secure. Do not share it with anyone.

The user must acknowledge this policy during signup and complete a key-possession challenge before the signup flow can be considered finished.


## Phase 0 source-level audit (2026-11-28)

The following findings were verified against the current default-branch source during implementation review. This is an audit update only; it does not claim the recovery feature is implemented.


### Current web signup behavior
- `website/app/gb.js` exports `signUp(username, password)`.
- The client generates a 16-byte random salt, derives the existing password keys using the compatibility-sensitive Argon2id protocol, locks the browser account signing key with the password-derived lock key, then directly submits `account.signup` with `username`, `salt`, `auth`, and `key`.
- After the server returns success, the client sends `hello`. No recovery-key enrollment, save acknowledgement, possession challenge, or signup-completion gate exists in this client path today.
- The website's existing Turnstile/person check is separate from recovery-key possession. It must not be treated as a substitute for the recovery-key challenge.

### Current native signup behavior
- `src/player/PlayerLogin.cpp` implements signup in `PlayerApp::signUp`.
- It derives password keys, creates a password-locked account-key backup, and sends `account.signup` directly. On success, it clears the signup password fields and advances to Home.
- The signup UI currently only enforces the existing 18+ and Terms acknowledgement; no recovery-key display/save/acknowledgement or possession challenge is present.
- Native signup must be brought into parity or the new signup policy must be explicitly release-gated for that client. It cannot silently remain a bypass.

### Existing backend / protocol constraints
- `src/server/ServerAccounts.cpp` contains the native account operation handler. It documents and implements shared account protocol behavior; the standalone server cannot email for `account.forgot` or `account.reset` and explicitly returns a failure for those email-dependent operations.
- `worker/server.js` is the Cloudflare Durable Object implementation of the same request protocol and server rules. Any new account operation and persistent recovery metadata must be implemented in both worker and native server, or native-server behavior must be explicitly defined and tested.
- `src/server/ServerShield.cpp` currently rate-limits `account.signup`, `account.forgot`, and `account.reset`, among other account operations. Recovery-key operations require their own rate-limit rules and abuse tests.
- The current `account.reset` flow is email-code based. `worker/test/support.test.mjs` tests a support-issued reset code that is tied to the browser/device used to submit the ticket; that legacy path must be reviewed and restricted so it cannot contradict the new no-bypass recovery policy.

### Implementation decisions required before code changes
1. Do not retrofit the existing `account.reset` payload with an unversioned incompatible format. Add a distinct, versioned recovery-key operation/protocol and preserve existing-account login, password change, email reset, and signing-key behavior.
2. Design the key-verifier scheme and proof protocol together with the recovery flow. The browser must not persist the raw recovery key beyond the one-time display/download step; the server must not receive the raw key or store it.
3. Signup must remain incomplete until backend confirmation of recovery enrollment and possession proof, not merely a client-side checkbox. The server must enforce this gate so modified clients cannot skip it.
4. Recovery must explicitly preserve the current Ed25519 account identity and encrypted account-key envelope. Any identity-key replacement is a separate reviewed migration, never an implicit side effect of password recovery.
5. Establish behavior for old accounts: do not block login or force unsafe automatic migrations. Existing users need an authenticated enrollment flow; the mandatory gate applies to new signup only after server enforcement is deployed.
6. The recovery credential is not an additional email-based or staff-assisted fallback. When the key is lost and no other method the user previously enabled is available, recovery fails permanently by policy.

### Remaining audit gaps before implementation
- Exact signup and recovery dispatch points, request-validation helpers, persistent schema, and test harness still need tracing in both `worker/server.js` and native server source.
- Cloudflare production configuration, deployed migrations, secrets, live rate limits, and rollback behavior have not been inspected.
- No code has been modified by this audit update; no tests/builds have been run.
