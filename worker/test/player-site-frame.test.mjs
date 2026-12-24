// "Edge to Edge": the Player's frame matches the website's: red bars across the whole
// window, the page as wide as the site's (sizes from design/tokens.json), pill tabs,
// "See all »" links and no old 2011 blue (docs/design-match.md).
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';

const read = (p) => readFileSync(new URL('../../' + p, import.meta.url), 'utf8');
const app = read('src/player/PlayerApp.cpp');

test('the page column uses the site\'s width and side gaps from the shared tokens', () => {
  assert.match(app, /BrandTokens::layoutGutterVw/);
  assert.match(app, /std::min\(BrandTokens::layoutPageWidth, size\.x\)/);
  assert.match(app, /BrandTokens::layoutBarHeight/);
  assert.match(app, /BrandTokens::layoutNavHeight/);
  assert.match(app, /BrandTokens::layoutPageTop/);
});

test('the red bar and the tab strip run edge to edge, with square corners', () => {
  const bar = app.slice(app.indexOf('void PlayerApp::drawTopBar('), app.indexOf('bool PlayerApp::drawTile('));
  assert.ok(!/RoundCornersTop|RoundCornersBottom/.test(bar), 'no rounded bar corners');
  assert.match(bar, /gradientRect\(dl, ImVec2\(edgeL, b0\.y\), ImVec2\(edgeR, b1\.y\)/);
  assert.match(bar, /gradientRect\(dl, ImVec2\(edgeL, n0\.y\), ImVec2\(edgeR, n1\.y\)/);
  assert.match(bar, /PushFont\(Brand::headFont, 0\.0f\)/, 'tab labels in the heading font');
});

test('pill tabs and "See all" links like the site', () => {
  const site = read('src/player/SiteUi.h');
  assert.match(site, /inline bool tab\(const char\* label, bool on/);
  assert.match(site, /inline bool seeAll\(/);
  assert.match(app, /Classic::beginBox\(title, title, seeAll \? &more : nullptr\)/);
  assert.match(app, /Classic::tab\(tabs\[i\], on/);
  assert.match(read('src/player/PlayerLogin.cpp'), /Classic::tab\(tabs\[i\], on/);
});

test('no old 2011 blue left in the Settings window', () => {
  assert.ok(!app.includes('ImVec4(0.86f, 0.91f, 0.98f, 1)'));
  assert.ok(!app.includes('ImVec4(0.80f, 0.88f, 0.98f, 1)'));
});
