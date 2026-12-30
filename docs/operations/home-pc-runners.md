# Home PC build runners, and what happens when the PC is off

Some builds can run on the owner's own PC (a "self-hosted runner"): the Windows build
and the Linux (WSL2) build on trusted pushes, and the Trusted Self-Hosted Windows Build
on `main`. Pull requests and release builds never run there; they always use GitHub's
computers.

## The rule

A build uses the home PC **only when GitHub says the PC's runner is online right
now**. If it's off (or GitHub can't be asked), the build runs on GitHub's computers
instead, so nothing sits queued waiting for a PC that's turned off:

- `build.yml` has a small first job, **Pick build computers**, that asks GitHub for the
  list of runners and picks `["self-hosted","Windows","X64"]` /
  `["self-hosted","Linux","X64","WSL2"]` when a matching runner is online, or
  `windows-latest` / `ubuntu-22.04` when it isn't. On GitHub's computers the build
  installs Rust itself, as pull requests do.
- `trusted-self-hosted-windows-build.yml` is a home-PC-only copy of the Windows build,
  so when the PC is off it is **skipped** rather than moved: `build.yml` already makes
  the same Windows build on GitHub's computers.
- The manual-only checks (Self-Hosted Runner Test, Self-Hosted Hardware Check) and the
  autonomous dev workflow still need the PC, because they test or use the PC itself.

The repository is public, so GitHub's standard computers cost nothing.

## The `RUNNER_STATUS_TOKEN` secret

GitHub's built-in workflow token isn't allowed to read the runner list, so the check
needs a token of its own. **Without it, every build uses GitHub's computers** (never
the home PC). To let builds use the PC again while it's on:

1. On GitHub: your picture > Settings > Developer settings > Personal access tokens >
   Fine-grained tokens > Generate new token.
2. Resource owner: **Guts-Bolts**. Repository access: only **Guts-Bolts/Guts-Bolts**.
3. Repository permissions: **Administration: Read-only**. Nothing else.
   (If the PC's runner is registered to the organization instead of the repository,
   also give Organization permissions > **Self-hosted runners: Read-only**.)
4. Copy the token, then in the repository: Settings > Secrets and variables > Actions >
   New repository secret, name `RUNNER_STATUS_TOKEN`, paste it, and save.

The token only reads; it's only given to the pick job on trusted pushes (never to pull
requests), and that job doesn't check out any code. When it expires, builds simply go
back to GitHub's computers until it's replaced.
