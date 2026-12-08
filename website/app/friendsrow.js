// The friends row: your friends as round avatar pictures in one line, like Roblox's home page.
// Under each name is the game they're in. A green badge with a controller = playing a game,
// a blue badge with a person = online. Point at a friend (or tap them on a phone) and a little
// card opens: "Ann is playing Obby" with Join (when you can join them), Chat and View Profile.
// Used on the Home page and the Friends page (app.js). friends.list (worker/server.js and
// src/server/ServerFriends.cpp) sends each friend's online/playing state, avatar and wearing.
//
//   sortFriends(friends)                 -> playing first, then online, then offline (A-Z inside each)
//   friendsRowBox(friends, o)            -> the box's HTML (a string)
//       o.requests: friend requests waiting for you (the number on the Add Friends circle)
//   mountFriendsRow(root, friends, o)    -> draws the avatar pictures and wires up the card
//       o.picture(avatar, wearing, size) -> a promise of a picture URL (avatar3d.js avatarPicture)
//       o.chat(friend)                   -> opens a chat with them (chatdock.js chatWith)

const esc = (s) => String(s ?? '').replace(/[&<>"']/g, (c) => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' }[c]));
const nameOf = (p) => p.username || p.name || 'A friend';
const profileOf = (p) => '#/user/' + encodeURIComponent(p.userId || p.id);
const stateOf = (p) => (p.playing && p.playing.game ? 'playing' : p.online ? 'online' : 'offline');

const ICON = {
  plus: '<svg viewBox="0 0 24 24" width="34" height="34" aria-hidden="true"><path d="M12 4v16M4 12h16" stroke="currentColor" stroke-width="2.6" stroke-linecap="round"/></svg>',
  game: '<svg viewBox="0 0 24 24" width="13" height="13" aria-hidden="true"><path fill="currentColor" d="M7 6h10a5 5 0 0 1 4.9 6l-.8 4.1a2.5 2.5 0 0 1-4.2 1.3L14.6 15H9.4l-2.3 2.4a2.5 2.5 0 0 1-4.2-1.3L2.1 12A5 5 0 0 1 7 6zm0 3.2a.8.8 0 0 0-.8.8v1.2H5a.8.8 0 0 0 0 1.6h1.2V14a.8.8 0 0 0 1.6 0v-1.2H9a.8.8 0 0 0 0-1.6H7.8V10a.8.8 0 0 0-.8-.8zm9.5.3a1.1 1.1 0 1 0 0 2.2 1.1 1.1 0 0 0 0-2.2zm-2 2.4a1.1 1.1 0 1 0 0 2.2 1.1 1.1 0 0 0 0-2.2z"/></svg>',
  person: '<svg viewBox="0 0 24 24" width="13" height="13" aria-hidden="true"><circle cx="12" cy="8" r="4" fill="currentColor"/><path fill="currentColor" d="M4 20a8 8 0 0 1 16 0z"/></svg>',
};

export function sortFriends(friends) {
  const rank = { playing: 0, online: 1, offline: 2 };
  return [...(friends || [])].filter(Boolean)
    .sort((a, b) => rank[stateOf(a)] - rank[stateOf(b)] || nameOf(a).localeCompare(nameOf(b)));
}

function tile(p) {
  const state = stateOf(p), id = esc(p.id || p.userId);
  const badge = state === 'playing' ? '<span class="fr-badge playing" title="In a game">' + ICON.game + '</span>'
    : state === 'online' ? '<span class="fr-badge online" title="Online">' + ICON.person + '</span>' : '';
  return '<a class="fr-friend ' + state + '" href="' + esc(profileOf(p)) + '" data-fr="' + id + '" aria-haspopup="dialog">' +
    '<span class="fr-circle"><span class="fr-pic" data-fr-pic="' + id + '">' + esc(nameOf(p).slice(0, 1).toUpperCase()) + '</span>' + badge + '</span>' +
    '<span class="fr-name">' + esc(nameOf(p)) + '</span>' +
    (state === 'playing' ? '<span class="fr-game">' + esc(p.playing.title || 'a game') + '</span>' : '') + '</a>';
}

export function friendsRowBox(friends, o = {}) {
  const list = sortFriends(friends), requests = o.requests || 0;
  const add = '<a class="fr-friend fr-add" href="' + (requests ? '#/friends' : '#/people') + '">' +
    '<span class="fr-circle">' + ICON.plus + (requests ? '<span class="fr-count" title="Friend requests">' + (requests > 99 ? '99+' : requests) + '</span>' : '') + '</span>' +
    '<span class="fr-name">Add Friends</span></a>';
  return '<div class="box friends-row"><h2 class="boxhead"><a href="#/friends">Friends (' + list.length + ') &rsaquo;</a></h2>' +
    '<div class="fr-wrap"><div class="fr-scroll">' + add + list.map(tile).join('') + '</div></div>' +
    (list.length ? '' : '<p class="small muted">No friends yet. Find some on the <a href="#/people">People</a> page!</p>') + '</div>';
}

// The little card for one friend.
export function friendCard(p) {
  const state = stateOf(p), g = p.playing || {};
  const who = '<b>' + esc(nameOf(p)) + '</b>';
  const head = state === 'playing'
    ? '<a class="fr-card-thumb" href="#/game/' + esc(encodeURIComponent(g.game)) + '"><img data-thumb="' + esc(g.game) + '" alt=""></a>' +
      '<div class="fr-card-text"><div>' + who + ' is playing</div><a class="fr-card-game" href="#/game/' + esc(encodeURIComponent(g.game)) + '">' + esc(g.title || 'a game') + '</a></div>'
    : '<div class="fr-card-text"><div>' + who + '</div><div class="small muted">' + (state === 'online' ? 'Online' : 'Offline') + '</div></div>';
  const join = state !== 'playing' ? ''
    : !g.session ? '<button class="btn fr-btn" disabled title="Their privacy settings don\'t let you join them">Can\'t join</button>'
    : '<button class="btn green fr-btn" data-act="joinServer" data-id="' + esc(g.game) + '" data-name="' + esc(g.title || 'a game') +
      '" data-server="' + esc(g.session) + '"' + (g.full ? ' disabled title="That server is full"' : '') + '>' + (g.full ? 'Full' : 'Join') + '</button>';
  return '<div class="fr-card-head">' + head + '</div>' + join +
    '<button type="button" class="btn fr-btn" data-fr-chat="' + esc(p.id) + '">Chat</button>' +
    '<a class="fr-profile" href="' + esc(profileOf(p)) + '">View Profile</a>';
}

export function mountFriendsRow(root, friends, o = {}) {
  if (!root) return;
  const wrap = root.querySelector('.fr-wrap'), scroll = root.querySelector('.fr-scroll');
  if (!wrap || !scroll) return;
  const byId = new Map((friends || []).map((p) => [String(p.id || p.userId), p]));
  // Their avatar pictures (the letter stays if the browser can't draw them).
  if (o.picture) {
    for (const p of byId.values()) {
      o.picture(p.avatar, p.wearing || [], 72).then((url) => {
        const el = root.querySelector('[data-fr-pic="' + CSS.escape(String(p.id || p.userId)) + '"]');
        if (url && el) el.innerHTML = '<img src="' + esc(url) + '" alt="">';
      }).catch(() => {});
    }
  }
  const card = document.createElement('div');
  card.className = 'fr-card';
  card.setAttribute('role', 'dialog');
  card.hidden = true;
  wrap.append(card);
  let openId = '', closeTimer = 0;
  // A mouse opens the card by pointing; a finger (or pen) opens it by tapping.
  let touch = false;
  root.addEventListener('pointerdown', (e) => { touch = e.pointerType !== 'mouse'; }, true);
  const hoverable = () => !touch;
  const close = () => { clearTimeout(closeTimer); card.hidden = true; openId = ''; scroll.querySelectorAll('.fr-friend.open').forEach((x) => x.classList.remove('open')); };
  const open = (el) => {
    clearTimeout(closeTimer);
    const p = byId.get(el.dataset.fr);
    if (!p) return;
    if (openId === el.dataset.fr && !card.hidden) return;
    close();
    openId = el.dataset.fr;
    el.classList.add('open');
    card.innerHTML = friendCard(p);
    card.hidden = false;
    if (o.thumbs) o.thumbs(card);
    // Under the friend, kept inside the box.
    const w = wrap.getBoundingClientRect(), t = el.getBoundingClientRect();
    const left = Math.max(0, Math.min(t.left - w.left + t.width / 2 - card.offsetWidth / 2, w.width - card.offsetWidth));
    card.style.left = left + 'px';
    card.style.top = (t.bottom - w.top + 4) + 'px';
  };
  const later = () => { clearTimeout(closeTimer); closeTimer = setTimeout(close, 180); };
  scroll.addEventListener('mouseover', (e) => { const el = e.target.closest('[data-fr]'); if (el && hoverable()) open(el); });
  scroll.addEventListener('mouseout', (e) => { if (e.target.closest('[data-fr]') && hoverable()) later(); });
  scroll.addEventListener('focusin', (e) => { const el = e.target.closest('[data-fr]'); if (el && !touch) open(el); });   // (keyboard)
  card.addEventListener('mouseenter', () => clearTimeout(closeTimer));
  card.addEventListener('mouseleave', () => { if (hoverable()) later(); });
  scroll.addEventListener('scroll', close, { passive: true });
  // A tap (phones): the first one opens the card, a second tap on the same friend goes to their profile.
  scroll.addEventListener('click', (e) => {
    const el = e.target.closest('[data-fr]');
    if (!el || hoverable()) return;
    if (openId !== el.dataset.fr) { e.preventDefault(); open(el); }
  });
  card.addEventListener('click', (e) => {
    const b = e.target.closest('[data-fr-chat]');
    if (b) { e.preventDefault(); const p = byId.get(b.dataset.frChat); close(); if (p && o.chat) o.chat(p); return; }
    if (e.target.closest('a, [data-act]')) setTimeout(close, 0);
  });
  const outside = (e) => {
    if (!root.isConnected) { document.removeEventListener('pointerdown', outside); document.removeEventListener('keydown', esc_); return; }
    if (!card.hidden && !card.contains(e.target) && !e.target.closest('[data-fr]')) close();
  };
  const esc_ = (e) => { if (e.key === 'Escape') close(); };
  document.addEventListener('pointerdown', outside);
  document.addEventListener('keydown', esc_);
}
