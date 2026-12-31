// A game that still points at a file on its maker's computer ("C:/Users/me/Downloads/jump.wav"),
// usually written by an AI agent: it works on that one computer and nowhere else, so other
// players see and hear nothing. The server refuses to publish it; Studio uploads those files
// first (src/editor/EditorOnline.cpp). src/online/LocalAssets.cpp is the same check for
// src/server, with the same words.

const ROOTS = ['Users/', 'home/', 'tmp/', 'private/', 'var/', 'mnt/', 'Volumes/', 'root/',
  'storage/', 'sdcard/', 'data/', 'opt/', 'media/', 'Library/', 'Applications/'];
// Words people read, never file references (a Part called "C:/logo.png" is just a name).
const TEXT_KEYS = new Set(['name', 'title', 'description', 'author', 'text', 'placeholder', 'toolTip',
  'action', 'object', 'tag', 'tags', 'label']);

// A full path on somebody's computer.
export function isAbsoluteLocal(s) {
  if (typeof s !== 'string' || s.length < 3 || s.length > 1024 || /[\r\n]/.test(s)) return false;
  if (/^[A-Za-z]:[\\/]/.test(s)) return true;          // C:\ or C:/
  if (/^\\\\[^\\]/.test(s)) return true;               // \\server\share
  if (/^file:/i.test(s)) return true;
  if (/^~[\\/]/.test(s)) return true;
  if (s[0] === '/') return ROOTS.some((r) => s.startsWith(r, 1));
  return false;
}

// The string literals in a script (decoded), comments skipped. Same rules as LocalAssets::luaStrings.
export function luaStrings(src) {
  const out = [];
  const n = src.length;
  const longBracket = (i) => {
    if (src[i] !== '[') return -1;
    let j = i + 1, level = 0;
    while (j < n && src[j] === '=') { level++; j++; }
    return j < n && src[j] === '[' ? level : -1;
  };
  let i = 0;
  while (i < n) {
    const c = src[i];
    if (c === '-' && src[i + 1] === '-') {
      const level = longBracket(i + 2);
      if (level >= 0) {
        const close = src.indexOf(']' + '='.repeat(level) + ']', i + 2 + level + 2);
        i = close < 0 ? n : close + level + 2;
      } else {
        while (i < n && src[i] !== '\n') i++;
      }
      continue;
    }
    if (c === '[') {
      const level = longBracket(i);
      if (level >= 0) {
        const open = i + level + 2;
        const close = src.indexOf(']' + '='.repeat(level) + ']', open);
        let start = open;
        if (src[start] === '\r') start++;
        if (src[start] === '\n') start++;
        out.push(src.slice(start, close < 0 ? n : close));
        i = close < 0 ? n : close + level + 2;
        continue;
      }
      i++;
      continue;
    }
    if (c === '"' || c === '\'' || c === '`') {
      let j = i + 1, value = '', closed = false;
      while (j < n) {
        const d = src[j];
        if (d === '\\' && j + 1 < n) {
          const e = src[j + 1];
          value += e === 'n' ? '\n' : e === 't' ? '\t' : e === 'r' ? '\r' : e;
          j += 2;
          continue;
        }
        if (d === c) { closed = true; break; }
        if (d === '\n') break;
        value += d;
        j++;
      }
      if (closed) out.push(value);
      i = closed ? j + 1 : j;
      continue;
    }
    i++;
  }
  return out;
}

const fileName = (p) => {
  const t = p.replace(/[\\/]+$/, '');
  const k = Math.max(t.lastIndexOf('/'), t.lastIndexOf('\\'));
  return k < 0 ? t : t.slice(k + 1);
};

// The first full local path in a game's data, or ''.
export function firstLocalPath(game) {
  let found = '';
  const walk = (x, key) => {
    if (found) return;
    if (Array.isArray(x)) { for (const y of x) { walk(y, key); if (found) return; } return; }
    if (x && typeof x === 'object') {
      for (const [k, v] of Object.entries(x)) {
        if (found) return;
        if (k === 'source' && typeof v === 'string') {
          for (const s of luaStrings(v)) if (isAbsoluteLocal(s)) { found = s; return; }
          continue;
        }
        walk(v, k);
      }
      return;
    }
    if (typeof x === 'string' && !TEXT_KEYS.has(key) && isAbsoluteLocal(x)) found = x;
  };
  walk(game, '');
  return found;
}

// Why the server won't take this game ('' = it's fine). `data` is the game file (bytes or text).
// Names only the file, never its folders (they often hold the maker's name).
export function localPathProblem(data) {
  let game;
  try {
    game = JSON.parse(typeof data === 'string' ? data : new TextDecoder().decode(data));
  } catch {
    return '';
  }
  const found = firstLocalPath(game);
  if (!found) return '';
  let name = fileName(found);
  const parent = fileName(found.replace(/[\\/]+$/, '').slice(0, -name.length || undefined)).toLowerCase();
  if (!name || name.length > 80 || parent === 'users' || parent === 'home' || !parent) name = 'a file';
  return 'This game uses "' + name + '", which is only on its maker\'s computer, so other players can\'t see or hear it. ' +
    'Publish it from Studio (it uploads files like this for you), or upload the file on the Create page and use its gb:<id>.';
}
