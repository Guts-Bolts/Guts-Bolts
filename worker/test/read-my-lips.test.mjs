// Voice captions (Read My Lips) are on the Updates page and done on the roadmap, and the
// Player has the pieces: the model built in, the setting, the voice-message mark, the filter.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { BUILT_IN_UPDATES } from '../updates.js';
import update from '../updates/read-my-lips.js';
import item from '../roadmap/voice-captions.js';

const src = (p) => readFileSync(new URL('../../' + p, import.meta.url), 'utf8');

test('the update is on the Updates page', () => {
  assert.ok(BUILT_IN_UPDATES.includes(update));
  const text = [update.name, update.summary, ...update.items].join(' ');
  for (const word of ['voice message', 'chat filter', 'muted', 'Voice Captions', 'outside service'])
    assert.ok(text.includes(word), `mentions ${word}`);
  assert.ok(!/marketplace|roblox/i.test(text));
});

test('the step is done on the roadmap', () => {
  assert.equal(item.status, 'done');
  assert.ok(item.version);
  assert.ok(item.pr > 0);
  assert.ok(item.title.length < 80 && item.text.length < 600);
});

test('the Player writes speech out on the device and shows it as a voice message', () => {
  const cmake = src('CMakeLists.txt');
  assert.match(cmake, /ggml-tiny\.en-q5_1\.bin/);            // the model, built in
  assert.match(cmake, /gb_add_speech\(GutsAndBoltsPlayer\)/);
  const stt = src('src/player/SpeechToText.cpp');
  assert.match(stt, /\.incbin/);
  assert.doesNotMatch(stt, /https?:\/\//);                     // no sound goes anywhere
  const net = src('src/net/NetGame.cpp');
  assert.match(net, /t == "vcap"/);
  assert.match(net, /TextFilter::filter\(cleanText\(said, 200\)\)/);   // the chat filter
  assert.match(net, /!Voice::muted\(from\)/);                          // not from muted people
  const settings = src('src/core/Settings.h');
  assert.match(settings, /bool\s+voiceCaptions = true/);
  assert.match(src('src/player/PlayerApp.cpp'), /"\(voice message\)"/);
});
