// The web Player's GutsAndBoltsPlayer.data holds games/, catalog/ and assets/ (CMakeLists.txt,
// --preload-file), and Cloudflare serves the website only if every file is at most 25 MiB. The
// catalog item files (.gbitems) are left out (--exclude-file): the servers build them in. This
// keeps the rest well under the limit, so a big new set of items never stops the site deploying.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync, readdirSync, statSync } from 'node:fs';
import { join } from 'node:path';
import { fileURLToPath } from 'node:url';

const root = fileURLToPath(new URL('../../', import.meta.url));
function size(dir, skip) {
  let total = 0;
  for (const name of readdirSync(dir)) {
    if (name.startsWith('.')) continue;   // (the packer leaves hidden files out too)
    const p = join(dir, name);
    const st = statSync(p);
    if (st.isDirectory()) total += size(p, skip);
    else if (!skip(name)) total += st.size;
  }
  return total;
}

test('the web Player leaves the catalog item files out of its .data file', () => {
  const cmake = readFileSync(join(root, 'CMakeLists.txt'), 'utf8');
  assert.match(cmake, /--exclude-file \*\.gbitems/);
});

test('what goes in the web Player .data file stays under Cloudflare\'s 25 MiB limit, with room to spare', () => {
  const bytes = ['games', 'catalog', 'assets'].reduce((n, d) => n + size(join(root, d), (name) => name.endsWith('.gbitems')), 0);
  const mib = bytes / 2 ** 20;
  assert.ok(mib < 20, 'the web Player data would be ' + mib.toFixed(1) + ' MiB (keep it under 20 MiB)');
});
