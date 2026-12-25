// "Boxed In": the Player's game rows sit in white titled boxes and its Settings popup
// dims the page behind it, like the website's rows and popups (docs/design-match.md).
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';

const read = (p) => readFileSync(new URL('../../' + p, import.meta.url), 'utf8');
const site = read('src/player/SiteUi.h');
const app = read('src/player/PlayerApp.cpp');

test('rows are white boxes with the site\'s corner size and a thin border', () => {
  const box = site.slice(site.indexOf('inline void beginBox('), site.indexOf('inline void endBox('));
  assert.match(box, /Brand::kRadiusMd/, 'medium corners, like the site\'s .box');
  assert.match(box, /Brand::kLine/, 'thin border colour from the shared tokens');
  assert.match(box, /seeAll\(id\)/, 'the "See all" link sits in the box title');
  assert.match(site, /inline void endBox\(\)/);
  const row = app.slice(app.indexOf('void PlayerApp::drawRow('), app.indexOf('void PlayerApp::drawHome('));
  assert.match(row, /Classic::beginBox\(/);
  assert.match(row, /Classic::endBox\(\)/);
});

test('the Settings popup dims the page and has round corners', () => {
  const dim = site.slice(site.indexOf('inline bool dimBackdrop('));
  assert.match(dim, /GetMainViewport/, 'covers the whole window');
  assert.ok(!/NoBringToFrontOnFocus/.test(dim.slice(0, dim.indexOf('ImGui::End()'))),
    'must not use NoBringToFrontOnFocus: ImGui then draws it under the page');
  const settings = app.slice(app.indexOf('if (m_showSettings) {'), app.indexOf('SettingsWindow::draw(&m_showSettings);'));
  assert.match(settings, /Classic::dimBackdrop\(/);
  assert.match(settings, /ImGuiStyleVar_WindowRounding, Brand::kRadiusLg/);
});
