# Recovery Key Protocol Design (PR #450)

Status: design decisions for implementation; not yet wired into signup, account storage, or recovery endpoints.

## User policy
- Every new account must enroll a recovery credential and prove possession before signup completes.
- The user must save/download the key and acknowledge that if it is lost while locked out without another previously configured method, staff cannot restore the account.
- The credential is independent of email verification.
- Staff cannot bypass cryptographic ownership proof or issue manual password resets.
- Authenticated users may rotate the recovery key after re-authentication; rotation invalidates the old key.

## Cryptographic approach
Use a dedicated Ed25519 recovery key pair, separate from the existing account signing key and password-derived values.
- Generate the private recovery key with a cryptographically secure RNG on the client.
- Encode the private key in a versioned, checksummed recovery string/file. Display it once; do not persist it in ordinary browser storage.
- Store only the public key server-side.
- Prove possession by signing a server-issued, random, single-use, short-lived challenge bound to account, purpose, challenge ID, expiry, and protocol version.
- Verify server-side using the public key. Reject invalid, expired, replayed, cross-account, or cross-purpose proofs.
- Persist challenge metadata and consume challenges atomically. Rate-limit per account and IP. Never log private recovery keys.
- Do not use an ad-hoc hash-only recovery scheme or transmit the private key to the server.

## Mandatory signup flow
1. Client requests signup preparation; server reserves a short-lived pending signup rather than activating an account.
2. Client generates recovery keypair, displays the private key once, and offers copy/download.
3. Client signs the server-issued signup challenge with the private key.
4. Client submits the public key and proof through a versioned enrollment operation.
5. Server validates the proof and pending state, then atomically finalizes signup.
6. The UI requires a save acknowledgement and deliberate possession challenge; backend proof and pending-signup gate are authoritative.
7. Once enforcement is enabled, legacy unsigned signup requests cannot create accounts. Roll out only after all clients and tests are ready.

## Recovery flow
1. Request a challenge by account identifier without revealing account existence.
2. Parse the key locally and sign the account-bound recovery challenge.
3. Server verifies against stored recovery public key and consumes challenge.
4. Successful proof creates a narrowly scoped, short-lived, single-use recovery authorization, not a full session.
5. Use that authorization to set a new password and create a new account-key envelope for the recovery device. Preserve account data and user ID; revoke prior device/account-key sessions because the recovery replaces the signing identity.
6. Consume authorization atomically and validate password protocol/key-envelope inputs compatibly with the current reset flow.
7. Email is notification-only and never required for key-based recovery.

## Data and operations (provisional names)
- Account field: recoveryPublicKey (versioned encoding; nullable for legacy accounts).
- Pending signup: opaque ID, username reservation, temporary signup data, challenge, expiry; clean up expired entries.
- Challenges: ID, nonce, account/purpose binding, expiry, attempts, consumed timestamp.
- Recovery authorization: purpose-limited token ID/hash, expiry, consumed state.
- Suggested operation namespace: account.recovery.signup.prepare, account.recovery.signup.finish, account.recovery.challenge, account.recovery.verify, account.recovery.complete, account.recovery.rotate. Confirm names against existing routing conventions before implementation.

## Compatibility and rollout
- Existing accounts remain able to log in; no forced silent migration.
- Audit existing email-reset and support-ticket reset paths. Support-issued reset must not bypass proof. If email remains an alternative, it must be explicitly user-configured and clearly disclosed; the user has requested recovery-key-first behavior where no other authorized method was set up.
- Keep Worker Durable Object and native C++ behavior aligned, or gate native signup before rollout.
- Do not alter password derivation, salts, auth hashes, or account signing identities without a separately reviewed migration.

## Acceptance tests
- Signup cannot finalize without proof; legacy signup payloads fail after enforcement.
- Wrong/malformed key, invalid signature, wrong account/purpose, expired/replayed challenge, expired pending signup, and username race fail safely.
- Recovery works without verified email.
- Recovery changes password/key envelope as intended and revokes old sessions.
- Authorization is purpose-limited, single-use, and expires.
- Rotation requires authenticated re-verification and invalidates the old key.
- Generic not-found behavior and rate limits reduce enumeration/brute force.
- Worker/native parity and existing-account login/password-change compatibility tests pass.
- Support-ticket reset cannot bypass ownership policy.

## Security gates
This protocol is not shippable until implementation, Worker/native tests, signup and recovery UI, threat review, CI, staged rollout, and rollback are complete.
