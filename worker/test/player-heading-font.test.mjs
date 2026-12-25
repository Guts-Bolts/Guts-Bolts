// "Headline Act": the Player's titles use the website's heading font (Plus Jakarta Sans
// ExtraBold), so the app looks like the site (docs/design-match.md).
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync, statSync } from 'node:fs';

const read = (p) => readFileSync(new URL('../../' + p, import.meta.url), 'utf8');

test('the site uses Plus Jakarta Sans for headings', () => {
  const css = read('website/fonts/font.css');
  assert.match(css, /--gb-display: "GB Display"/);
  assert.match(css, /font-family: "GB Display";[^}]*plus-jakarta-sans-latin-wght-normal\.woff2/);
});

test('the Player carries the same heading font, with its licence', () => {
  for (const f of ['PlusJakartaSans-ExtraBold.ttf', 'PlusJakartaSans-ExtraBold-LatinExt.ttf']) {
    const size = statSync(new URL('../../assets/fonts/' + f, import.meta.url)).size;
    assert.ok(size > 10000 && size < 200000, f + ' ' + size);
  }
  assert.match(read('assets/fonts/OFL-PlusJakartaSans.txt'), /SIL Open Font License/);
  const cmake = read('CMakeLists.txt');
  assert.match(cmake, /gb_embed\("\$\{CMAKE_SOURCE_DIR\}\/assets\/fonts\/PlusJakartaSans-ExtraBold\.ttf" kHeadFontData/);
  assert.match(cmake, /PlusJakartaSans-ExtraBold-LatinExt\.ttf" kHeadFontExtData/);
});

test('the Player loads it and its page titles use it', () => {
  assert.match(read('src/editor/Theme.cpp'), /Brand::headFont = io\.Fonts->AddFontFromMemoryTTF\(.*kHeadFontData/s);
  assert.match(read('src/core/BrandFonts.h'), /PushFont\(headFont, 0\.0f\)/);
  assert.match(read('src/player/PlayerLogin.cpp'), /Brand::heading\(m_loginTab == 0 \? "Sign Up" : "Log In"/);
  const online = read('src/player/PlayerOnline.cpp');
  for (const t of ['"Create"', '"Bolts"', 'title, 1.25f']) assert.ok(online.includes('Brand::heading(' + t), t);
});
