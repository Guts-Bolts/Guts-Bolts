// Games that point at files on their maker's computer ("C:/Users/me/Downloads/jump.wav", often
// written by an AI agent) can't be published: nobody else would see or hear those files. Studio
// uploads them first. Also: games/shipped-files.txt lists every file that comes with the games.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { makeServer } from './helpers.mjs';
import { isAbsoluteLocal, luaStrings, localPathProblem } from '../local-paths.js';

const here = path.dirname(fileURLToPath(import.meta.url));
const gamesDir = path.join(here, '..', '..', 'games');
const game = (nodes) => Buffer.from(JSON.stringify({ format: 'GutsAndBolts', version: 2, info: { title: 'T' }, nodes })).toString('base64');

test('full paths on a computer are spotted, uploaded and shipped files are not', () => {
  for (const p of ['C:/Users/sam/Downloads/jump.wav', 'C:\\Users\\sam\\a.png', 'D:/art/', '\\\\nas\\share\\a.png',
    'file:///C:/a.png', '~/Music/a.mp3', '/Users/sam/a.png', '/home/sam/a.ogg', '/tmp/x.wav'])
    assert.equal(isAbsoluteLocal(p), true, p);
  for (const p of ['gb:12', 'Ball Bearing Bash/ramp.png', 'coin', 'https://x.com/a.png', '/thumb/12', 'a:b', ''])
    assert.equal(isAbsoluteLocal(p), false, p);
});

test('script strings are read without comments', () => {
  const src = 'local a = "C:/x/a.wav" -- "C:/not/this.wav"\n--[[ "C:/nor/this.wav" ]]\nlocal b = [[\nD:/long/b.png]]\nlocal c = \'it\\\'s\'';
  assert.deepEqual(luaStrings(src), ['C:/x/a.wav', 'D:/long/b.png', "it's"]);
});

test('a game with a local file is refused, without naming the folders', () => {
  const s = makeServer();
  const bob = s.signUp('bob');
  const sound = [{ id: 1, name: 'Ding', kind: 'Sound', soundId: 'C:/Users/sam/Downloads/ding.wav' }];
  let r = s.call(bob, 'upload', { kind: 'game', name: 'Dings', data: game(sound) });
  assert.equal(r.ok, false);
  assert.match(r.error, /"ding\.wav", which is only on its maker's computer/);
  assert.doesNotMatch(r.error, /sam|Downloads/);

  // In a script, as a folder the script adds names to (what an AI agent wrote for Marble Mania).
  const script = [{ id: 2, name: 'Main', kind: 'Script', source: 'local DIR = "C:/Users/sam/Downloads/MBUAudio/"\nSounds.Play(DIR .. "go.wav")' }];
  r = s.call(bob, 'upload', { kind: 'game', name: 'Marbles', data: game(script) });
  assert.equal(r.ok, false);
  assert.match(r.error, /"MBUAudio"/);

  // A comment that mentions a path is fine, and so are uploaded and shipped files.
  const fine = [{ id: 3, name: 'Main', kind: 'Script', source: '-- was C:/Users/sam/a.wav\nSounds.Play("gb:12")' },
    { id: 4, name: 'Floor', kind: 'Part', texture: 'Ball Bearing Bash/floor.png' },
    { id: 5, name: 'C:/Users/sam/name-is-just-text.png', kind: 'Part' }];
  r = s.call(bob, 'upload', { kind: 'game', name: 'Fine', data: game(fine) });
  assert.ok(r.ok, r.error);

  // Updating a published game with a local file is refused too, and the live game stays as it was.
  const id = r.asset.id;
  r = s.call(bob, 'update', { id, data: game(sound) });
  assert.equal(r.ok, false);
  assert.match(r.error, /ding\.wav/);
});

test('a path that ends in someone\'s user folder says "a file"', () => {
  const msg = localPathProblem(JSON.stringify({ nodes: [{ texture: 'C:/Users/sam' }] }));
  assert.match(msg, /uses "a file"/);
  assert.doesNotMatch(msg, /sam/);
});

test('the games that come with Guts&Bolts use no local files', () => {
  for (const f of fs.readdirSync(gamesDir).filter((x) => x.endsWith('.gbscene')))
    assert.equal(localPathProblem(fs.readFileSync(path.join(gamesDir, f), 'utf8')), '', f);
});

test('games/shipped-files.txt lists every file in the games\' folders', () => {
  const listed = fs.readFileSync(path.join(gamesDir, 'shipped-files.txt'), 'utf8').split('\n')
    .map((l) => l.trim()).filter((l) => l && !l.startsWith('#')).sort();
  const found = [];
  for (const d of fs.readdirSync(gamesDir, { withFileTypes: true }).filter((x) => x.isDirectory())) {
    const walk = (rel) => {
      for (const e of fs.readdirSync(path.join(gamesDir, rel), { withFileTypes: true })) {
        const r = rel + '/' + e.name;
        if (e.isDirectory()) walk(r); else found.push(r);
      }
    };
    walk(d.name);
  }
  found.sort();
  assert.deepEqual(listed, found, 'Remake games/shipped-files.txt (the command is at its top).');
});
