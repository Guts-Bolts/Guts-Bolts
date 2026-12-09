// G&B Wallpapers (#/wallpapers): free backgrounds for your PC and phone, made by G&B artists.
//
// Nothing new on the server: a wallpaper is a piece on the Art portal with the tag
// "wallpaper" (art.list with tag). Artists post one through the normal Post art page
// (#/artpost?tag=wallpaper fills the tag in), it gets the same staff check as other art,
// and faves and comments are the Art ones. The full picture is /artpic/<id> (up to 2560 px).
//   #/wallpapers?sort=new|top&shape=wide|tall&page=

export const kWallpaperTag = 'wallpaper';

// "wide" (PC), "tall" (phone) or "square", from a picture's width and height.
export function shapeOf(w, h) {
  if (!w || !h) return '';
  const r = w / h;
  return r >= 1.15 ? 'wide' : r <= 0.87 ? 'tall' : 'square';
}

export function wallpaperPages(ctx) {
  const { html, show, pageCall } = ctx;
  const pages = {};

  pages.wallpapers = async () => {
    const q = new URLSearchParams(location.hash.split('?')[1] || '');
    const sort = q.get('sort') === 'top' ? 'top' : 'new';
    const shape = ['wide', 'tall'].includes(q.get('shape')) ? q.get('shape') : '';
    const page = Math.max(1, Number(q.get('page') || 1));
    const link = (change) => {
      const n = new URLSearchParams({ sort, shape, page: '1', ...change });
      for (const [k, v] of [...n]) if (!v || (k === 'sort' && v === 'new') || (k === 'page' && v === '1')) n.delete(k);
      const s = n.toString();
      return '#/wallpapers' + (s ? '?' + s : '');
    };
    const r = await pageCall('art.list', { tag: kWallpaperTag, sort, page });
    const tab = (label, on, href) => html`<a class="${on ? 'on' : ''}" href="${href}">${label}</a>`;
    show(html`<div class="portal-hero wall-hero"><div><span class="portal-kicker">G&amp;B WALLPAPERS</span><h1>Wallpapers</h1>
        <p>Free backgrounds for your computer and your phone, made by Guts&amp;Bolts artists. Open one, press Save, and it's yours.</p>
        <p><a class="btn green" href="#/artpost?tag=wallpaper">Share a wallpaper</a></p></div></div>
      <div class="box">
        <div class="art-cats wall-tabs">${tab('Newest', sort === 'new', link({ sort: 'new' }))}${tab('Most faved', sort === 'top', link({ sort: 'top' }))}
          <span class="wall-gap"></span>
          ${tab('All shapes', !shape, link({ shape: '' }))}${tab('For PC', shape === 'wide', link({ shape: 'wide' }))}${tab('For phones', shape === 'tall', link({ shape: 'tall' }))}</div>
        ${!r.ok ? html`<p class="error">${r.error}</p>` : !r.pieces.length
          ? html`<p class="muted">No wallpapers here yet. Post a picture on <a href="#/artpost?tag=wallpaper">Art</a> with the tag <b>wallpaper</b> and it shows up here.</p>`
          : html`<div class="wall-grid">${r.pieces.map((p) => html`<figure class="wall-card" data-wall="${p.id}">
              <a href="#/artpiece/${p.id}"><img loading="lazy" src="/artpic/${encodeURIComponent(p.id)}/thumb" alt="${p.title}"></a>
              <figcaption><b>${p.title}</b><span class="small muted">by <a href="#/user/${p.by.userId || p.by.id}">${p.by.name}</a> &middot; &#9829; ${p.faves}</span>
                <span class="wall-actions"><span class="wall-shape small muted"></span>
                <a class="btn small" href="/artpic/${encodeURIComponent(p.id)}" download="${p.title}" target="_blank" rel="noopener">Save</a></span></figcaption></figure>`)}</div>
            <p class="wall-none muted" hidden>None of these fit that shape. Try another page or "All shapes".</p>
            <p class="small">${page > 1 ? html`<a href="${link({ page: String(page - 1) })}">&laquo; Newer</a> ` : ''}${r.more ? html`<a href="${link({ page: String(page + 1) })}">More &raquo;</a>` : ''}</p>`}
      </div>
      <p class="small muted">Only share pictures you made yourself (or have the right to share). Wallpapers follow the same <a href="#/terms">rules</a> as all art.</p>`);
    // The shape (PC or phone) comes from the preview picture's own size, once it loads.
    const cards = [...document.querySelectorAll('[data-wall]')];
    const tidy = () => { const none = document.querySelector('.wall-none'); if (none) none.hidden = !shape || cards.some((c) => !c.hidden); };
    cards.forEach((card) => {
      const img = card.querySelector('img');
      const done = () => {
        const s = shapeOf(img.naturalWidth, img.naturalHeight);
        card.dataset.shape = s;
        card.querySelector('.wall-shape').textContent = s === 'wide' ? 'PC' : s === 'tall' ? 'Phone' : s === 'square' ? 'Square' : '';
        if (shape) card.hidden = s !== shape;
        tidy();
      };
      if (img.complete && img.naturalWidth) done(); else img.addEventListener('load', done, { once: true });
    });
  };
  return pages;
}
