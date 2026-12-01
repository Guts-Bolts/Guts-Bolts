# Recovery-Key Signup: Implementation Status & Completion Plan

This document tracks the recovery-key signup protection work in this pull request, including the implementation already present, the security properties it is designed to enforce, the remaining client work, and the requirements for safely rolling it out.

**Current status: partially implemented; not rollout-ready.** The server protocol and browser signup flow are implemented. Native Player signup support, full client coverage, recovery/rotation, coordinated enforcement, and deployment validation remain outstanding.

## Goals and security invariants

- Protected signup must not create an account until the user proves possession of the recovery private key.
- The recovery private key stays on the client. The server stores the recovery public key only.
- Recovery keys are separate from the device/request-signing key used by normal API requests.
- Proof is cryptographically bound to the challenge, its purpose, pending signup, expiry, and nonce.
- Challenges and pending signup records are short-lived and one-use.
- Finalization must reject replay and duplicate signup attempts and revalidate username constraints/availability.
- Recovery-key backup must be exported and acknowledged by the user before signup can proceed. A client must never silently proceed if it cannot safely save/export the backup.
- Legacy signup must remain available only during the planned compatibility period. It must not be disabled until supported clients are covered, tested, and rollout is coordinated.
- Existing accounts must not be silently migrated or have their credentials/recovery state changed.

## Implemented work

### 1. Server-side challenge and proof primitives

- Added versioned Ed25519 recovery-key proof primitives.
- The challenge message is constructed in a deterministic, versioned format and includes the account/signup context, purpose, issue time, expiry, and nonce.
- Proof verification checks the signature against the submitted recovery public key.
- The server-side design stores the public key, not the recovery private key.

### 2. One-time challenge lifecycle

- Added Durable Object-backed challenge storage.
- Challenges have an expiry (five minutes) and are tracked for one-time use.
- Challenge validation includes binding to the expected signup purpose and pending signup context.
- Replay protection is part of the finalize protocol.
- Invalid proof attempts do not consume the valid challenge; successful finalization consumes the challenge and pending signup state.

### 3. Pending signup lifecycle

- Pending signups expire after 15 minutes.
- Pending records are bound to the originating device/request account.
- The record holds signup material needed to complete account creation, including the password hash and encrypted account-key backup; it does not retain the raw password/auth secret.
- Pending records have cleanup/expiration behavior and are consumed during successful finalization.
- Signup request gates provide rate-limiting protections; additional abuse-control review remains required.

### 4. Protected server endpoints

Implemented signed HTTP `/api` endpoints:

- **`account.signup.prepareRecovery`** — validates request fields, username rules, current username availability, and recovery public key; creates a short-lived pending signup and returns a pending identifier and challenge.
- **`account.signup.finalizeRecovery`** — accepts the pending identifier, nonce, and signature proof; validates the pending state and challenge, verifies Ed25519 proof, revalidates username constraints, consumes the one-time records, creates the account, and stores the recovery public key.

The finalize path is structured so there is no `await` between proof verification and the challenge/pending consumption and account-creation sequence, reducing the opportunity for concurrent replay/race behavior in that critical section.

### 5. Website signup flow

The browser signup implementation:

- Generates an Ed25519 recovery keypair.
- Exports a versioned JSON recovery-key backup containing the PKCS#8 private key and public key.
- Requires the user to confirm they saved the backup before continuing.
- Calls the signed prepare endpoint.
- Signs the exact challenge message in-browser with the recovery private key.
- Calls the finalize endpoint with the proof.
- Keeps the recovery private key client-side; it is not sent to the server.

Legacy signup is still present for compatibility while the protected flow is being validated and other supported clients are migrated.

### 6. Tests currently included

The PR includes tests covering:

- Recovery-key proof primitive behavior.
- Challenge record creation/validation and expiration.
- Pending-signup binding and expiry.
- Pending-record cleanup and one-time consumption.
- Invalid record handling.
- Protocol behavior that ensures no account is created before valid proof.
- Invalid proof rejection.
- Successful finalization.
- Replay rejection.

The test coverage is intended to verify the protocol's critical lifecycle and security properties. Complete cross-client end-to-end and deployment validation are still pending.

## Remaining work

### A. Native Player signup — not yet implemented

