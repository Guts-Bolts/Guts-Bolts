// Game Jams' pages (worker/jams.js does the work on the server):
//   #/jams              jams on now and coming up, and past ones with their winners
//   #/jam/<id>          one jam: the theme, the dates, the entries, entering your game, voting, results
//   #/jamnew?id=<id>    staff: start a jam, or change one (id=)
// A jam is also a "Game jam" event on the calendar, so it shows there too.
// app.js hands over its helpers with jamPages(ctx).

const params = () => new URLSearchParams((location.hash.split('?')[1] || ''));
const pad = (n) => String(n).padStart(2, '0');
const sec = (d) => Math.floor(d.getTime() / 1000);
const timeText = (s) => new Date(s * 1000).toLocaleString(undefined, { weekday: 'short', month: 'short', day: 'numeric', hour: 'numeric', minute: '2-digit' });
const localInput = (s) => { const d = new Date(s * 1000); return d.getFullYear() + '-' + pad(d.getMonth() + 1) + '-' + pad(d.getDate()) + 'T' + pad(d.getHours()) + ':' + pad(d.getMinutes()); };
const STAGES = { soon: 'Coming up', making: 'Making games now', voting: 'Voting now', over: 'Finished' };
const medal = (place) => (place === 1 ? '\u{1F947}' : place === 2 ? '\u{1F948}' : place === 3 ? '\u{1F949}' : '#' + place);

