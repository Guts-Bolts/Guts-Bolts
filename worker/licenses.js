// Licenses and "how to use this" notes for Library creations (models, sounds, decals, plugins and
// animations). src/server/ServerLicenses.cpp has the same rules.
//
//   - when you upload one, you can pick a license (meta.license, one of LICENSES) and write a short
//     note on how to use it (meta.howto, up to kHowToText letters, through the text filter)
//   - later, its creator (or staff) can change both with asset.license
//   - no license picked = '' ("Not picked yet"), the same as before this existed
//   - anything else in meta.license / meta.howto is thrown away at upload, so nobody can sneak
//     in an unknown license or unfiltered text
//
// Requests:
//   asset.license {id, license, howto}   -> {asset}      creator or staff
// Both fields are optional: leave one out to keep it.

// [key, name, what it means in plain words]
export const LICENSES = [
  ['use', 'Free to use', 'Use it in anything you make and change it however you like. No credit needed.'],
  ['credit', 'Free to use with credit', 'Use it and change it, but say who made it (in your game\'s description, for example).'],
  ['asis', 'Use as it is', 'Use it in your things, but don\'t change it or upload it again as your own.'],
  ['look', 'Just to look', 'It\'s here to look at and learn from. Please don\'t use it in your own things.'],
];
export const LICENSE_KINDS = ['model', 'audio', 'decal', 'plugin', 'animation'];
export const kHowToText = 1000;
export const LICENSE_COSTLY = { 'asset.license': [60, 180, 3600] };

const okay = (extra) => Object.assign({ ok: true }, extra || {});
const fail = (error) => ({ ok: false, error });
const str = (a, k) => (a && typeof a[k] === 'string' ? a[k] : '');
export const isLicense = (k) => LICENSES.some((l) => l[0] === k);

// At upload: keep a known license and a filtered note on kinds that have them, nothing else.
export function cleanLicenseMeta(kind, meta, say) {
  if (!meta || typeof meta !== 'object') return;
  const license = typeof meta.license === 'string' ? meta.license : '';
  const howto = typeof meta.howto === 'string' ? meta.howto : '';
  delete meta.license; delete meta.howto;
  if (!LICENSE_KINDS.includes(kind)) return;
  if (isLicense(license)) meta.license = license;
  const note = say(howto, kHowToText, true);
  if (note) meta.howto = note;
}

export function installLicenses(Cls, say) {
  const P = Cls.prototype;

  P.licenseOp = function (name, me, args) {
    if (name !== 'asset.license') return fail('Unknown request.');
    const a = this.assets.get(str(args, 'id'));
    if (!a) return fail('That doesn\'t exist (any more).');
    if (!LICENSE_KINDS.includes(a.kind)) return fail('Only models, sounds, decals, plugins and animations have a license.');
    if (a.creator !== me.id && !this.isStaff(me)) return fail('Only its creator can change its license.');
    a.meta = a.meta && typeof a.meta === 'object' ? a.meta : {};
    if ('license' in args) {
      const license = str(args, 'license');
      if (license && !isLicense(license)) return fail('Pick one of the licenses.');
      if (license) a.meta.license = license; else delete a.meta.license;
    }
    if ('howto' in args) {
      const raw = str(args, 'howto');
      if ([...raw].length > kHowToText) return fail('Keep the note under ' + kHowToText + ' letters.');
      const note = say(raw, kHowToText, true);
      if (note) a.meta.howto = note; else delete a.meta.howto;
    }
    this.saveAsset(a);
    if (a.creator !== me.id) this.staffDid(me, 'asset-license', 'Changed the license of "' + a.name + '" (' + a.id + ')', a.creator);
    return okay({ asset: this.publicAsset(a, me) });
  };
}
