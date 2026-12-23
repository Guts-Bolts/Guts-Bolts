// Ban lists on the website (worker/banlists.js does the work):
//   mountBanLists(box, call, toast)          Create > Ban lists: make lists, ban people, share, answer appeals, see the log
//   mountGameBans(box, game, call, toast)    a game's Configure page: which lists it uses (yours, or ones other creators
//                                            shared), "ban someone from this game", and "let someone in anyway"
//   mountBanNotice(box, game, call, toast)   a game's page, for someone who is banned: why, and an appeal box

const esc = (s) => String(s ?? '').replace(/[&<>"']/g, (c) => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' }[c]));
const day = (t) => new Date(t * 1000).toLocaleDateString();
const person = (p) => p ? '<a href="#/user/' + esc(p.userId || p.id) + '">' + esc(p.name) + '</a>' : '?';
const until = (e) => e.until ? 'until ' + day(e.until) : 'for good';
const DAYS = [[0, 'For good'], [1, '1 day'], [3, '3 days'], [7, '1 week'], [30, '30 days'], [365, '1 year']];
const daysPick = '<select name="days">' + DAYS.map(([d, l]) => '<option value="' + d + '">' + l + '</option>').join('') + '</select>';
const DID = { create: 'made the list', add: 'banned', change: 'changed the ban on', remove: 'unbanned', share: 'added editor', unshare: 'removed editor',
  rename: 'renamed it to', appeal: 'appealed their ban from', accept: 'accepted the appeal of', deny: 'turned down the appeal of', use: 'used it on', unuse: 'stopped using it on',
  publish: 'shared it with other creators', unpublish: 'stopped sharing it' };

const SAFETY = '<p class="small muted">Ban someone once and they can\'t join any game that uses the list. Lists are private: only you and ' +
  'the editors you add can change them. Every ban needs a reason, keeps who added it, and goes in the log. Banned players see the ' +
  'reason and can appeal, and you answer here.</p>';

export async function mountBanLists(box, call, toast) {
  let open = new URLSearchParams(location.hash.split('?')[1] || '').get('list') || '';
  const draw = async () => {
    const r = await call('banlist.mine', {});
    if (!r.ok) { box.innerHTML = '<h2 class="boxhead">Ban lists</h2><p class="error">' + esc(r.error) + '</p>'; return; }
    const rows = r.lists.map((l) => '<div><span class="grow"><b>' + esc(l.name) + '</b> <span class="small muted">' +
      (l.role === 'owner' ? 'yours' : 'by ' + esc(l.owner.name)) + ' · ' + l.bans + ' banned' +
      (l.games.length ? ' · used on ' + l.games.map((g) => esc(g.name)).join(', ') : ' · not on any game yet') +
      (l.shared ? ' · shared' + (l.followers ? ', in ' + l.followers + ' other creator' + (l.followers === 1 ? '\'s game' : 's\' games') : '') : '') + '</span>' +
      (l.openAppeals ? ' <span class="badge-pill">' + l.openAppeals + ' appeal' + (l.openAppeals === 1 ? '' : 's') + '</span>' : '') +
      '</span><button type="button" class="btn small" data-open="' + esc(l.id) + '">Open</button></div>').join('');
    box.innerHTML = '<h2 class="boxhead">Ban lists</h2>' + SAFETY +
      (rows ? '<div class="list">' + rows + '</div>' : '<p class="muted">No ban lists yet.</p>') +
      '<form class="form row" data-new><input type="text" name="name" maxlength="40" placeholder="Like: Cheaters" required>' +
      '<button class="btn green">Make a list</button></form><div data-detail></div>';
    box.querySelector('[data-new]').addEventListener('submit', async (e) => {
      e.preventDefault();
      const done = await call('banlist.create', { name: e.currentTarget.name.value });
      if (!done.ok) { toast(done.error); return; }
      open = done.list.id;
      draw();
    });
    box.querySelectorAll('[data-open]').forEach((b) => b.addEventListener('click', () => { open = b.dataset.open; detail(); }));
    if (open) detail();
  };
  const detail = async () => {
    const spot = box.querySelector('[data-detail]');
    const r = await call('banlist.get', { id: open });
    if (!r.ok) { spot.innerHTML = '<p class="error">' + esc(r.error) + '</p>'; return; }
    const l = r.list, owner = l.role === 'owner' || l.role === 'staff';
    const appeals = l.appeals.filter((a) => a.status === 'open');
    spot.innerHTML = '<h3>' + esc(l.name) + ' <span class="small muted">(' + esc(l.role) + ')</span></h3>' +
      (appeals.length ? '<h4>Appeals</h4><div class="list">' + appeals.map((a) => '<div><span class="grow">' + person(a.who) +
        ' <span class="small muted">' + day(a.at) + '</span><br>' + esc(a.text) + '</span>' +
        '<input type="text" maxlength="200" placeholder="A note (optional)" data-note="' + esc(a.id) + '" style="max-width:200px">' +
        '<button type="button" class="btn small green" data-answer="' + esc(a.id) + '" data-accept="1">Unban</button>' +
        '<button type="button" class="btn small red" data-answer="' + esc(a.id) + '">Keep ban</button></div>').join('') + '</div>' : '') +
      '<h4>Banned (' + l.entries.length + ')</h4>' +
      (l.entries.length ? '<div class="list">' + l.entries.map((e) => '<div><span class="grow">' + person(e.who) + ' <span class="small muted">' +
        until(e) + ' · by ' + esc(e.by.name) + ' on ' + day(e.at) + '</span><br>' + esc(e.reason) + '</span>' +
        '<button type="button" class="btn small" data-unban="' + esc(e.who.id) + '">Unban</button></div>').join('') + '</div>' : '<p class="muted">Nobody yet.</p>') +
      '<form class="form" data-ban><label>Ban someone <span class="muted small">(their user number or username)</span></label>' +
      '<input type="text" name="who" maxlength="64" required><label>Why <span class="muted small">(they\'ll see this)</span></label>' +
      '<input type="text" name="reason" maxlength="200" required><label>How long</label>' + daysPick +
      '<p><button class="btn red">Ban</button></p></form>' +
      '<h4>Editors</h4><p class="small muted">Creators you trust to ban people on this list. They can use it on their own games too.</p>' +
      (l.editors.length ? '<div class="list">' + l.editors.map((p) => '<div><span class="grow">' + person(p) + '</span>' +
        (owner ? '<button type="button" class="btn small" data-unshare="' + esc(p.id) + '">Remove</button>' : '') + '</div>').join('') + '</div>' : '<p class="muted">Just you.</p>') +
      '<h4>Sharing</h4>' + (l.shared
        ? '<p class="small">Shared since ' + day(l.sharedAt) + ': other creators can use this list in their games' +
          (l.followers ? ' (it\'s in ' + l.followers + ' of them now)' : '') + '. They see its name and how many people are on it, never who, ' +
          'and they can\'t change it. New bans reach their games a day after you add them.</p>'
        : '<p class="small muted">Share the list so other creators can use it in their games too. They can\'t change it or see who\'s on it. ' +
          'To keep shared lists fair: a new ban reaches their games only a day later, a shared list can add ' + 50 + ' bans a day, ' +
          'their games can let someone in anyway, and sharing stops at once if you turn it off.</p>') +
      (owner ? '<p><button type="button" class="btn small" data-publish>' + (l.shared ? 'Stop sharing' : 'Share with other creators') + '</button></p>' : '') +
      (owner ? '<form class="form row" data-share><input type="text" name="who" maxlength="64" placeholder="Username or user number" required>' +
        '<button class="btn">Add editor</button></form>' +
        '<p><button type="button" class="btn small" data-rename>Rename</button> <button type="button" class="btn small red" data-delete>Delete list</button></p>' : '') +
      '<h4>Log</h4><div class="small">' + (l.log.map((x) => '<div>' + day(x.at) + ': <b>' + esc(x.by.name) + '</b> ' + esc(DID[x.did] || x.did) +
        (x.who ? ' ' + esc(x.who.name) : '') + (x.note ? ' <span class="muted">(' + esc(x.note) + ')</span>' : '') + '</div>').join('') || '<span class="muted">Nothing yet.</span>') + '</div>';
    const after = (done, msg) => { if (!done.ok) toast(done.error); else { if (msg) toast(msg); draw(); } };
    spot.querySelector('[data-ban]').addEventListener('submit', async (e) => {
      e.preventDefault();
      const f = e.currentTarget;
      after(await call('banlist.add', { id: l.id, who: f.who.value, reason: f.reason.value, days: Number(f.days.value) }), 'Banned.');
    });
    spot.querySelectorAll('[data-unban]').forEach((b) => b.addEventListener('click', async () => after(await call('banlist.remove', { id: l.id, who: b.dataset.unban }), 'Unbanned.')));
    spot.querySelectorAll('[data-answer]').forEach((b) => b.addEventListener('click', async () => {
      const note = spot.querySelector('[data-note="' + b.dataset.answer + '"]').value;
      after(await call('banlist.answer', { id: l.id, appeal: b.dataset.answer, accept: !!b.dataset.accept, note }), 'Answered.');
    }));
    spot.querySelectorAll('[data-unshare]').forEach((b) => b.addEventListener('click', async () => after(await call('banlist.share', { id: l.id, who: b.dataset.unshare, remove: true }))));
    const share = spot.querySelector('[data-share]');
    if (share) share.addEventListener('submit', async (e) => { e.preventDefault(); after(await call('banlist.share', { id: l.id, who: e.currentTarget.who.value }), 'Editor added.'); });
    const publish = spot.querySelector('[data-publish]');
    if (publish) publish.addEventListener('click', async () => {
      if (!l.shared && !confirm('Share "' + l.name + '"? Other creators will be able to use it to keep people out of their games.')) return;
      after(await call('banlist.publish', { id: l.id, on: !l.shared }), l.shared ? 'Sharing stopped.' : 'Shared.');
    });
    const rename = spot.querySelector('[data-rename]');
    if (rename) rename.addEventListener('click', async () => { const n = prompt('New name for the list', l.name); if (n) after(await call('banlist.rename', { id: l.id, name: n })); });
    const del = spot.querySelector('[data-delete]');
    if (del) del.addEventListener('click', async () => {
      if (!confirm('Delete "' + l.name + '"? Everyone on it can play your games again.')) return;
      open = '';
      after(await call('banlist.delete', { id: l.id }), 'List deleted.');
    });
  };
  draw();
}

export async function mountGameBans(box, game, call, toast) {
  const draw = async () => {
    const [used, mine] = await Promise.all([call('game.banLists', { game }), call('banlist.mine', {})]);
    if (!used.ok || !mine.ok) { box.innerHTML = '<h2 class="boxhead">Bans</h2><p class="error">' + esc((used.ok ? mine : used).error) + '</p>'; return; }
    const on = new Set(used.lists.map((l) => l.id));
    const all = [...used.lists, ...mine.lists.filter((l) => !on.has(l.id))];
    const followed = used.lists.filter((l) => !l.role);   // shared lists from other creators
    const passes = used.passes || [];
    box.innerHTML = '<h2 class="boxhead">Bans</h2><p class="small muted">Keep people out of this game. Ban lists work across all your games: ' +
      'tick the ones this game uses. <a href="#/create/bans">Manage your ban lists</a>.</p>' +
      (all.length ? all.map((l) => '<label class="choice"><input type="checkbox" data-use="' + esc(l.id) + '"' + (on.has(l.id) ? ' checked' : '') + '> ' +
        esc(l.name) + ' <span class="small muted">(' + (l.role ? '' : 'shared by ' + esc(l.owner.name) + ', ') + l.bans + ' banned' +
        (!l.role && !l.shared ? ', no longer shared so it does nothing' : '') + ')</span></label>').join('') : '<p class="muted">You have no ban lists yet. Banning someone below makes one.</p>') +
      '<details data-findbox><summary>Use a list another creator shared</summary><p class="small muted">You can\'t change a shared list or see who\'s on it. ' +
      'New bans on it reach this game a day after they\'re added, and you can always let someone in anyway.</p>' +
      '<form class="form row" data-find><input type="text" name="q" maxlength="40" placeholder="List or creator name"><button class="btn">Find</button></form>' +
      '<div data-found></div></details>' +
      (followed.length || passes.length ? '<h4>Let in anyway</h4><p class="small muted">People on a shared list who can still play this game.</p>' +
        (passes.length ? '<div class="list">' + passes.map((p) => '<div><span class="grow">' + person(p) + '</span>' +
          '<button type="button" class="btn small" data-unpass="' + esc(p.id) + '">Remove</button></div>').join('') + '</div>' : '') +
        '<form class="form row" data-pass><input type="text" name="who" maxlength="64" placeholder="Username or user number" required>' +
        '<button class="btn">Let in</button></form>' : '') +
      '<form class="form" data-ban><label>Ban someone from this game <span class="muted small">(user number or username)</span></label>' +
      '<input type="text" name="who" maxlength="64" required><label>Why <span class="muted small">(they\'ll see this)</span></label>' +
      '<input type="text" name="reason" maxlength="200" required><label>How long</label>' + daysPick +
      '<p><button class="btn red">Ban</button></p></form>';
    const find = async (q) => {
      const r = await call('banlist.shared', { q });
      const spot = box.querySelector('[data-found]');
      if (!r.ok) { spot.innerHTML = '<p class="error">' + esc(r.error) + '</p>'; return; }
      const rows = r.lists.filter((l) => !on.has(l.id));
      spot.innerHTML = rows.length ? '<div class="list">' + rows.map((l) => '<div><span class="grow"><b>' + esc(l.name) + '</b> <span class="small muted">by ' +
        person(l.owner) + ' · ' + l.bans + ' banned · in ' + l.followers + ' other game' + (l.followers === 1 ? '' : 's') + '</span></span>' +
        '<button type="button" class="btn small" data-follow="' + esc(l.id) + '">Use</button></div>').join('') + '</div>' : '<p class="muted">No shared lists found.</p>';
      spot.querySelectorAll('[data-follow]').forEach((b) => b.addEventListener('click', async () => {
        const done = await call('game.banLists', { game, lists: [...on, b.dataset.follow] });
        if (!done.ok) { toast(done.error); return; }
        toast('This game uses it now.');
        draw();
      }));
    };
    box.querySelector('[data-find]').addEventListener('submit', (e) => { e.preventDefault(); find(e.currentTarget.q.value); });
    box.querySelector('[data-findbox]').addEventListener('toggle', (e) => { if (e.currentTarget.open) find(''); });
    const passForm = box.querySelector('[data-pass]');
    if (passForm) passForm.addEventListener('submit', async (e) => {
      e.preventDefault();
      const done = await call('game.letIn', { game, who: e.currentTarget.who.value });
      if (!done.ok) { toast(done.error); return; }
      toast('Let in. Shared lists won\'t keep them out of this game.');
      draw();
    });
    box.querySelectorAll('[data-unpass]').forEach((b) => b.addEventListener('click', async () => {
      const done = await call('game.letIn', { game, who: b.dataset.unpass, remove: true });
      if (!done.ok) toast(done.error); else draw();
    }));
    box.querySelectorAll('[data-use]').forEach((c) => c.addEventListener('change', async () => {
      const lists = [...box.querySelectorAll('[data-use]')].filter((x) => x.checked).map((x) => x.dataset.use);
      const done = await call('game.banLists', { game, lists });
      if (!done.ok) { toast(done.error); c.checked = !c.checked; } else toast('Saved.');
    }));
    box.querySelector('[data-ban]').addEventListener('submit', async (e) => {
      e.preventDefault();
      const f = e.currentTarget;
      const done = await call('game.ban', { game, who: f.who.value, reason: f.reason.value, days: Number(f.days.value) });
      if (!done.ok) { toast(done.error); return; }
      toast('Banned. They can appeal, and you\'ll get a note if they do.');
      draw();
    });
  };
  draw();
}

export async function mountBanNotice(box, game, call, toast) {
  const r = await call('banlist.check', { game });
  if (!r.ok || !r.banned) { box.innerHTML = ''; return; }
  const b = r.ban, a = b.appeal;
  box.innerHTML = '<div class="box warn"><h2 class="boxhead">You\'re banned from this game</h2>' +
    '<p><b>Reason:</b> ' + esc(b.reason) + '</p><p class="small muted">Banned ' + day(b.at) + ', ' + until(b) + ', by ' + esc(b.owner.name) + '\'s list "' + esc(b.list) + '".' +
    (b.shared ? ' This game uses that list, which another creator shared. Your appeal goes to the list\'s team, and this game\'s creator can also let you in.' : '') + '</p>' +
    (a ? '<p>Your appeal: <b>' + esc(a.status === 'open' ? 'waiting for an answer' : a.status) + '</b>' + (a.note ? ' · "' + esc(a.note) + '"' : '') + '</p>' : '') +
    (b.canAppeal ? '<form class="form" data-appeal><label>Appeal <span class="muted small">(say why you should be let back in)</span></label>' +
      '<textarea name="text" maxlength="500" rows="3" required></textarea><p><button class="btn">Send appeal</button></p></form>' : '') + '</div>';
  const f = box.querySelector('[data-appeal]');
  if (f) f.addEventListener('submit', async (e) => {
    e.preventDefault();
    const done = await call('banlist.appeal', { game, text: f.text.value });
    if (!done.ok) { toast(done.error); return; }
    toast('Appeal sent.');
    mountBanNotice(box, game, call, toast);
  });
}
