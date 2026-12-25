// The profile rewards gallery (#/line/rewards): every Showcase background, avatar decoration and emoji on one page.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { COSMETICS } from '../cosmetics.js';
import { NAMES, BACKGROUNDS, DECORATIONS, EMOJIS, galleryHtml } from '../../website/app/cosmetics.js';

test('the website knows every profile reward by the same name as the servers', () => {
  for (const c of COSMETICS) assert.equal(NAMES[c.id], c.name, 'name of ' + c.id);
  assert.equal(Object.keys(NAMES).length, COSMETICS.length, 'no extra names');
});

test('the gallery shows every background, decoration and emoji', () => {
  const page = galleryHtml({ avatar: '<svg id="av"></svg>', smallAvatar: '<svg id="small"></svg>' });
  for (const id of Object.keys(BACKGROUNDS)) assert.ok(page.includes('data-cosg-bg="' + id + '"'), 'background ' + id);
  for (const id of Object.keys(DECORATIONS)) assert.ok(page.includes('data-cosg-deco="' + id + '"'), 'decoration ' + id);
  for (const id of Object.keys(EMOJIS)) assert.ok(page.includes('<b>' + NAMES[id] + '</b>'), 'emoji ' + id);
  assert.ok(page.includes('Showcase backgrounds (8)') && page.includes('Avatar decorations (6)') && page.includes('Emojis (12)'));
  assert.ok(page.includes('<svg id="av"></svg>') && page.includes('<svg id="small"></svg>'), 'uses the sample avatar');
});

test('the gallery says which stations give each one this month', () => {
  const page = galleryHtml({ where: { 'bg-foundry': ['Main Line, station 30'], 'emo-bolt': ['Main Line, station 5', 'Boltworks Line, station 8'] } });
  assert.ok(page.includes('This month: Main Line, station 30'));
  assert.ok(page.includes('This month: Main Line, station 5 and Boltworks Line, station 8'));
  assert.ok(page.includes('Not on this month&#39;s line') || page.includes("Not on this month's line"));
  assert.ok(galleryHtml({ where: { 'bg-chrome': ['<b>x</b>'] } }).includes('&lt;b&gt;x&lt;/b&gt;'), 'escaped');
});

test('the gallery page draws the sample avatar, not "[object Object]"', async () => {
  const { linePages } = await import('../../website/app/line.js');
  const raw = (s) => ({ s });
  const put = (v) => (v && typeof v === 'object' && 's' in v ? v.s : Array.isArray(v) ? v.map(put).join('') : v == null || v === false ? '' : String(v));
  const html = (strings, ...vals) => raw(strings.reduce((out, str, i) => out + str + (i < vals.length ? put(vals[i]) : ''), ''));
  let shown = '';
  const hadDocument = 'document' in globalThis;
  if (!hadDocument) globalThis.document = { getElementById: () => null };
  try {
    const pages = linePages({ html, raw, show: (v) => { shown = put(v); }, call: async () => ({}), toast: () => {}, signedIn: () => false, clubSvg: () => '',
      pageCall: async () => ({ ok: true, line: { list: [{ n: 30, main: { cosmetic: { id: 'bg-foundry' } }, club: {} }] } }),
      avatarSvg: (av, size) => raw('<svg data-size="' + size + '"></svg>') });
    await pages.line('rewards');
  } finally { if (!hadDocument) delete globalThis.document; }
  assert.ok(shown.includes('<svg data-size="110"></svg>') && shown.includes('<svg data-size="34"></svg>'), 'avatars drawn');
  assert.ok(!shown.includes('[object Object]'));
  assert.ok(shown.includes('This month: Main Line, station 30'));
});
