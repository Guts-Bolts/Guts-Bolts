# Mandatory recovery-key signup protocol

This document is a design checkpoint for the draft implementation in PR #454. It is not a statement that signup protection is active.

## Security invariants

- A signup does not create a user record until recovery-key possession is proved.
- Recovery-key private material is generated and retained by the client only. The server stores a public key.
- The existing device/request-signing key remains distinct from the recovery key.
- The recovery key is the independent recovery factor. Email, email verification, and staff actions do not substitute for it.
- Challenge proof is bound to a one-time nonce, purpose, account/device identity, and expiry.
- Invalid proofs do not consume a challenge; successful proof and challenge consumption must occur in a serialized/transactional finalization path.
- Pending signup is short-lived, rate-limited, and cannot be used to enumerate usernames or accounts.
- Finalization revalidates username availability inside the same serialized operation that creates the user.
- Finalization rejects duplicate attempts; challenge replay cannot create a second account.
- Legacy signup must be disabled only after supported clients use the protected protocol. Existing accounts must not be silently retrofitted.

## Proposed protocol

### 1. Prepare

Client submits a signed `account.signup.prepare` request containing username, password salt/hash material, encrypted account-key backup (same validations as the current signup flow), and the recovery public key.

Server validates request shape, username rules, and availability without reserving a public account. It stores a pending record keyed by an opaque random pending ID, bound to the authenticated device/request account, with a short expiration. Store only the password hash—not raw password/auth secret—and encrypted key backup. Apply IP/device rate limits and avoid responses that leak whether an account exists.

Prepare returns the opaque pending ID and a signup challenge. The challenge must bind pending ID, device/request account, purpose `signup`, issue/expiry timestamps, and nonce. Use a dedicated canonical format/version; do not overload the existing challenge account field without clearly defining its semantics.

### 2. Prove recovery-key possession

Client signs the exact canonical challenge message with its locally held recovery private key. The client must never send the private key.

### 3. Finalize

Client sends a signed `account.signup.finalize` request with pending ID, recovery public key, and proof signature. Server checks pending record and challenge, verifies recovery proof asynchronously, then consumes the challenge and creates the user through one serialized Durable Object finalization path. Revalidate username and all constraints at finalize time. Persist the recovery public key with the account. Do not create a user record, allocate a public user ID, or issue welcome notifications before proof succeeds.

### 4. Failure and cleanup

- Missing, invalid, expired, mismatched, or consumed proof: fail closed and do not create a user.
- Invalid proof should not consume a valid challenge, but retries must be strictly rate-limited; pending records should expire or be invalidated when limits are exceeded.
- Expired pending rows/challenges are cleaned up.
- Successful finalization deletes the pending record and challenge.
- Concurrency tests cover simultaneous finalize attempts, username collisions, challenge replay, and Durable Object re-entry.

## Rollout checklist

- Implement server prepare/finalize handlers without changing legacy signup yet.
- Add integration tests: valid proof, invalid proof, expiry, replay, no-account-before-proof, duplicate finalize, username race, pending cleanup, and official/staff account edge cases.
- Add web signup recovery-key generation, clear export/save confirmation, proof signing, and failure-safe UX.
- Update native Player signup before server enforcement.
- Implement signed-in recovery-key rotation and recovery flow. Rotation requires current recovery proof and atomically invalidates the old key.
- Explain irreversible loss of the recovery key when no other authorized factor exists. Staff must not bypass recovery proof or restore access.
- Add abuse throttling and audit telemetry without storing recovery secrets.
- Security and client-compatibility review before enabling enforcement.
- Keep this PR draft until end-to-end protocol and client coverage are implemented and verified.
