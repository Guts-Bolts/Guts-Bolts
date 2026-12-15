// Creator portfolios (#/user/<number>/portfolio): one public page of everything someone has made
// on Guts&Bolts: games, catalog items, Library things (models, sounds, plugins...), videos, art and
// Academy courses, with the skills their work shows. It only reads what the site already shows to
// the person looking (profile, video.list, art.list and academy.list with by: each one hides what
// the viewer isn't allowed to see), so it needs nothing new on either server.
// app.js hands over its helpers with portfolioPage(ctx) and calls the function it returns.

// Skills shown by what someone made. kinds: an asset kind (or 'video', 'art', 'course') -> skill.
const SKILL_OF = { game: 'Game making', model: '3D modeling', animation: 'Animation', audio: 'Music and sound', plugin: 'Plugins and tools',
  decal: 'Pictures and decals', video: 'Video', art: 'Art', course: 'Teaching' };
const ITEM_SKILL = 'Item design';   // hats, shirts, gear and other catalog items

// The skills a portfolio shows, most-used first: [{name, count}]. topicNames: Academy topic -> name
// (a course on Scripting shows Scripting too).
export function portfolioSkills({ creations = [], videos = [], art = [], courses = [] }, topicNames = {}) {
  const count = new Map();
  const bump = (name, n = 1) => { if (name) count.set(name, (count.get(name) || 0) + n); };
  for (const a of creations) bump(SKILL_OF[a.kind] || (a.kind ? ITEM_SKILL : ''));
  bump(SKILL_OF.video, videos.length);
  bump(SKILL_OF.art, art.length);
  bump(SKILL_OF.course, courses.length);
  for (const c of courses) bump(topicNames[c.topic]);
  return [...count].filter(([, n]) => n > 0).sort((x, y) => y[1] - x[1] || x[0].localeCompare(y[0])).map(([name, n]) => ({ name, count: n }));
}

// What's in each part of the page (creations split into games, items and Library things).
export function portfolioParts(creations, libraryKinds) {
  const games = creations.filter((a) => a.kind === 'game');
  const library = creations.filter((a) => libraryKinds.includes(a.kind));
  const items = creations.filter((a) => a.kind !== 'game' && !libraryKinds.includes(a.kind));
  return { games, items, library };
}

// Your own profile lists your private and unchecked things too: a portfolio is public, so not those.
export const publicOnly = (creations) => creations.filter((a) => (!a.access || a.access === 'public') && !a.review);

