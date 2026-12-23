// Every request the website server (worker/*.js) handles is handled by the C++ server too
// (src/server), or answered there with a clear "only on the main server" message through a
// prefix check like name.rfind("ai.", 0) == 0. A request that's missing gets the confusing
// "The server doesn't know how to do ..." on self-hosted servers.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync, readdirSync } from 'node:fs';

const read = (dir) => readdirSync(new URL(dir, import.meta.url)).filter((f) => /\.(js|cpp)$/.test(f))
  .map((f) => readFileSync(new URL(dir + f, import.meta.url), 'utf8')).join('\n');
const worker = read('../');
const cpp = read('../../src/server/');
const ops = [...new Set([...worker.matchAll(/name === '([a-z][A-Za-z]*(?:\.[A-Za-z]+)+)'/g)].map((m) => m[1]))]
  .filter((op) => !/^(www\.)?gutsandbolts\.net$|^gb\.internal$/.test(op));   // (host names, not requests)
const prefixes = [...cpp.matchAll(/rfind\("([a-z]+\.)", 0\) == 0/g)].map((m) => m[1]);

test('the request lists were read', () => {
  assert.ok(ops.length > 400, ops.length + ' website requests');
  assert.ok(prefixes.length > 20, prefixes.length + ' C++ prefix routes');
});

test('every website request is handled or answered by the C++ server', () => {
  const missing = ops.filter((op) => !cpp.includes('"' + op + '"') && !prefixes.some((p) => op.startsWith(p)));
  assert.deepEqual(missing, [], 'add these to src/server (or a "main server only" answer)');
});