export function jamPages(ctx) {
  const { html, show, call, pageCall, signedIn, toast, needSignIn, gamePic } = ctx;
  const me = () => ctx.me();
  const isStaff = () => !!(me() && me().staff);

  const hero = html`<div class="portal-hero cal-hero"><div><span class="portal-kicker">G&amp;B COMMUNITIES</span><h1>Game Jams</h1>
      <p>Make a game about a theme in a set time, then everyone plays the entries and votes for their favourite.
        Jams are also on the <a href="#/calendar">calendar</a>.</p>
      ${isStaff() ? html`<p><a class="btn green" href="#/jamnew">Start a jam</a></p>` : ''}</div></div>`;

  const stageTag = (j) => html`<span class="cal-tag ${j.stage === 'over' ? 'over' : j.stage === 'soon' ? '' : 'now'}">${STAGES[j.stage]}</span>`;
  const row = (j) => html`<a class="cal-row cal-jam" href="#/jam/${j.id}">
      <span class="cal-when"><b>${new Date(j.start * 1000).toLocaleDateString(undefined, { month: 'short', day: 'numeric' })}</b>
        <span>${j.entries} ${j.entries === 1 ? 'entry' : 'entries'}</span></span>
      <span class="cal-what"><span class="cal-kind">Game jam</span> ${stageTag(j)}
        <b>${j.title}</b><span class="small muted">${j.theme ? html`Theme: <b>${j.theme}</b> &middot; ` : html`Theme revealed at the start &middot; `}voting ends ${timeText(j.voteEnd)}</span></span></a>`;

  const pages = {};

  pages.jams = async () => {
    const [now, past] = await Promise.all([pageCall('jam.list', {}), pageCall('jam.list', { when: 'past' })]);
    if (!now.ok) { show(html`${hero}<div class="box"><p class="error">${now.error}</p></div>`); return; }
    show(html`${hero}
      <div class="box"><h2 class="boxhead">On now and coming up</h2>
        ${now.jams.length ? html`<div class="cal-list">${now.jams.map(row)}</div>` : html`<p class="muted">No jams right now. Keep an eye on the <a href="#/calendar">calendar</a>!</p>`}</div>
      <div class="box"><h2 class="boxhead">Past jams</h2>
        ${past.ok && past.jams.length ? html`<div class="cal-list">${past.jams.map(row)}</div>` : html`<p class="muted">No finished jams yet.</p>`}</div>`);
  };

  pages.jam = async (id) => {
    const r = await pageCall('jam.get', { id });
    if (!r.ok) { show(html`<h1>Game Jams</h1><p class="error">${r.error}</p><p><a href="#/jams">&laquo; All jams</a></p>`); return; }
    let mine = [];
    if (signedIn() && r.jam.stage === 'making') {
      const g = await pageCall('list', { kind: 'game', creator: me().id, sort: 'updated', limit: 100 });
      mine = g.ok ? g.assets.filter((a) => a.creator === me().id) : [];
    }
    const draw = (j) => {
      const entry = (g) => html`<div class="jam-entry ${j.myVote === g.id ? 'voted' : ''}">
          <a href="#/game/${g.num || g.id}">${gamePic(g)}</a>
          <div><a href="#/game/${g.num || g.id}"><b>${g.name}</b></a> <span class="small muted">by ${g.creatorName}</span>
            ${j.stage === 'voting' && signedIn() && g.id !== j.mine ? html`<p>${j.myVote === g.id
              ? html`<b>Your vote</b> <button class="btn small" data-jam="unvote">Take it back</button>`
              : g.played ? html`<button class="btn small green" data-jam="vote" data-game="${g.id}">Vote for this</button>`
                : html`<a class="btn small" href="#/game/${g.num || g.id}">Play it to vote</a>`}</p>` : ''}
            ${j.canEdit && j.stage !== 'over' ? html`<p><button class="btn small red" data-jam="remove" data-game="${g.id}">Take out</button></p>` : ''}</div></div>`;
      const results = j.results ? html`<div class="box"><h2 class="boxhead">Results</h2>
          ${j.results.ranked.length ? html`<ol class="jam-results">${j.results.ranked.map((g) => html`<li><span class="jam-place">${medal(g.place)}</span>
            <a href="#/game/${g.num || g.id}"><b>${g.name}</b></a> <span class="small muted">by ${g.creatorName} &middot; ${g.votes} ${g.votes === 1 ? 'vote' : 'votes'}</span></li>`)}</ol>`
            : html`<p class="muted">Nobody entered this jam.</p>`}
          <p class="small muted">${j.results.counted} votes counted.${j.results.notCounted ? ' ' + j.results.notCounted + ' didn\'t count (more than one account on a device, or accounts waiting for a check).' : ''}</p></div>` : '';
      const enter = j.stage === 'making' && signedIn() ? html`<div class="box"><h2 class="boxhead">Your entry</h2>
          ${mine.length ? html`<form class="form" data-jam-enter><p>Pick your game (it has to be public, and made or updated since the jam started):</p>
            <p><select name="game">${mine.map((g) => html`<option value="${g.id}" ${j.mine === g.id ? 'selected' : ''}>${g.name}</option>`)}</select>
            <button class="btn green">${j.mine ? 'Swap my entry' : 'Enter this game'}</button>
            ${j.mine ? html`<button class="btn small" type="button" data-jam="withdraw">Take my game out</button>` : ''}</p></form>`
            : html`<p class="muted">Publish a game from Studio first, then come back to enter it.</p>`}</div>` : '';
      return html`<p class="small"><a href="#/jams">&laquo; All jams</a></p>
        <div class="box cal-event cal-jam">
          <p class="cal-kind">Game jam <span class="cal-tag official">Official</span> ${stageTag(j)}</p>
          <h1>${j.title}</h1>
          <p class="jam-theme">${j.theme ? html`Theme: <b>${j.theme}</b>` : html`The theme is revealed when the jam starts.`}</p>
          <dl class="cal-facts"><dt>Making</dt><dd>${timeText(j.start)} to ${timeText(j.end)}</dd>
            <dt>Voting</dt><dd>until ${timeText(j.voteEnd)}</dd><dt>Entries</dt><dd>${j.list.length}</dd></dl>
          ${j.text ? html`<p class="cal-text">${j.text}</p>` : ''}
          <p class="small muted">One vote each, for the game you liked best. You can't vote for your own, and you have to play a game before voting for it.
            Nobody sees the counts until voting ends.</p>
          ${!signedIn() && j.stage !== 'over' ? html`<p><a class="btn green" href="#/login">Sign up to take part</a></p>` : ''}
          ${j.canEdit ? html`<p class="press-tools"><a class="btn small" href="#/jamnew?id=${j.id}">Change it</a> <a class="btn small" href="#/calevent/${j.id}">On the calendar</a></p>` : ''}
        </div>
        ${results}${enter}
        <div class="box"><h2 class="boxhead">Entries</h2>
          ${j.list.length ? html`<div class="jam-entries">${j.list.map(entry)}</div>` : html`<p class="muted">No entries yet.</p>`}
          ${j.removed && j.removed.length ? html`<p class="small muted">Taken out by staff: ${j.removed.map((g) => g.name + ' (' + g.reason + ')').join(', ')}</p>` : ''}</div>`;
    };
    const wire = (j) => {
      const after = (done, text) => { if (!done.ok) { toast(done.error); return; } if (text) toast(text); show(draw(done.jam)); wire(done.jam); };
      const form = document.querySelector('[data-jam-enter]');
      if (form) form.addEventListener('submit', async (e) => { e.preventDefault(); after(await call('jam.submit', { id: j.id, game: form.game.value }), 'You\'re in the jam. Good luck!'); });
      document.querySelectorAll('[data-jam]').forEach((b) => b.addEventListener('click', async (e) => {
        e.preventDefault();
        const what = b.dataset.jam;
        if (what === 'vote') after(await call('jam.vote', { id: j.id, game: b.dataset.game }), 'Thanks for voting!');
        else if (what === 'unvote') after(await call('jam.vote', { id: j.id, game: '' }), 'Vote taken back.');
        else if (what === 'withdraw') { if (confirm('Take your game out of this jam?')) after(await call('jam.withdraw', { id: j.id }), 'Taken out.'); }
        else if (what === 'remove') {
          const reason = prompt('Why is this entry being taken out? (the maker is told)');
          if (reason !== null) after(await call('jam.remove', { id: j.id, game: b.dataset.game, reason }), 'Taken out.');
        }
      }));
    };
    show(draw(r.jam)); wire(r.jam);
  };

  pages.jamnew = async () => {
    if (!signedIn()) { show(html`${hero}${needSignIn('start game jams')}`); return; }
    if (!isStaff()) { show(html`${hero}<div class="box"><p>Only staff can start a game jam. You can put your own jam on the <a href="#/calnew">calendar</a>.</p></div>`); return; }
    const id = params().get('id') || '';
    let old = null;
    if (id) { const r = await pageCall('jam.get', { id }); if (r.ok && r.jam.canEdit) old = r.jam; }
    const soon = Math.ceil(Date.now() / 3600000) * 3600 + 86400;
    show(html`<div class="box"><h2 class="boxhead">${old ? 'Change "' + old.title + '"' : 'Start a game jam'}</h2>
      <p class="small muted">The theme stays secret until the jam starts. Entries close when it ends, then voting runs until the voting end.</p>
      <form class="form" data-jam-new>
        <p><label>Name<br><input type="text" name="title" maxlength="80" value="${old ? old.title : ''}" required style="width:100%"></label></p>
        <p><label>Theme<br><input type="text" name="theme" maxlength="60" value="${old ? old.theme : ''}" required style="width:100%"></label></p>
        <div class="row paste-options">
          <label>Starts<br><input type="datetime-local" name="start" value="${localInput(old ? old.start : soon)}" required></label>
          <label>Entries close<br><input type="datetime-local" name="end" value="${localInput(old ? old.end : soon + 7 * 86400)}" required></label>
          <label>Voting ends<br><input type="datetime-local" name="voteEnd" value="${localInput(old ? old.voteEnd : soon + 10 * 86400)}" required></label>
        </div>
        <p><label>Rules and prizes<br><textarea name="text" rows="8" maxlength="3000" style="width:100%">${old ? old.text : ''}</textarea></label></p>
        <p><button class="btn green">${old ? 'Save' : 'Start it'}</button> <span id="jamMsg" class="small"></span></p>
      </form></div>`);
    const form = document.querySelector('[data-jam-new]');
    const msg = document.getElementById('jamMsg');
    form.addEventListener('submit', async (e) => {
      e.preventDefault();
      const args = { title: form.title.value, theme: form.theme.value, text: form.text.value,
        start: sec(new Date(form.start.value)), end: sec(new Date(form.end.value)), voteEnd: sec(new Date(form.voteEnd.value)) };
      const r = await call(old ? 'jam.edit' : 'jam.make', old ? Object.assign({ id: old.id }, args) : args);
      if (!r.ok) { msg.textContent = r.error; msg.className = 'small error'; return; }
      toast(old ? 'Saved.' : 'The jam is on the calendar!');
      location.hash = '#/jam/' + r.jam.id;
    });
  };

  return pages;
}
