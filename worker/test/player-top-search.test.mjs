// "Seek and Ye Shall Find": the Player has the website's search box in its top bar (with
// the "/" shortcut) and a Search page with the same groups of results as the site's,
// from the server's search.all (docs/design-match.md).
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';

const read = (p) => readFileSync(new URL('../../' + p, import.meta.url), 'utf8');
const social = read('src/player/PlayerSocial.cpp');
const app = read('src/player/PlayerApp.cpp');

test('the top bar has the site\'s search box, with the same hint and the "/" shortcut', () => {
  assert.match(app, /drawTopSearch\(ImVec2\(searchLeft/);
  assert.match(social, /"Search games, items, people, videos\.\.\."/);
  assert.match(social, /ImGuiKey_Slash/);
  assert.match(read('website/app/index.html'), /Search games, items, people, videos/, 'the site uses the same hint');
});

test('the Search page asks the server like the site does, and shows its groups in boxes', () => {
  assert.match(social, /Online::request\("search\.all", \{\{"q", q\}, \{"each", 10\}\}/);
  assert.match(read('website/app/sitesearch.js'), /pageCall\('search\.all', \{ q, each: 10 \}\)/);
  const page = social.slice(social.indexOf('void PlayerApp::drawSearch()'));
  assert.match(page, /Classic::beginBox\(/);
  assert.match(page, /Search results for \\"/);
  assert.match(page, /Nothing found\. Try fewer or different words\./);
  assert.match(app, /case Page::Search:\s+drawSearch\(\); break;/);
});

test('a result opens the right place: profiles, groups, forum threads, games and items in the Player', () => {
  const open = social.slice(social.indexOf('void PlayerApp::openSearchResult('), social.indexOf('void PlayerApp::drawSearch()'));
  for (const k of ['people', 'groups', 'forum', 'games', 'items']) assert.match(open, new RegExp(`kind == "${k}"`));
  assert.match(open, /asset\.info/);
  assert.match(open, /https:\/\/gutsandbolts\.net\/app\//, 'videos, audio, art and courses open on the website');
});
