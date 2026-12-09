// G&B Radio (#/radio): press a station and it plays music from the Audio portal, shuffled,
// one song after another, through the same player bar at the bottom of the screen (audio.js).
//
// Nothing new on the server: every station is just an Audio list (audio.list) with a
// category, genre or sort picked for you. So there's nothing to store and nothing to pay for,
// and every song is still a Library audio asset its maker uploaded and anyone can use.
//   #/radio              the stations, and what's on now
//   #/radio?station=<id> start that station (handy for sharing a link)

import { audioBar } from './audio.js';

// Each station is a recipe for audio.list. `shuffle: false` keeps the list's own order.
export const STATIONS = [
  { id: 'hits', name: 'G&B Hits', about: 'The most faved music on Guts&Bolts.', args: { cat: 'music', sort: 'top' }, color: '#e11d2a' },
  { id: 'fresh', name: 'Fresh Drops', about: 'The newest music, newest first.', args: { cat: 'music', sort: 'new' }, color: '#f97316', shuffle: false },
  { id: 'week', name: 'This Week', about: 'What people faved most in the last 7 days.', args: { cat: 'music', sort: 'week' }, color: '#eab308' },
  { id: 'chiptune', name: '8-Bit Arcade', about: 'Chiptune and game-sounding music.', args: { cat: 'music', genre: 'chiptune' }, color: '#22c55e' },
  { id: 'electronic', name: 'Electric Avenue', about: 'Electronic music.', args: { cat: 'music', genre: 'electronic' }, color: '#06b6d4' },
  { id: 'lofi', name: 'Lo-fi Lounge', about: 'Slow, calm lo-fi to build or study to.', args: { cat: 'music', genre: 'lofi' }, color: '#8b5cf6' },
  { id: 'rock', name: 'Riff Raff', about: 'Rock and metal.', args: { cat: 'music', genre: 'rock' }, also: { cat: 'music', genre: 'metal' }, color: '#64748b' },
  { id: 'orchestral', name: 'Epic Scores', about: 'Orchestral music for big moments.', args: { cat: 'music', genre: 'orchestral' }, color: '#b45309' },
  { id: 'hiphop', name: 'Beat Street', about: 'Hip-hop and funk beats.', args: { cat: 'music', genre: 'hiphop' }, also: { cat: 'music', genre: 'funk' }, color: '#db2777' },
  { id: 'ambient', name: 'Night Shift', about: 'Ambient music and ambience to fall asleep to.', args: { cat: 'music', genre: 'ambient' }, also: { cat: 'ambience' }, color: '#1e3a8a' },
  { id: 'loops', name: 'Loop Station', about: 'Loops that go round and round: great for game menus.', args: { cat: 'loop', sort: 'top' }, color: '#0f766e' },
];
export const kPagesPerStation = 3;   // how many pages of audio.list one station reads (40 songs a page)

// A shuffled copy (Fisher-Yates), so every listen is a bit different.
export function shuffled(list, rand = Math.random) {
  const out = list.slice();
  for (let i = out.length - 1; i > 0; i--) { const j = Math.floor(rand() * (i + 1)); [out[i], out[j]] = [out[j], out[i]]; }
  return out;
}

