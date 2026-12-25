// "Shelf Life": the catalog looks neat on the website and the same in the Player
// (docs/design-match.md): the Official badge sits in the picture's corner, tags stay on
// one line, names take two lines at most, and the Player dropped the old grey look.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';

const read = (p) => readFileSync(new URL('../../' + p, import.meta.url), 'utf8');
const css = read('website/app/polish.css');

test('website: the badge sits in the picture, tags stay on one line, names are cut at two lines', () => {
  assert.match(css, /\.bcard \.pic-wrap \{ display: block; \}/, 'the link around the picture is a block, so the badge is placed inside it');
  assert.match(css, /\.limited-tag, \.timed-tag \{ white-space: nowrap;/);
  assert.match(css, /\.bcard \.name \{[^}]*-webkit-line-clamp: 2/);
});

test('website: a heading instead of capitals, a tidy search row and a hint in the box', () => {
  assert.match(css, /\.bcaps \{ text-transform: none;/);
  assert.match(css, /\.bsearch input\[type=search\], \.bsearch select, \.bsearch \.btn \{ height: 42px;/);
  assert.match(read('website/app/app.js'), /placeholder="Search the \$\{title\.toLowerCase\(\)\}"/);
});

test('Player: the catalog helpers use the site look, not the old grey bar or capitals', () => {
  const b = read('src/player/BrowseUi.h');
  assert.ok(!b.includes('IM_COL32(90, 95, 102, 255)'), 'no grey gradient "Browse by Category" bar');
  assert.ok(!b.includes('std::toupper'), 'the heading over the tiles is not in capitals');
  assert.match(b, /Brand::kRadiusMd/);
  assert.match(b, /InputTextWithHint\("##q", hint\.c_str\(\)/, 'a hint in the search box, like the site');
  for (const f of ['tileBack', 'tag', 'officialBadge', 'name', 'price']) assert.match(b, new RegExp(`inline \\w+ ${f}\\(`));
});

test('Player: catalog and Library tiles use the shared tile helpers', () => {
  const online = read('src/player/PlayerOnline.cpp');
  assert.match(online, /Browse::tileBack\(dl, p, tile, hover\)/);
  assert.match(online, /Browse::officialBadge\(dl, p, tile\)/);
  assert.match(online, /Browse::name\(it\.name, tile, hover\)/);
  assert.match(online, /Browse::price\(it\.price\)/, 'green prices, like the site');
  assert.ok(!online.includes('IM_COL32(245, 184, 0, 255)'), 'no old gold hover square');
  const lib = read('src/player/PlayerLibrary.cpp');
  assert.match(lib, /Browse::tileBack\(/);
  assert.match(lib, /Browse::name\(/);
  assert.match(read('src/player/PlayerApp.cpp'), /Browse::tileBack\(dl, p, tile, hover\)/);
});
