// Settings > Discord: link your Guts&Bolts account to your Discord account, so the Guts&Bolts
// bot gives you your roles in our Discord server (worker/discord-link.js does the rest).
//   mountDiscordLink(box, call, toast)

const esc = (s) => String(s ?? '').replace(/[&<>"']/g, (c) => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' }[c]));

// What the website says when Discord sends someone back (#/settings?discord=...).
export const RESULTS = {
  linked: 'Your Discord is linked. Your roles in the Guts&Bolts Discord server are on their way.',
  'linked-join': 'Your Discord is linked. Join the Guts&Bolts Discord server and your roles will show up within a few minutes.',
  taken: 'That Discord account is already linked to another Guts&Bolts account. Unlink it there first.',
  cancelled: 'Linking Discord was cancelled.',
  expired: 'That link timed out. Press "Link Discord" again.',
  failed: 'Discord didn\'t let us link your account. Try again in a bit.',
  off: 'Discord linking isn\'t set up yet.',
};

function draw(box, s) {
  const gets = s.gets && s.gets.length ? '<p class="small">Roles you get: ' + s.gets.map(esc).join(', ') + '.</p>' : '';
  box.innerHTML = '<h2 class="boxhead">Discord</h2>' +
    '<p class="small muted">Link your Discord account to get your roles in the Guts&amp;Bolts Discord server by themselves, like ' +
    'your Boltworks Club tier. We only see your Discord name and ID, nothing else.</p>' +
    (s.linked
      ? '<p>Linked to <b>' + esc(s.linked.name || 'your Discord account') + '</b>.</p>' + gets +
        '<p><button class="btn small" type="button" data-discord="unlink">Unlink Discord</button></p>'
      : '<p><button class="btn green" type="button" data-discord="link">Link Discord</button></p>') +
    '<p class="small muted">In the Discord server, type <b>/verify</b> to check your roles again.</p>';
}

export async function mountDiscordLink(box, call, toast) {
  if (!box) return;
  const result = new URLSearchParams(location.hash.split('?')[1] || '').get('discord');
  const s = await call('discord.status', {});
  if (!s.ok || !s.on) { box.hidden = true; return; }   // (not set up on this server)
  draw(box, s);
  if (result && RESULTS[result]) toast(RESULTS[result]);
  if (result) box.scrollIntoView({ block: 'center' });
  box.addEventListener('click', async (e) => {
    const b = e.target.closest('[data-discord]');
    if (!b) return;
    b.disabled = true;
    if (b.dataset.discord === 'link') {
      const r = await call('discord.link', { origin: location.origin });
      if (r.ok && r.url) { location.href = r.url; return; }
      toast(r.error || 'Couldn\'t start linking Discord.');
    } else {
      const r = await call('discord.unlink', {});
      if (r.ok) { toast('Discord unlinked. The bot takes your roles back within a few minutes.'); draw(box, Object.assign(s, r)); return; }
      toast(r.error || 'Couldn\'t unlink Discord.');
    }
    b.disabled = false;
  });
}
