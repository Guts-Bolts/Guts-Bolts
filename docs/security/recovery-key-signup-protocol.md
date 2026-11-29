# Mandatory recovery-key signup protocol

This draft implements an initial server-side prepare/prove/finalize flow. **It is not yet mandatory signup enforcement or rollout-ready.**

## Security invariants

- A protected signup does not create a user record until recovery-key possession is proved.
- Recovery private material remains client-side; the server stores only the recovery public key.
- The existing device/request-signing key is separate from the recovery key.
- Email and staff actions do not substitute for recovery-key proof.
- Proof is bound to a challenge nonce, purpose, pending signup ID, and expiry.
- Invalid proof does not consume the challenge; challenge and pending record are consumed after proof validation.
- Pending signup is short-lived, bound to the originating device account, and rate-limited by server request gates.
- Finalization revalidates username availability before creating the account.
- Finalization rejects replay/duplicate attempts.
- Legacy signup remains available until supported clients are migrated and enforcement is coordinated. Existing accounts are not silently migrated.

## Implemented server protocol

### Prepare: `account.signup.prepareRecovery`

Signed HTTP `/api` request. Arguments: `username`, `salt`, `auth`, `key` (encrypted account key backup), and `recoveryPublicKey`.

The server validates fields, username rules, and current username availability; it stores a 15-minute pending record bound to the request/device account. The pending record contains the password hash and encrypted key backup, not the raw password/auth secret. It returns a pending ID and Ed25519 challenge. The challenge binds its signup purpose, pending ID, issue/expiry, and nonce.

### Proof

Client signs the exact `challenge.message` with its recovery private key. The private key is never sent to the server.

### Finalize: `account.signup.finalizeRecovery`

Signed HTTP `/api` request. Arguments: `pendingId`, `nonce`, and `proof` signature. The server loads the pending signup and challenge, verifies the Ed25519 signature asynchronously, rechecks username constraints, consumes the challenge and pending record, then creates the user and stores the recovery public key. The finalize path contains no await after signature verification and before challenge/pending consumption and account creation.

## Web signup UX implemented

The website signup flow generates an Ed25519 keypair in the browser, downloads a versioned JSON recovery-key file containing the PKCS#8 private key and public key, and requires a user confirmation that they saved it before continuing. It then calls the signed prepare endpoint, signs the exact challenge message in-browser, and finalizes signup. The private recovery key is never sent to the server. Legacy signup remains available for existing clients during rollout.

## Tests

Unit tests cover pending-record binding, expiration, cleanup, one-time consumption, and invalid records. Protocol integration tests cover no account before proof, invalid proof, successful finalization, and replay rejection.

## Still required before mandatory protection is enabled

- Native Player signup support; protected endpoints are HTTP-only at this stage.
- Native Player signup support; protected endpoints are HTTP-only at this stage.
- Legacy signup disablement after coordinated client coverage; this PR does not yet disable legacy signup.
- Signed-in recovery and rotation flows, including old-key invalidation after successful rotation.
- Stronger pending-signup abuse controls and security review of account creation/transaction semantics.
- Existing-account migration strategy, irreversible-loss education, and staff policy.
- End-to-end client and deployment compatibility validation before enforcement.

Do not describe signup protection as active until legacy signup is closed and every supported client uses the protected flow.
