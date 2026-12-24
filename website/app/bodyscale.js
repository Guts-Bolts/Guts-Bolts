// Body sizes (the Avatar page's sliders). Whole percents, 100 = normal; body type and
// proportions go from 0 (the blocky classic shape) to 100. The limits are the servers'
// (worker/bodyscale.js, src/server/BodyScale.h) and the sums are the game's (scene/AvatarRules.h).
export const BODY_SLIDERS = [
  { key: 'height', name: 'Height', min: 90, max: 105, normal: 100 },
  { key: 'width', name: 'Width', min: 70, max: 100, normal: 100 },
  { key: 'depth', name: 'Thickness', min: 70, max: 100, normal: 100 },
  { key: 'head', name: 'Head', min: 95, max: 100, normal: 100 },
  { key: 'bodyType', name: 'Body type', min: 0, max: 100, normal: 0 },
  { key: 'proportion', name: 'Proportions', min: 0, max: 100, normal: 0 },
];

// Someone's sizes, every one filled in and inside the limits.
export function bodyScale(avatar) {
  const s = (avatar && avatar.scale) || {}, out = {};
  for (const b of BODY_SLIDERS) {
    const v = Number.isFinite(s[b.key]) ? Math.round(s[b.key]) : b.normal;
    out[b.key] = Math.max(b.min, Math.min(b.max, v));
  }
  return out;
}

// What the drawn character is stretched by: body = [across, up, front to back], head = its own size.
export function bodyStretch(avatar) {
  const s = bodyScale(avatar), type = s.bodyType / 100, slim = 1 - 0.08 * type - 0.1 * type * (s.proportion / 100);
  return { body: [(s.width / 100) * slim, (s.height / 100) * (1 + 0.15 * type), (s.depth / 100) * slim],
    head: (s.head / 100) * (1 - 0.05 * type) };
}
