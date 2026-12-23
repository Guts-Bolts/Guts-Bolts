// The body sizes and body (B6 / B15) someone picked on the Avatar page. Sizes are whole
// percents (100 = normal). Kept the same as src/server/BodyScale.h, and the limits as the
// sliders' (website/app/bodyscale.js) and the game's (src/scene/AvatarRules.cpp).
const LIMITS = {
  height: [90, 105, 100], width: [70, 100, 100], depth: [70, 100, 100], head: [95, 100, 100],
  bodyType: [0, 100, 0], proportion: [0, 100, 0],
};

// `sent`: the avatar being saved. `was`: the one saved before: an app from before there were
// sizes doesn't send any, and saving from it keeps what was picked. Only what isn't normal is stored.
export function bodyChoices(sent, was) {
  const out = {};
  const from = sent.scale && typeof sent.scale === 'object' && !Array.isArray(sent.scale) ? sent.scale : was && was.scale;
  const scale = {};
  for (const [key, [min, max, normal]] of Object.entries(LIMITS)) {
    const v = from && Number.isInteger(from[key]) ? Math.max(min, Math.min(max, from[key])) : normal;
    if (v !== normal) scale[key] = v;
  }
  if (Object.keys(scale).length) out.scale = scale;
  const rig = sent.rig === 'B6' || sent.rig === 'B15' ? sent.rig : was && was.rig;
  if (rig === 'B15') out.rig = 'B15';
  return out;
}
