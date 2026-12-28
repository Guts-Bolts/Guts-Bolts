// The New Year theme (0.8.4, website/seasons.js + newyear.js + newyear.css): 31 December to
// 6 January, a countdown ribbon, fireworks that respect less motion, and a switch to turn it off.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import vm from 'node:vm';

const read = (p) => readFileSync(new URL('../../' + p, import.meta.url), 'utf8');
const seasons = read('website/seasons.js'), ny = read('website/newyear.js'), css = read('website/newyear.css');

function loadSeasons(force = '') {
  const added = [], classes = new Set();
  const box = {
    window: {}, location: { search: '' }, sessionStorage: { getItem: () => null, setItem() {}, removeItem() {} }, localStorage: { getItem: () => null },
    document: { readyState: 'complete', documentElement: { classList: { add: (c) => classes.add(c), toggle() {} } }, getElementsByTagName: () => [],
      currentScript: { src: 'https://gutsandbolts.net/seasons.js?v=1' },
      querySelector: () => null, querySelectorAll: () => [], addEventListener() {}, head: { appendChild: (x) => added.push(x) },
      createElement: (tag) => ({ tag, setAttribute() {} }) },
  };
  vm.runInNewContext(seasons.replace("var FORCE = '';", `var FORCE = '${force}';`), box);
  return { w: box.window, added, classes };
}

test('the calendar turns Christmas into New Year on the 31st', () => {
  const { byDate } = loadSeasons('none').w.gbSeasons;   // (the date check needs no season on)
  assert.equal(byDate(new Date(2026, 11, 30)), 'christmas');
  assert.equal(byDate(new Date(2026, 11, 31, 0, 1)), 'newyear');
  assert.equal(byDate(new Date(2027, 0, 1)), 'newyear');
  assert.equal(byDate(new Date(2027, 0, 6, 23, 59)), 'newyear');
  assert.equal(byDate(new Date(2027, 0, 7)), '');
});

test('New Year brings in its own stylesheet and script, and keeps the normal logo', () => {
  const { w, added, classes } = loadSeasons('newyear');
  assert.equal(w.gbSeasons.season(), 'newyear');
  assert.equal(w.gbSeasons.logo(), 'logo.png');
  assert.deepEqual(added.map((x) => x.href || x.src), ['https://gutsandbolts.net/newyear.css', 'https://gutsandbolts.net/newyear.js']);
  assert.ok(classes.has('gb-ny') && classes.has('gb-ny-season'));
  assert.equal(w.gbChristmas.isOn(), false, 'no Christmas bits at New Year');
});

test('the ribbon counts down on the 31st, then wishes a happy new year', () => {
  const box = { window: {}, document: { readyState: 'loading', documentElement: { classList: { toggle() {} } }, addEventListener() {} }, localStorage: { getItem: () => null } };
  vm.runInNewContext(ny, box);
  const { words, nextYear, msLeft } = box.window.gbNewYear;
  const eve = new Date(2026, 11, 31, 21, 47, 30);
  assert.equal(nextYear(eve), 2027);
  assert.equal(msLeft(eve), (2 * 3600 + 12 * 60 + 30) * 1000);
  assert.equal(words(eve).big, '2 hours 13 minutes to 2027!');
  assert.equal(words(new Date(2026, 11, 31, 23, 59, 50)).big, '10 seconds to 2027!');
  assert.equal(words(new Date(2027, 0, 1, 0, 0, 5)).big, 'Happy New Year 2027 from Guts&Bolts!');
  assert.equal(words(new Date(2027, 0, 5)).big, 'Happy New Year 2027 from Guts&Bolts!');
});

test('visitors can switch it off, and less motion means no fireworks', () => {
  assert.match(ny, /var KEY = 'gb\.newyear'/);
  assert.match(ny, /if \(fw \|\| calm\(\) \|\| !document\.body\) return;/);
  assert.match(ny, /document\.hidden/);
  assert.match(css, /prefers-reduced-motion: reduce/);
  assert.match(css, /html:not\(\.gb-ny\) \.ny-ribbon \{ display: none; \}/);
  // No pictures: drawn with CSS, SVG and canvas only.
  assert.doesNotMatch(ny + css, /\.(png|jpe?g|gif|webp)\b/);
});