The native Player signup flow still uses the legacy signup request. It must be migrated to the protected prepare/prove/finalize flow.

Required work:

- Generate a recovery keypair using the existing native cryptography support, keeping recovery material separate from the device/request-signing key.
- Produce a backup in a versioned format compatible with the recovery design and website flow where compatibility is intended.
- Implement prepare request, exact challenge-message construction, signing, and finalize request.
- Handle failures, challenge expiry, retry behavior, and cancellation without leaving orphaned or incorrectly finalized signup state.
- Ensure the account cannot be created through the protected native flow until the backup has been successfully exported and explicitly acknowledged.

### B. Secure backup export on supported platforms

- Desktop: implement and test the native save/export path for the recovery-key backup, using the platform file dialog facilities available to the Player.
- Android: implement an appropriate Android Storage Access Framework/document-save bridge for the native client, or keep protected signup unavailable on Android until a secure export path exists.
- Do not substitute a fake export, clipboard-only flow, temporary file that users cannot reliably retrieve, or a checkbox that bypasses the actual backup step.
- Verify the exported file format, contents, naming, and user-facing recovery warning.
- Verify that private recovery material is not logged, transmitted, or accidentally exposed in diagnostics.

### C. Compatibility and protocol validation

- Confirm native and web clients construct the exact same versioned challenge message and use the same field encoding and signature format.
- Validate endpoint argument schemas and signed-request behavior against the server implementation.
- Test expiry, invalid signatures, wrong-purpose/context proof, missing fields, duplicate attempts, replay, username conflicts, and interrupted signup.
- Test client/server version compatibility and error handling.

### D. Account recovery and key rotation — future work

Signup proof is not a complete account-recovery system. Additional work is required for signed-in recovery-key management:

- Secure recovery-key replacement/rotation.
- Requiring proof of possession of the current key for rotation where appropriate.
- Invalidating the old key after successful rotation.
- Safe handling of key loss and user education about the consequences of losing the recovery backup.
- Recovery workflows and policy for existing accounts, including migration, without silently modifying them.

### E. Abuse prevention and security review

- Review pending-signup and challenge rate limits under abuse scenarios.
- Review storage lifecycle, expiry, cleanup, replay handling, and concurrent finalize behavior.
- Review username validation and account-creation transactional guarantees.
- Confirm sensitive values are excluded from logs, telemetry, error messages, and debugging output.
- Conduct a focused security review of the complete signup and recovery-key lifecycle before enforcement.

### F. Rollout and enforcement — not enabled

- Keep legacy signup available during migration and validation.
- Establish the supported-client coverage and rollout plan.
- Decide and document the existing-account migration strategy.
- Update user-facing documentation, signup copy, recovery warnings, and staff guidance.
- Validate deployment configuration and production endpoint compatibility.
- Only after every supported client is implemented and tested, coordinate legacy signup disablement and mandatory enforcement.
- Monitor rollout for signup failures and recovery-backup usability issues, with a rollback plan.

## Completion checklist

### Completed in the current implementation
- [x] Versioned recovery-key proof primitives.
- [x] Challenge storage and expiry handling.
- [x] Pending signup storage, binding, expiry, and cleanup.
- [x] Protected prepare/finalize endpoints.
- [x] Browser recovery-key generation and backup export.
- [x] Browser save-confirmation gate.
- [x] Browser challenge signing and protected signup completion.
- [x] Server unit and protocol tests for key lifecycle and proof enforcement.

### Outstanding
- [ ] Native Player protected signup.
- [ ] Desktop recovery backup export integrated and verified in signup.
- [ ] Android secure document export and signup integration (or safely disable protected signup until available).
- [ ] Cross-client protocol parity and end-to-end tests.
- [ ] Additional abuse-control and security review.
- [ ] Signed-in recovery and rotation workflows.
- [ ] Existing-account migration plan and user education.
- [ ] Deployment/production validation.
- [ ] Coordinated legacy-signup disablement and mandatory enforcement.

## Release and enforcement status

**Recovery-key proof is implemented for the protected server flow and website signup, but signup protection is not mandatory platform-wide.** Legacy signup remains available. Native Player signup and supported-client rollout have not been completed. Do not claim that every account or signup path is protected until all supported clients use the protected flow and legacy signup is disabled through a deliberate, validated rollout.
