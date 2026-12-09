// Round profile pictures for lists (group members, channel chat, My Feed, the forum,
// leaderboards, server faces): each person's real 2D avatar render, head and shoulders,
// wearing their clothes, the same character the avatar page draws.
//
// headshot(person, size) gives the markup straight away (an empty round spot); a watcher
// on the page swaps in the picture once it's drawn, so any list built from text (like
// channels.js) gets them too. What people wear is looked up in one batch (items.worn).
import { avatarHeadshot } from './avatar3d.js';

let call = null, flat = null;          // set by setupHeadshots
const people = new Map();              // key -> { avatar, wearing }
const worn = new Map();                // item id -> the item (or null: gone)
let nextKey = 1;

const esc = (s) => String(s).replace(/[&<>"']/g, (c) => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' }[c]));

// The ids someone wears: from what the server already sent (wearing), else their avatar's list.
export function wornIds(person) {
  if (!person) return [];
  if (Array.isArray(person.wearing) && person.wearing.length && typeof person.wearing[0] === 'object')
    return person.wearing.map((i) => i && i.id).filter(Boolean);
  const a = person.avatar;
  return a && Array.isArray(a.wearing) ? a.wearing.filter((x) => typeof x === 'string') : [];
}

// The markup for one round picture (a string). `person` has .avatar (and maybe .wearing).
export function headshot(person, size = 40, cls = '') {
  const key = 'h' + nextKey++;
  const items = person && Array.isArray(person.wearing) && person.wearing.length && typeof person.wearing[0] === 'object' ? person.wearing : null;
  if (items) for (const it of items) if (it && it.id && !worn.has(it.id)) worn.set(it.id, it);
  people.set(key, { avatar: (person && person.avatar) || null, ids: wornIds(person) });
  if (people.size > 4000) people.delete(people.keys().next().value);   // (old pages' entries)
  const n = Math.round(size) || 40;
  return '<span class="gb-headshot' + (cls ? ' ' + esc(cls) : '') + '" data-headshot="' + key + '" style="width:' + n + 'px;height:' + n + 'px" role="img" aria-label="Avatar"></span>';
}

// Looks up the clothes nobody has fetched yet, in batches.
async function fetchWorn(ids) {
  const missing = [...new Set(ids)].filter((id) => !worn.has(id));
  for (let i = 0; i < missing.length; i += 200) {
    const part = missing.slice(i, i + 200);
    part.forEach((id) => worn.set(id, null));   // (asked: don't ask again)
    const r = call ? await call('items.worn', { ids: part }).catch(() => null) : null;
    if (r && r.ok) for (const it of r.items || []) worn.set(it.id, it);
  }
}

let busy = false, again = false;
// Draws every picture on the page that isn't drawn yet.
export async function upgradeHeadshots(root = document) {
  if (busy) { again = true; return; }
  busy = true;
  try {
    const els = [...root.querySelectorAll('[data-headshot]:not([data-hs])')];
    if (!els.length) return;
    els.forEach((el) => { el.dataset.hs = '1'; });
    const wanted = els.map((el) => people.get(el.dataset.headshot)).filter(Boolean);
    await fetchWorn(wanted.flatMap((p) => p.ids));
    for (const el of els) {
      const p = people.get(el.dataset.headshot);
      if (!p) continue;
      const items = p.ids.map((id) => worn.get(id)).filter(Boolean);
      const size = parseInt(el.style.width, 10) || 40;
      const url = await avatarHeadshot(p.avatar, items, size).catch(() => null);
      if (!el.isConnected) continue;
      if (url) el.innerHTML = '<img src="' + url + '" alt="" draggable="false">';
      else if (flat) el.innerHTML = flat(p.avatar, size, items);   // (no WebGL here)
      el.classList.add('ready');
    }
  } finally {
    busy = false;
    if (again) { again = false; queueMicrotask(() => upgradeHeadshots(root)); }
  }
}

// call: the website's server call; flatHead(avatar, size, items) -> svg text, used only
// where the browser can't draw 3D.
export function setupHeadshots(opts) {
  call = opts.call; flat = opts.flatHead || null;
  if (typeof MutationObserver === 'undefined' || typeof document === 'undefined') return;
  let queued = false;
  new MutationObserver(() => {
    if (queued) return;
    queued = true;
    requestAnimationFrame(() => { queued = false; upgradeHeadshots(document); });
  }).observe(document.body, { childList: true, subtree: true });
  upgradeHeadshots(document);
}
