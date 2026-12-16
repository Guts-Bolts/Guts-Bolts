// Licenses and "how to use this" notes for Library uploads (sounds, decals, models, plugins and
// animations). The creator picks what others may do with it, and can write a short note on how to
// use it. Both show on the thing's Library page (website/app/licenses.js draws them).
// src/server/ServerLicenses.cpp has the same rules.
//
// How it works:
//   - The license is one word from LICENSES ('' = the creator hasn't picked one yet: ask them).
//     It only tells people what's allowed. It doesn't stop anyone inserting a public model, just
//     like a license on any other website.
//   - The note (howto) is plain text, kHowto letters at most, cleaned by the same word filter as
//     descriptions.
//   - Set when uploading (upload {..., license, howto}), or later with asset.license. Only the
//     creator or staff can change it. Games don't have one (they have their own page).
//
// Requests:
//   asset.license {id, license?, howto?}  -> {asset}      (the creator or staff; leave one out to keep it)
//   asset.licenses {}                      -> {licenses}   the choices, for the website (guests too)
import { clean } from './banlists.js';

// The choices, in the order the website lists them. (Keep in step with kLicenses in ServerLicenses.cpp.)
export const LICENSES = [
  { id: 'gb-free', name: 'Free to use in Guts&Bolts', text: 'Anyone can use it in their Guts&Bolts games and creations. No credit needed.' },
  { id: 'credit', name: 'Free to use, give credit', text: 'Anyone can use it in their Guts&Bolts games and creations, as long as they name you somewhere (like a credits board or the description).' },
  { id: 'cc0', name: 'CC0 (public domain)', text: 'Anyone can use it for anything, anywhere, even outside Guts&Bolts. No credit needed.', link: 'https://creativecommons.org/publicdomain/zero/1.0/' },
  { id: 'cc-by', name: 'CC BY 4.0', text: 'Anyone can use and change it for anything, anywhere, as long as they credit you.', link: 'https://creativecommons.org/licenses/by/4.0/' },
  { id: 'cc-by-sa', name: 'CC BY-SA 4.0', text: 'Anyone can use and change it, as long as they credit you and share their changed version under the same license.', link: 'https://creativecommons.org/licenses/by-sa/4.0/' },
  { id: 'cc-by-nc', name: 'CC BY-NC 4.0', text: 'Anyone can use and change it if they credit you, but not to make money (no selling it, or games that sell things because of it).', link: 'https://creativecommons.org/licenses/by-nc/4.0/' },
  { id: 'ask', name: 'Ask me first', text: 'You keep all rights. People should message you and get a yes before they use it.' },
];
export const LICENSE_IDS = LICENSES.map((l) => l.id);
export const LICENSED_KINDS = ['audio', 'model', 'decal', 'plugin', 'animation'];
export const kHowto = 1000;
export const LICENSE_LOOK_ONLY = ['asset.licenses'];

const okay = (extra) => Object.assign({ ok: true }, extra || {});
const fail = (error) => ({ ok: false, error });

// Checks a license word: '' (not picked), one of LICENSE_IDS, or null when it's none of those.
export function licenseWord(x) {
  if (x === undefined || x === null || x === '') return '';
  const w = String(x).trim().toLowerCase();
  return LICENSE_IDS.includes(w) ? w : null;
}

export function installLicenses(Cls) {
  const P = Cls.prototype;

  // Puts args.license / args.howto on asset `a` (only the ones in args). Returns '' or why not.
  P.licenseSet = function (a, args) {
    if (!LICENSED_KINDS.includes(a.kind)) return ('license' in args && args.license) || ('howto' in args && args.howto) ? 'Only Library uploads (sounds, decals, models, plugins and animations) have a license.' : '';
    if ('license' in args) {
      const w = licenseWord(args.license);
      if (w === null) return 'Pick one of the licenses in the list.';
      if (w) a.license = w; else delete a.license;
    }
    if ('howto' in args) {
      const note = clean(typeof args.howto === 'string' ? args.howto : '', kHowto, true);
      if (note) a.howto = note; else delete a.howto;
    }
    return '';
  };
  // What publicAsset adds: { license, howto } (undefined when not set or not a Library kind).
  P.licenseJson = function (a) {
    if (!LICENSED_KINDS.includes(a.kind)) return {};
    return { license: a.license || '', howto: a.howto || '' };
  };

  P.licenseOp = function (name, me, args) {
    if (name === 'asset.licenses') return okay({ licenses: LICENSES, kinds: LICENSED_KINDS });
    if (name === 'asset.license') {
      const a = this.assets.get(typeof args.id === 'string' ? args.id.trim().replace(/^gb:/, '') : '');
      if (!a || !LICENSED_KINDS.includes(a.kind)) return fail('That isn\'t a Library upload (any more).');
      if (a.creator !== me.id && !this.isStaff(me)) return fail('Only its creator or staff can change its license.');
      const why = this.licenseSet(a, args);
      if (why) return fail(why);
      this.saveAsset(a);
      return okay({ asset: this.publicAsset(a, me) });
    }
    return fail('Unknown request.');
  };
}
