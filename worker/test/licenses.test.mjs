// Licenses and "how to use this" notes on Library uploads (worker/licenses.js; src/server
// ServerLicensesTests.cpp checks the C++ server the same way).
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { makeServer } from './helpers.mjs';
import { LICENSES, LICENSE_IDS, licenseWord, kHowto } from '../licenses.js';

const read = (p) => readFileSync(new URL('../../' + p, import.meta.url), 'utf8');
const sound = Buffer.from('ID3 some sound').toString('base64');
const upAudio = (s, me, extra = {}) => s.call(me, 'upload', Object.assign({ kind: 'audio', name: 'Boss Theme', data: sound, meta: { ext: 'mp3' }, access: 'public' }, extra));

test('the license words', () => {
  assert.deepEqual(LICENSE_IDS, ['gb-free', 'credit', 'cc0', 'cc-by', 'cc-by-sa', 'cc-by-nc', 'ask']);
  for (const l of LICENSES) assert.ok(l.name && l.text, l.id);
  assert.equal(licenseWord(''), '');
  assert.equal(licenseWord(undefined), '');
  assert.equal(licenseWord(' CC0 '), 'cc0');
  assert.equal(licenseWord('mit'), null);
});

test('pick a license and write a note when uploading, and everyone sees them', () => {
  const s = makeServer();
  const bob = s.signUp('bob');
  const r = upAudio(s, s.staff, { license: 'cc-by', howto: 'Loop it from 0:04.\nCredit "Guts".' });
  assert.ok(r.ok, r.error);
  assert.equal(r.asset.license, 'cc-by');
  assert.equal(r.asset.howto, 'Loop it from 0:04.\nCredit "Guts".');
  const seen = s.call(bob, 'asset.info', { id: r.asset.id });
  assert.equal(seen.asset.license, 'cc-by');
  assert.match(seen.asset.howto, /Loop it/);
  const none = upAudio(s, s.staff, { name: 'Quiet' });
  assert.equal(none.asset.license, '', 'not picked: ask the creator');
  assert.equal(none.asset.howto, '');
});

test('a license that isn\'t on the list stops the upload before anything is spent', () => {
  const s = makeServer();
  const before = s.nextAssetNum;
  const r = upAudio(s, s.staff, { license: 'steal-it' });
  assert.equal(r.ok, false);
  assert.match(r.error, /licenses in the list/);
  assert.equal(s.nextAssetNum, before);
});

test('only the creator or staff change it later, and leaving one out keeps it', () => {
  const s = makeServer();
  const ann = s.signUp('ann'), bob = s.signUp('bob');
  const up = upAudio(s, s.staff, { license: 'ask', howto: 'Ask me on my profile.' });
  const id = up.asset.id;
  assert.ok(up.ok, up.error);
  s.assets.get(id).creator = ann.id;   // (ann made it)
  assert.match(s.call(bob, 'asset.license', { id, license: 'cc0' }).error, /Only its creator or staff/);
  const r = s.call(ann, 'asset.license', { id, license: 'gb-free' });
  assert.ok(r.ok, r.error);
  assert.equal(r.asset.license, 'gb-free');
  assert.equal(r.asset.howto, 'Ask me on my profile.', 'no howto sent: kept');
  assert.equal(s.call(ann, 'asset.license', { id, howto: '' }).asset.howto, '', 'empty: taken off');
  assert.equal(s.call(s.staff, 'asset.license', { id, license: '' }).asset.license, '', 'staff can too');
  assert.match(s.call(ann, 'asset.license', { id, license: 'nope' }).error, /licenses in the list/);
  const long = s.call(ann, 'asset.license', { id, howto: 'x'.repeat(kHowto + 50) });
  assert.equal(long.asset.howto.length, kHowto);
});

test('games and catalog items don\'t have one', () => {
  const s = makeServer();
  const ann = s.signUp('ann');
  const game = s.addGame(ann, 'Obby');
  assert.match(s.call(ann, 'asset.license', { id: game.id, license: 'cc0' }).error, /isn't a Library upload/);
  assert.equal(s.call(ann, 'asset.info', { id: game.id }).asset.license, undefined);
  const list = s.call(null, 'asset.licenses', {});
  assert.ok(list.ok, list.error);
  assert.equal(list.licenses.length, LICENSES.length);
});

test('the Library page and the upload form show and set them', () => {
  const app = read('website/app/app.js'), page = read('website/app/licenses.js');
  assert.match(app, /licenseBox\(/);
  assert.match(app, /licensePicker\(/);
  assert.match(page, /asset\.license'/);
});

test('the website\'s copy of the license list matches the server\'s', async () => {
  const site = await import('../../website/app/licenses.js');
  assert.deepEqual(site.LICENSES, LICENSES);
});
