// The Christmas theme ("Tinsel Town"): one switch, every page, Script's own logo, no extra pictures.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import vm from 'node:vm';

const bytes = (p) => readFileSync(new URL('../../' + p, import.meta.url));
const read = (p) => bytes(p).toString('utf8');
const js = read('website/christmas.js');
const css = read('website/christmas.css');

test('the Christmas logo is a real see-through PNG the same shape as the normal one', () => {
  for (const p of ['website/img/logo-christmas.png', 'assets/logo/logo-christmas.png']) {
    const b = bytes(p);
    assert.equal(b.toString('latin1', 1, 4), 'PNG', p);
    const w = b.readUInt32BE(16), h = b.readUInt32BE(20);
    assert.ok(w > h * 2.5 && w < h * 3.5, `${p} is ${w}x${h}`);
    assert.equal(b[25], 6, `${p} should have see-through edges (RGBA)`);
  }
  assert.ok(bytes('website/img/logo.png').length > 1000, 'the normal logo stays for after the holidays');
});

test('christmas.js loads christmas.css by itself, only in season', () => {
  assert.match(js, /link\.href = me\.replace\(\/christmas\\\.js/);
  assert.ok(js.indexOf('if (!available())') < js.indexOf("createElement('link')"));
});

test('one switch at the top of christmas.js, on by itself from 1 December to 6 January', () => {
  assert.match(js, /var MODE = 'season';/);
  const box = { document: { documentElement: { classList: { add() {} } } }, window: {}, localStorage: { getItem: () => null } };
  vm.runInNewContext(js.replace("var MODE = 'season';", "var MODE = 'off';"), box);
  assert.equal(box.window.gbChristmas.isOn(), false, "MODE 'off' switches everything off");
  const season = js.match(/function inSeason\(d\) \{[^\n]+\}/)[0];
  const inSeason = vm.runInNewContext('(' + season.replace('function inSeason', 'function') + ')');
  assert.equal(inSeason(new Date(2026, 11, 1)), true);
  assert.equal(inSeason(new Date(2026, 11, 25)), true);
  assert.equal(inSeason(new Date(2027, 0, 6)), true);
  assert.equal(inSeason(new Date(2027, 0, 7)), false);
  assert.equal(inSeason(new Date(2026, 10, 30)), false);
  assert.equal(inSeason(new Date(2026, 9, 31)), false, 'Gutstober keeps October');
});

test('visitors can turn it off, and it respects less motion', () => {
  assert.match(js, /localStorage\.getItem\(KEY\) !== 'off'/);
  assert.match(js, /className = 'xmas-toggle'/);
  assert.match(js, /prefers-reduced-motion: reduce/);
  assert.match(js, /if \(snow \|\| calm\(\)/);
  assert.match(js, /document\.hidden/, 'snow stops while the tab is hidden');
  assert.match(css, /@media \(prefers-reduced-motion: reduce\) \{\s*\.xm-lights i::after \{ animation: none; \}/);
  assert.match(css, /\.xm-snow \{[^}]*pointer-events: none;/);
});

test('everything is drawn with code: no pictures besides the logo', () => {
  assert.doesNotMatch(css, /url\((?!"data:image\/svg\+xml)/, 'only inline SVG in christmas.css');
  assert.doesNotMatch(js, /\.(jpe?g|gif|webp)\b/);
});

test('every page with the logo loads the theme', () => {
  const pages = { 'website/index.html': '', 'website/app/index.html': '../', 'website/products.html': '/', 'website/products/contentforge.html': '/',
    'website/products/sysfix.html': '/', 'website/checkout.html': '', 'website/bitcoin-checkout.html': '', 'website/privacy.html': '',
    'website/cookies.html': '', 'website/copyright.html': '', 'website/contact.html': '' };
  for (const [p, pre] of Object.entries(pages)) {
    const s = read(p);
    assert.ok(s.includes(`<script src="${pre}christmas.js"></script>`), p);
    assert.doesNotMatch(s, /christmas\.css/, p + ': christmas.js brings its own stylesheet');
    assert.ok(s.indexOf('christmas.js') < s.indexOf('</head>'), p + ' loads it in <head>');
  }
  assert.match(read('worker/seo.js'), /<script src="\/christmas\.js"><\/script>/);
});
