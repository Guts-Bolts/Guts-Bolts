// "Spit and Polish": small fixes that make the website look neat (website/app/finish.css).
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';

const read = (p) => readFileSync(new URL('../../' + p, import.meta.url), 'utf8');
const app = read('website/app/index.html');
const css = read('website/app/finish.css');

test('the site footer is a plain row of links: no "|" items and no stray \\n text', () => {
  const links = app.slice(app.indexOf('<div class="links">'), app.indexOf('</div>', app.indexOf('foot-socials-menu')));
  assert.ok(links.length > 100, 'found the footer links');
  assert.ok(!links.includes('|'), 'no pipe separators');
  assert.ok(!links.includes('\\n'), 'no literal \\n');
  assert.match(links, /Chat on Lyreto<\/a>\s*<details class="foot-socials">/);
});

test('finish.css loads after the page stylesheets, just before wide.css', () => {
  const at = (h) => app.indexOf('rel="stylesheet" href="' + h + '"');
  assert.ok(at('finish.css') > at('polish.css') && at('finish.css') > at('frontpage.css') && at('finish.css') > at('sitesearch.css'));
  assert.ok(at('finish.css') < at('../wide.css'));
});

test('a product picture fits its tile instead of spilling out', () => {
  assert.match(css, /\.product-icon\.has-logo img \{[^}]*width: 100%[^}]*height: 100%[^}]*object-fit: contain/);
  assert.match(css, /\.product-icon\.has-logo \{[^}]*overflow: hidden/);
});

test('a small button beside a big one is the same height', () => {
  assert.match(css, /\.btn\.big \+ \.btn:not\(\.big\) \{[^}]*padding: 12px 22px/);
});

test('ads, the cookie question and Privacy choices use the site tokens, not the old red frames', () => {
  for (const sel of ['.gb-ad', '.gb-cookies', '.gb-choices']) {
    const rule = css.match(new RegExp(sel.replace('.', '\\.') + ' \\{([^}]*)\\}'));
    assert.ok(rule, sel);
    assert.match(rule[1], /border: 1px solid var\(--line\)/, sel + ' border');
    assert.match(rule[1], /border-radius: var\(--r-(md|lg)\)/, sel + ' corners');
  }
});

test('the front page uses the brand red token, not a near-miss red', () => {
  const front = read('website/app/frontpage.css');
  assert.ok(!/#d4202a/i.test(front));
  assert.match(front, /var\(--gb-red, #e11d2a\)/);
});
