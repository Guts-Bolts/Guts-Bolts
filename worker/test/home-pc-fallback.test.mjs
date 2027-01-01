// The Linux and Windows builds use the home PC only while it's online, and GitHub's
// computers otherwise, so a build never sits waiting for a PC that's turned off.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync, mkdtempSync, writeFileSync, chmodSync } from 'node:fs';
import { execFileSync } from 'node:child_process';
import { tmpdir } from 'node:os';
import { join } from 'node:path';

const root = new URL('../../', import.meta.url);
const build = readFileSync(new URL('.github/workflows/build.yml', root), 'utf8');
const trusted = readFileSync(new URL('.github/workflows/trusted-self-hosted-windows-build.yml', root), 'utf8');

// The bash script inside a workflow's "See whether ..." step.
function pickScript(yml) {
  const lines = yml.split('\n');
  let i = lines.findIndex((l) => l.includes('- name: See whether the home PC runner'));
  assert.ok(i >= 0, 'the step that checks the home PC is there');
  while (!/^\s+run: \|\s*$/.test(lines[i])) i++;
  const indent = lines[i + 1].match(/^ */)[0].length;
  const out = [];
  for (i++; i < lines.length && (lines[i].trim() === '' || lines[i].startsWith(' '.repeat(indent))); i++) {
    out.push(lines[i].slice(indent));
  }
  return out.join('\n');
}

const online = JSON.stringify({ runners: [
  { status: 'online', labels: [{ name: 'self-hosted' }, { name: 'Windows' }, { name: 'X64' }] },
  { status: 'offline', labels: [{ name: 'self-hosted' }, { name: 'Linux' }, { name: 'X64' }, { name: 'WSL2' }] },
] });

// Runs the script with a pretend curl that answers with `runners` (or fails when it's null).
function pick(script, env, runners) {
  const dir = mkdtempSync(join(tmpdir(), 'pick-'));
  writeFileSync(join(dir, 'script.sh'), script);
  writeFileSync(join(dir, 'runners.json'), runners ?? '');
  writeFileSync(join(dir, 'curl'), runners === null ? '#!/bin/bash\nexit 22\n'
    : `#!/bin/bash\ncase "\${@: -1}" in *repos/*) cat "${join(dir, 'runners.json')}";; *) exit 22;; esac\n`);
  chmodSync(join(dir, 'curl'), 0o755);
  const output = join(dir, 'out');
  writeFileSync(output, '');
  execFileSync('bash', [join(dir, 'script.sh')], {
    env: { PATH: `${dir}:${process.env.PATH}`, GITHUB_OUTPUT: output, REPO: 'a/b', OWNER: 'a', RELEASE: 'false', ...env },
    stdio: ['ignore', 'ignore', 'ignore'],
  });
  return Object.fromEntries(readFileSync(output, 'utf8').trim().split('\n').map((l) => l.split(/=(.*)/s).slice(0, 2)));
}

test('the Linux and Windows builds take their computer from the pick job, not a fixed home PC', () => {
  assert.match(build, /runs-on: \$\{\{ fromJSON\(needs\.pick-runners\.outputs\.linux\) \}\}/);
  assert.match(build, /runs-on: \$\{\{ fromJSON\(needs\.pick-runners\.outputs\.windows\) \}\}/);
  for (const line of build.split('\n').filter((l) => /^\s+runs-on:/.test(l))) {
    assert.doesNotMatch(line, /self-hosted/i, `no build job waits on the home PC by name: ${line.trim()}`);
  }
});

test('pull requests and releases always use GitHub\'s computers', () => {
  const script = pickScript(build);
  for (const env of [{ EVENT: 'pull_request' }, { EVENT: 'push', RELEASE: 'true' }]) {
    const out = pick(script, { ...env, RUNNER_STATUS_TOKEN: 'x' }, online);
    assert.equal(out.windows, '"windows-latest"');
    assert.equal(out.linux, '"ubuntu-22.04"');
  }
});

test('a push uses the home PC only when GitHub says it is online', () => {
  const script = pickScript(build);
  const out = pick(script, { EVENT: 'push', RUNNER_STATUS_TOKEN: 'x' }, online);
  assert.equal(out.windows, '["self-hosted","Windows","X64"]');
  assert.equal(out.windows_hosted, 'false');
  assert.equal(out.linux, '"ubuntu-22.04"', 'the Linux runner is offline, so GitHub\'s computer is used');
  assert.equal(out.linux_hosted, 'true');
});

test('with no token, or a token that can\'t read the runners, a push uses GitHub\'s computers', () => {
  const script = pickScript(build);
  for (const [token, runners] of [['', online], ['x', null]]) {
    const out = pick(script, { EVENT: 'push', RUNNER_STATUS_TOKEN: token }, runners);
    assert.equal(out.windows, '"windows-latest"');
    assert.equal(out.windows_hosted, 'true');
    assert.equal(out.linux, '"ubuntu-22.04"');
  }
});

test('the home-PC-only Windows build is skipped instead of waiting when the PC is off', () => {
  assert.match(trusted, /needs\.pick-runner\.outputs\.windows_hosted == 'false'/);
  const script = pickScript(trusted);
  assert.equal(pick(script, { EVENT: 'push', RUNNER_STATUS_TOKEN: '' }, online).windows_hosted, 'true');
  assert.equal(pick(script, { EVENT: 'push', RUNNER_STATUS_TOKEN: 'x' }, online).windows_hosted, 'false');
});
