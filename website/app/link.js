// #/link?code=BCDF-GHJK: linking a desktop app (like ContentForge) to your account with a code,
// like signing in on a TV. The app opens this page for you with its code already filled in;
// you can also type the code. worker/connect-device.js does the work on the server.
// app.js hands over its helpers with linkPages(ctx).

const params = () => new URLSearchParams((location.hash.split('?')[1] || ''));

export function linkPages(ctx) {
  const { html, show, call, pageCall, signedIn } = ctx;
  const pages = {};

  const typeCode = (error) => show(html`<div class="form" style="margin:0 auto"><h1>Link an app</h1>
      <p>Type the code the app shows you (8 letters, like <b>BCDF-GHJK</b>).</p>
      ${error ? html`<p class="error">${error}</p>` : ''}
      <form id="linkForm"><input name="code" autocomplete="off" autocapitalize="characters" maxlength="12" placeholder="BCDF-GHJK"
        style="font-size:1.4em;letter-spacing:.15em;text-align:center">
      <p class="popup-buttons"><button class="btn green big">Next</button></p></form></div>`);

  pages.link = async () => {
    const code = params().get('code') || '';
    if (!signedIn()) {
      try { sessionStorage.setItem('gb.back', location.hash); } catch { /* (then they come back by hand) */ }
      show(html`<div class="form" style="margin:0 auto"><h1>Link an app</h1>
        <p>An app on your computer wants to link to your Guts&amp;Bolts account. Log in first, and you'll come straight back here.</p>
        <p class="popup-buttons"><a class="btn blue big" href="#/login">Log In</a> <a class="btn green big" href="#/signup">Sign Up</a></p></div>`);
      return;
    }
    if (!code) {
      typeCode('');
      wireForm();
      return;
    }
    const r = await pageCall('connect.device', { user_code: code });
    if (!r.ok) { typeCode(r.error); wireForm(); return; }
    if (r.done) {
      show(html`<div class="form" style="margin:0 auto"><h1>Already used</h1>
        <p>This code was already used. If ${r.app.name} still isn't linked, press "Link" in ${r.app.name} again for a new code.</p>
        <p><a class="btn" href="#/">Home</a></p></div>`);
      return;
    }
    const me = ctx.me();
    show(html`<div class="form" style="margin:0 auto">
      <h1>Link ${r.app.name}?</h1>
      <p>Check that <b>${r.app.name}</b> on your computer shows this code: <b style="font-size:1.3em;letter-spacing:.1em">${r.code}</b></p>
      <p>It wants to link to your Guts&amp;Bolts account, <b>${me ? me.username : ''}</b>.${r.connected ? ' (It\'s already linked: approving again just refreshes it.)' : ''}</p>
      <p>It will be able to:</p>
      <ul>${(r.scopes || []).map((s) => html`<li>${s.text}</li>`)}</ul>
      <p class="small muted">It can't see your password, email, Bolts or messages, and it can't do anything else as you.
        You can take the link away any time in Settings &gt; Connected apps.</p>
      <p class="popup-buttons"><button class="btn green big" id="linkYes">Approve</button>
        <button class="btn big" id="linkNo">Cancel</button></p>
      <p class="small" id="linkMsg"></p></div>`);
    const msg = document.getElementById('linkMsg');
    const answer = async (ok) => {
      msg.className = 'muted'; msg.textContent = ok ? 'Linking...' : 'Cancelling...';
      const a = await call('connect.deviceApprove', ok ? { user_code: r.code, ok: true, picture: await ctx.connectPicture() } : { user_code: r.code, ok: false });
      if (!a.ok) { msg.className = 'error'; msg.textContent = a.error; return; }
      show(ok ? html`<div class="form" style="margin:0 auto"><h1>Linked!</h1>
          <p>Go back to <b>${r.app.name}</b>: it finishes by itself in a few seconds. You can close this page.</p></div>`
        : html`<div class="form" style="margin:0 auto"><h1>Not linked</h1><p>${r.app.name} wasn't linked. You can close this page.</p></div>`);
    };
    document.getElementById('linkYes').addEventListener('click', () => answer(true));
    document.getElementById('linkNo').addEventListener('click', () => answer(false));
  };

  function wireForm() {
    const form = document.getElementById('linkForm');
    if (!form) return;
    form.code.focus();
    form.addEventListener('submit', (e) => {
      e.preventDefault();
      location.hash = '#/link?code=' + encodeURIComponent(form.code.value.trim());
    });
  }
  return pages;
}
