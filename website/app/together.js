// "Together" pages: things to do with other people (the servers' worker/missions.js, tournaments.js,
// watch-parties.js, personal-spaces.js and convention.js do the work):
//   #/missions            your daily and weekly missions: do things, collect Bolts and XP
//   #/tournaments         tournaments on now and finished ones; #/tournament/<id> one bracket
//   #/tourneynew?game=    run a tournament for a game you made
//   #/ranks?game=         a game's ranked ladder for the season
//   #/watchparty/<id>     a watch party: the video plays in step for everyone, with a chat
//   #/watchparties        your watch parties and your friends' open ones
//   #/space/<userId>      someone's personal space; #/myspace to set up your own
//   #/cons                G&B Convention: #/con/<id> one convention, #/connew?id= (staff)
// app.js hands over its helpers with togetherPages(ctx).

const params = () => new URLSearchParams((location.hash.split('?')[1] || ''));
const pad = (n) => String(n).padStart(2, '0');
const sec = (d) => Math.floor(d.getTime() / 1000);
const timeText = (s) => new Date(s * 1000).toLocaleString(undefined, { weekday: 'short', month: 'short', day: 'numeric', hour: 'numeric', minute: '2-digit' });
const localInput = (s) => { const d = new Date(s * 1000); return d.getFullYear() + '-' + pad(d.getMonth() + 1) + '-' + pad(d.getDate()) + 'T' + pad(d.getHours()) + ':' + pad(d.getMinutes()); };

// How long until a reset, in plain words ("5 hours", "2 days").
export function untilText(ends, t = Date.now() / 1000) {
  const s = Math.max(0, ends - t);
  if (s < 3600) return Math.max(1, Math.round(s / 60)) + ' min';
  if (s < 2 * 86400) { const h = Math.round(s / 3600); return h + (h === 1 ? ' hour' : ' hours'); }
  return Math.round(s / 86400) + ' days';
}

// The round's name in a bracket: the last one is the final.
export function roundName(i, count) {
  const left = count - i;
  return left === 1 ? 'Final' : left === 2 ? 'Semi-finals' : left === 3 ? 'Quarter-finals' : 'Round ' + (i + 1);
}

// Where a watch party's video should be, from the host's last play/pause/jump (worker/watch-parties.js
// partyPosition): `got` is when the answer arrived, so the time it took is counted too.
export function partyShould(state, gotMs, nowMs = Date.now()) {
  return state.playing ? state.should + Math.max(0, nowMs - gotMs) / 1000 : state.should;
}