export function radioPages(ctx) {
  const { html, show, pageCall, toast } = ctx;
  let tuned = null;   // the station you picked (while this page is open)

  // Read a station's songs: its list (and its second list, if it has one), a few pages each.
  async function songsOf(st) {
    const seen = new Set(), out = [];
    for (const args of [st.args, st.also].filter(Boolean)) {
      for (let page = 1; page <= kPagesPerStation; page++) {
        const r = await pageCall('audio.list', Object.assign({ sort: 'top' }, args, { page }));
        if (!r.ok) { if (!out.length) throw new Error(r.error); break; }
        for (const t of r.tracks || []) if (!seen.has(t.id) && !t.review) { seen.add(t.id); out.push(t); }
        if (!r.more) break;
      }
    }
    return st.shuffle === false ? out : shuffled(out);
  }

  async function tune(id) {
    const st = STATIONS.find((s) => s.id === id);
    if (!st) return;
    tuned = st;
    const box = document.querySelector('[data-radio-now]');
    if (box) box.innerHTML = html`<p class="muted">Tuning in to ${st.name}...</p>`.s;
    let songs;
    try { songs = await songsOf(st); } catch (e) { toast(e.message); return; }
    if (!songs.length) {
      if (box) box.innerHTML = html`<p><b>${st.name}</b> has no songs yet.</p>
        <p class="small muted">Music turns up here when people upload it to <a href="#/audio">Audio</a> with the right category and genre.
        <a href="#/audioupload">Upload yours</a> and you could be the first song on the air.</p>`.s;
      return;
    }
    audioBar.start(songs, songs[0].id);
    paint();
  }

  // The "on air" box: what's playing, play/pause, skip and the next few songs.
  function paint() {
    const box = document.querySelector('[data-radio-now]');
    if (!box) return;
    const t = audioBar.track();
    document.querySelectorAll('[data-station]').forEach((b) => b.classList.toggle('on', !!tuned && b.dataset.station === tuned.id));
    if (!t) return;
    const next = audioBar.next().slice(0, 5);
    box.innerHTML = html`<div class="radio-onair"><span class="radio-live${audioBar.playing() ? ' on' : ''}">${audioBar.playing() ? 'ON AIR' : 'PAUSED'}</span>
        ${tuned ? html`<span class="small muted">${tuned.name}</span>` : ''}</div>
      <p class="radio-title"><a href="#/track/${t.id}">${t.title}</a></p>
      <p class="small">by <a href="#/user/${t.by.userId || t.by.id}">${t.by.name}</a>${t.plays ? html` &middot; ${t.plays} plays` : ''}
        &middot; <a href="#/track/${t.id}">Use it in your game</a></p>
      <p class="radio-btns"><button class="btn green" data-radio="toggle">${audioBar.playing() ? 'Pause' : 'Play'}</button>
        <button class="btn" data-radio="skip" ${next.length ? '' : 'disabled'}>Skip</button></p>
      ${next.length ? html`<p class="small muted radio-next-head">Up next</p><ol class="radio-next">${next.map((n) => html`<li>${n.title} <span class="muted">by ${n.by.name}</span></li>`)}</ol>`
        : html`<p class="small muted">That's the last song on this station for now. Pick another one, or press it again to hear it all again.</p>`}`.s;
  }

  const pages = {};
  pages.radio = async () => {
    const q = new URLSearchParams(location.hash.split('?')[1] || '');
    show(html`<div class="portal-hero radio-hero"><div><span class="portal-kicker">G&amp;B RADIO</span><h1>Radio</h1>
        <p>Pick a station and press play. It plays music made by the Guts&amp;Bolts crowd, shuffled, one song after another.
          It keeps going while you look around the site, and every song can go in your own games for free.</p></div>
        <div class="radio-dial" aria-hidden="true"><i></i><i></i><i></i><i></i><i></i></div></div>
      <div class="radio-layout">
        <div class="box"><h2 class="boxhead">Stations</h2>
          <div class="radio-stations">${STATIONS.map((s) => html`<button class="radio-station" data-station="${s.id}" style="--st:${s.color}">
            <b>${s.name}</b><span>${s.about}</span></button>`)}</div></div>
        <div class="box radio-now" aria-live="polite"><h2 class="boxhead">On air</h2><div data-radio-now>
          <p class="muted">Nothing playing yet. Press a station to start.</p></div></div>
      </div>
      <p class="small muted">Made some music? <a href="#/audioupload">Upload it to Audio</a> with a genre, and it goes on the matching station by itself.</p>`);
    document.querySelectorAll('[data-station]').forEach((b) => b.addEventListener('click', () => tune(b.dataset.station)));
    document.querySelector('[data-radio-now]').addEventListener('click', (e) => {
      const b = e.target.closest('[data-radio]');
      if (!b) return;
      if (b.dataset.radio === 'toggle') audioBar.toggle(); else audioBar.skip();
    });
    paint();
    if (q.get('station')) tune(q.get('station'));
  };
  window.addEventListener('gb-audio-changed', () => { if (document.querySelector('[data-radio-now]')) paint(); });
  return pages;
}
