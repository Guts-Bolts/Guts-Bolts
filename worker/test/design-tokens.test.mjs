// The Player app must always look like the website. Both get their colours and corners
// from design/tokens.json (tools/design/tokens.mjs makes website/app/tokens.css and
// src/core/BrandTokens.h). These checks fail if the two drift apart (docs/design-match.md).
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { outputs, loadTokens, parseColour } from '../../tools/design/tokens.mjs';

const read = (p) => readFileSync(new URL('../../' + p, import.meta.url), 'utf8');
const tokens = loadTokens();
const shared = new Set([...Object.keys(tokens.light), ...Object.keys(tokens.dark), ...Object.keys(tokens.radius),
  'gb-page-width', 'gb-gutter', 'gb-page-top', 'gb-bar-height', 'gb-nav-height']);

test('tokens.css and BrandTokens.h are up to date with design/tokens.json', () => {
  for (const [path, text] of Object.entries(outputs(tokens)))
    assert.equal(read(path), text, `${path} is out of date: run node tools/design/tokens.mjs`);
});

test('every token value is a real colour or size', () => {
  for (const v of [...Object.values(tokens.light), ...Object.values(tokens.dark)]) assert.equal(parseColour(v).length, 4);
  for (const v of Object.values(tokens.radius)) assert.ok(Number.isInteger(v) && v > 0);
  for (const v of Object.values(tokens.layout)) assert.ok(typeof v === 'number' && v > 0);
});

// The :root blocks of a stylesheet (light and dark), where it would set a token for the whole page.
function rootBlocks(css) {
  const out = [];
  for (const m of css.matchAll(/(^|[}\s])(:root(?::not\(\[data-theme="light"\]\))?)\s*\{([^}]*)\}/g)) out.push(m[3]);
  return out;
}

test('no stylesheet loaded after tokens.css sets a shared token for the whole page again', () => {
  for (const [page, prefix] of [['website/app/index.html', 'website/app/'], ['website/index.html', 'website/']]) {
    const html = read(page);
    const sheets = [...html.matchAll(/rel="stylesheet" href="([^"]+)"/g)].map((m) => m[1]);
    const at = sheets.findIndex((h) => h.endsWith('tokens.css'));
    assert.ok(at >= 0, page + ' loads tokens.css');
    for (const href of sheets.slice(at + 1)) {
      if (/^https?:/.test(href)) continue;
      const path = new URL(href, 'file:///' + prefix).pathname.slice(1);
      for (const block of rootBlocks(read(path)))
        for (const m of block.matchAll(/--([\w-]+)\s*:/g))
          assert.ok(!shared.has(m[1]), `${path} sets --${m[1]} on :root; change design/tokens.json instead`);
    }
  }
});

test('the Player builds its shared colours and corners from BrandTokens, not copies', () => {
  const brand = read('src/core/Brand.h');
  assert.match(brand, /#include "BrandTokens\.h"/);
  const wants = {
    kRed: 'gbRed', kRedDark: 'gbRed2', kRedSoft: 'gbRedSoft', kLink: 'link', kGreen: 'green', kGold: 'gold',
    kPanel: 'panel', kPanel2: 'panel2', kPageBg: 'bg', kInk: 'text', kMuted: 'muted', kLine: 'line', kLineStrong: 'lineStrong',
    kDarkRed: 'darkBlue', kDarkBg: 'darkPanel', kDarkBg2: 'darkPanel2', kDarkDeep: 'darkBg', kDarkText: 'darkText',
    kDarkMuted: 'darkMuted', kDarkLine: 'darkLine', kRadiusLg: 'radiusLg', kRadiusMd: 'radiusMd', kRadiusSm: 'radiusSm',
    kBarLeft: 'bar1', kBarRight: 'bar3', kNavTop: 'nav1', kNavBottom: 'nav2',
  };
  for (const [k, t] of Object.entries(wants))
    assert.match(brand, new RegExp(`\\b${k}\\s*=\\s*(rgb\\()?BrandTokens::${t}\\b`), `${k} comes from BrandTokens::${t}`);
  // No token colour typed out again by hand in Brand.h.
  for (const v of Object.values(tokens.light).concat(Object.values(tokens.dark))) {
    const [r, g, b] = parseColour(v);
    assert.ok(!new RegExp(`rgb\\(\\s*${r}\\s*,\\s*${g}\\s*,\\s*${b}\\s*[,)]`).test(brand), `Brand.h copies ${v}; use BrandTokens`);
  }
});

test('the repo rules say the Player always matches the site', () => {
  assert.match(read('CLAUDE.md'), /design\/tokens\.json/);
  assert.match(read('docs/design-match.md'), /tools\/design\/tokens\.mjs/);
});

test('the site\'s red bars use the shared bar colours', () => {
  const polish = read('website/app/polish.css');
  assert.match(polish, /\.topbar \{[^}]*var\(--bar-1\)[^}]*var\(--bar-2\)[^}]*var\(--bar-3\)/);
  assert.match(polish, /\.nav \{[^}]*linear-gradient\(180deg, var\(--nav-1\), var\(--nav-2\)\)/);
});
