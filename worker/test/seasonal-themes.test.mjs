// Seasonal looks (website/seasons.js): the logo and theme change by date (Halloween in
// October, autumn in November, Christmas 1 Dec - 6 Jan), one override switch, every page, no extra pictures.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import vm from 'node:vm';

const bytes = (p) => readFileSync(new URL('../../' + p, import.meta.url));
const read = (p) => bytes(p).toString('utf8');
const js = read('website/seasons.js');
const css = read('website/christmas.css');

// Runs seasons.js in a pretend page and hands back window.gbSeasons / gbChristmas.
function load({ force = '', search = '', stored = {} } = {}) {
  const store = new Map(Object.entries(stored));
  const ss = { getItem: (k) => (store.has(k) ? store.get(k) : null), setItem: (k, v) => store.set(k, String(v)), removeItem: (k) => store.delete(k) };
  const box = {
    window: {}, location: { search }, sessionStorage: ss, localStorage: { getItem: () => null },
    document: { readyState: 'complete', documentElement: { classList: { add() {}, toggle() {} } }, getElementsByTagName: () => [],
      querySelector: () => null, querySelectorAll: () => [], addEventListener() {}, head: { appendChild() {} }, createElement: () => ({ setAttribute() {} }) },
  };
  const src = js.replace("var FORCE = '';", `var FORCE = '${force}';`).replace(/if \(current !== 'christmas'\) \{/, 'if (true) {');
  vm.runInNewContext(src, box);
  return box.window;
}

test('both seasonal logos are real see-through PNGs the same shape as the normal one', () => {
  for (const p of ['website/img/logo-christmas.png', 'assets/logo/logo-christmas.png', 'website/img/logo-halloween.png', 'assets/logo/logo-halloween.png',
    'website/img/logo-autumn.png', 'assets/logo/logo-autumn.png']) {
    const b = bytes(p);
    assert.equal(b.toString('latin1', 1, 4), 'PNG', p);
    const w = b.readUInt32BE(16), h = b.readUInt32BE(20);
    assert.ok(w > h * 2.5 && w < h * 3.5, `${p} is ${w}x${h}`);
    assert.equal(b[25], 6, `${p} should have see-through edges (RGBA)`);
  }
  assert.ok(bytes('website/img/logo.png').length > 1000, 'the normal logo stays for the rest of the year');
});

test('the calendar picks the season by itself', () => {
  const { byDate } = load().gbSeasons;
  const on = (y, m, d) => byDate(new Date(y, m - 1, d));
  assert.equal(on(2026, 9, 30), '');
  assert.equal(on(2026, 10, 1), 'halloween');
  assert.equal(on(2026, 10, 31), 'halloween');
  assert.equal(on(2026, 11, 1), 'autumn');
  assert.equal(on(2026, 11, 30), 'autumn');
  assert.equal(on(2026, 12, 1), 'christmas');
  assert.equal(on(2026, 12, 25), 'christmas');
  assert.equal(on(2026, 12, 30), 'christmas');
  assert.equal(on(2026, 12, 31), 'newyear');   // (New Year takes over: new-year-theme.test.mjs)
  assert.equal(on(2027, 1, 6), 'newyear');
  assert.equal(on(2027, 1, 7), '');
  assert.equal(on(2027, 6, 15), '');
});

test('one override for everybody, and ?theme= for testing in one tab', () => {
  assert.match(js, /var FORCE = '';/);
  assert.equal(load({ force: 'halloween' }).gbSeasons.season(), 'halloween');
  assert.equal(load({ force: 'none' }).gbSeasons.season(), '');
  assert.equal(load({ search: '?theme=christmas' }).gbSeasons.season(), 'christmas');
  assert.equal(load({ search: '?theme=halloween', force: 'none' }).gbSeasons.season(), 'halloween');
  assert.equal(load({ search: '?theme=none' }).gbSeasons.season(), '');
  assert.equal(load({ search: '?theme=auto', stored: { 'gb.season': 'christmas' } }).gbSeasons.season(), load().gbSeasons.byDate());
  assert.equal(load({ stored: { 'gb.season': 'halloween' } }).gbSeasons.season(), 'halloween', 'the tab keeps its test season');
});

test('the logo follows the season', () => {
  assert.equal(load({ force: 'halloween' }).gbSeasons.logo(), 'logo-halloween.png');
  assert.equal(load({ force: 'christmas' }).gbSeasons.logo(), 'logo-christmas.png');
  assert.equal(load({ force: 'autumn' }).gbSeasons.logo(), 'logo-autumn.png');
  assert.equal(load({ force: 'none' }).gbSeasons.logo(), 'logo.png');
});

test('the site uses the same dates for Gutstober', () => {
  const app = read('website/app/app.js');
  assert.match(app, /function isGutstober\(d = new Date\(\)\) \{ return window\.gbSeasons \? window\.gbSeasons\.season\(\) === 'halloween'/);
  assert.match(app, /window\.gbSeasons\.refresh\(\)/);
});

test('visitors can turn Christmas off, and it respects less motion', () => {
  assert.match(js, /localStorage\.getItem\(SEASONS\[name\]\.key\) !== 'off'/);
  assert.match(js, /className = 'xmas-toggle'/);
  assert.match(js, /prefers-reduced-motion: reduce/);
  assert.match(js, /if \(snow \|\| calm\(\)/);
  assert.match(js, /document\.hidden/, 'snow stops while the tab is hidden');
  assert.match(css, /@media \(prefers-reduced-motion: reduce\) \{\s*\.xm-lights i::after \{ animation: none; \}/);
  assert.match(css, /\.xm-snow \{[^}]*pointer-events: none;/);
});

test('the Christmas stylesheet only loads in its season, and is drawn with code', () => {
  assert.ok(js.indexOf("if (current !== 'christmas') {") < js.indexOf("createElement('link')"));
  assert.doesNotMatch(css, /url\((?!"data:image\/svg\+xml)/, 'only inline SVG in christmas.css');
  assert.doesNotMatch(js, /\.(jpe?g|gif|webp)\b/);
});

test('every page with the logo loads seasons.js in its <head>', () => {
  const pages = { 'website/index.html': '', 'website/app/index.html': '../', 'website/products.html': '/', 'website/products/contentforge.html': '/',
    'website/products/sysfix.html': '/', 'website/checkout.html': '', 'website/bitcoin-checkout.html': '', 'website/privacy.html': '',
    'website/cookies.html': '', 'website/copyright.html': '', 'website/contact.html': '' };
  for (const [p, pre] of Object.entries(pages)) {
    const s = read(p);
    assert.ok(s.includes(`<script src="${pre}seasons.js"></script>`), p);
    assert.ok(s.indexOf('seasons.js') < s.indexOf('</head>'), p + ' loads it in <head>');
    assert.doesNotMatch(s, /christmas\.css/, p + ': seasons.js brings the stylesheet itself');
  }
  assert.match(read('worker/seo.js'), /<script src="\/seasons\.js"><\/script>/);
});
