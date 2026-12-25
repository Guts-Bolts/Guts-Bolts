#!/usr/bin/env node
// Makes the website's and the Player's design values from one file, design/tokens.json:
//   website/app/tokens.css   CSS variables (--gb-red, --panel, --r-md...), light and dark
//   src/core/BrandTokens.h   the same values for the Player (core/Brand.h uses them)
//
//   node tools/design/tokens.mjs           write both files
//   node tools/design/tokens.mjs --check   only check they're up to date (exit 1 if not)
//
// The Player must always look like the site (docs/design-match.md), so never edit the
// two made files by hand: change design/tokens.json and run this.
import { readFileSync, writeFileSync } from 'node:fs';
import { fileURLToPath } from 'node:url';

const ROOT = new URL('../../', import.meta.url);
export const OUTPUTS = { css: 'website/app/tokens.css', cpp: 'src/core/BrandTokens.h' };

export function loadTokens() {
  return JSON.parse(readFileSync(new URL('design/tokens.json', ROOT), 'utf8'));
}

// "#e11d2a" or "rgba(225, 29, 42, .1)" -> [225, 29, 42, 0.1]
export function parseColour(v) {
  let m = /^#([0-9a-f]{6})$/i.exec(v);
  if (m) { const n = parseInt(m[1], 16); return [n >> 16, (n >> 8) & 255, n & 255, 1]; }
  m = /^rgba?\(\s*(\d+)\s*,\s*(\d+)\s*,\s*(\d+)\s*(?:,\s*([\d.]+)\s*)?\)$/.exec(v);
  if (m) return [+m[1], +m[2], +m[3], m[4] === undefined ? 1 : +m[4]];
  throw new Error('design/tokens.json: not a colour: ' + v);
}

const camel = (name) => name.replace(/-([a-z0-9])/g, (_, c) => c.toUpperCase());
const HEAD = 'Made by tools/design/tokens.mjs from design/tokens.json. Do not edit: change\n   design/tokens.json and run `node tools/design/tokens.mjs` (docs/design-match.md).';

export function makeCss(t) {
  const vars = (obj, pad) => Object.entries(obj).map(([k, v]) => `${pad}--${k}: ${v};`).join('\n');
  const radius = Object.fromEntries(Object.entries(t.radius).map(([k, v]) => [k, v + 'px']));
  const L = t.layout;
  const layout = { 'gb-page-width': L['page-width'] + 'px', 'gb-gutter': `clamp(${L['gutter-min']}px, ${L['gutter-vw']}vw, ${L['gutter-max']}px)`,
    'gb-page-top': L['page-top'] + 'px', 'gb-bar-height': L['bar-height'] + 'px', 'gb-nav-height': L['nav-height'] + 'px' };
  return `/* The Guts&Bolts design values, shared with the Player app (src/core/BrandTokens.h).
   ${HEAD} */
:root {
${vars(t.light, '  ')}
${vars(radius, '  ')}
  /* The frame: page width, side gaps (they grow with the window), bar heights. */
${vars(layout, '  ')}
}
/* Dark mode: when your device is set to dark (and you haven't picked light), or when you
   pick dark (theme.js turns this on and off). */
@media (prefers-color-scheme: dark) {
  :root:not([data-theme="light"]) {
${vars(t.dark, '    ')}
  }
}
`;
}

export function makeCpp(t) {
  const fmt = (a) => (a === 1 ? '1.0f' : String(a).replace(/^0\./, '0.') + 'f');
  const colours = (obj, prefix) => Object.entries(obj).map(([k, v]) => {
    const [r, g, b, a] = parseColour(v);
    const name = camel(prefix ? prefix + '-' + k : k);
    return `inline constexpr Rgba ${name.padEnd(14)} { ${String(r).padStart(3)}, ${String(g).padStart(3)}, ${String(b).padStart(3)}, ${fmt(a)} };   // --${k}: ${v}`;
  }).join('\n');
  const radii = Object.entries(t.radius).map(([k, v]) =>
    `inline constexpr float ${camel(k.replace(/^r-/, 'radius-')).padEnd(14)} = ${v}.0f;   // --${k}: ${v}px`).join('\n');
  const layout = Object.entries(t.layout).map(([k, v]) =>
    `inline constexpr float ${camel('layout-' + k).padEnd(18)} = ${Number.isInteger(v) ? v + '.0f' : v + 'f'};`).join('\n');
  return `#pragma once
// The Guts&Bolts design values, shared with the website (website/app/tokens.css).
// ${HEAD.replace('\n   ', '\n// ')}
// The Player's colours (core/Brand.h) are built from these, so the app and the site match.

namespace BrandTokens {

struct Rgba { int r, g, b; float a; };

// --- Light (the site's default look) --------------------------------------------------
${colours(t.light, '')}

// --- Dark (the site's dark mode; the Player's in-game menus and overlays) ---------------
${colours(t.dark, 'dark')}

// --- Corners ----------------------------------------------------------------------------
${radii}

// --- The frame (the site's wide.css and bars): the page is as wide as the window up to
// layoutPageWidth, with side gaps of layoutGutterVw % of the width, kept between
// layoutGutterMin and layoutGutterMax; the red bar and the tab strip's heights.
${layout}

} // namespace BrandTokens
`;
}

export function outputs(t = loadTokens()) {
  return { [OUTPUTS.css]: makeCss(t), [OUTPUTS.cpp]: makeCpp(t) };
}

if (process.argv[1] && fileURLToPath(import.meta.url) === process.argv[1]) {
  const check = process.argv.includes('--check');
  let stale = 0;
  for (const [path, text] of Object.entries(outputs())) {
    const url = new URL(path, ROOT);
    let old = null;
    try { old = readFileSync(url, 'utf8'); } catch {}
    if (old === text) continue;
    if (check) { console.error(`${path} is out of date: run node tools/design/tokens.mjs`); stale++; }
    else { writeFileSync(url, text); console.log('wrote ' + path); }
  }
  if (stale) process.exit(1);
}
