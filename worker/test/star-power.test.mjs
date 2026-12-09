// "Star Power": the Products page redo, Starstruck OS (in development), G&B Radio and
// G&B Wallpapers (website/app/radio.js, wallpapers.js), and website Fyxa's gb_products.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync, existsSync } from 'node:fs';
import { PRODUCTS, APPS, GROUPS, productOf, activeLink } from '../../website/app/products.js';
import { STATIONS, shuffled } from '../../website/app/radio.js';
import { shapeOf, kWallpaperTag } from '../../website/app/wallpapers.js';
import { productsText, FYXA_WEB_TOOLS, runTool } from '../../website/app/fyxaweb.js';

const read = (p) => readFileSync(new URL('../../' + p, import.meta.url), 'utf8');

test('the Products page lists every website product, in its group', () => {
  const page = read('website/products.html');
  for (const p of PRODUCTS) assert.match(page, new RegExp('data-product="' + p.id + '"'), p.id + ' is on the Products page');
  for (const g of GROUPS) if (g.products.length) assert.match(page, new RegExp('id="group-' + g.id + '"'), g.id);
  assert.match(page, /id="status"/, 'the label key is there');
  assert.ok(!/Marketplace/.test(page));
});

test('Starstruck OS is honest: in development, no download, logo on a see-through background', () => {
  const st = APPS.find((a) => a.id === 'starstruckos');
  assert.ok(st);
  assert.equal(st.stage, 'dev');
  const page = read('website/products/starstruckos.html');
  assert.match(page, /In development/);
  assert.ok(!/class="dl\b|\/download\//.test(page), 'no download links while it is being made');
  assert.ok(!/github\.com/i.test(page), 'no private repo links');
  for (const f of ['website/img/starstruck-os.png', 'website/img/starstruck-os-small.png', 'assets/starstruck-os/logo.png'])
    assert.ok(existsSync(new URL('../../' + f, import.meta.url)), f);
  const png = readFileSync(new URL('../../website/img/starstruck-os.png', import.meta.url));
  assert.equal(png[25], 6, 'the logo PNG has an alpha channel (colour type 6)');
  assert.match(productsText(), /Starstruck OS[^\n]*NO download yet/);
});

test('Radio and Wallpapers are open products with their own pages', () => {
  const app = read('website/app/app.js');
  for (const id of ['radio', 'wallpapers']) {
    const p = PRODUCTS.find((x) => x.id === id);
    assert.equal(p.status, 'open');
    assert.equal(productOf(id).id, id);
    assert.match(app, new RegExp('pages\\.' + id + ' = '));
  }
  assert.ok(GROUPS.find((g) => g.id === 'media').products.includes('radio'));
  assert.ok(GROUPS.find((g) => g.id === 'creation').products.includes('wallpapers'));
  assert.equal(activeLink('wallpapers', '#/wallpapers?sort=top'), 'wallpapers-top');
  assert.equal(activeLink('wallpapers', '#/wallpapers'), 'wallpapers');
  assert.match(read('website/app/index.html'), /href="radio\.css"/);
});

test('Radio stations only use Audio lists (no new server calls)', () => {
  const ids = new Set();
  for (const s of STATIONS) {
    assert.match(s.id, /^[a-z]+$/); assert.ok(!ids.has(s.id)); ids.add(s.id);
    assert.ok(s.name && s.about && s.args && /^#[0-9a-f]{6}$/.test(s.color), s.id);
  }
  const src = read('website/app/radio.js');
  const ops = [...src.matchAll(/pageCall\('([a-z.]+)'/g)].map((m) => m[1]);
  assert.deepEqual([...new Set(ops)], ['audio.list']);
  const list = [1, 2, 3, 4, 5, 6];
  const mixed = shuffled(list, () => 0.3);
  assert.deepEqual([...mixed].sort(), list, 'shuffle keeps every song');
  assert.deepEqual(list, [1, 2, 3, 4, 5, 6], 'and leaves the original alone');
});

test('Wallpapers are Art pieces with the wallpaper tag, sorted into PC and phone shapes', () => {
  assert.equal(kWallpaperTag, 'wallpaper');
  assert.equal(shapeOf(1920, 1080), 'wide');
  assert.equal(shapeOf(1080, 1920), 'tall');
  assert.equal(shapeOf(1000, 1000), 'square');
  assert.equal(shapeOf(0, 0), '');
  const src = read('website/app/wallpapers.js');
  const ops = [...src.matchAll(/pageCall\('([a-z.]+)'/g)].map((m) => m[1]);
  assert.deepEqual([...new Set(ops)], ['art.list']);
  assert.match(read('website/app/art.js'), /params\(\)\.get\('tag'\)/, '#/artpost?tag=wallpaper fills the tag in');
});

test('website Fyxa can list the products without any server call', async () => {
  assert.ok(FYXA_WEB_TOOLS.some((t) => t.function.name === 'gb_products'));
  let calls = 0;
  const r = await runTool('gb_products', {}, { call: async () => { calls++; return { ok: true }; }, me: () => null });
  assert.equal(calls, 0);
  for (const p of PRODUCTS) assert.ok(r.text.includes(p.name), p.name);
  assert.match(r.text, /Radio/);
});
