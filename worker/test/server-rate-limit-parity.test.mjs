// Both servers limit the same requests the same way: every request in worker/server.js's COSTLY
// table (with its modules' *_COSTLY tables) that src/server also handles must be in
// src/server/ServerShield.cpp's kCostly with the same numbers, and kCostly has nothing extra.
// (31 limits were missing from the C++ server before this check.)
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync, readdirSync } from 'node:fs';
import { COSTLY } from '../server.js';

const root = new URL('../../src/server/', import.meta.url);
const shield = readFileSync(new URL('ServerShield.cpp', root), 'utf8');
const start = shield.indexOf('kCostly[] = {');
const table = shield.slice(start, shield.indexOf('};', start));
const cpp = {};
for (const m of table.matchAll(/\{"([^"]+)",\s*(\d+),\s*(\d+),\s*(\d+)\}/g)) cpp[m[1]] = [+m[2], +m[3], +m[4]];
const cppSource = readdirSync(root).filter((f) => f.endsWith('.cpp')).map((f) => readFileSync(new URL(f, root), 'utf8')).join('\n');
const handledInCpp = (op) => cppSource.includes('name == "' + op + '"') || cppSource.includes('"' + op + '"');

test('kCostly was read', () => {
  assert.ok(Object.keys(cpp).length > 50, 'found ' + Object.keys(cpp).length + ' rows');
});

test('every limited request the C++ server handles is limited there too, the same way', () => {
  const missing = [], different = [];
  for (const [op, v] of Object.entries(COSTLY)) {
    if (!cpp[op]) { if (handledInCpp(op)) missing.push(op); }
    else if (cpp[op].join() !== v.join()) different.push(op + ' (website ' + v + ', C++ ' + cpp[op] + ')');
  }
  assert.deepEqual(missing, [], 'add these to kCostly in src/server/ServerShield.cpp');
  assert.deepEqual(different, [], 'these limits differ');
});

test('the C++ server has no limits the website server lacks', () => {
  assert.deepEqual(Object.keys(cpp).filter((op) => !COSTLY[op]), []);
});