export function portfolioPage(ctx) {
  const { html, show, pageCall, call, verified, gameCard, inventoryCard, kinds, topicNames, artCats, videoTime, ago } = ctx;
  const LIBRARY = ['model', 'audio', 'decal', 'plugin', 'animation'];
  const shown = 12;   // per part; "See all" goes to the full list

  const videoCard = (v) => html`<a class="video-card" href="#/watch/${v.id}">
      <span class="video-thumb">${v.poster ? html`<img loading="lazy" src="${v.poster}" alt="${v.title}">` : html`<span class="video-nopic">&#9654;</span>`}
        ${v.secs ? html`<span class="video-time">${videoTime(v.secs)}</span>` : ''}</span>
      <span class="video-card-text"><b>${v.title}</b><span class="small muted">${Number(v.views || 0).toLocaleString()} views &middot; ${ago(v.at)}</span></span></a>`;
  const artCard = (p) => html`<a class="art-card" href="#/artpiece/${p.id}">
      <span class="art-thumb"><img loading="lazy" src="/artpic/${encodeURIComponent(p.id)}/thumb" alt="${p.title}"></span>
      <span class="art-card-text"><b>${p.title}</b><span class="small">&#9829; ${p.faves} &middot; ${artCats[p.cat] || 'Other'}</span></span></a>`;
  const courseCard = (c) => html`<a class="academy-card" href="#/course/${c.id}">
      <span class="academy-tag">${topicNames[c.topic] || 'Other'}</span><b>${c.title}</b><span class="small">${c.summary}</span>
      <span class="small muted">${c.lessons} lesson${c.lessons === 1 ? '' : 's'} &middot; &#128077; ${c.likes} &middot; ${c.learners} learner${c.learners === 1 ? '' : 's'}</span></a>`;
  const part = (title, list, total, card, gridClass, more) => list.length ? html`<section class="box pf-part">
      <h2 class="boxhead">${title} (${total})${more && total > list.length ? html` <a class="small pf-more" href="${more}">See all</a>` : ''}</h2>
      <div class="${gridClass}">${list.slice(0, shown).map(card)}</div></section>` : '';

  return async (id) => {
    const r = await pageCall('profile', { id: String(id) });
    if (!r.ok) { show(html`<h1>Not found</h1><p class="muted">${r.error}</p>`); return; }
    const u = r.user, num = u.userId || u.id, name = u.username || u.name;
    // The rest load together; a part that fails (an older server) is just left out.
    const [v, a, c] = await Promise.all([call('video.list', { by: num }), call('art.list', { by: num }), call('academy.list', { by: num })]);
    // Your own lists also have things still waiting for a check: a portfolio only shows public ones.
    const allVideos = v && v.ok ? v.videos : [], allArt = a && a.ok ? a.pieces : [];
    const videos = allVideos.filter((x) => (!x.state || x.state === 'ready') && !x.review), art = allArt.filter((x) => !x.review);
    const courses = c && c.ok ? c.courses : [];
    const counts = { videos: v && v.ok ? v.total - (allVideos.length - videos.length) : 0, art: a && a.ok ? a.total - (allArt.length - art.length) : 0,
      courses: c && c.ok ? c.total : 0 };
    const creations = publicOnly(r.creations || []);
    const { games, items, library } = portfolioParts(creations, LIBRARY);
    const skills = portfolioSkills({ creations, videos, art, courses }, topicNames);
    const made = games.length + items.length + library.length + counts.videos + counts.art + counts.courses;
    const self = r.friendship === 'self';
    const libraryKinds = [...new Set(library.map((x) => x.kind))];
    show(html`<div class="pf">
      <p><a href="#/user/${num}">&lt; ${name}'s profile</a></p>
      <h1>${name}${verified(u.verified)}: Portfolio</h1>
      ${r.blurb ? html`<p class="blurb">${r.blurb}</p>` : ''}
      <div class="pf-counts">
        ${[['Games', games.length], ['Items', items.length], ['Library', library.length], ['Videos', counts.videos], ['Art', counts.art], ['Courses', counts.courses]]
          .map(([label, n]) => html`<span class="pf-count"><b>${n.toLocaleString()}</b> ${label}</span>`)}
      </div>
      ${skills.length ? html`<div class="pf-skills"><span class="small muted">Skills from what they made:</span>
        ${skills.map((s) => html`<span class="badge-pill" title="${s.count} thing${s.count === 1 ? '' : 's'}">${s.name}</span>`)}</div>` : ''}
      ${made ? '' : html`<div class="box"><p class="muted">${self ? 'Nothing here yet. Make a game, an item, a video, art or a course, and it shows up here.' : name + ' hasn\'t made anything public yet.'}</p></div>`}
      ${part('Games', games, games.length, gameCard, 'grid', '')}
      ${part('Items', items, items.length, inventoryCard, 'grid', '')}
      ${part('Library' + (libraryKinds.length ? ': ' + libraryKinds.map((k) => kinds[k] || k).join(', ') : ''), library, library.length, inventoryCard, 'grid', '#/user/' + num + '/inventory/creations')}
      ${part('Videos', videos, counts.videos, videoCard, 'video-grid', '#/videos?by=' + num)}
      ${part('Art', art, counts.art, artCard, 'art-grid', '#/art?by=' + num)}
      ${part('Academy courses', courses, counts.courses, courseCard, 'academy-grid', '#/academy?by=' + num)}
      ${self ? html`<p class="small muted">This page is public. Only things other people can already see are on it.</p>` : ''}
    </div>`);
  };
}
