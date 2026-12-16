// Licenses and "how to use this" notes on Library uploads (worker/licenses.js does the checking).
//   licensePicker(html, kind)       the License list and How-to box in an upload form (nothing for other kinds)
//   licenseArgs(form)               what to send with 'upload' from that form
//   licenseBox(ctx, a)              the "License and how to use it" box on a Library page, with a
//                                   Change form for its creator (and staff)
// The choices are in worker/licenses.js LICENSES; the website keeps a copy so the upload form
// doesn't have to ask first. (licenses.test.mjs checks the two lists match.)

export const LICENSED_KINDS = ['audio', 'model', 'decal', 'plugin', 'animation'];
export const LICENSES = [
  { id: 'gb-free', name: 'Free to use in Guts&Bolts', text: 'Anyone can use it in their Guts&Bolts games and creations. No credit needed.' },
  { id: 'credit', name: 'Free to use, give credit', text: 'Anyone can use it in their Guts&Bolts games and creations, as long as they name you somewhere (like a credits board or the description).' },
  { id: 'cc0', name: 'CC0 (public domain)', text: 'Anyone can use it for anything, anywhere, even outside Guts&Bolts. No credit needed.', link: 'https://creativecommons.org/publicdomain/zero/1.0/' },
  { id: 'cc-by', name: 'CC BY 4.0', text: 'Anyone can use and change it for anything, anywhere, as long as they credit you.', link: 'https://creativecommons.org/licenses/by/4.0/' },
  { id: 'cc-by-sa', name: 'CC BY-SA 4.0', text: 'Anyone can use and change it, as long as they credit you and share their changed version under the same license.', link: 'https://creativecommons.org/licenses/by-sa/4.0/' },
  { id: 'cc-by-nc', name: 'CC BY-NC 4.0', text: 'Anyone can use and change it if they credit you, but not to make money (no selling it, or games that sell things because of it).', link: 'https://creativecommons.org/licenses/by-nc/4.0/' },
  { id: 'ask', name: 'Ask me first', text: 'You keep all rights. People should message you and get a yes before they use it.' },
];
const kHowto = 1000;
const byId = (id) => LICENSES.find((l) => l.id === id) || null;

const options = (html, picked) => html`<option value="" ${picked ? '' : 'selected'}>Not picked (people should ask you)</option>
  ${LICENSES.map((l) => html`<option value="${l.id}" ${picked === l.id ? 'selected' : ''}>${l.name}</option>`)}`;

export function licensePicker(html, kind) {
  if (!LICENSED_KINDS.includes(kind)) return '';
  return html`<label>License <span class="muted small">(what others may do with it)</span></label>
    <select name="license" data-license-pick>${options(html, 'gb-free')}</select>
    <p class="small muted" data-license-text>${byId('gb-free').text}</p>
    <label>How to use it <span class="muted small">(optional: a short note shown on its page, like where to put it or what the settings do)</span></label>
    <textarea name="howto" maxlength="${kHowto}" rows="3"></textarea>`;
}
export function licenseArgs(f) {
  const field = (n) => f.elements.namedItem(n);
  return field('license') ? { license: field('license').value, howto: field('howto') ? field('howto').value : '' } : {};
}
// Picking a license shows its words under the list (any form on any page).
if (typeof document !== 'undefined') document.addEventListener('change', (e) => {
  const sel = e.target && e.target.closest ? e.target.closest('[data-license-pick]') : null;
  const words = sel && sel.form ? sel.form.querySelector('[data-license-text]') : null;
  if (!words) return;
  const l = byId(sel.value);
  words.textContent = l ? l.text : 'You haven\'t said, so people should ask you before using it.';
});

// The box on a Library page. ctx: { html, call, toast, mine } (mine: its creator or staff).
export function licenseBox(ctx, a) {
  const { html } = ctx;
  if (!LICENSED_KINDS.includes(a.kind)) return '';
  const l = byId(a.license);
  return html`<div class="box license-box" id="licenseBox"><h2 class="boxhead">License and how to use it</h2>
    <p><b>${l ? l.name : 'No license picked'}</b>${l && l.link ? html` <a class="small" href="${l.link}" target="_blank" rel="noopener">(read it)</a>` : ''}<br>
      <span class="small">${l ? l.text : 'The creator hasn\'t said what others may do with it, so ask them before you use it in your own work.'}</span></p>
    ${a.howto ? html`<h3 class="license-how">How to use it</h3><p class="license-howto">${a.howto}</p>` : ''}
    ${ctx.mine ? html`<details class="license-edit"><summary class="small">Change the license or note</summary>
      <form class="form" data-license-form>
        <label>License</label><select name="license" data-license-pick>${options(html, a.license || '')}</select>
        <p class="small muted" data-license-text>${l ? l.text : 'You haven\'t said, so people should ask you before using it.'}</p>
        <label>How to use it <span class="muted small">(optional)</span></label>
        <textarea name="howto" maxlength="${kHowto}" rows="3">${a.howto || ''}</textarea>
        <p><button class="btn small green">Save</button></p></form></details>` : ''}</div>`;
}
// Hooks up the Change form in licenseBox (after the page is drawn). onSaved(asset) redraws.
export function mountLicenseBox(ctx, a, onSaved) {
  const box = document.getElementById('licenseBox');
  if (!box) return;
  const form = box.querySelector('[data-license-form]');
  if (!form) return;
  form.addEventListener('submit', async (e) => {
    e.preventDefault();
    const r = await ctx.call('asset.license', { id: a.id, license: form.license.value, howto: form.howto.value });
    if (!r.ok) { ctx.toast(r.error); return; }
    ctx.toast('Saved!');
    onSaved(r.asset);
  });
}
