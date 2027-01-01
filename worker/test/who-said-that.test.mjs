// Voice chat's speaking icon (Who Said That?) is on the Updates page and done on the roadmap,
// and the Player has the pieces: the glow, the click to mute, and the same icon in the lists.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { BUILT_IN_UPDATES } from '../updates.js';
import update from '../updates/who-said-that.js';
import item from '../roadmap/voice-speaking-icon.js';

const src = (p) => readFileSync(new URL('../../' + p, import.meta.url), 'utf8');

test('the update is on the Updates page', () => {
  assert.ok(BUILT_IN_UPDATES.includes(update));
  const text = [update.name, update.summary, ...update.items].join(' ');
  for (const word of ['green', 'mute', 'player list', 'Players tab', 'controller'])
    assert.ok(text.includes(word), `mentions ${word}`);
  assert.ok(!/marketplace|roblox/i.test(text));
});

test('the step is done on the roadmap', () => {
  assert.equal(item.status, 'done');
  assert.ok(item.version);
  assert.ok(item.pr > 0);
  assert.ok(item.title.length < 80 && item.text.length < 600);
});

test('the Player draws the glowing icon and lets you click it to mute', () => {
  const hud = src('src/game/Hud.cpp');
  assert.match(hud, /void drawVoiceBadge\(/);
  assert.match(hud, /VoiceTag::glowRadius/);
  assert.match(hud, /std::string voiceTagAt\(/);
  assert.match(hud, /\*muteToggle = p\.name/);   // the player list's icon
  const app = src('src/player/PlayerApp.cpp');
  assert.match(app, /Hud::voiceTagAt\(/);                     // over heads
  assert.match(app, /voiceTag\.empty\(\)/);                   // (that click doesn't also hit the world)
  assert.match(app, /InvisibleButton\("##voice"/);            // the menu's Players tab
  const voice = src('src/core/Voice.h');
  assert.match(voice, /void eachTag\(/);
});