export function togetherPages(ctx) {
  const { html, show, call, pageCall, signedIn, toast, needSignIn, gamePic, itemCard, headshot, popup } = ctx;
  const me = () => ctx.me();
  const isStaff = () => !!(me() && me().staff);
  const who = (p) => html`<a href="#/user/${p.userId}">${p.name}</a>`;
  const pages = {};

  // ---- Missions -------------------------------------------------------------------------------
  const missionHero = html`<div class="portal-hero cal-hero"><div><span class="portal-kicker">G&amp;B COMMUNITIES</span><h1>Missions</h1>
      <p>Small things to do every day and every week. Finish one, collect free Bolts and XP. New missions every day at midnight (UTC) and every Monday.</p></div></div>`;
  pages.missions = async () => {
    if (!signedIn()) { show(html`${missionHero}${needSignIn('get missions')}`); return; }
    const r = await pageCall('missions.list', {});
    if (!r.ok) { show(html`${missionHero}<div class="box"><p class="error">${r.error}</p></div>`); return; }
    const one = (m, canSwap) => html`<div class="mission ${m.claimed ? 'claimed' : m.done ? 'done' : ''}">
        <div class="mission-words"><b>${m.text}</b>
          <div class="mission-bar" role="progressbar" aria-valuemin="0" aria-valuemax="${m.need}" aria-valuenow="${m.have}"><span style="width:${Math.round((m.have / m.need) * 100)}%"></span></div>
          <span class="small muted">${m.have} / ${m.need} &middot; ${m.bolts} Bolts + ${m.xp} XP</span></div>
        <div class="mission-act">${m.claimed ? html`<span class="small"><b>Collected</b></span>`
          : m.done ? html`<button class="btn green" data-mission="claim" data-id="${m.id}">Collect</button>`
          : canSwap ? html`<button class="btn small" data-mission="swap" data-id="${m.id}" title="Swap it for a different mission">Swap</button>` : ''}</div></div>`;
    const draw = (x) => show(html`${missionHero}
      <div class="box"><h2 class="boxhead">Today <span class="small muted">new ones in ${untilText(x.daily.ends)}</span></h2>
        ${x.daily.list.map((m) => one(m, x.daily.canSwap))}
        <p class="small muted">${x.daily.canSwap ? 'Don\'t like one? You can swap one daily mission a day.' : 'You swapped today\'s mission already.'}</p></div>
      <div class="box"><h2 class="boxhead">This week <span class="small muted">new ones in ${untilText(x.weekly.ends)}</span></h2>
        ${x.weekly.list.map((m) => one(m, x.weekly.canSwap))}
        <p class="small muted">${x.weekly.canSwap ? 'You can swap one weekly mission a week.' : 'You swapped this week\'s mission already.'}</p></div>`);
    const wire = () => document.querySelectorAll('[data-mission]').forEach((b) => b.addEventListener('click', async () => {
      b.disabled = true;
      const done = await call('missions.' + b.dataset.mission, { id: b.dataset.id });
      if (!done.ok) { toast(done.error); b.disabled = false; return; }
      if (done.got) toast('+' + done.got.bolts + ' Bolts and ' + done.got.xp + ' XP!');
      draw(done); wire();
    }));
    draw(r); wire();
  };

  // ---- Tournaments ----------------------------------------------------------------------------
  const tourneyHero = html`<div class="portal-hero cal-hero"><div><span class="portal-kicker">G&amp;B COMMUNITIES</span><h1>Tournaments</h1>
      <p>Knock-out brackets for games made on Guts&amp;Bolts. The host runs each match and puts in who won; every result also counts on the game's
        ranked ladder for the season. Joining is always free.</p>
      ${signedIn() ? html`<p><a class="btn green" href="#/tourneynew">Run a tournament</a></p>` : ''}</div></div>`;
  const STATES = { signup: 'Sign-ups open', running: 'Playing now', done: 'Finished', cancelled: 'Called off' };
  const tRow = (x) => html`<a class="cal-row tourney-row" href="#/tournament/${x.id}">
      <span class="cal-when"><b>${new Date(x.start * 1000).toLocaleDateString(undefined, { month: 'short', day: 'numeric' })}</b>
        <span>${x.players} / ${x.size}</span></span>
      <span class="cal-what"><span class="cal-kind">Tournament</span> <span class="cal-tag ${x.state === 'running' ? 'now' : x.state === 'signup' ? '' : 'over'}">${STATES[x.state]}</span>
        <b>${x.title}</b><span class="small muted">${x.game.name} &middot; hosted by ${x.host.name}${x.champ ? html` &middot; won by <b>${x.champ.name}</b>` : ''}</span></span></a>`;

  pages.tournaments = async () => {
    const game = params().get('game') || '';
    const [now, done] = await Promise.all([pageCall('tourney.list', { game }), pageCall('tourney.list', { game, when: 'done' })]);
    if (!now.ok) { show(html`${tourneyHero}<div class="box"><p class="error">${now.error}</p></div>`); return; }
    show(html`${tourneyHero}
      <div class="box"><h2 class="boxhead">Open and playing</h2>
        ${now.tournaments.length ? html`<div class="cal-list">${now.tournaments.map(tRow)}</div>` : html`<p class="muted">No tournaments right now. Made a game? Run one!</p>`}</div>
      <div class="box"><h2 class="boxhead">Finished</h2>
        ${done.ok && done.tournaments.length ? html`<div class="cal-list">${done.tournaments.map(tRow)}</div>` : html`<p class="muted">None finished yet.</p>`}</div>`);
  };

  pages.tournament = async (id) => {
    const r = await pageCall('tourney.get', { id });
    if (!r.ok) { show(html`<h1>Tournaments</h1><p class="error">${r.error}</p><p><a href="#/tournaments">&laquo; All tournaments</a></p>`); return; }
    const draw = (x) => {
      const slot = (p, m, ri, mi, side) => {
        if (!p) return html`<div class="bk-slot empty">${ri === 0 && side === 'b' ? 'bye' : '...'}</div>`;
        const won = m.win === p.id, lost = m.win && !won;
        const canReport = x.canRun && x.state === 'running' && m.a && m.b;
        return html`<div class="bk-slot ${won ? 'won' : lost ? 'lost' : ''}">${who(p)}
          ${canReport && !won ? html`<button class="btn small" data-tr="report" data-round="${ri}" data-match="${mi}" data-win="${p.id}" title="${p.name} won this match">Won</button>` : ''}</div>`;
      };
      const bracket = x.rounds.length ? html`<div class="bracket">${x.rounds.map((round, ri) => html`<div class="bk-round"><h3>${roundName(ri, Math.log2(x.rounds[0].length * 2))}</h3>
          ${round.map((m, mi) => html`<div class="bk-match">${slot(m.a, m, ri, mi, 'a')}${slot(m.b, m, ri, mi, 'b')}</div>`)}</div>`)}</div>` : '';
      const signedUp = me() && x.joined;
      return html`<p class="small"><a href="#/tournaments">&laquo; All tournaments</a></p>
        <div class="box cal-event tourney">
          <p class="cal-kind">Tournament <span class="cal-tag ${x.state === 'running' ? 'now' : x.state === 'signup' ? '' : 'over'}">${STATES[x.state]}</span></p>
          <h1>${x.title}</h1>
          ${x.champ ? html`<p class="tourney-champ">&#127942; Champion: <b>${who(x.champ)}</b></p>` : ''}
          <dl class="cal-facts"><dt>Game</dt><dd><a href="#/game/${x.game.id}">${x.game.name}</a></dd>
            <dt>Host</dt><dd>${who(x.host)}</dd><dt>Starts</dt><dd>${timeText(x.start)}</dd>
            <dt>Players</dt><dd>${x.players} of ${x.size}</dd><dt>Season</dt><dd><a href="#/ranks?game=${x.game.id}&amp;season=${x.season}">${x.season} ladder</a></dd></dl>
          ${x.text ? html`<p class="cal-text">${x.text}</p>` : ''}
          <p class="press-tools">
            <a class="btn" href="#/game/${x.game.id}">&#9654; Play the game</a>
            ${x.state === 'signup' && signedIn() ? html`<button class="btn ${signedUp ? '' : 'green'}" data-tr="${signedUp ? 'leave' : 'join'}">${signedUp ? 'Leave' : 'Join (free)'}</button>` : ''}
            ${x.state === 'signup' && !signedIn() ? html`<a class="btn green" href="#/login">Sign up to join</a>` : ''}
            ${x.canRun && x.state === 'signup' ? html`<button class="btn blue" data-tr="begin">Start it now</button>` : ''}
            ${x.canRun && (x.state === 'signup' || x.state === 'running') ? html`<button class="btn small red" data-tr="cancel">Call it off</button>` : ''}</p>
          ${x.canRun && x.state === 'running' ? html`<p class="small muted">Press <b>Won</b> next to whoever won each match. You can fix a mistake until the next round's match is played.</p>` : ''}
        </div>
        ${bracket ? html`<div class="box"><h2 class="boxhead">Bracket</h2>${bracket}</div>` : ''}
        <div class="box"><h2 class="boxhead">Players (${x.list.length})</h2>
          ${x.list.length ? html`<p>${x.list.map((p, i) => html`${i ? ', ' : ''}${who(p)}`)}</p>` : html`<p class="muted">Nobody yet. Be the first!</p>`}</div>`;
    };
    const wire = (x) => document.querySelectorAll('[data-tr]').forEach((b) => b.addEventListener('click', async () => {
      const what = b.dataset.tr;
      if (what === 'cancel' && !confirm('Call off this tournament for everyone?')) return;
      const args = { id: x.id };
      if (what === 'report') Object.assign(args, { round: Number(b.dataset.round), match: Number(b.dataset.match), win: b.dataset.win });
      const done = await call('tourney.' + what, args);
      if (!done.ok) { toast(done.error); return; }
      show(draw(done.tournament)); wire(done.tournament);
    }));
    show(draw(r.tournament)); wire(r.tournament);
  };

  pages.tourneynew = async () => {
    if (!signedIn()) { show(html`${tourneyHero}${needSignIn('run tournaments')}`); return; }
    const g = await pageCall('list', { kind: 'game', creator: me().id, sort: 'updated', limit: 100 });
    const mine = g.ok ? g.assets.filter((a) => a.creator === me().id || isStaff()) : [];
    if (!mine.length) { show(html`${tourneyHero}<div class="box"><p>Publish a game from Studio first, then you can run a tournament for it.</p></div>`); return; }
    const pick = params().get('game') || '';
    const soon = Math.ceil(Date.now() / 3600000) * 3600 + 86400;
    show(html`<div class="box"><h2 class="boxhead">Run a tournament</h2>
      <p class="small muted">Players sign up for free. When you start it, the bracket is drawn at random. You run each match in your game and put in who won.</p>
      <form class="form" data-tr-new>
        <p><label>Game<br><select name="game">${mine.map((a) => html`<option value="${a.id}" ${a.id === pick ? 'selected' : ''}>${a.name}</option>`)}</select></label></p>
        <p><label>Name<br><input type="text" name="title" maxlength="80" required style="width:100%" placeholder="Winter Cup"></label></p>
        <div class="row paste-options">
          <label>Players<br><select name="size">${[4, 8, 16, 32].map((n) => html`<option value="${n}" ${n === 8 ? 'selected' : ''}>${n}</option>`)}</select></label>
          <label>Starts<br><input type="datetime-local" name="start" value="${localInput(soon)}" required></label></div>
        <p><label>Rules and prizes<br><textarea name="text" rows="5" maxlength="1000" style="width:100%"></textarea></label></p>
        <p><button class="btn green">Open sign-ups</button> <span id="trMsg" class="small"></span></p></form></div>`);
    const form = document.querySelector('[data-tr-new]');
    form.addEventListener('submit', async (e) => {
      e.preventDefault();
      const done = await call('tourney.make', { game: form.game.value, title: form.title.value, size: Number(form.size.value),
        start: sec(new Date(form.start.value)), text: form.text.value });
      if (!done.ok) { const m = document.getElementById('trMsg'); m.textContent = done.error; m.className = 'small error'; return; }
      toast('Sign-ups are open!');
      location.hash = '#/tournament/' + done.tournament.id;
    });
  };

  pages.ranks = async () => {
    const q = params(), game = q.get('game') || '';
    const r = await pageCall('tourney.ranks', { game, season: q.get('season') || '' });
    if (!r.ok) { show(html`<h1>Ranked ladder</h1><p class="error">${r.error}</p>`); return; }
    show(html`<p class="small"><a href="#/tournaments?game=${game}">&laquo; Tournaments for ${r.game.name}</a></p>
      <div class="box"><h1>${r.game.name}: ranked ladder</h1>
        <p class="small muted">Everyone starts at 1000. Beating someone rated higher moves you up more. A new ladder starts every three months.</p>
        <p class="tabs">${r.seasons.map((s) => html`<a class="btn small ${s === r.season ? 'blue' : ''}" href="#/ranks?game=${game}&amp;season=${s}">${s}</a>`)}</p>
        ${r.list.length ? html`<table class="ranks"><tr><th>#</th><th>Player</th><th>Rating</th><th>Won</th><th>Lost</th></tr>
          ${r.list.map((x) => html`<tr><td>${x.place}</td><td>${who(x.user)}</td><td><b>${x.rating}</b></td><td>${x.wins}</td><td>${x.losses}</td></tr>`)}</table>`
          : html`<p class="muted">No ranked matches this season yet.</p>`}</div>`);
  };

  // ---- Watch parties --------------------------------------------------------------------------
  pages.watchparties = async () => {
    if (!signedIn()) { show(html`<h1>Watch parties</h1>${needSignIn('watch with friends')}`); return; }
    const r = await pageCall('watch.mine', {});
    if (!r.ok) { show(html`<h1>Watch parties</h1><p class="error">${r.error}</p>`); return; }
    show(html`<div class="portal-hero cal-hero"><div><span class="portal-kicker">G&amp;B COMMUNITIES</span><h1>Watch parties</h1>
        <p>Watch a video or a live stream together with friends: it plays at the same moment for everyone, with a chat beside it.
          Start one with <b>Watch together</b> under any video.</p></div></div>
      <div class="box"><h2 class="boxhead">Yours and your friends'</h2>
        ${r.parties.length ? html`<div class="cal-list">${r.parties.map((p) => html`<a class="cal-row" href="#/watchparty/${p.id}">
          <span class="cal-when"><b>${p.people.length}</b><span>watching</span></span>
          <span class="cal-what"><span class="cal-kind">${p.kind === 'stream' ? 'Live stream' : 'Video'}</span> <b>${p.watching.title}</b>
            <span class="small muted">${p.mine ? 'Your party' : 'Hosted by ' + p.host.name}</span></span></a>`)}</div>`
          : html`<p class="muted">No watch parties right now. <a href="#/videos">Find a video</a> and press Watch together.</p>`}</div>`);
  };

  pages.watchparty = async (id) => {
    if (!signedIn()) { show(html`<h1>Watch party</h1>${needSignIn('watch with friends')}`); return; }
    let r = await call('watch.join', { id });
    if (!r.ok) { show(html`<h1>Watch party</h1><p class="error">${r.error}</p><p><a href="#/watchparties">&laquo; Watch parties</a></p>`); return; }
    let p = r.party, got = Date.now(), lastChat = 0;
    const w = p.watching;
    const stage = w.gone ? html`<div class="live-over"><b>This ${p.kind === 'stream' ? 'stream has ended' : 'video isn\'t available any more'}.</b></div>`
      : p.kind === 'stream' ? html`<div class="live-over"><b>${w.title}</b><span class="small">Live streams already play at the same moment for everyone.</span>
          <a class="btn green" href="#/live/${p.what}" target="_blank" rel="noopener">Open the stream</a></div>`
      : html`<video id="partyVideo" playsinline preload="auto" src="${w.src}" ${w.poster ? html`poster="${w.poster}"` : ''} ${p.canControl ? 'controls' : ''}></video>`;
    const people = (x) => html`${x.people.map((u) => html`<span class="party-person ${u.here ? 'here' : ''}" title="${u.here ? 'Watching now' : 'Away'}">${headshot(u, 28)} ${u.name}</span>`)}`;
    show(html`<p class="small"><a href="#/watchparties">&laquo; Watch parties</a></p>
      <div class="video-watch live-watch party">
        <div class="video-main">
          <div class="video-stage">${stage}</div>
          <h1 class="video-title">&#127871; ${w.title}</h1>
          <div class="video-bar"><span class="small">${w.by ? 'by ' + w.by + ' · ' : ''}hosted by <b>${p.host.name}</b></span>
            <span class="video-actions">${p.mine ? html`<button class="btn small" data-party="invite">Invite friends</button>
              <label class="small"><input type="checkbox" data-party="anyone" ${p.anyone ? 'checked' : ''}> Everyone can pause and skip</label>
              <button class="btn small red" data-party="end">End the party</button>`
              : html`<button class="btn small" data-party="leave">Leave</button>`}</span></div>
          <p class="small muted" id="partyHint">${p.canControl ? 'When you play, pause or skip, it happens for everyone.' : 'The host is in charge of play, pause and skip. You\'ll follow along.'}</p>
          <div class="box"><h2 class="boxhead">Here</h2><p id="partyPeople">${people(p)}</p></div>
        </div>
        <aside class="live-chat box"><h2 class="boxhead">Chat</h2>
          <div class="live-lines" id="partyLines"></div>
          <form class="form live-say" data-party-say><input type="text" name="text" maxlength="300" placeholder="Say something" autocomplete="off"><button class="btn green">Send</button></form></aside>
      </div>`);

    const video = document.getElementById('partyVideo');
    let quiet = 0;   // (while we move the video ourselves, its play/pause/seek events aren't the host pressing things)
    const apply = () => {
      if (!video || !video.duration && video.readyState < 1) return;
      const should = partyShould(p.state, got);
      if (Math.abs(video.currentTime - should) > 1.5) { quiet = Date.now() + 800; video.currentTime = Math.min(should, video.duration || should); }
      if (p.state.playing && video.paused) { quiet = Date.now() + 800; video.play().catch(() => { document.getElementById('partyHint').textContent = 'Press play once to join in (your browser wants a tap first).'; }); }
      if (!p.state.playing && !video.paused) { quiet = Date.now() + 800; video.pause(); }
    };
    if (video) {
      video.addEventListener('loadedmetadata', apply);
      const tell = async () => {
        if (!p.canControl || Date.now() < quiet) return;
        const done = await call('watch.sync', { id, playing: !video.paused, pos: video.currentTime });
        if (done.ok) { p = done.party; got = Date.now(); }
      };
      for (const ev of ['play', 'pause', 'seeked']) video.addEventListener(ev, tell);
    }
    const lines = document.getElementById('partyLines');
    const addChat = (list) => {
      for (const c of list) {
        lastChat = Math.max(lastChat, c.n);
        const d = document.createElement('div');
        d.className = 'live-line';
        d.innerHTML = html`<b>${c.by.name}</b> ${c.text}`.s;
        lines.appendChild(d);
      }
      if (list.length) lines.scrollTop = lines.scrollHeight;
    };
    const poll = async () => {
      if (!document.getElementById('partyLines')) { clearInterval(timer); return; }   // (left the page)
      const asked = Date.now();
      const done = await call('watch.get', { id, after: lastChat });
      if (!done.ok) { clearInterval(timer); toast(done.error); location.hash = '#/watchparties'; return; }
      p = done.party; got = asked + (Date.now() - asked) / 2;
      addChat(done.chat);
      document.getElementById('partyPeople').innerHTML = people(p).s;
      if (!p.mine) apply();
    };
    const timer = setInterval(poll, 2000);
    poll();
    document.querySelector('[data-party-say]').addEventListener('submit', async (e) => {
      e.preventDefault();
      const f = e.currentTarget, text = f.text.value.trim();
      if (!text) return;
      const done = await call('watch.say', { id, text });
      if (!done.ok) { toast(done.error); return; }
      f.text.value = '';
      poll();
    });
    document.querySelectorAll('[data-party]').forEach((b) => b.addEventListener(b.type === 'checkbox' ? 'change' : 'click', async () => {
      const what = b.dataset.party;
      if (what === 'anyone') { const done = await call('watch.set', { id, anyone: b.checked }); if (!done.ok) toast(done.error); return; }
      if (what === 'end' || what === 'leave') {
        if (what === 'end' && !confirm('End the watch party for everyone?')) return;
        await call('watch.' + what, { id });
        clearInterval(timer);
        location.hash = '#/watchparties';
        return;
      }
      if (what === 'invite') inviteFriends((ids) => call('watch.invite', { id, who: ids }));
    }));
  };

  // Pick friends and send them an invite (watch parties and spaces).
  const inviteFriends = async (send) => {
    const r = await call('friends.list', {});
    if (!r.ok || !r.friends.length) { toast(r.ok ? 'Add some friends first.' : r.error); return; }
    const box = popup(html`<div class="popup-title">Invite friends</div>
      <div class="invite-list">${r.friends.map((f) => html`<label><input type="checkbox" value="${f.userId}"> ${f.username || f.name}</label>`)}</div>
      <div class="popup-buttons"><button class="btn green" data-inv="send">Invite</button> <button class="btn" data-inv="close">Cancel</button></div>`);
    box.addEventListener('click', async (e) => {
      const what = e.target.dataset && e.target.dataset.inv;
      if (what === 'close') { box.remove(); return; }
      if (what !== 'send') return;
      const ids = [...box.querySelectorAll('input:checked')].map((i) => Number(i.value));
      if (!ids.length) { toast('Tick some friends first.'); return; }
      const done = await send(ids);
      if (!done.ok) { toast(done.error); return; }
      box.remove();
      toast('Invited ' + done.invited.length + (done.invited.length === 1 ? ' friend.' : ' friends.'));
    });
  };

  // "Watch together" (on a video's page and a live stream's page): start a party and go there.
  const startParty = async (kind, what) => {
    if (!signedIn()) { location.hash = '#/login'; return; }
    const done = await call('watch.make', { kind, what });
    if (!done.ok) { toast(done.error); return; }
    location.hash = '#/watchparty/' + done.party.id;
  };

  // ---- Personal spaces ------------------------------------------------------------------------
  pages.space = async (id) => {
    if (!id) { if (signedIn()) { location.hash = '#/space/' + me().userId; return; } show(html`<h1>Spaces</h1>${needSignIn('have a space')}`); return; }
    const r = await pageCall('space.get', { id: String(id) });
    if (!r.ok) { show(html`<h1>Space</h1><p class="error">${r.error}</p>`); return; }
    const draw = (s) => html`<div class="space space-${s.theme}">
        <div class="space-top">${headshot(s.owner, 72)}<div><h1>${s.owner.name}'s space</h1>
          ${s.motto ? html`<p class="space-motto">"${s.motto}"</p>` : ''}
          <p class="small">${s.themeName} &middot; level ${s.level} &middot; ${s.visits} ${s.visits === 1 ? 'visit' : 'visits'} &middot; ${s.likes} ${s.likes === 1 ? 'like' : 'likes'}</p>
          <p class="press-tools">${s.mine ? html`<a class="btn green" href="#/myspace">Decorate</a> <button class="btn small" data-space="invite">Invite friends over</button>`
            : signedIn() ? html`<button class="btn ${s.liked ? '' : 'green'}" data-space="like">${s.liked ? '&#9829; Liked' : '&#9825; Like'}</button>` : ''}
            <a class="btn small" href="#/user/${s.owner.userId}">Profile</a></p></div></div>
        <div class="space-room">
          <h2>Shelf</h2>${s.items.length ? html`<div class="grid space-shelf">${s.items.map((a) => html`<div class="inv-item">${itemCard(a)}${a.serials.length ? html`<div class="small serials">${a.serials.map((n) => '#' + n).join(', ')}</div>` : ''}</div>`)}</div>`
            : html`<p class="muted">${s.mine ? 'Nothing on the shelf yet: pick some of your things in Decorate.' : 'The shelf is empty.'}</p>`}
          <h2>Arcade wall</h2>${s.games.length ? html`<div class="space-games">${s.games.map((g) => html`<a class="space-game" href="#/game/${g.id}">${gamePic(g)}<b>${g.name}</b></a>`)}</div>`
            : html`<p class="muted">${s.mine ? 'Show off games you made here.' : 'No games on the wall.'}</p>`}
          ${s.badges.length ? html`<h2>Trophy case</h2><p class="space-badges">${s.badges.map((b) => html`<span class="space-badge">&#127941; ${b.name}</span>`)}</p>` : ''}
          ${s.mine && s.guests && s.guests.length ? html`<h2>Recent visitors</h2><p>${s.guests.map((g) => html`<a class="party-person" href="#/space/${g.userId}">${headshot(g, 28)} ${g.name}</a> `)}</p>` : ''}
        </div></div>`;
    const wire = (s) => document.querySelectorAll('[data-space]').forEach((b) => b.addEventListener('click', async () => {
      if (b.dataset.space === 'invite') { inviteFriends((ids) => call('space.invite', { who: ids })); return; }
      const done = await call('space.like', { id: String(s.owner.userId), on: !s.liked });
      if (!done.ok) { toast(done.error); return; }
      show(draw(done.space)); wire(done.space);
    }));
    show(draw(r.space)); wire(r.space);
  };

  pages.myspace = async () => {
    if (!signedIn()) { show(html`<h1>My space</h1>${needSignIn('have a space')}`); return; }
    const [r, inv, g] = await Promise.all([pageCall('space.get', { id: String(me().userId) }),
      pageCall('profile.inventory', { id: String(me().userId), cat: 'all', offset: 0, limit: 200 }),
      pageCall('list', { kind: 'game', creator: me().id, sort: 'updated', limit: 100 })]);
    if (!r.ok) { show(html`<h1>My space</h1><p class="error">${r.error}</p>`); return; }
    const s = r.space;
    const onShelf = new Set(s.items.map((a) => a.id)), onWall = new Set(s.games.map((a) => a.id));
    const items = inv.ok ? inv.items : [], games = g.ok ? g.assets.filter((a) => a.creator === me().id) : [];
    show(html`<p class="small"><a href="#/space/${me().userId}">&laquo; My space</a></p>
      <div class="box"><h2 class="boxhead">Decorate your space</h2>
      <form class="form" data-space-edit>
        <p><b>Look</b></p><div class="space-looks">${Object.entries(s.themes).map(([k, n]) => html`<label class="space-look space-${k}"><input type="radio" name="theme" value="${k}" ${k === s.theme ? 'checked' : ''}> ${n}</label>`)}</div>
        <p><label>Motto<br><input type="text" name="motto" maxlength="120" value="${s.motto}" style="width:100%" placeholder="Welcome in!"></label></p>
        <p><label>Who can visit<br><select name="who">${[['everyone', 'Everyone'], ['friends', 'Friends only'], ['nobody', 'Nobody (just me)']]
          .map(([k, n]) => html`<option value="${k}" ${k === s.who ? 'selected' : ''}>${n}</option>`)}</select></label></p>
        <p><b>Shelf</b> <span class="small muted">(up to 12 things you own)</span></p>
        <div class="space-pick">${items.length ? items.map((a) => html`<label><input type="checkbox" name="items" value="${a.id}" ${onShelf.has(a.id) ? 'checked' : ''}> ${a.name}</label>`)
          : html`<span class="muted small">You don't own anything yet: visit the <a href="#/catalog">Avatar Shop</a>.</span>`}</div>
        <p><b>Arcade wall</b> <span class="small muted">(up to 6 public games you made)</span></p>
        <div class="space-pick">${games.length ? games.map((a) => html`<label><input type="checkbox" name="games" value="${a.id}" ${onWall.has(a.id) ? 'checked' : ''}> ${a.name}</label>`)
          : html`<span class="muted small">Publish a game from Studio to put it here.</span>`}</div>
        <p><button class="btn green">Save</button> <span id="spaceMsg" class="small"></span></p></form></div>`);
    const form = document.querySelector('[data-space-edit]');
    form.addEventListener('submit', async (e) => {
      e.preventDefault();
      const ticked = (n) => [...form.querySelectorAll('input[name=' + n + ']:checked')].map((i) => i.value);
      const done = await call('space.set', { theme: form.theme.value, motto: form.motto.value, who: form.who.value, items: ticked('items'), games: ticked('games') });
      if (!done.ok) { const m = document.getElementById('spaceMsg'); m.textContent = done.error; m.className = 'small error'; return; }
      toast('Saved!');
      location.hash = '#/space/' + me().userId;
    });
  };

  // ---- G&B Convention -------------------------------------------------------------------------
  const conHero = html`<div class="portal-hero cal-hero con-hero"><div><span class="portal-kicker">G&amp;B COMMUNITIES</span><h1>G&amp;B Convention</h1>
      <p>An online festival: creators show their games at booths, there are talks and hangouts, and you collect a stamp for every booth you visit.
        Fill your passport for bonus XP. It's free for everyone, and it's on the <a href="#/calendar">calendar</a> too.</p>
      ${isStaff() ? html`<p><a class="btn green" href="#/connew">Put on a convention</a></p>` : ''}</div></div>`;
  const CON_STAGES = { soon: 'Coming up', on: 'On now', over: 'Finished' };
  const conRow = (c) => html`<a class="cal-row" href="#/con/${c.id}">
      <span class="cal-when"><b>${new Date(c.start * 1000).toLocaleDateString(undefined, { month: 'short', day: 'numeric' })}</b><span>${c.booths} booths</span></span>
      <span class="cal-what"><span class="cal-kind">Convention</span> <span class="cal-tag ${c.stage === 'on' ? 'now' : c.stage === 'over' ? 'over' : ''}">${CON_STAGES[c.stage]}</span>
        <b>${c.title}</b><span class="small muted">${timeText(c.start)} to ${timeText(c.end)} &middot; ${c.talks} talks</span></span></a>`;

  pages.cons = async () => {
    const [now, past] = await Promise.all([pageCall('con.list', {}), pageCall('con.list', { when: 'past' })]);
    if (!now.ok) { show(html`${conHero}<div class="box"><p class="error">${now.error}</p></div>`); return; }
    show(html`${conHero}
      <div class="box"><h2 class="boxhead">On now and coming up</h2>${now.cons.length ? html`<div class="cal-list">${now.cons.map(conRow)}</div>` : html`<p class="muted">No convention planned yet. Watch the <a href="#/calendar">calendar</a>!</p>`}</div>
      <div class="box"><h2 class="boxhead">Past conventions</h2>${past.ok && past.cons.length ? html`<div class="cal-list">${past.cons.map(conRow)}</div>` : html`<p class="muted">None yet.</p>`}</div>`);
  };

  pages.con = async (id) => {
    const r = await pageCall('con.get', { id });
    if (!r.ok) { show(html`<h1>G&amp;B Convention</h1><p class="error">${r.error}</p><p><a href="#/cons">&laquo; Conventions</a></p>`); return; }
    let mine = [];
    if (signedIn() && r.con.stage !== 'over') {
      const g = await pageCall('list', { kind: 'game', creator: me().id, sort: 'updated', limit: 100 });
      mine = g.ok ? g.assets.filter((a) => a.creator === me().id) : [];
    }
    const draw = (c) => {
      const booth = (b) => html`<div class="con-booth ${b.stamped ? 'stamped' : ''}">
          <a href="#/game/${b.id}">${gamePic(b)}</a>
          <div><a href="#/game/${b.id}"><b>${b.name}</b></a> <span class="small muted">by ${b.creatorName}</span>
            <p class="small">${b.pitch}</p>
            <p>${b.video ? html`<a class="btn small" href="#/watch/${b.video}">&#9654; Trailer</a> ` : ''}
              ${c.stage === 'on' && signedIn() ? b.stamped ? html`<span class="con-stamp">&#10004; Stamped</span>`
                : html`<a class="btn small green" href="#/game/${b.id}" data-con="stamp" data-booth="${b.booth}">Visit + stamp</a>` : ''}
              <span class="small muted">${b.visits} ${b.visits === 1 ? 'visitor' : 'visitors'}</span></p></div></div>`;
      const pending = c.pending && c.pending.length ? html`<div class="box"><h2 class="boxhead">Booth requests (staff)</h2>
          ${c.pending.map((b) => html`<div class="con-booth"><a href="#/game/${b.id}">${gamePic(b)}</a><div><b>${b.name}</b> <span class="small muted">by ${b.creatorName}</span>
            <p class="small">${b.pitch}</p><p><button class="btn small green" data-con="yes" data-booth="${b.booth}">Let it in</button>
            <button class="btn small red" data-con="no" data-booth="${b.booth}">Say no</button></p></div></div>`)}</div>` : '';
      const myBooth = signedIn() && c.stage !== 'over' ? html`<div class="box"><h2 class="boxhead">Your booth</h2>
          ${c.mine ? html`<p>${c.mine.state === 'ok' ? html`<b>You're in!</b> "${c.mine.name}" has a booth.` : c.mine.state === 'pending' ? html`Waiting for staff to look at "${c.mine.name}".`
            : html`Not accepted${c.mine.note ? ': ' + c.mine.note : '.'} You can change it and ask again.`}</p>` : ''}
          ${mine.length ? html`<form class="form" data-con-apply>
            <p><label>Game<br><select name="game">${mine.map((g) => html`<option value="${g.id}" ${c.mine && c.mine.id === g.id ? 'selected' : ''}>${g.name}</option>`)}</select></label></p>
            <p><label>Pitch (what's it about?)<br><textarea name="pitch" rows="3" maxlength="300" style="width:100%" required>${c.mine ? c.mine.pitch : ''}</textarea></label></p>
            <p><label>Trailer video ID (optional)<br><input type="text" name="video" value="${c.mine ? c.mine.video : ''}" placeholder="from #/watch/..."></label></p>
            <p><button class="btn green">${c.mine ? 'Update my booth' : 'Ask for a booth (free)'}</button>
              ${c.mine ? html`<button class="btn small" type="button" data-con="leave">Take my booth down</button>` : ''}</p></form>`
            : html`<p class="muted">Publish a game from Studio to get a booth.</p>`}</div>` : '';
      const staffTools = c.canEdit ? html`<div class="box"><h2 class="boxhead">Schedule (staff)</h2>
          <form class="form row" data-con-talk><input name="title" placeholder="Talk title" maxlength="100" required><input name="speaker" placeholder="Speaker" maxlength="60" required>
            <input type="datetime-local" name="start" value="${localInput(Math.max(c.start, Math.ceil(Date.now() / 3600000) * 3600))}" required>
            <input name="minutes" type="number" min="5" max="240" value="30" style="width:5em"><input name="link" placeholder="#/live/..."><button class="btn small">Add talk</button></form>
          <form class="form row" data-con-hangout><input name="title" placeholder="Hangout name" maxlength="100" required><input name="link" placeholder="#/group/... or #/game/..." required><button class="btn small">Add hangout</button></form></div>` : '';
      return html`<p class="small"><a href="#/cons">&laquo; Conventions</a></p>
        <div class="box cal-event con">
          <p class="cal-kind">Convention <span class="cal-tag official">Official</span> <span class="cal-tag ${c.stage === 'on' ? 'now' : c.stage === 'over' ? 'over' : ''}">${CON_STAGES[c.stage]}</span></p>
          <h1>${c.title}</h1>
          <dl class="cal-facts"><dt>When</dt><dd>${timeText(c.start)} to ${timeText(c.end)}</dd><dt>Booths</dt><dd>${c.list.length}</dd><dt>Going</dt><dd>${c.going}</dd></dl>
          ${c.text ? html`<p class="cal-text">${c.text}</p>` : ''}
          ${signedIn() ? html`<p class="con-passport">&#128221; Passport: <b>${c.stamps}</b> / ${c.passport} stamps ${c.passportDone ? html`<span class="cal-tag now">Full! +50 XP</span>` : html`<span class="small muted">(fill it for 50 XP)</span>`}</p>`
            : html`<p><a class="btn green" href="#/login">Sign up to collect stamps</a></p>`}
          <p class="press-tools"><a class="btn small" href="#/calevent/${c.id}">On the calendar</a>
            ${c.canEdit ? html`<a class="btn small" href="#/connew?id=${c.id}">Change it</a>` : ''}</p></div>
        ${c.talks.length || c.hangouts.length ? html`<div class="box"><h2 class="boxhead">Talks and hangouts</h2>
          <ul class="con-talks">${c.talks.map((k) => html`<li><b>${new Date(k.start * 1000).toLocaleTimeString(undefined, { hour: 'numeric', minute: '2-digit' })}</b>
            ${k.link ? html`<a href="${k.link}">${k.title}</a>` : k.title} <span class="small muted">with ${k.speaker}, ${k.minutes} min</span>
            ${c.canEdit ? html`<button class="btn small" data-con="drop" data-what="talk" data-item="${k.id}">x</button>` : ''}</li>`)}
            ${c.hangouts.map((h) => html`<li>&#128172; <a href="${h.link}">${h.title}</a>${c.canEdit ? html` <button class="btn small" data-con="drop" data-what="hangout" data-item="${h.id}">x</button>` : ''}</li>`)}</ul></div>` : ''}
        ${pending}${staffTools}
        <div class="box"><h2 class="boxhead">Booths</h2>${c.list.length ? html`<div class="con-booths">${c.list.map(booth)}</div>` : html`<p class="muted">No booths yet.</p>`}</div>
        ${myBooth}`;
    };
    const wire = (c) => {
      const after = (done, text) => { if (!done.ok) { toast(done.error); return false; } if (text) toast(text); show(draw(done.con)); wire(done.con); return true; };
      const apply = document.querySelector('[data-con-apply]');
      if (apply) apply.addEventListener('submit', async (e) => { e.preventDefault(); after(await call('con.apply', { id: c.id, game: apply.game.value, pitch: apply.pitch.value, video: apply.video.value.trim() }), 'Sent! Staff will take a look.'); });
      const talk = document.querySelector('[data-con-talk]');
      if (talk) talk.addEventListener('submit', async (e) => { e.preventDefault(); after(await call('con.talk', { id: c.id, title: talk.title.value, speaker: talk.speaker.value, start: sec(new Date(talk.start.value)), minutes: Number(talk.minutes.value), link: talk.link.value.trim() })); });
      const hang = document.querySelector('[data-con-hangout]');
      if (hang) hang.addEventListener('submit', async (e) => { e.preventDefault(); after(await call('con.hangout', { id: c.id, title: hang.title.value, link: hang.link.value.trim() })); });
      document.querySelectorAll('[data-con]').forEach((b) => b.addEventListener('click', async (e) => {
        const what = b.dataset.con;
        if (what === 'stamp') {   // stamp, then go and play the game
          const done = await call('con.stamp', { id: c.id, booth: b.dataset.booth });
          if (done.ok && done.got) toast('Passport full: +' + done.got + ' XP!');
          return;   // (the link carries on to the game)
        }
        e.preventDefault();
        if (what === 'leave') { if (confirm('Take your booth down?')) after(await call('con.leave', { id: c.id })); }
        else if (what === 'yes' || what === 'no') {
          const note = what === 'no' ? prompt('Why not? (the maker is told)') : '';
          if (note !== null) after(await call('con.review', { id: c.id, booth: b.dataset.booth, ok: what === 'yes', note }));
        } else if (what === 'drop') after(await call('con.drop', { id: c.id, what: b.dataset.what, item: b.dataset.item }));
      }));
    };
    show(draw(r.con)); wire(r.con);
  };

  pages.connew = async () => {
    if (!signedIn()) { show(html`${conHero}${needSignIn('put on a convention')}`); return; }
    if (!isStaff()) { show(html`${conHero}<div class="box"><p>Only staff can put on a convention. You can ask for a booth at one!</p></div>`); return; }
    const id = params().get('id') || '';
    let old = null;
    if (id) { const r = await pageCall('con.get', { id }); if (r.ok && r.con.canEdit) old = r.con; }
    const soon = Math.ceil(Date.now() / 3600000) * 3600 + 7 * 86400;
    show(html`<div class="box"><h2 class="boxhead">${old ? 'Change "' + old.title + '"' : 'Put on a convention'}</h2>
      <form class="form" data-con-new>
        <p><label>Name<br><input type="text" name="title" maxlength="80" value="${old ? old.title : 'G&B Con'}" required style="width:100%"></label></p>
        <div class="row paste-options"><label>Starts<br><input type="datetime-local" name="start" value="${localInput(old ? old.start : soon)}" required></label>
          <label>Ends<br><input type="datetime-local" name="end" value="${localInput(old ? old.end : soon + 2 * 86400)}" required></label></div>
        <p><label>About it<br><textarea name="text" rows="6" maxlength="3000" style="width:100%">${old ? old.text : ''}</textarea></label></p>
        <p><button class="btn green">${old ? 'Save' : 'Put it on the calendar'}</button> <span id="conMsg" class="small"></span></p></form></div>`);
    const form = document.querySelector('[data-con-new]');
    form.addEventListener('submit', async (e) => {
      e.preventDefault();
      const args = { title: form.title.value, text: form.text.value, start: sec(new Date(form.start.value)), end: sec(new Date(form.end.value)) };
      const done = await call(old ? 'con.edit' : 'con.make', old ? Object.assign({ id: old.id }, args) : args);
      if (!done.ok) { const m = document.getElementById('conMsg'); m.textContent = done.error; m.className = 'small error'; return; }
      toast('Saved!');
      location.hash = '#/con/' + done.con.id;
    });
  };

  return { pages, startParty };
}
