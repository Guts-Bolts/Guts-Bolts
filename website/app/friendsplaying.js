// "Friends playing": which of your friends are in a game right now, with a Join button.
// Used on the Home page and the Friends page (app.js). friends.list already says where each
// friend is (worker/server.js presence() and src/server/ServerFriends.cpp):
//   playing: { game, title, full, session }   session is null when their privacy says you can't join.
// Friends in the same server are put on one card, so there's one Join button per server.
//
//   friendsPlaying(friends)        -> the groups: [{ game, title, session, full, friends: [...] }]
//   friendsPlayingBox(friends, o)  -> the box's HTML (a string), or '' when nobody is playing
//       o.limit: show at most this many cards (the rest are counted in a "more" line)
//       o.more:  where the "more" line links to (like '#/friends')

const esc = (s) => String(s ?? '').replace(/[&<>"']/g, (c) => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' }[c]));
const nameOf = (p) => p.username || p.name || 'A friend';
const userLink = (p) => '#/user/' + encodeURIComponent(p.userId || p.id);

export function friendsPlaying(friends) {
  const groups = new Map();
  for (const p of friends || []) {
    const g = p && p.playing;
    if (!g || !g.game) continue;
    // One card per server you can join; a friend whose server you can't join gets their own card.
    const key = g.session ? 's:' + g.session : 'f:' + (p.id || p.userId);
    if (!groups.has(key)) groups.set(key, { game: g.game, title: g.title || 'a game', session: g.session || null, full: !!g.full, friends: [] });
    groups.get(key).friends.push(p);
  }
  // Joinable servers first, then the ones with the most friends in them.
  return [...groups.values()].sort((a, b) => (b.session ? 1 : 0) - (a.session ? 1 : 0) || b.friends.length - a.friends.length);
}

function names(list) {
  const links = list.slice(0, 3).map((p) => '<a href="' + esc(userLink(p)) + '">' + esc(nameOf(p)) + '</a>');
  if (list.length > 3) links.push((list.length - 3) + ' more');
  return links.length > 1 ? links.slice(0, -1).join(', ') + ' and ' + links[links.length - 1] : links[0];
}

function card(g) {
  const join = !g.session ? '<span class="small muted fp-nojoin" title="Their privacy settings don\'t let you join them">Can\'t join</span>'
    : '<button class="btn green small" data-act="joinServer" data-id="' + esc(g.game) + '" data-name="' + esc(g.title) +
      '" data-server="' + esc(g.session) + '"' + (g.full ? ' disabled title="That server is full"' : '') + '>' + (g.full ? 'Full' : 'Join') + '</button>';
  return '<div class="fp-card">' +
    '<a class="fp-thumb" href="#/game/' + esc(encodeURIComponent(g.game)) + '"><img data-thumb="' + esc(g.game) + '" alt="" loading="lazy"></a>' +
    '<div class="fp-text"><div class="fp-who">' + names(g.friends) + '</div>' +
    '<div class="small">playing <a href="#/game/' + esc(encodeURIComponent(g.game)) + '"><b>' + esc(g.title) + '</b></a></div></div>' +
    join + '</div>';
}

export function friendsPlayingBox(friends, o = {}) {
  const groups = friendsPlaying(friends);
  if (!groups.length) return '';
  const limit = o.limit || groups.length, shown = groups.slice(0, limit), left = groups.length - shown.length;
  const count = groups.reduce((n, g) => n + g.friends.length, 0);
  return '<div class="box friends-playing"><h2 class="boxhead">Friends playing (' + count + ')</h2>' +
    '<div class="fp-list">' + shown.map(card).join('') + '</div>' +
    (left > 0 ? '<p class="small"><a href="' + esc(o.more || '#/friends') + '">' + left + ' more game' + (left === 1 ? '' : 's') + ' &raquo;</a></p>' : '') +
    '</div>';
}
