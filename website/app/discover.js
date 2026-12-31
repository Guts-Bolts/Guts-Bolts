// Finding games (worker/discover.js does the work on the server):
//   - discoverShelves(): the top of the Games page: Game of the Day, "Surprise me" and
//     "Hidden gem" buttons, Popular with your friends, Hidden gems, and a few game lists
//   #/gems               all the hidden gems
//   #/lists              game lists people made (#/lists/mine: yours)
//   #/list/<id>          one list (its maker can change it there)
//   #/listnew?game=<id>  make a list (with that game in it to start)
//   - addToListButton(g): the "Add to a list" button on a game's page
// app.js hands over its helpers with discoverPages(ctx).

const params = () => new URLSearchParams((location.hash.split('?')[1] || ''));
const plural = (n, one, many) => n + ' ' + (n === 1 ? one : many);
let installed = false;

export function discoverPages(ctx) {
  const { html, show, call, pageCall, signedIn, toast, needSignIn, gameCard, gamePic, popup } = ctx;
  const me = () => ctx.me();
  const isStaff = () => !!(me() && me().staff);
  const go = (hash) => { if (location.hash === hash) ctx.render(); else location.hash = hash; };

  // A list's card: the first few games' pictures, its name, who made it.
  const listCard = (l) => html`<a class="glist-card" href="#/list/${l.id}">
      <span class="glist-peek">${l.peek.length ? l.peek.map((g) => gamePic(g, 'glist-pic')) : html`<span class="glist-empty">No games yet</span>`}</span>
      <b class="glist-title">${l.title}</b>
      <span class="small muted">by ${l.by.name} &middot; ${plural(l.count, 'game', 'games')}${l.visibility === 'unlisted' ? ' · Unlisted' : ''}</span></a>`;

  // The buttons that pick a game for you.
  const surpriseButtons = html`<span class="disc-buttons">
      <button class="btn blue" data-disc="surprise">&#127922; Surprise me</button>
      <button class="btn" data-disc="surprise" data-gem="1">&#128142; Find a hidden gem</button></span>`;

  // --- The top of the Games page ---
  async function shelves() {
    const [today, gems, friends, lists] = await Promise.all([
      pageCall('discover.today', {}),
      pageCall('discover.gems', { limit: 8 }),
      signedIn() ? pageCall('discover.friends', { limit: 8 }) : Promise.resolve({ ok: false }),
      pageCall('gamelist.list', {}),
    ]);
    const g = today.ok ? today.game : null;
    const dayBox = html`<div class="box gotd-box"><div class="gotd">
        ${g ? html`<a class="gotd-pic" href="#/game/${g.num || g.id}">${gamePic(g)}</a>` : ''}
        <div class="gotd-text"><span class="portal-kicker">GAME OF THE DAY${today.ok && today.staffPick ? ' · STAFF PICK' : ''}</span>
          ${g ? html`<h2><a href="#/game/${g.num || g.id}">${g.name}</a></h2>
              <p class="small muted">by ${g.group ? g.group.name : g.creatorName} &middot; ${g.plays || 0} visits${(g.likes || 0) + (g.dislikes || 0)
                ? html` &middot; &#128077; ${Math.round(100 * g.likes / (g.likes + g.dislikes))}%` : ''}</p>
              ${g.description ? html`<p class="gotd-about">${g.description.slice(0, 180)}${g.description.length > 180 ? '…' : ''}</p>` : ''}
              <p><a class="btn green" href="#/game/${g.num || g.id}">Play it</a> ${surpriseButtons}</p>`
            : html`<h2>No game today yet</h2><p class="small muted">Once some games are published, one gets picked every day.</p><p>${surpriseButtons}</p>`}
          <p class="small muted">A new one every day at midnight (UTC).</p>
          ${isStaff() ? html`<form class="disc-pick" data-disc-pick><input name="game" placeholder="Game ID (empty = pick by itself)" aria-label="Game ID">
              <select name="when" aria-label="When"><option value="today">today</option><option value="tomorrow">tomorrow</option></select>
              <button class="btn small">Set Game of the Day</button></form>` : ''}</div></div></div>`;
    const friendsBox = friends.ok && friends.games.length ? html`<div class="box discovery-box"><h2 class="boxhead">Popular with your friends</h2>
        <div class="grid">${friends.games.map((x) => html`<div class="disc-friend-card">${gameCard(x)}
          <span class="disc-friends small" title="${x.friends.map((f) => f.name).join(', ')}">&#128101; ${x.friends.map((f) => f.name).join(', ')}${x.friendCount > x.friends.length ? ' +' + (x.friendCount - x.friends.length) : ''}</span></div>`)}</div></div>` : '';
    const gemsBox = gems.ok && gems.assets.length ? html`<div class="box discovery-box"><h2 class="boxhead">&#128142; Hidden gems
        <a href="#/gems" style="float:right">See all &raquo;</a></h2>
        <p class="small muted">Games people love that not many have found yet.</p>
        <div class="grid">${gems.assets.map(gameCard)}</div></div>` : '';
    const listsBox = html`<div class="box discovery-box"><h2 class="boxhead">Game lists
        <a href="#/lists" style="float:right">See all &raquo;</a></h2>
        ${lists.ok && lists.lists.length ? html`<div class="glist-grid">${lists.lists.slice(0, 4).map(listCard)}</div>`
          : html`<p class="small muted">Make a list of games you like, like "Best obbies", and share it.</p>`}
        ${signedIn() ? html`<p><a class="btn small" href="#/listnew">Make a list</a> <a class="small" href="#/lists/mine">My lists</a></p>` : ''}</div>`;
    return { day: dayBox, rest: html`${friendsBox}${gemsBox}${listsBox}` };
  }

  // --- "Add to a list" on a game's page ---
  const addToListButton = (g) => html`<button class="btn small" data-disc="addlist" data-id="${g.id}" data-name="${g.name}">&#10133; Add to a list</button>`;

  async function addListPopup(id, name) {
    if (!signedIn()) { toast('Sign up to make game lists.'); return; }
    const r = await call('gamelist.mine', { game: id });
    if (!r.ok) { toast(r.error); return; }
    popup(html`<h2>Add "${name}" to a list</h2>
      ${r.lists.length ? html`<div class="glist-picks">${r.lists.map((l) => html`<label class="glist-pick"><input type="checkbox" data-disc="listtoggle"
          data-list="${l.id}" data-id="${id}" ${l.has ? html`checked` : ''}> ${l.title} <span class="small muted">(${plural(l.count + l.hidden, 'game', 'games')})</span></label>`)}</div>`
        : html`<p class="muted">You don't have any lists yet.</p>`}
      <p><a class="btn green" href="#/listnew?game=${encodeURIComponent(id)}" data-disc="newlist">Make a new list</a></p>`);
  }

  // One delegated click handler for everything here (buttons are drawn again on every page).
  if (!installed) {
    installed = true;
    document.addEventListener('click', async (e) => {
      const b = e.target.closest('[data-disc]');
      if (!b) return;
      const d = b.dataset;
      if (d.disc === 'listtoggle') {
        const r = await call(b.checked ? 'gamelist.add' : 'gamelist.remove', { id: d.list, game: d.id });
        if (!r.ok) { b.checked = !b.checked; toast(r.error); return; }
        toast(b.checked ? 'Added to "' + r.list.title + '".' : 'Taken out of "' + r.list.title + '".');
        return;
      }
      e.preventDefault();
      if (d.disc === 'surprise') {
        b.disabled = true;
        const r = await call('discover.random', { gem: d.gem === '1' });
        b.disabled = false;
        if (!r.ok) { toast(r.error); return; }
        go('#/game/' + (r.game.num || r.game.id));
      } else if (d.disc === 'newlist') {
        document.querySelectorAll('.modal').forEach((m) => m.remove());
        go(b.getAttribute('href'));
      } else if (d.disc === 'addlist') {
        await addListPopup(d.id, d.name);
      }
    });
    document.addEventListener('submit', async (e) => {
      const f = e.target.closest('[data-disc-pick]');
      if (!f) return;
      e.preventDefault();
      const r = await call('discover.pick', { game: f.game.value.trim(), when: f.when.value });
      if (!r.ok) { toast(r.error); return; }
      toast(r.game ? '"' + r.game.name + '" is the Game of the Day for ' + f.when.value + '.' : 'It picks by itself again.');
      ctx.render();
    });
  }

  const pages = {};

  pages.gems = async () => {
    const r = await pageCall('discover.gems', { limit: 50 });
    show(html`<p><a href="#/games">&lt; Games</a></p><h1>&#128142; Hidden gems</h1>
      <p class="muted">Well-liked games that not many people have played yet. Go find your next favourite! ${surpriseButtons}</p>
      ${r.ok ? (r.assets.length ? html`<div class="grid">${r.assets.map(gameCard)}</div>` : html`<p class="muted">No hidden gems yet. Like the games you enjoy to help others find them.</p>`)
        : html`<p class="error">${r.error}</p>`}`);
  };

  pages.lists = async (which) => {
    const mine = which === 'mine';
    if (mine && !signedIn()) { show(html`<h1>My game lists</h1>${needSignIn('make game lists')}`); return; }
    const page = Math.max(1, Number(params().get('page')) || 1);
    const r = mine ? await pageCall('gamelist.mine', {}) : await pageCall('gamelist.list', { page });
    show(html`<p><a href="#/games">&lt; Games</a></p><h1>Game lists</h1>
      <p class="muted">Lists of games people put together. Make your own and share the link.</p>
      <div class="tabs"><a class="btn ${mine ? '' : 'blue'}" href="#/lists">Everyone's</a>
        <a class="btn ${mine ? 'blue' : ''}" href="#/lists/mine">Mine</a>
        ${signedIn() ? html`<a class="btn green" href="#/listnew">Make a list</a>` : ''}</div>
      ${r.ok ? (r.lists.length ? html`<div class="glist-grid">${r.lists.map(listCard)}</div>`
        : html`<p class="muted">${mine ? 'You haven\'t made a list yet. Press "Add to a list" on any game\'s page.' : 'No lists yet. Be the first!'}</p>`)
        : html`<p class="error">${r.error}</p>`}
      ${!mine && r.ok && (page > 1 || r.more) ? html`<p>${page > 1 ? html`<a class="btn small" href="#/lists?page=${page - 1}">&laquo; Newer</a> ` : ''}
        ${r.more ? html`<a class="btn small" href="#/lists?page=${page + 1}">Older &raquo;</a>` : ''}</p>` : ''}`);
  };

  pages.list = async (id) => {
    const r = await pageCall('gamelist.get', { id });
    if (!r.ok) { show(html`<h1>Game lists</h1><p class="error">${r.error}</p><p><a href="#/lists">&laquo; All lists</a></p>`); return; }
    const l = r.list;
    show(html`<p><a href="#/lists">&lt; Game lists</a></p>
      <div class="box glist-head"><h1>${l.title}</h1>
        <p class="small muted">by <a href="#/user/${l.by.id}">${l.by.name}</a> &middot; ${plural(l.count, 'game', 'games')} &middot; ${plural(l.views, 'view', 'views')}${l.visibility === 'unlisted' ? ' · Unlisted (only people with the link)' : ''}</p>
        ${l.text ? html`<p class="glist-text">${l.text}</p>` : ''}
        <p><button class="btn small" data-glist="copy">Copy link</button>
          ${l.mine ? html` <a class="btn small" href="#/listnew?id=${l.id}">Change it</a>` : ''}
          ${l.canDelete ? html` <button class="btn small red" data-glist="delete">Delete</button>` : ''}</p></div>
      ${l.games.length ? html`<ol class="glist-games">${l.games.map((g) => html`<li>${gameCard(g)}
          ${l.mine ? html`<button class="btn small" data-glist="remove" data-game="${g.id}">Take out</button>` : ''}</li>`)}</ol>`
        : html`<p class="muted">No games in this list${l.hidden ? ' that you can see' : ''} yet.</p>`}
      ${l.hidden ? html`<p class="small muted">${plural(l.hidden, 'game is', 'games are')} hidden because ${l.hidden === 1 ? 'it\'s' : 'they\'re'} private or above your content level.</p>` : ''}`);
    document.querySelectorAll('[data-glist]').forEach((b) => b.addEventListener('click', async () => {
      const what = b.dataset.glist;
      if (what === 'copy') {
        const link = location.origin + location.pathname + '#/list/' + l.id;
        try { await navigator.clipboard.writeText(link); toast('Link copied.'); } catch { toast(link, 8000); }
        return;
      }
      if (what === 'delete') {
        if (b.dataset.sure !== '1') { b.dataset.sure = '1'; b.textContent = 'Really delete it?'; return; }
        const x = await call('gamelist.delete', { id: l.id });
        if (!x.ok) { toast(x.error); return; }
        toast('List deleted.');
        location.hash = '#/lists/mine';
        return;
      }
      if (what === 'remove') {
        const x = await call('gamelist.remove', { id: l.id, game: b.dataset.game });
        if (!x.ok) { toast(x.error); return; }
        ctx.render();
      }
    }));
  };

  // Make a list, or change one (id=). The games can be put in order with the arrows.
  pages.listnew = async () => {
    if (!signedIn()) { show(html`<h1>Make a game list</h1>${needSignIn('make game lists')}`); return; }
    const q = params(), id = q.get('id') || '', start = q.get('game') || '';
    let l = { title: '', text: '', visibility: 'public', games: [] };
    if (id) {
      const r = await pageCall('gamelist.get', { id });
      if (!r.ok || !r.list.mine) { show(html`<h1>Game lists</h1><p class="error">${r.ok ? 'That isn\'t your list.' : r.error}</p>`); return; }
      l = r.list;
    } else if (start) {
      const r = await pageCall('asset.info', { id: start });
      if (r.ok && r.asset.kind === 'game') l.games = [r.asset];
    }
    let games = l.games.slice();
    const kept = id ? (l.ids || []).filter((x) => !games.some((g) => g.id === x)) : [];   // games you can't see any more stay in
    const draw = () => {
      const box = document.querySelector('[data-glist-games]');
      if (!box) return;
      box.innerHTML = (games.length ? html`<ol class="glist-edit">${games.map((g, i) => html`<li>${gamePic(g, 'glist-pic')} <b>${g.name}</b>
          <span class="glist-edit-buttons"><button type="button" class="btn small" data-move="${i}" data-by="-1" ${i === 0 ? html`disabled` : ''} aria-label="Move up">&uarr;</button>
          <button type="button" class="btn small" data-move="${i}" data-by="1" ${i === games.length - 1 ? html`disabled` : ''} aria-label="Move down">&darr;</button>
          <button type="button" class="btn small red" data-drop="${i}">Take out</button></span></li>`)}</ol>`
        : html`<p class="small muted">No games yet. Find them below, or press "Add to a list" on any game's page.</p>`).s;
    };
    show(html`<p><a href="${id ? '#/list/' + id : '#/lists/mine'}">&lt; Back</a></p><h1>${id ? 'Change your list' : 'Make a game list'}</h1>
      <form class="form box" data-glist-form>
        <label>Name <input name="title" maxlength="60" required value="${l.title}" placeholder="Best obbies"></label>
        <label>About it <textarea name="text" maxlength="300" rows="3" placeholder="What makes these games good?">${l.text}</textarea></label>
        <label>Who can see it <select name="visibility">
          <option value="public" ${l.visibility === 'public' ? html`selected` : ''}>Everyone (on the Game lists page)</option>
          <option value="unlisted" ${l.visibility === 'unlisted' ? html`selected` : ''}>Only people with the link</option></select></label>
        <h3>Games (up to 50)</h3><div data-glist-games></div>
        <div class="glist-find"><input type="search" name="find" placeholder="Find a game to add" aria-label="Find a game to add">
          <button type="button" class="btn small" data-glist-find>Search</button></div>
        <div class="glist-found" data-glist-found></div>
        <p><button class="btn green">${id ? 'Save' : 'Make the list'}</button></p></form>`);
    draw();
    const form = document.querySelector('[data-glist-form]');
    const found = document.querySelector('[data-glist-found]');
    const search = async () => {
      const r = await call('list', { kind: 'game', query: form.find.value.trim(), sort: 'popular', limit: 12 });
      if (!r.ok) { toast(r.error); return; }
      found.innerHTML = (r.assets.length ? html`${r.assets.map((g) => html`<button type="button" class="glist-found-one" data-add="${g.id}">${gamePic(g, 'glist-pic')} ${g.name}</button>`)}`
        : html`<p class="small muted">No games found.</p>`).s;
      found.querySelectorAll('[data-add]').forEach((b) => b.addEventListener('click', () => {
        const g = r.assets.find((x) => x.id === b.dataset.add);
        if (games.some((x) => x.id === g.id)) { toast('It\'s in the list already.'); return; }
        if (games.length + kept.length >= 50) { toast('A list can have up to 50 games.'); return; }
        games.push(g); draw();
      }));
    };
    document.querySelector('[data-glist-find]').addEventListener('click', search);
    form.find.addEventListener('keydown', (e) => { if (e.key === 'Enter') { e.preventDefault(); search(); } });
    document.querySelector('[data-glist-games]').addEventListener('click', (e) => {
      const m = e.target.closest('[data-move]'), dr = e.target.closest('[data-drop]');
      if (m) { const i = Number(m.dataset.move), j = i + Number(m.dataset.by); [games[i], games[j]] = [games[j], games[i]]; draw(); }
      if (dr) { games.splice(Number(dr.dataset.drop), 1); draw(); }
    });
    form.addEventListener('submit', async (e) => {
      e.preventDefault();
      const args = { title: form.title.value, text: form.text.value, visibility: form.visibility.value, games: [...games.map((g) => g.id), ...kept] };
      const r = id ? await call('gamelist.edit', Object.assign({ id }, args)) : await call('gamelist.make', args);
      if (!r.ok) { toast(r.error); return; }
      toast(id ? 'Saved.' : 'Your list is ready. Share the link!');
      location.hash = '#/list/' + r.list.id;
    });
  };

  return { pages, shelves, addToListButton };
}
