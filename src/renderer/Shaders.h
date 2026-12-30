#pragma once
// GLSL source for the scene renderer. Everything is rendered in linear HDR,
// then post-processed (ambient occlusion, bloom, tone mapping, colour grading,
// FXAA) into the final 8-bit image.

namespace Shaders {

// Shared helpers pasted into several shaders: a line reading
// "#pragma gb_common" is replaced with this (see Shader.cpp).
inline const char* common = R"(
vec3 lin(vec3 c) { return pow(max(c, vec3(0.0)), vec3(2.2)); }   // colour picker -> linear
// Random numbers without sin(): fract(sin(x) * 43758) runs out of precision on graphics
// cards (phones especially) once x gets big, far from the middle of the map, and shows as
// blocky repeating patterns. These stay even everywhere ("Hash without Sine", D. Hoskins).
float hash12(vec2 p) { vec3 q = fract(vec3(p.xyx) * 0.1031); q += dot(q, q.yzx + 33.33); return fract((q.x + q.y) * q.z); }
float hash13(vec3 p) { p = fract(p * 0.1031); p += dot(p, p.zyx + 31.32); return fract((p.x + p.y) * p.z); }
// Noise that is different every frame and spreads evenly over neighbouring pixels
// (Jimenez's interleaved gradient noise): the temporal upscaler averages it away into a
// smooth result, where noise that stays put would be seen as grain.
float ign(vec2 px, float frame) { px += 5.588238 * mod(frame, 64.0); return fract(52.9829189 * fract(0.06711056 * px.x + 0.00583715 * px.y)); }
float vnoise(vec2 p) {
    vec2 i = floor(p), f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(hash12(i), hash12(i + vec2(1, 0)), f.x),
               mix(hash12(i + vec2(0, 1)), hash12(i + vec2(1, 1)), f.x), f.y);
}
float fbm(vec2 p) {
    float v = 0.0, a = 0.5;
    for (int i = 0; i < 5; ++i) { v += a * vnoise(p); p = p * 2.03 + vec2(1.7, 9.2); a *= 0.5; }
    return v;
}
// Procedural sky colour in a direction (also used for reflections).
vec3 skyGradient(vec3 dir, vec3 zenith, vec3 horizon, vec3 ground) {
    float t = dir.y;
    if (t > 0.0) return mix(horizon, zenith, pow(clamp(t, 0.0, 1.0), 0.45));
    return mix(horizon, ground, pow(clamp(-t, 0.0, 1.0), 0.5));
}
// Rain hitting still water and puddles: little rings spreading out from where each drop
// lands. Three layers of cells; each cell gets one drop at a random spot and time, and its
// ring stays inside the cell, so it's 3 looks per pixel (cheap enough for phones).
// Returns how much to tip the surface (x, z). `rain` 0..1 is how hard it's raining.
vec2 rainRings(vec2 p, float t, float rain) {
    vec2 g = vec2(0.0);
    for (int k = 0; k < 3; ++k) {
        vec2 q = p * 1.6 + vec2(float(k) * 0.37, float(k) * 0.71);
        vec2 cell = floor(q);
        float h1 = hash12(cell + float(k) * 17.3), h2 = hash12(cell + 41.7 + float(k) * 5.1);
        float h3 = hash12(cell * 1.7 + 93.1 + float(k));
        if (h3 > 0.35 + rain * 0.65) continue;               // light rain: fewer drops
        vec2 centre = cell + 0.3 + 0.4 * vec2(h1, h2);
        float phase = fract(t * (0.9 + 0.5 * h3) + h1 * 7.0);
        float r = phase * 0.3;
        vec2 d = q - centre;
        float dist = length(d);
        float band = 1.0 - smoothstep(0.0, 0.05, abs(dist - r));
        float wave = sin((dist - r) * 60.0) * band * (1.0 - phase) * (1.0 - phase);
        g += (d / max(dist, 1e-3)) * wave;
    }
    return g;
}
)";

// ---------------------------------------------------------------------------
// Lit geometry
// ---------------------------------------------------------------------------

inline const char* litVert = R"(#version 410 core
layout(location=0) in vec3 aPos;
layout(location=1) in vec3 aNormal;
layout(location=2) in vec2 aUV;
layout(location=3) in vec4 aBlend;   // terrain: how much grass, dirt, sand, rock (snow and mud in aUV)
layout(location=4) in vec4 aColor;
layout(location=5) in vec4 aTangent;
// Many copies of one mesh drawn at once (Mesh::drawInstanced): each copy's own settings.
layout(location=8)  in mat4 aIModel;   // (8-11)
layout(location=12) in vec4 aIColor;   // rgb, alpha
layout(location=13) in vec4 aIInfo;    // material, selected, wet, seed (a gib's or a splat's)
layout(location=14) in vec4 aIExtra;   // a splat: look, dry, mark; a gib: skin colour, skin on
uniform bool uInstanced;
flat out vec4 vIColor;
flat out vec4 vIInfo;
flat out vec4 vIExtra;

uniform mat4 uModel;
uniform mat4 uView;
uniform mat4 uProj;
uniform mat3 uNormalMat;

out vec3 vNormal;
out vec3 vWorldPos;
out vec2 vUV;
out vec4 vBlend;
out vec3 vLocalPos;      // in the part's own space (-0.5..0.5): for faces painted on heads
out vec3 vLocalNormal;
out vec3 vObjPos;        // in the part's own space, in world units from its corner: material patterns
out vec4 vColor;
out vec4 vTangent;

void main() {
    mat4 model = uModel;
    mat3 normalMat = uNormalMat;
    vIColor = aIColor;
    vIInfo = aIInfo;
    vIExtra = aIExtra;
    if (uInstanced) {
        model = aIModel;
        // (copies are only ever moved, turned and stretched along their own sides, so
        // this is the same as transpose(inverse(...)), without the work)
        vec3 x = model[0].xyz, y = model[1].xyz, z = model[2].xyz;
        normalMat = mat3(x / max(dot(x, x), 1e-12), y / max(dot(y, y), 1e-12), z / max(dot(z, z), 1e-12));
    }
    vUV = aUV;
    vBlend = aBlend;
    vColor = aColor;
    vTangent = vec4(normalize(mat3(model) * aTangent.xyz), aTangent.w);
    vLocalPos = aPos;
    vLocalNormal = aNormal;
    vObjPos = (aPos + 0.5) * vec3(length(model[0].xyz), length(model[1].xyz), length(model[2].xyz));
    vec4 world = model * vec4(aPos, 1.0);
    vWorldPos  = world.xyz;
    vNormal    = normalize(normalMat * aNormal);
    gl_Position = uProj * uView * world;
}
)";

inline const char* litFrag = R"(#version 410 core
in vec3 vNormal;
in vec3 vWorldPos;
in vec2 vUV;
in vec4 vBlend;
in vec3 vLocalPos;
in vec3 vLocalNormal;
in vec3 vObjPos;
in vec4 vColor;
in vec4 vTangent;

uniform bool      uUseDecal;   // drawing a Decal: its picture colours the surface
uniform bool      uFace;       // a head: its face picture (uDecal) is painted onto the front of it
uniform float     uMouthOpen;  // lip sync: 0 = the face as drawn, 1 = mouth wide open (talking)
uniform float     uBlink;      // 0 eyes open .. 1 shut (the eyes squash flat to a line)
uniform vec2      uFaceLook;   // an animated face: where the eyes look (-1..1 left / right, down / up)
uniform float     uFaceBrows;  // an animated face: the brows lowered (-1) .. raised (1)
uniform bool      uClothing;   // a shirt / pants picture (uDecal) painted over the part's colour
uniform bool      uHasTShirt;  // a torso with a T-shirt: its picture flat on the front
uniform sampler2D uTShirt;
uniform sampler2D uDecal;
// A MaterialVariant on this part: its pictures, tiled on each face of the part from its
// corner (uVTile world units per copy), which of them it has, and its roughness, metalness
// and glow for the ones it doesn't. Occlusion, roughness and metalness come packed in one
// picture (uVOrm: red, green, blue), so one read gets all three (OrmPack.h).
uniform bool      uVariant;
uniform sampler2D uVColor, uVNormal, uVOrm;
uniform vec4      uVHas;      // (1 = has it): colour, normal
uniform vec3      uVOrmHas;   // (1 = the packed picture has it): occlusion, roughness, metalness
uniform float     uVTile;
uniform vec3      uVParams;
// A SurfaceAppearance (in the part) uses the same pictures, but laid on the mesh by its own
// UVs (like a shirt) instead of tiled on each face.
uniform bool      uVMeshUV;

uniform vec3  uColor;
uniform int   uMaterial;      // 0 plastic 1 metal 2 neon 3 wood 4 glass 5 concrete 6 ice (7 water, 8 liquid, 9 terrain)
                              // 10 sand 11 grass 12 brick 13 fabric 14 slate 15 granite 16 marble
                              // 17 cobblestone 18 foil 19 diamond plate 20 smooth plastic (materialShaderId)
uniform float uAlpha;
uniform bool  uSelected;
uniform vec3  uViewPos;
uniform float uTime;
uniform int   uShading;       // Studio's view style: 0 the real look, 1 Solid, 2 Flat colours, 4 Clay, 5 Normals (SceneRenderer::Shading)
uniform float uXrayFade;      // X-ray: how much see-through to add (0 = none)

uniform vec3  uSunDir;        // surface -> sun
uniform vec3  uSunColor;
uniform float uSunIntensity;
uniform vec3  uAmbientSky;
uniform vec3  uAmbientGround;
uniform float uAmbientIntensity;
uniform float uReflections;
uniform vec3  uZenith, uHorizon, uGround;

uniform bool  uFogEnabled;
uniform bool  uFogVolumetric;   // the fog is put on afterwards (volumetric fog), not here
uniform vec3  uFogColor;
uniform float uFogDensity;
uniform float uRenderDist;    // render distance: things fade into the sky towards it (0 = no limit)
// Wetness: splashed and dripped-on patches (position, radius; how wet), and a whole
// part the liquid ran over or a character just out of the water.
uniform int   uWetCount;
uniform vec4  uWetSpots[16];
uniform float uWetAmt[16];
uniform float uWetPart;
uniform float uRainWet;       // rain (Lighting.Weather): how wet everything facing up is, 0..1
uniform float uRaining;       // how hard it is raining right now, 0..1 (rings on water and puddles)
uniform float uSnow;          // snow: how much has settled on tops, 0..1
uniform vec3  uGibSkin;       // a gib (uMaterial 31) cut from a body part: that part's colour on its outer side
uniform bool  uGibSkinOn;
uniform float uGibSeed;       // 0..1: every chunk looks a bit different
uniform int   uSplatLook;     // landed blood (uMaterial 30): 0 pool / splash / stain, 1 smear, 2 footprint
uniform float uSplatSeed;     // 0..1: every splat gets its own wobbly edge
uniform float uSplatDry;      // 0 fresh and wet .. 1 dried dark and dull
uniform int   uSplatMark;     // not blood: 1 a dry mark (footprint in snow, tyre track, bullet hole, bruise), 2 a wet one
uniform float uFogSunGlow;
// Drawing many copies at once (uInstanced): each copy's colour, material... come from
// the vertex shader instead of the uniforms.
uniform bool uInstanced;
flat in vec4 vIColor;
flat in vec4 vIInfo;
flat in vec4 vIExtra;
#define gColor    (uInstanced ? vIColor.rgb : uColor)
#define gAlpha    (uInstanced ? vIColor.a : uAlpha)
#define gMaterial (uInstanced ? int(vIInfo.x + 0.5) : uMaterial)
#define gSelected (uInstanced ? (vIInfo.y > 0.5) : uSelected)
#define gWetPart  (uInstanced ? vIInfo.z : uWetPart)
// Blood stains and gibs drawn many at once: their own settings ride along with each copy.
#define gSplatSeed (uInstanced ? vIInfo.w : uSplatSeed)
#define gGibSeed   (uInstanced ? vIInfo.w : uGibSeed)
#define gSplatLook (uInstanced ? int(vIExtra.x + 0.5) : uSplatLook)
#define gSplatDry  (uInstanced ? vIExtra.y : uSplatDry)
#define gSplatMark (uInstanced ? int(vIExtra.z + 0.5) : uSplatMark)
#define gGibSkin   (uInstanced ? vIExtra.xyz : uGibSkin)
#define gGibSkinOn (uInstanced ? (vIExtra.w > 0.5) : uGibSkinOn)

uniform bool      uShadowsEnabled;
uniform int       uShadowQuality;     // 0 hard, 1 soft, 2 PCSS
uniform float     uShadowSoftness;
uniform float     uShadowStrength;
uniform float     uShadowTexelWorld;  // world size of one shadow-map texel
uniform float     uShadowDepthRange;  // world distance covered by depth 0..1
uniform mat4      uLightSpace;
uniform sampler2D uShadowMap;
// Cascades (ShadowCascades.h): up to 4 shadow maps round the camera's focus, smallest
// (sharpest) first. One is the base map above; the others are tiles of uShadowAtlas.
#define MAX_CASCADES 4
uniform int       uCascadeCount;
uniform mat4      uCascadeSpace[MAX_CASCADES];
uniform vec2      uCascadeInfo[MAX_CASCADES];   // x: world size of one of its texels, y: world distance its depth 0..1 covers
uniform vec4      uCascadeRect[MAX_CASCADES];   // its tile in the atlas: corner xy, size zw (z < 0: the base map)
uniform sampler2D uShadowAtlas;
// The same two pictures read through the graphics card's own shadow filter: each read
// compares 4 texels and blends them, so 16 reads give smooth edges instead of steps.
uniform sampler2DShadow uShadowMapCmp;
uniform sampler2DShadow uShadowAtlasCmp;
// Which frame this is (0..63) and whether frames get mixed (temporal upscaler on): then
// the noise in soft shadows and reflections changes every frame and gets averaged away.
uniform float uFrame;
uniform bool  uTemporalNoise;
// Ambient occlusion (GTAO) from the frame before, laid back onto this one: it only dims
// the sky light, bounce light and reflections, never direct sun or lamps. rg: how open
// the spot is, how far it was from that frame's camera (to tell when it saw something else).
uniform bool      uAoOn;
uniform sampler2D uAo;
uniform mat4      uAoViewProj;
uniform vec3      uAoCamPos;
uniform float     uAoStrength;

#define MAX_LIGHTS 32
uniform int  uLightCount;
uniform vec4 uLightPosRange[MAX_LIGHTS];   // xyz position, w range
uniform vec4 uLightColor[MAX_LIGHTS];      // rgb colour * brightness, w: 0 point 1 spot 2 bounce 3 surface
uniform vec4 uLightDir[MAX_LIGHTS];        // xyz direction, w cos(half angle) (surface: xyz half its width)
// A surface light (w 3) is a glowing side of a part: uLightPosRange its middle, uLightDir.xyz
// and uLightClip.xyz half its width and height (it shines towards cross(width, height)),
// uLightClip.w its shadow slot (-1 = none).
// Lamp shadows: a few lamps with Shadows on get six little depth pictures each (one
// per side, like a cube), packed in one texture: slot s, side f is tile
// ((s%2)*3 + f%3, (s/2)*2 + f/3) of a 6 x 4 grid.
// uLightClip, one per light: xyz = 0 -> w is its shadow slot (-1 = none). Otherwise a
// wall it must not shine through: xyz that wall's way out (towards the light), and
// dot(xyz, p) + w < 0 behind it (lamps without Shadows, and bounce glows).
uniform vec4      uLightClip[MAX_LIGHTS];
float lampSlot(int i) { return dot(uLightClip[i].xyz, uLightClip[i].xyz) < 0.25 ? uLightClip[i].w : -1.0; }
// 1 on the light's side of its wall, 0 behind it (soft over a few hundredths of a stud,
// so the wall's own front face stays lit and its back face doesn't).
float wallCut(int i) {
    vec4 c = uLightClip[i];
    if (dot(c.xyz, c.xyz) < 0.25) return 1.0;
    return smoothstep(-0.12, -0.03, dot(c.xyz, vWorldPos) + c.w);
}
uniform sampler2D uLampShadows;
uniform float     uLampTileTexel;    // 1 / pixels across one tile
// Bounced light traced across the screen last frame (TemporalShaders.h ssgiFrag): rgb the
// light bouncing in from things nearby, a how much of the sky reaches here; and how far
// each of its pixels was from its camera (to tell when it saw something else there).
uniform bool      uBounceOn;
uniform sampler2D uBounce;
uniform sampler2D uBounceDist;
uniform mat4      uBounceView;
uniform mat4      uBounceViewProj;
// Shiny parts mirror the world (screen-space reflections, like Unreal's): last frame's lit
// picture and its depth, the camera it was seen from, and how many steps a ray may take.
uniform bool      uSsrOn;
uniform sampler2D uSsrColor;
uniform sampler2D uSsrDepth;
uniform mat4      uSsrViewProj;
uniform vec2      uSsrNearFar;
uniform int       uSsrSteps;
uniform float     uSsrNoise;     // 1: each pixel starts its ray at a random spot (the upscaler smooths it out)
// Height fog (like Unreal's exponential height fog): thick down low, thinning out higher up.
// uFogFalloff 0 = the same everywhere (the old fog); uFogHeight = where it's as thick as uFogDensity.
uniform float     uFogHeight;
uniform float     uFogFalloff;

out vec4 FragColor;
#pragma gb_common
const float PI = 3.14159265;

// How much fog lies between the camera and a point: the fog's thickness added up along
// the way. With height fog it thins out going up, so a valley fills with mist while the
// hill tops stay clear (and looking up into the sky there's less of it).
float fogAmount(vec3 eye, vec3 p) {
    float dist = length(p - eye);
    float k = uFogDensity * dist;
    if (uFogFalloff > 0.0) {
        float dy = p.y - eye.y;
        float t = uFogFalloff * dy;
        float along = abs(t) > 0.01 ? (1.0 - exp(-t)) / t : 1.0 - t * 0.5;
        k *= exp(min(-uFogFalloff * (eye.y - uFogHeight), 8.0)) * along;
    }
    return 1.0 - exp(-max(k, 0.0));
}

float ssrDistance(float depth01) {   // a depth from the depth picture -> studs from the camera
    float z = depth01 * 2.0 - 1.0;
    float n = uSsrNearFar.x, f = uSsrNearFar.y;
    return 2.0 * n * f / (f + n - z * (f - n));
}

// Walk along the reflected ray through last frame's picture. Where the ray goes just
// behind something in it, that's what this spot mirrors. Returns its colour, and in a
// how sure that is (0 = it left the screen or found nothing: use the sky instead).
vec4 screenReflection(vec3 P, vec3 R, vec3 V) {
    float stepLen = 0.3;
    float jit = uSsrNoise > 0.5 ? ign(gl_FragCoord.xy, uFrame) : 0.5;
    vec3 prevQ = P;
    vec3 q = P + R * (0.05 + stepLen * jit);
    for (int i = 0; i < 64; ++i) {
        if (i >= uSsrSteps) break;
        vec4 c = uSsrViewProj * vec4(q, 1.0);
        if (c.w <= 0.1) break;                       // went behind the camera
        vec2 uv = c.xy / c.w * 0.5 + 0.5;
        if (uv.x < 0.0 || uv.y < 0.0 || uv.x > 1.0 || uv.y > 1.0) break;   // left the screen
        float behind = c.w - ssrDistance(texture(uSsrDepth, uv).r);
        if (behind > 0.0 && behind < max(0.4, stepLen * 2.0)) {
            // Found it somewhere between the last step and this one: halve the gap a few times.
            vec3 a = prevQ, b = q;
            for (int k = 0; k < 5; ++k) {
                vec3 m = (a + b) * 0.5;
                vec4 mc = uSsrViewProj * vec4(m, 1.0);
                if (mc.w - ssrDistance(texture(uSsrDepth, mc.xy / mc.w * 0.5 + 0.5).r) > 0.0) b = m; else a = m;
            }
            vec4 bc = uSsrViewProj * vec4(b, 1.0);
            vec2 huv = bc.xy / bc.w * 0.5 + 0.5;
            // Less sure near the screen's edges, at the end of the walk, and for rays
            // coming back towards the camera (it can't see what's behind itself).
            vec2 edge = smoothstep(0.0, 0.07, huv) * smoothstep(0.0, 0.07, 1.0 - huv);
            float fade = edge.x * edge.y;
            fade *= 1.0 - pow(float(i) / float(uSsrSteps), 2.0);
            fade *= 1.0 - smoothstep(0.35, 0.85, dot(R, V));
            return vec4(max(texture(uSsrColor, huv).rgb, vec3(0.0)), clamp(fade, 0.0, 1.0));
        }
        prevQ = q;
        stepLen *= 1.25;
        q += R * stepLen;
    }
    return vec4(0.0);
}

const vec2 POISSON[16] = vec2[](
    vec2(-0.94201624, -0.39906216), vec2( 0.94558609, -0.76890725),
    vec2(-0.09418410, -0.92938870), vec2( 0.34495938,  0.29387760),
    vec2(-0.91588581,  0.45771432), vec2(-0.81544232, -0.87912464),
    vec2(-0.38277543,  0.27676845), vec2( 0.97484398,  0.75648379),
    vec2( 0.44323325, -0.97511554), vec2( 0.53742981, -0.47373420),
    vec2(-0.26496911, -0.41893023), vec2( 0.79197514,  0.19090188),
    vec2(-0.24188840,  0.99706507), vec2(-0.81409955,  0.91437590),
    vec2( 0.19984126,  0.78641367), vec2( 0.14383161, -0.14100790));

// 1 = lit, 0 = in shadow, from one shadow map. Soft shadows get softer the
// further the shadow is from whatever casts it (contact-hardening, like real
// sunlight). `edge` says how close to the side of the map the point is (0 middle, 1 edge).
// `rect` is the piece of the picture this map lives in (a tile of the atlas; the whole
// picture is 0, 0, 1, 1): lookups never leave it, so tiles don't bleed into each other.
float shadowFrom(sampler2D map, sampler2DShadow cmap, mat4 lightSpace, float texelWorld, float depthRange, vec4 rect, vec3 N, vec3 L, out float edge) {
    // Normal offset: move the lookup point off the surface a little (more on surfaces
    // turned away from the sun), so a surface never shadows itself ("acne"). Small, so
    // a box sitting on the ground still shadows the ground right up to its edge.
    float NoL = clamp(dot(N, L), 0.0, 1.0);
    vec3 wp = vWorldPos + N * texelWorld * (0.5 + 1.5 * (1.0 - NoL));
    vec4 lc = lightSpace * vec4(wp, 1.0);
    vec3 p  = lc.xyz / lc.w * 0.5 + 0.5;
    edge = max(abs(p.x - 0.5), abs(p.y - 0.5)) * 2.0;
    if (p.z > 1.0 || edge > 1.0) { edge = 2.0; return 1.0; }

    // Depth bias in studs, sized from this map's own texels: every cascade covers a
    // different distance, so one fixed number was too little up close (acne) and far too
    // much far away (shadows floating off things). More where the sun grazes the surface.
    float tanT  = sqrt(max(1.0 - NoL * NoL, 0.0)) / max(NoL, 0.08);
    float bias  = texelWorld * (0.25 + 0.5 * min(tanT, 6.0)) / max(depthRange, 1e-3);
    vec2  texel = 1.0 / vec2(textureSize(map, 0));
    vec2  lo = rect.xy + texel * 0.5, hi = rect.xy + rect.zw - texel * 0.5;
    p.xy = rect.xy + p.xy * rect.zw;
    if (uShadowQuality == 0)
        return texture(cmap, vec3(clamp(p.xy, lo, hi), p.z - bias));

    float a = (uTemporalNoise ? ign(gl_FragCoord.xy, uFrame) : hash12(gl_FragCoord.xy)) * 6.2831853;
    mat2 rot = mat2(cos(a), sin(a), -sin(a), cos(a));

    float radius = 1.0 + 1.5 * uShadowSoftness;          // in texels
    if (uShadowQuality == 2) {
        float search = 3.0 + 8.0 * uShadowSoftness;
        float sum = 0.0; int n = 0;
        for (int i = 0; i < 16; ++i) {
            float d = texture(map, clamp(p.xy + rot * POISSON[i] * search * texel, lo, hi)).r;
            if (d < p.z - bias) { sum += d; ++n; }
        }
        if (n == 0) return 1.0;
        float dist = (p.z - sum / float(n)) * depthRange;              // world units
        float penumbra = dist * 0.05 * uShadowSoftness / texelWorld;
        radius = clamp(penumbra, 1.0, 24.0);
    }

    // (Each read is filtered by the graphics card: 4 texels compared and blended.)
    float lit = 0.0;
    for (int i = 0; i < 16; ++i)
        lit += texture(cmap, vec3(clamp(p.xy + rot * POISSON[i] * radius * texel, lo, hi), p.z - bias));
    return lit / 16.0;
}

// How much of lamp i reaches this spot (0 = blocked, 1 = lit). Works out which side
// of the lamp the spot is on, and reads that side's depth picture (soft 3x3 edges).
float lampVisibilityIn(float slot, int i, vec3 N) {
    if (slot < 0.0) return 1.0;
    vec3  lp  = uLightPosRange[i].xyz;
    float far = max(uLightPosRange[i].w, 0.2);
    float near = 0.1;
    // How big one of the tile's pixels is out here (each side sees 90 degrees, so a tile
    // spans twice the distance): the lookup is moved off the surface by about that much,
    // more where the lamp grazes it, and the depth check only needs a small, even margin.
    // (It used to be 1.5% of the distance, which let light leak under walls far from the lamp.)
    vec3 v0 = vWorldPos - lp;
    float texW = 2.0 * length(v0) * uLampTileTexel;
    float NoLp = clamp(dot(N, -normalize(v0)), 0.0, 1.0);
    vec3 v = v0 + N * (0.02 + texW * (1.0 + 1.5 * (1.0 - NoLp)));
    vec3 a = abs(v);
    int f;
    vec3 F;
    if (a.x >= a.y && a.x >= a.z)  { f = v.x > 0.0 ? 0 : 1; F = vec3(sign(v.x), 0.0, 0.0); }
    else if (a.y >= a.z)           { f = v.y > 0.0 ? 2 : 3; F = vec3(0.0, sign(v.y), 0.0); }
    else                           { f = v.z > 0.0 ? 4 : 5; F = vec3(0.0, 0.0, sign(v.z)); }
    vec3 U = (f == 2 || f == 3) ? vec3(0.0, 0.0, 1.0) : vec3(0.0, 1.0, 0.0);
    vec3 R = cross(U, -F);
    float dd = dot(v, F);
    if (dd < near || dd > far) return 1.0;
    vec2 uv = vec2(dot(v, R), dot(v, U)) / dd * 0.5 + 0.5;
    int s = int(slot + 0.5);
    vec2 tile = vec2(float((s % 2) * 3 + f % 3), float((s / 2) * 2 + f / 3));
    float lit = 0.0;
    for (int y = -1; y <= 1; ++y)
        for (int x = -1; x <= 1; ++x) {
            vec2 t = clamp(uv + vec2(float(x), float(y)) * uLampTileTexel * 1.5,
                           vec2(uLampTileTexel), vec2(1.0 - uLampTileTexel));
            float d = texture(uLampShadows, (tile + t) / vec2(6.0, 4.0)).r;
            // Back to studs from the lamp, and compare there (even bias near and far).
            float ndc = d * 2.0 - 1.0;
            float stored = 2.0 * far * near / ((far + near) - ndc * (far - near));
            lit += (dd - 0.02 - texW * 0.6 > stored) ? 0.0 : 1.0;
        }
    return lit / 9.0;
}
float lampVisibility(int i, vec3 N) { return lampVisibilityIn(lampSlot(i), i, N); }

// How close a spot is to the side of cascade i (0 middle, 1 its edge, 2 outside it).
float cascadeEdge(int i) {
    vec4 lc = uCascadeSpace[i] * vec4(vWorldPos, 1.0);
    vec3 p  = lc.xyz / lc.w * 0.5 + 0.5;
    float edge = max(abs(p.x - 0.5), abs(p.y - 0.5)) * 2.0;
    return (p.z > 1.0 || p.z < 0.0 || edge > 1.0) ? 2.0 : edge;
}
float cascadeShadow(int i, vec3 N, vec3 L, out float edge) {
    vec4 r = uCascadeRect[i];
    if (r.z < 0.0) return shadowFrom(uShadowMap, uShadowMapCmp, uCascadeSpace[i], uCascadeInfo[i].x, uCascadeInfo[i].y, vec4(0.0, 0.0, 1.0, 1.0), N, L, edge);
    return shadowFrom(uShadowAtlas, uShadowAtlasCmp, uCascadeSpace[i], uCascadeInfo[i].x, uCascadeInfo[i].y, r, N, L, edge);
}

// The sun's shadow: from the sharpest cascade this spot is inside, blending into the
// next one out near its edge (so you never see a line where they meet), and fading out
// altogether at the edge of the widest.
float sunVisibility(vec3 N, vec3 L) {
    int pick = -1;
    for (int i = 0; i < uCascadeCount; ++i) {
        if (cascadeEdge(i) < 0.93) { pick = i; break; }
    }
    if (pick < 0) pick = uCascadeCount - 1;
    float edge;
    float lit = cascadeShadow(pick, N, L, edge);
    if (pick == uCascadeCount - 1)
        return mix(lit, 1.0, smoothstep(0.85, 1.0, min(edge, 1.0)));
    float blend = smoothstep(0.75, 0.93, edge);
    if (blend <= 0.0) return lit;
    float edgeNext;
    float next = cascadeShadow(pick + 1, N, L, edgeNext);
    if (pick + 1 == uCascadeCount - 1) next = mix(next, 1.0, smoothstep(0.85, 1.0, min(edgeNext, 1.0)));
    return mix(lit, next, blend);
}

// Cook-Torrance GGX specular + Lambert diffuse.
vec3 shade(vec3 N, vec3 V, vec3 L, vec3 albedo, float rough, float metal, vec3 radiance) {
    vec3  H   = normalize(L + V);
    float NoL = max(dot(N, L), 0.0);
    if (NoL <= 0.0) return vec3(0.0);
    float NoV = max(dot(N, V), 1e-3);
    float NoH = max(dot(N, H), 0.0);
    float VoH = max(dot(V, H), 0.0);

    float a  = max(rough * rough, 0.002);
    float a2 = a * a;
    float dd = NoH * NoH * (a2 - 1.0) + 1.0;
    float D  = a2 / (PI * dd * dd);
    float k  = (rough + 1.0) * (rough + 1.0) / 8.0;
    float G  = (NoV / (NoV * (1.0 - k) + k)) * (NoL / (NoL * (1.0 - k) + k));
    vec3  f0 = mix(vec3(0.04), albedo, metal);
    vec3  F  = f0 + (1.0 - f0) * pow(1.0 - VoH, 5.0);

    vec3 spec = D * G * F / (4.0 * NoV * NoL + 1e-4);
    vec3 kd   = (1.0 - F) * (1.0 - metal);
    return (kd * albedo / PI + spec) * radiance * NoL;
}

vec2 hash22(vec2 p) {
    vec3 q = fract(vec3(p.xyx) * vec3(0.1031, 0.1030, 0.0973));   // (sine-free, see hash12)
    q += dot(q, q.yzx + 33.33);
    return fract((q.xx + q.yz) * q.zy);
}
// Cells (stones, crystals, crinkles): x = distance to the nearest cell's centre,
// y = how far from the edge between cells, z = a random number per cell; id = the cell.
vec3 voronoi(vec2 p, out vec2 id) {
    vec2 i = floor(p), f = fract(p);
    float d1 = 8.0, d2 = 8.0;
    id = i;
    for (int y = -1; y <= 1; ++y)
        for (int x = -1; x <= 1; ++x) {
            vec2 g = vec2(float(x), float(y));
            vec2 r = g + hash22(i + g) * 0.85 + 0.075 - f;
            float d = dot(r, r);
            if (d < d1) { d2 = d1; d1 = d; id = i + g; }
            else if (d < d2) d2 = d;
        }
    d1 = sqrt(d1); d2 = sqrt(d2);
    return vec3(d1, (d2 - d1) * 0.5, hash12(id));
}
// Bumps from a height (in world units) painted on the surface: tilts the normal
// along how fast the height changes on screen (no extra textures or tangents needed).
vec3 bump(vec3 N, float h) {
    vec3 dpdx = dFdx(vWorldPos), dpdy = dFdy(vWorldPos);
    float dhx = dFdx(h), dhy = dFdy(h);
    vec3 r1 = cross(dpdy, N), r2 = cross(N, dpdx);
    float det = dot(dpdx, r1);
    if (abs(det) < 1e-12) return N;
    vec3 grad = sign(det) * (dhx * r1 + dhy * r2);
    return normalize(abs(det) * N - grad);
}
// A picture tiled on the surface (it doesn't wrap by itself), with the right blur far away.
vec4 tiled(sampler2D tex, vec2 uv) { return textureGrad(tex, fract(uv), dFdx(uv), dFdy(uv)); }
// A normal map's bumps (tangent space, the picture's x and y along uv) on the surface N.
vec3 mapNormal(vec3 N, vec2 uv, vec3 tn) {
    vec3 dp1 = dFdx(vWorldPos), dp2 = dFdy(vWorldPos);
    vec2 duv1 = dFdx(uv), duv2 = dFdy(uv);
    vec3 dp2perp = cross(dp2, N), dp1perp = cross(N, dp1);
    vec3 T = dp2perp * duv1.x + dp1perp * duv2.x;
    vec3 B = dp2perp * duv1.y + dp1perp * duv2.y;
    float m = max(dot(T, T), dot(B, B));
    if (m < 1e-20) return N;
    float k = inversesqrt(m);
    return normalize(mat3(T * k, B * k, N) * tn);
}
// How much of a pattern to show: all of it while it repeats every 5 or so pixels,
// none once it's down to about 2 (no shimmer). px: fwidth length (~2 pixels).
float fadeAt(float px, float period) { return clamp((period / px - 1.0) / 1.5, 0.0, 1.0); }
// A soft-edged line: 1 within `w` of an edge, anti-aliased over a pixel.
float lineAA(float d, float w, float px) { return 1.0 - smoothstep(w - px * 0.35, w + px * 0.35, d); }

void main() {
    vec3 N = normalize(vNormal);
    vec3 V = normalize(uViewPos - vWorldPos);
    vec3 albedo = lin(gColor) * lin(vColor.rgb);
    float decalAlpha = vColor.a;
    if (uUseDecal) {
        vec4 px = texture(uDecal, vUV);
        if (px.a < 0.01) discard;
        albedo *= lin(px.rgb);
        decalAlpha *= px.a;
    }
    if (uClothing) {   // see-through bits of the clothing show the body colour
        vec4 px = texture(uDecal, vUV);
        albedo = mix(albedo, lin(px.rgb), px.a);
    }
    if (uHasTShirt && vLocalNormal.z > 0.0) {
        // A T-shirt: the picture flat on the front of the torso (over the shirt), seen
        // straight on, fading out where the torso curves round to the sides.
        vec2 tuv = vec2(vLocalPos.x + 0.5, vLocalPos.y + 0.5);
        vec4 px = texture(uTShirt, tuv);
        float front = smoothstep(0.35, 0.6, normalize(vLocalNormal).z);
        albedo = mix(albedo, lin(px.rgb), px.a * front);
    }
    if (uFace && vLocalNormal.z > 0.0) {
        // Like Roblox: the face picture is flat, seen straight on from the front, and
        // painted onto the head's own (round) surface, so it hugs the head exactly.
        // The picture covers the whole front of the head; only the front gets it.
        vec2 fuv = vLocalPos.xy + 0.5;
        // Blinking: the eye band (a strip across the upper face) squashes toward its
        // middle line, so the eyes close to a line and the skin shows above and below.
        const float eyeMid = 0.62, eyeHalf = 0.13;
        bool shut = false;
        // An animated face (Anim::showFace): the brows (the strip above the eyes) slide up or
        // down, and the eyes slide the way they look. (Sliding a strip of the face picture.)
        if (abs(uFaceBrows) > 0.01 && fuv.y > eyeMid + eyeHalf && fuv.y < eyeMid + eyeHalf + 0.16)
            fuv.y -= uFaceBrows * 0.045 * (1.0 - smoothstep(0.08, 0.16, fuv.y - eyeMid - eyeHalf));
        if (dot(uFaceLook, uFaceLook) > 1e-4 && abs(fuv.y - eyeMid) < eyeHalf)
            fuv -= vec2(-uFaceLook.x * 0.05, uFaceLook.y * 0.03);
        if (uBlink > 0.01 && abs(fuv.y - eyeMid) < eyeHalf) {
            float s = max(1.0 - uBlink, 0.06);
            fuv.y = eyeMid + (fuv.y - eyeMid) / s;
            shut = abs(fuv.y - eyeMid) > eyeHalf;
        }
        vec4 px = shut ? vec4(0.0) : texture(uDecal, fuv);
        albedo = mix(albedo, lin(px.rgb), px.a * smoothstep(0.0, 0.3, normalize(vLocalNormal).z));
        if (uMouthOpen > 0.01) {
            // Talking: an open mouth (dark inside, a hint of tongue) over the face's own.
            vec2 m = (vLocalPos.xy - vec2(0.0, -0.2)) / vec2(0.15, 0.015 + 0.075 * uMouthOpen);
            float d = length(m);
            float inside = 1.0 - smoothstep(0.85, 1.0, d);
            vec3 mouthCol = mix(vec3(0.08, 0.01, 0.015), vec3(0.45, 0.08, 0.1), smoothstep(0.2, 0.9, -m.y) * 0.6);
            albedo = mix(albedo, mouthCol, inside * smoothstep(0.1, 0.35, normalize(vLocalNormal).z));
        }
    }

    // --- Material look ---
    // Fine surface detail fades out when it gets smaller than a pixel (no shimmering).
    float detail = clamp(1.5 - length(fwidth(vWorldPos)) * 24.0, 0.0, 1.0);
    float rough = 0.5, metal = 0.0;
    float matAo = 1.0;        // a material's own occlusion: how much sky and bounce light gets in (1 = all)
    float splatWet = 0.0;     // landed blood: how wet and shiny it still is
    if (uVariant) {
        // A MaterialVariant: its own pictures instead of the built-in look.
        vec3 an = abs(vLocalNormal);
        bool top = an.y >= max(an.x, an.z);
        vec2 uv = (top ? vObjPos.xz : (an.x > an.z ? vObjPos.zy : vObjPos.xy)) / max(uVTile, 0.01);
        uv.y = -uv.y;   // (pictures are upright on the sides)
        if (uVMeshUV) uv = vUV;
        if (uVHas.x > 0.5) albedo *= lin(tiled(uVColor, uv).rgb);
        rough = uVParams.x;
        metal = uVParams.y;
        if (uVOrmHas.x + uVOrmHas.y + uVOrmHas.z > 0.5) {
            vec3 orm = tiled(uVOrm, uv).rgb;
            if (uVOrmHas.x > 0.5) matAo = orm.r;
            if (uVOrmHas.y > 0.5) rough = orm.g;
            if (uVOrmHas.z > 0.5) metal = orm.b;
        }
        if (uVHas.y > 0.5) {
            // (Only the sideways directions are read: a packed normal map keeps just those,
            // TexturePack.h. The third comes from them being one unit long.)
            vec2 nxy = tiled(uVNormal, uv).xy * 2.0 - 1.0;
            N = mapNormal(N, uv, vec3(nxy, sqrt(max(0.0, 1.0 - dot(nxy, nxy)))));
        }
    }
    else if (gMaterial == 1) { rough = 0.3; metal = 1.0;
        albedo *= mix(1.0, 0.92 + 0.08 * vnoise(vec2(dot(vWorldPos.xz, vec2(1.0)) * 60.0, vWorldPos.y * 2.0)), detail * 0.5); }
    else if (gMaterial == 3) {                                    // wood grain
        float rings = sin((vWorldPos.x * 0.7 + vWorldPos.z * 0.3 + fbm(vWorldPos.xy * 1.5) * 1.2) * 14.0);
        albedo *= 0.78 + 0.22 * (0.5 + 0.5 * rings);
        rough = 0.75;
    }
    else if (gMaterial == 9) {                                    // terrain: a mix of grounds (Terrain.h)
        vec2 p = vWorldPos.xz;
        float px = length(fwidth(vWorldPos));                    // one pixel, in studs
        float macro = fbm(p * 0.011 + 3.7);                       // big patches, so the ground never looks tiled
        float n1 = fbm(p * 0.35), n2 = vnoise(p * 4.0);
        float strata = 0.5 + 0.5 * sin(vWorldPos.y * 1.7 + n1 * 4.0);
        // How much of each: grass, dirt, sand, rock, snow, mud.
        float w[6] = float[6](vBlend.x, vBlend.y, vBlend.z, vBlend.w, vUV.x, vUV.y);
        // Cliffs are bare rock whatever was painted there: grass, sand and snow don't hold
        // on steep ground (a little dirt clings on the way up).
        float steep = 1.0 - smoothstep(0.52, 0.78, N.y + (n1 - 0.5) * 0.12);
        for (int i = 0; i < 6; ++i) w[i] *= 1.0 - steep * 0.92;
        w[3] += steep * 0.8;
        w[1] += steep * 0.12;
        // Close-up detail for each ground: pebbles, grass blades, sand ripples, cracks.
        vec2 cid;
        vec3 peb = voronoi(p * 2.4, cid);                         // little stones (dirt, mud)
        // (On cliffs the pattern stands up the face instead of being stretched down it.)
        vec2 rp = N.y < 0.7 ? vec2(dot(vWorldPos.xz, normalize(vec2(-N.z, N.x) + 1e-4)), vWorldPos.y) : p;
        vec3 crk = voronoi(rp * vec2(0.45, 0.9), cid);           // rock: cracked slabs
        float fBlade = fadeAt(px, 0.06), fPeb = fadeAt(px, 0.25), fRip = fadeAt(px, 0.9), fCrk = fadeAt(px, 0.6);
        float blades = vnoise(p * 30.0) * 0.6 + vnoise(p * 61.0) * 0.4;
        float clumps = vnoise(p * 2.7);
        float pebble = (1.0 - smoothstep(0.1, 0.3, peb.x)) * step(0.6, peb.z) * (0.4 + 0.6 * vnoise(p * 0.7));
        float ripple = sin(dot(p, vec2(1.9, 0.7)) + fbm(p * 0.25) * 6.0);
        float crack = lineAA(crk.y, 0.035, px * 0.6);
        vec3 col[6];
        col[0] = mix(mix(vec3(0.24, 0.42, 0.13), vec3(0.38, 0.56, 0.20), n1), vec3(0.52, 0.55, 0.26), smoothstep(0.55, 0.8, macro) * 0.7);   // grass (drier patches)
        col[0] *= mix(1.0, 0.62 + 0.62 * blades, fBlade * 0.8) * (0.85 + 0.25 * clumps);
        col[1] = mix(vec3(0.38, 0.27, 0.17), vec3(0.50, 0.38, 0.25), n1);                     // dirt with pebbles
        col[1] = mix(col[1], mix(col[1], vec3(0.50, 0.47, 0.43), 0.6) * (0.75 + 0.4 * peb.z), pebble * fPeb * 0.7);
        col[2] = mix(vec3(0.80, 0.71, 0.49), vec3(0.91, 0.84, 0.63), n1) * (0.94 + 0.06 * ripple * fRip);   // sand ripples
        col[3] = mix(vec3(0.36, 0.35, 0.33), vec3(0.52, 0.50, 0.46), mix(n1, strata, 0.35 * fRip) * 0.6 + n2 * 0.4);  // rock: layers (close up), cracks
        col[3] *= mix(1.0, 0.55, crack * fCrk) * (0.85 + 0.3 * crk.z * fCrk);
        col[4] = mix(vec3(0.84, 0.88, 0.94), vec3(0.98, 0.98, 1.0), n1);                       // snow
        col[5] = mix(vec3(0.20, 0.15, 0.09), vec3(0.30, 0.22, 0.14), n1);                      // mud
        col[5] = mix(col[5], vec3(0.36, 0.33, 0.30), pebble * fPeb * 0.4);
        float rr[6] = float[6](0.92, 0.95, 0.9, 0.82, 0.55, 0.3);
        // Each ground's own bumps. Where two meet, the taller one shows through (rock
        // pokes out of grass, pebbles out of sand) instead of a blurry fade.
        float hh[6];
        hh[0] = 0.45 + 0.25 * blades * fBlade + 0.2 * clumps;
        hh[1] = 0.35 + 0.45 * pebble + 0.1 * n2;
        hh[2] = 0.30 + 0.12 * ripple * fRip;
        hh[3] = 0.55 + 0.35 * (1.0 - crack) * crk.z;
        hh[4] = 0.60 + 0.15 * n1;
        hh[5] = 0.20 + 0.2 * pebble;
        float best = 0.0;
        for (int i = 0; i < 6; ++i) best = max(best, w[i] + hh[i] * 0.4);
        vec3 c = vec3(0.0);
        float r = 0.0, total = 0.0, hgt = 0.0;
        for (int i = 0; i < 6; ++i) {
            float k = max(w[i] + hh[i] * 0.4 - best + 0.45, 0.0) * w[i];
            c += lin(col[i]) * k;
            r += rr[i] * k;
            hgt += hh[i] * k;
            total += k;
        }
        albedo = total > 1e-4 ? c / total : lin(col[0]);
        rough = total > 1e-4 ? r / total : 0.9;
        hgt = total > 1e-4 ? hgt / total : 0.5;
        albedo *= mix(1.0, 0.85 + 0.3 * n2, detail) * (0.9 + 0.2 * macro);
        N = bump(N, hgt * 0.035 * detail);
    }
    else if (gMaterial == 4) { rough = 0.04; }                    // glass
    else if (gMaterial == 5) {                                    // concrete speckle
        albedo *= mix(0.92, 0.85 + 0.25 * hash13(floor(vWorldPos * 24.0)) * vnoise(vWorldPos.xz * 3.0), detail);
        rough = 0.95;
    }
    else if (gMaterial == 6) { rough = 0.08; albedo = mix(albedo, vec3(0.8, 0.9, 1.0), 0.2); }
    else if (gMaterial >= 10 && gMaterial <= 20) {
        // The newer materials are drawn on each face of the part in its own space
        // (so bricks line up with its edges and patterns move with it), from its corner.
        vec3 an = abs(vLocalNormal);
        bool top = an.y >= max(an.x, an.z);
        vec2 uv = top ? vObjPos.xz : (an.x > an.z ? vObjPos.zy : vObjPos.xy);
        float px = length(fwidth(vWorldPos));                    // one pixel, in world units
        float h = 0.0;
        vec2 cid;
        if (gMaterial == 10) {                                    // sand: fine grains, wind ripples
            float f = fadeAt(px, 0.03);
            float grain = hash12(floor(uv * 35.0));
            float ripple = sin(uv.x * 3.5 + uv.y * 1.2 + fbm(uv * 0.5) * 5.0);
            albedo *= mix(1.0, 0.85 + 0.25 * grain, f) * (0.82 + 0.3 * fbm(uv * 2.5)) * (0.95 + 0.05 * ripple);
            h = ripple * 0.02 * fadeAt(px, 1.5) + grain * 0.003 * f;
            rough = 0.95;
        } else if (gMaterial == 11) {                             // grass: blades (upright on the sides), patches
            float f = fadeAt(px, 0.07);
            float blades = top ? vnoise(uv * 28.0) : vnoise(vec2(uv.x * 26.0, uv.y * 3.0 + vnoise(uv * 7.0) * 2.0));
            float clumps = vnoise(uv * 5.0);
            float patches = fbm(uv * 0.45);
            albedo *= mix(1.0, 0.55 + 0.7 * blades, f) * (0.75 + 0.35 * clumps) * (0.8 + 0.4 * patches);
            albedo *= mix(vec3(1.0), vec3(1.1, 1.05, 0.75), smoothstep(0.55, 0.8, patches) * 0.6);   // sun-dried bits
            h = blades * 0.015 * f;
            rough = 0.92;
        } else if (gMaterial == 12) {                             // brick: rows of bricks, every other row shifted
            vec2 b = uv / vec2(1.0, 0.4);
            float row = floor(b.y);
            b.x += mod(row, 2.0) * 0.5;
            vec2 f2 = fract(b);
            vec2 e = min(f2, 1.0 - f2) * vec2(1.0, 0.4);
            float mortar = lineAA(min(e.x, e.y), 0.04, px);
            float tint = hash12(vec2(floor(b.x), row));
            vec3 brick = albedo * (0.75 + 0.4 * tint) * (0.88 + 0.24 * vnoise(uv * 14.0));
            vec3 mortarCol = mix(lin(vec3(0.66, 0.64, 0.6)), albedo, 0.25);
            float f = fadeAt(px, 0.2);
            albedo = mix(albedo * 0.95, mix(brick, mortarCol, mortar), f);
            h = (1.0 - mortar) * 0.02 * f + vnoise(uv * 20.0) * 0.003 * f;
            rough = 0.9;
        } else if (gMaterial == 13) {                             // fabric: woven threads, a bit fuzzy
            vec2 t = uv * 16.0;
            float over = mod(floor(t.x) + floor(t.y), 2.0);
            float thread = over > 0.5 ? sin(3.14159 * fract(t.y)) : sin(3.14159 * fract(t.x));
            float f = fadeAt(px, 0.025);                          // (only close up: a weave moirés)
            float fuzz = vnoise(uv * 6.0) * 0.5 + vnoise(uv * 15.0) * 0.5 * fadeAt(px, 0.07);   // soft and felty
            albedo *= mix(0.92, 0.76 + 0.28 * thread, f) * (0.8 + 0.3 * fuzz) * (0.92 + 0.12 * fbm(uv * 1.5));
            h = thread * 0.01 * f;
            rough = 1.0;
        } else if (gMaterial == 14) {                             // slate: flat, layered slabs
            float n = fbm(uv * vec2(0.6, 1.8) + vec2(3.1, 0.0));
            float slabs = floor(n * 6.0) / 6.0;
            float f = fadeAt(px, 0.1);
            albedo *= (0.7 + 0.5 * slabs) * mix(1.0, 0.9 + 0.2 * vnoise(uv * 18.0), f);
            h = slabs * 0.04 + vnoise(uv * 6.0) * 0.006 * f;
            rough = 0.75;
        } else if (gMaterial == 15) {                             // granite: dark and light crystals, polished
            vec3 v = voronoi(uv * 9.0, cid);
            float f = fadeAt(px, 0.11);
            vec3 g = albedo * (0.8 + 0.35 * fbm(uv * 1.5));
            if (v.z < 0.22) g = albedo * 0.25;
            else if (v.z > 0.86) g = mix(albedo, vec3(0.95), 0.6);
            else if (v.z > 0.7) g = albedo * vec3(1.15, 0.95, 0.9);
            albedo = mix(albedo * (0.8 + 0.3 * fbm(uv * 1.5)), g, f);
            rough = 0.4;
        } else if (gMaterial == 16) {                             // marble: polished, with soft winding veins
            float w = fbm(uv * 0.8);
            float vein  = 1.0 - smoothstep(0.0, 0.1, abs(sin((uv.x + uv.y * 0.6) * 1.6 + w * 7.0)));
            float vein2 = 1.0 - smoothstep(0.0, 0.05, abs(sin((uv.x * 0.4 - uv.y) * 3.5 + fbm(uv * 1.7 + 3.0) * 6.0)));
            albedo *= 0.94 + 0.12 * w;
            albedo = mix(albedo, albedo * 0.35, max(vein * 0.75, vein2 * 0.45) * fadeAt(px, 0.3));
            rough = 0.12;
        } else if (gMaterial == 17) {                             // cobblestone: rounded stones, dark gaps
            vec3 v = voronoi(uv * 1.7, cid);
            float gap = lineAA(v.y / 1.7, 0.035, px);
            float f = fadeAt(px, 0.3);
            vec3 stone = albedo * (0.65 + 0.5 * v.z) * (0.85 + 0.3 * vnoise(uv * 10.0));
            albedo = mix(albedo * 0.85, mix(stone, albedo * 0.25, gap), f);
            h = (smoothstep(0.0, 0.2, v.y) * 0.05 + vnoise(uv * 8.0) * 0.005) * f;
            rough = 0.85;
        } else if (gMaterial == 18) {                             // foil: thin crinkled metal, every facet tilted
            vec3 v = voronoi(uv * 5.0, cid);
            float f = fadeAt(px, 0.2);
            vec3 tilt = vec3(hash12(cid + 3.7), hash12(cid + 9.1), hash12(cid + 5.3)) - 0.5;
            N = normalize(N + tilt * 0.5 * f);
            albedo *= mix(1.0, 0.85 + 0.25 * v.z, f);
            h = v.y * 0.01 * f;
            metal = 1.0; rough = 0.25;
        } else if (gMaterial == 19) {                             // diamond plate: raised stripes, every other one turned
            vec2 p = uv * 1.6;
            vec2 cell = floor(p), q = fract(p) - 0.5;
            q = mod(cell.x + cell.y, 2.0) > 0.5 ? vec2(q.x + q.y, q.x - q.y) : vec2(q.x - q.y, q.x + q.y);
            float d = abs(q.x) / 0.62 + abs(q.y) / 0.16;
            float stud = 1.0 - smoothstep(0.8, 1.0, d);
            float f = fadeAt(px, 0.1);
            h = stud * 0.03 * f;
            albedo *= mix(0.85, 0.72 + 0.35 * stud, f) * (0.95 + 0.05 * vnoise(vec2(uv.x * 40.0, uv.y * 2.0)));
            metal = 1.0; rough = mix(0.4, 0.28, stud * f);
        } else {                                                  // smooth plastic: no grain, glossier
            rough = 0.22;
        }
        N = bump(N, h);
    }
    else if (gMaterial == 8) {                                    // wet liquid (blood, oil): glossy, a bit darker in the middle
        rough = 0.15;
        albedo *= 0.7;
    }
    else if (gMaterial == 31) {                                   // a gib: lumpy wet meat (skin on one side if cut from a body part)
        vec3 lp = vLocalPos + gGibSeed * 7.0;
        float lumps = fbm(lp.xz * 4.0 + lp.y * 3.0);
        vec2 cid;
        vec3 cell = voronoi(vLocalPos.xy * 5.0 + vLocalPos.zx * 3.0 + gGibSeed * 11.0, cid);
        albedo *= 0.6 + 0.6 * lumps;
        albedo = mix(albedo, lin(vec3(0.85, 0.7, 0.62)), smoothstep(0.72, 0.9, vnoise(lp.xy * 7.0 + lp.z * 4.0)) * 0.55);   // fat and sinew
        albedo *= 1.0 - (1.0 - smoothstep(0.0, 0.06, cell.y)) * 0.5;   // dark torn gaps
        rough = 0.22;
        N = bump(N, lumps * 0.03 * detail);
        if (gGibSkinOn && vLocalNormal.y > 0.5) {
            // The outside of the body part, with a ragged, bloody edge where it tore.
            float edge = max(abs(vLocalPos.x), abs(vLocalPos.z)) * 2.0;
            float torn = smoothstep(0.62, 0.8, edge + 0.25 * (vnoise(vLocalPos.xz * 10.0 + gGibSeed * 5.0) - 0.5));
            albedo = mix(lin(gGibSkin) * (0.9 + 0.1 * lumps), albedo, torn);
            rough = mix(0.55, 0.22, torn);
        }
    }
    else if (gMaterial == 30) {                                   // blood that has landed: pools, smears, footprints, stains
        if (vLocalNormal.y < 0.5) discard;                        // just a film on top of the surface
        vec2 q = vLocalPos.xz * 2.0;                              // -1..1 across
        float sd = gSplatSeed * 37.0;
        float inside;                                             // 0 at the edge of the shape, up to 1 in the middle
        if (gSplatLook == 2) {                                    // footprint: sole and heel (toe along +z), patchy tread
            float sole = length((q - vec2(0.0, 0.28)) / vec2(0.92, 0.66));
            float heel = length((q - vec2(0.0, -0.55)) / vec2(0.72, 0.42));
            float d = min(sole, heel);
            float tread = vnoise(q * vec2(9.0, 5.0) + sd) * 0.55 + vnoise(q * 22.0 + sd) * 0.45;
            if (d > 1.0 || tread < 0.3 + 0.25 * (1.0 - gAlpha)) discard;   // fainter prints are patchier
            inside = 1.0 - d;
        } else if (gSplatLook == 1) {                             // smear: streaks along the way it was dragged (z)
            float streak = vnoise(vec2(q.x * 7.0 + sd, q.y * 0.6)) * 0.7 + vnoise(vec2(q.x * 19.0 - sd, q.y * 1.3)) * 0.3;
            float ends  = abs(q.y) + (vnoise(vec2(q.x * 4.0, sd)) - 0.5) * 0.5;
            float sides = abs(q.x) + (vnoise(vec2(q.y * 3.0, sd + 5.0)) - 0.5) * 0.3;
            if (ends > 1.0 || sides > 0.95 || streak < 0.28 + 0.35 * smoothstep(0.3, 1.0, ends)) discard;
            inside = clamp(min(1.0 - ends, 0.95 - sides) * 2.0, 0.0, 1.0);
        } else if (gSplatLook == 3) {                          // high-energy impact with irregular spines
            float r = length(q);
            float a = atan(q.y, q.x);
            float spokes = pow(max(0.0, 0.5 + 0.5 * sin(a * 11.0 + sd + vnoise(q * 7.0 + sd) * 2.2)), 5.0);
            float edge = 0.64 + 0.17 * (vnoise(vec2(a * 2.0, sd)) - 0.5)
                       + spokes * (0.12 + 0.12 * vnoise(vec2(a * 5.0 + sd, sd + 4.0)));
            if (r > edge) discard;
            inside = (edge - r) / max(edge, 1e-4);
        } else {                                                  // pool / splash / stain: a blob with lumpy, rounded edges
            float r = length(q);
            vec2 ring = q / max(r, 1e-4);
            float edge = 0.8 + 0.26 * (vnoise(ring * 1.6 + sd) - 0.5) + 0.14 * (vnoise(ring * 4.5 + sd + 3.0) - 0.5);
            if (r > edge) discard;
            inside = (edge - r) / edge;
        }
        float rim = 1.0 - smoothstep(0.0, 0.2, inside);           // the edge, where it's thickest and clots first
        if (gSplatMark > 0) {                                     // a mark: soft-edged, no drying or cracking
            albedo *= 0.88 + 0.12 * vnoise(vLocalPos.xz * 24.0 + sd);
            rough = gSplatMark == 2 ? 0.12 : 0.95;
            splatWet = gSplatMark == 2 ? 0.6 : 0.0;
        } else {
        float dry = clamp(gSplatDry * 1.5 - inside * 0.6, 0.0, 1.0);   // dries from the edge in
        albedo *= mix(1.0, 0.7, rim) * (0.85 + 0.15 * vnoise(vLocalPos.xz * 30.0 + sd));
        albedo = mix(albedo, albedo * vec3(0.32, 0.2, 0.17), dry);      // dried: dark brown
        // Dried blood cracks into little flakes.
        vec2 cid;
        vec3 cell = voronoi(vObjPos.xz * 9.0 + sd, cid);
        albedo *= 1.0 - (1.0 - smoothstep(0.0, 0.05, cell.y)) * 0.55 * smoothstep(0.65, 1.0, dry);
        rough = mix(0.04, 0.8, dry);
        splatWet = 1.0 - dry;
        // A domed surface (surface tension) catches the light along the rim.
        N = bump(N, smoothstep(0.0, 0.3, inside) * 0.008 * splatWet);
        }
    }
    else if (gMaterial == 7) {                                    // water: little moving ripples on top
        rough = 0.02;
        if (N.y > 0.3) {
            vec2 p = vWorldPos.xz;
            float t = uTime;
            vec2 slope = vec2(sin(p.x * 3.1 + t * 1.9) + sin(p.x * 1.3 + p.y * 2.3 + t * 1.3) + 0.5 * sin(p.x * 7.0 - p.y * 5.0 + t * 3.1),
                              cos(p.y * 2.7 - t * 1.6) + cos(p.x * 2.1 - p.y * 1.4 + t * 1.1) + 0.5 * cos(p.y * 6.3 + p.x * 4.1 - t * 2.7));
            N = normalize(N + vec3(slope.x, 0.0, slope.y) * 0.035 * (0.3 + 0.7 * detail));
            if (uRaining > 0.01) {   // rain drops making rings
                float closeBy = 1.0 - smoothstep(25.0, 50.0, length(vWorldPos - uViewPos));
                vec2 rg = rainRings(p, t, uRaining) * 0.12 * uRaining * closeBy;
                N = normalize(N + vec3(rg.x, 0.0, rg.y));
            }
        }
    }

    // Wet things: darker (water soaks into wood, concrete and the like) and shinier,
    // with little puddles on flat tops. Patchy as they dry.
    if (gMaterial != 2 && gMaterial != 7 && gMaterial != 8 && gMaterial != 30 && gMaterial != 31) {
        float wet = max(gWetPart, uRainWet * smoothstep(-0.4, 0.3, N.y));
        for (int i = 0; i < uWetCount; ++i) {
            float d = length(vWorldPos - uWetSpots[i].xyz);
            wet = max(wet, uWetAmt[i] * (1.0 - smoothstep(uWetSpots[i].w * 0.5, uWetSpots[i].w, d)));
        }
        if (wet > 0.0) {
            wet *= smoothstep(0.15, 0.55, vnoise(vWorldPos.xz * 1.3 + vWorldPos.y * 0.7) * 0.6 + wet * 0.6);
            // Rain running down walls: thin wobbly trickles, each at its own speed.
            if (uRainWet > 0.05 && abs(N.y) < 0.6) {
                vec2 across = abs(N.x) > abs(N.z) ? vec2(0.0, 1.0) : vec2(1.0, 0.0);
                float u = dot(vWorldPos.xz, across) * 2.2 + vnoise(vec2(vWorldPos.y * 0.9, dot(vWorldPos.xz, across))) * 0.5;
                float lane = floor(u), seed = hash12(vec2(lane, 7.0));
                float line = 1.0 - smoothstep(0.03, 0.11, abs(fract(u) - 0.5));
                float run = fract(vWorldPos.y * (0.12 + 0.1 * seed) + uTime * (0.35 + 0.5 * seed) + seed * 9.0);
                float trickle = line * smoothstep(0.0, 0.08, run) * (1.0 - run) * step(0.45, seed + uRainWet * 0.5);
                trickle *= uRainWet * (1.0 - smoothstep(60.0, 110.0, length(vWorldPos - uViewPos)));
                wet = max(wet, trickle);
                rough = mix(rough, 0.04, trickle);
            }
            bool soaks = gMaterial == 3 || gMaterial == 5 || (gMaterial >= 10 && gMaterial <= 14) || gMaterial == 17;
            float porous = soaks ? 0.5 : (gMaterial == 0 || gMaterial == 20 ? 0.72 : 0.88);
            albedo *= mix(1.0, porous, wet);
            float puddle = wet * smoothstep(0.75, 0.95, N.y);
            rough = mix(rough, 0.05, max(wet * 0.75, puddle));
            // Rain still falling: rings on the puddles too.
            if (uRaining > 0.01 && puddle > 0.2) {
                float closeBy = 1.0 - smoothstep(20.0, 40.0, length(vWorldPos - uViewPos));
                vec2 rg = rainRings(vWorldPos.xz, uTime, uRaining) * 0.1 * uRaining * puddle * closeBy;
                N = normalize(N + vec3(rg.x, 0.0, rg.y));
            }
        }
        // Snow settling on whatever faces up: patchy at first, then a white layer.
        if (uSnow > 0.0) {
            float cover = uSnow * smoothstep(0.35, 0.85, N.y);
            cover *= smoothstep(0.25, 0.6, vnoise(vWorldPos.xz * 0.9) * 0.5 + uSnow * 0.7);
            albedo = mix(albedo, vec3(0.86, 0.89, 0.94), cover);
            rough = mix(rough, 0.85, cover);
            metal = mix(metal, 0.0, cover);
        }
    }

    // Specular anti-aliasing (Tokuyoshi & Kaplanyan, as in Filament): where the surface
    // turns a lot inside one pixel (round or bumpy things, far away), a mirror-smooth
    // highlight would be one-pixel sparkles that flicker as you move. Make it as rough as
    // the pixel is wide instead, so it turns into a steady sheen.
    {
        vec3 du = dFdx(N), dv = dFdy(N);
        float variance = 0.15 * (dot(du, du) + dot(dv, dv));
        float a2 = rough * rough * rough * rough + min(2.0 * variance, 0.2);
        rough = sqrt(sqrt(clamp(a2, 0.0, 1.0)));
    }
    // Ambient occlusion from last frame's GTAO, where it saw this same spot.
    float ao = 1.0;
    if (uAoOn) {
        vec4 ac = uAoViewProj * vec4(vWorldPos, 1.0);
        vec2 au = ac.xy / ac.w * 0.5 + 0.5;
        if (ac.w > 0.0 && au.x > 0.0 && au.y > 0.0 && au.x < 1.0 && au.y < 1.0) {
            vec2 a = texture(uAo, au).rg;
            float expect = length(vWorldPos - uAoCamPos);
            float same = 1.0 - smoothstep(0.04, 0.12, abs(a.g - expect) / max(expect, 0.5));
            ao = mix(1.0, a.r, same * clamp(uAoStrength, 0.0, 2.0) * 0.85);
        }
    }

    vec3 color;
    float alpha = gAlpha * decalAlpha;

    if (gMaterial == 2) {
        // Neon glows on its own (and blooms).
        color = albedo * 4.0;
    } else {
        vec3 L = normalize(uSunDir);
        float vis = 1.0;
        if (uShadowsEnabled) vis = mix(1.0, sunVisibility(N, L), uShadowStrength);
        color = shade(N, V, L, albedo, rough, metal, lin(uSunColor) * uSunIntensity * PI * vis);

        // Point / spot lights.
        for (int i = 0; i < uLightCount; ++i) {
            if (uLightColor[i].w > 2.5) {
                // Surface light: the nearest spot on the glowing side lights this one, so a
                // big panel lights a wide area evenly; only out of the side it's on, spread
                // as wide as its Angle.
                vec3  hu = uLightDir[i].xyz, hv = uLightClip[i].xyz;
                vec3  Nl = normalize(cross(hu, hv));
                vec3  d  = vWorldPos - uLightPosRange[i].xyz;
                if (dot(d, Nl) <= 0.0) continue;
                float su = clamp(dot(d, hu) / max(dot(hu, hu), 1e-6), -1.0, 1.0);
                float sv = clamp(dot(d, hv) / max(dot(hv, hv), 1e-6), -1.0, 1.0);
                vec3  toS = uLightPosRange[i].xyz + hu * su + hv * sv - vWorldPos;
                float ds  = length(toS);
                float rs  = uLightPosRange[i].w;
                if (ds > rs) continue;
                vec3  Ls  = toS / max(ds, 1e-4);
                float fs  = pow(clamp(1.0 - pow(ds / rs, 4.0), 0.0, 1.0), 2.0) / (ds * ds + 1.0);
                float c0  = uLightDir[i].w;
                fs *= smoothstep(c0 - 0.02, mix(c0, 1.0, 0.25), dot(-Ls, Nl));
                fs *= lampVisibilityIn(uLightClip[i].w, i, N);
                color += shade(N, V, Ls, albedo, rough, metal, uLightColor[i].rgb * fs * 6.0);
                continue;
            }
            vec3  toL  = uLightPosRange[i].xyz - vWorldPos;
            float dist = length(toL);
            float range = uLightPosRange[i].w;
            if (dist > range) continue;
            vec3  Ld   = toL / max(dist, 1e-4);
            float fall = pow(clamp(1.0 - pow(dist / range, 4.0), 0.0, 1.0), 2.0) / (dist * dist + 1.0);
            if (uLightColor[i].w > 0.5 && uLightColor[i].w < 1.5) {
                float cd = dot(-Ld, uLightDir[i].xyz);
                float c0 = uLightDir[i].w;
                fall *= smoothstep(c0, mix(c0, 1.0, 0.25), cd);
            }
            if (uLightColor[i].w > 1.5) {
                // Bouncy light (BounceLight.h): soft, no shiny spot. It shines out of the
                // surface it came from (uLightDir = that surface's way out), not back onto it.
                // (Only to the side it faces: it used to reach 30% behind it too, which
                // glowed through the floor or wall it bounced off.)
                float lobe = smoothstep(-0.05, 0.35, dot(-Ld, uLightDir[i].xyz)) * wallCut(i);
                color += albedo * (1.0 - metal) * uLightColor[i].rgb * fall * 6.0 * lobe * (max(dot(N, Ld), 0.0) * 0.7 + 0.3);
                continue;
            }
            if (lampSlot(i) >= 0.0) fall *= lampVisibility(i, N);
            else fall *= wallCut(i);
            color += shade(N, V, Ld, albedo, rough, metal, uLightColor[i].rgb * fall * 6.0);
        }

        // Ambient: sky light from above, bounce light from below. With traced bounce light,
        // corners and gaps get less sky and the colour of what's next to them instead.
        vec3 hemi = mix(lin(uAmbientGround), lin(uAmbientSky), N.y * 0.5 + 0.5);
        float skyVis = 1.0;
        vec3 bounced = vec3(0.0);
        if (uBounceOn) {
            vec4 bc = uBounceViewProj * vec4(vWorldPos, 1.0);
            vec2 bu = bc.xy / bc.w * 0.5 + 0.5;
            if (bc.w > 0.0 && bu.x >= 0.0 && bu.y >= 0.0 && bu.x <= 1.0 && bu.y <= 1.0) {
                // It's smaller than the screen: of its 4 nearest pixels, use the ones that saw
                // this same spot (about as far away), so edges don't bleed or stripe.
                float expect = -(uBounceView * vec4(vWorldPos, 1.0)).z;
                vec2 gsz = vec2(textureSize(uBounce, 0));
                vec2 gp = bu * gsz - 0.5;
                vec2 gf = fract(gp);
                ivec2 g0 = ivec2(floor(gp));
                vec4 acc = vec4(0.0);
                float wsum = 0.0;
                for (int k = 0; k < 4; ++k) {
                    ivec2 o = ivec2(k - (k / 2) * 2, k / 2);
                    ivec2 q = clamp(g0 + o, ivec2(0), ivec2(gsz) - 1);
                    float bw = (o.x == 1 ? gf.x : 1.0 - gf.x) * (o.y == 1 ? gf.y : 1.0 - gf.y);
                    float w = bw * exp(-abs(texelFetch(uBounceDist, q, 0).r - expect) / max(expect * 0.05, 0.08));
                    acc += texelFetch(uBounce, q, 0) * w;
                    wsum += w;
                }
                float same = smoothstep(0.02, 0.3, wsum);
                vec4 g = wsum > 1e-5 ? acc / wsum : vec4(0.0, 0.0, 0.0, 1.0);
                skyVis = mix(1.0, clamp(g.a, 0.0, 1.0), same);
                bounced = max(g.rgb, vec3(0.0)) * same;
            }
        }
        // (AO with a little light bounced back in by bright colours: a white corner doesn't
        // go as grey as a dark one. Jimenez et al. 2016, "Practical Real-Time Strategies".)
        vec3 aoAlb = clamp(albedo, 0.0, 0.9);
        vec3 aoMulti = max(vec3(ao), ((ao * (2.0404 * aoAlb - 0.3324) + (-4.7951 * aoAlb + 0.6417)) * ao + (2.7552 * aoAlb + 0.6903)) * ao);
        color += albedo * (1.0 - metal) * (hemi * uAmbientIntensity * skyVis + bounced) * matAo * aoMulti;

        // Reflections of the sky on shiny surfaces.
        vec3  f0  = mix(vec3(0.04), albedo, metal);
        float NoV = max(dot(N, V), 0.0);
        // How much of the surroundings a surface mirrors, averaged over its roughness (the
        // "split sum" lookup, Karis's fit of it for phones): rough surfaces stop getting a
        // bright rim at grazing angles, smooth ones get the full Fresnel edge.
        vec3  F;
        {
            vec4 r = rough * vec4(-1.0, -0.0275, -0.572, 0.022) + vec4(1.0, 0.0425, 1.04, -0.04);
            float a004 = min(r.x * r.x, exp2(-9.28 * NoV)) * r.x + r.y;
            vec2 AB = vec2(-1.04, 1.04) * a004 + r.zw;
            F = f0 * AB.x + AB.y;
        }
        vec3  R   = reflect(-V, N);
        vec3  env = lin(skyGradient(R, uZenith, uHorizon, uGround));
        vec3  avg = lin((uZenith + uHorizon + uGround) / 3.0);
        env = mix(env, avg, rough) * mix(1.0, skyVis, 0.75);   // (no sky reflected deep in a corner)
        env *= mix(1.0, matAo, 0.75);                          // (...or down in a material's own grooves)
        // Specular occlusion (Lagarde & de Rousiers 2014): a corner hides most of the sky
        // a smooth surface would mirror, more so seen at a low angle.
        env *= clamp(pow(NoV + ao, exp2(-16.0 * rough * rough - 1.0)) - 1.0 + ao, 0.0, 1.0);
        float shine = (gMaterial == 7 ? max(uReflections, 0.8) : gMaterial == 8 ? uReflections * 0.2 : gMaterial == 30 ? max(uReflections, 0.5) * 0.7 * splatWet : gMaterial == 31 ? uReflections * 0.3 : uReflections);   // (roughness is in F now)
        // Smooth, shiny things (metal, glass, ice, polished stone, wet floors) mirror the
        // world around them, not only the sky (High and up; see screenReflection).
        if (uSsrOn && uShading == 0 && rough < 0.45 && shine * max(F.r, max(F.g, F.b)) > 0.004) {
            vec3 Rs = R;
            if (uSsrNoise > 0.5 && rough > 0.05) {   // a little blur on the less smooth ones
                vec3 h3 = vec3(ign(gl_FragCoord.xy, uFrame), ign(gl_FragCoord.yx + 17.0, uFrame), ign(gl_FragCoord.xy + 41.0, uFrame + 7.0));
                Rs = normalize(R + (h3 - 0.5) * rough * 0.5);
            }
            vec4 hit = screenReflection(vWorldPos + N * 0.03, Rs, V);
            env = mix(env, hit.rgb, hit.a * (1.0 - smoothstep(0.2, 0.45, rough)));
        }
        color += env * F * shine;

        // Glass & ice get more opaque at glancing angles.
        if (gMaterial == 4 || gMaterial == 6 || gMaterial == 7)
            alpha = mix(alpha, 1.0, pow(1.0 - NoV, 3.0) * (gMaterial == 7 ? 0.85 : 0.7));
    }

    if (uVariant && uVParams.z > 0.0) color += albedo * uVParams.z * 2.0;   // a glowing variant

    // Studio's building views: Solid = the colours under a soft light from the camera and
    // above (like Blender's), Flat = just the colours. No shadows, sun or fog in either.
    if (uShading == 1) {
        float head = max(dot(N, V), 0.0);
        float top  = N.y * 0.5 + 0.5;
        color = albedo * (0.12 + 0.75 * head * head + 0.3 * top) * 1.3;
    } else if (uShading == 2) {
        color = albedo * 1.1;
    } else if (uShading == 4) {   // Clay: one matte grey under a soft studio light, so only the shape shows
        float head = max(dot(N, V), 0.0);
        float top  = N.y * 0.5 + 0.5;
        float rim  = pow(1.0 - head, 4.0);
        color = vec3(0.72, 0.71, 0.69) * (0.18 + 0.62 * head + 0.32 * top) + vec3(0.10) * rim;
        alpha = max(alpha, 0.999);
    } else if (uShading == 5) {   // Normals: the way each surface faces, as a colour (X red, Y green, Z blue)
        color = N * 0.5 + 0.5;
        alpha = max(alpha, 0.999);
    }
    alpha *= 1.0 - uXrayFade;

    if (gSelected) {
        float rim = pow(1.0 - max(dot(N, V), 0.0), 3.0);
        color = mix(color, vec3(2.0, 0.9, 0.2), rim * 0.8);
    }

    if (uFogEnabled && uShading == 0 && !uFogVolumetric) {
        float f = fogAmount(uViewPos, vWorldPos);
        vec3 fog = lin(uFogColor);
        float toward = pow(max(dot(-V, normalize(uSunDir)), 0.0), 8.0);
        fog += lin(uSunColor) * uSunIntensity * toward * uFogSunGlow * 0.6;
        color = mix(color, fog, clamp(f, 0.0, 1.0));
    }
    if (uRenderDist > 0.0 && uShading == 0) {
        // Near the edge of the render distance, fade into the sky behind (no popping).
        vec3 away = vWorldPos - uViewPos;
        float edge = smoothstep(uRenderDist * 0.8, uRenderDist, length(away));
        vec3 skyBehind = lin(skyGradient(normalize(away), uZenith, uHorizon, uGround)) * uAmbientIntensity;
        if (uFogEnabled) skyBehind = lin(uFogColor);
        color = mix(color, skyBehind, edge);
    }

    FragColor = vec4(color, alpha);
}
)";

// ---------------------------------------------------------------------------
// Sky
// ---------------------------------------------------------------------------

inline const char* skyVert = R"(#version 410 core
// Fullscreen triangle generated from gl_VertexID — no vertex buffer needed.
out vec2 vNdc;
void main() {
    float x = float((gl_VertexID & 1) << 2) - 1.0;  // -1, 3, -1
    float y = float((gl_VertexID & 2) << 1) - 1.0;  // -1, -1, 3
    vNdc = vec2(x, y);
    gl_Position = vec4(x, y, 0.0, 1.0);
}
)";

inline const char* skyFrag = R"(#version 410 core
#ifdef GL_ES
precision highp sampler3D;
#endif
in vec2 vNdc;
// Real 3D clouds (High graphics and up): the ray from the eye is walked through the
// cloud layer and the light worked out on the way.
uniform int   uCloudShape;     // 0 the painted clouds below; 1 cumulus, 2 stratus, 3 cumulonimbus, 4 supercell
uniform int   uCloudSteps;     // steps along the ray
uniform vec3  uCamPos;
uniform sampler3D uCloudNoise; // soft blobs, repeating
uniform vec2  uCloudDrift;     // how far the wind has carried them (studs)
uniform vec3  uStorm;          // the supercell: its middle (x, z) and how far it has turned (radians)
uniform vec4  uWallCloud;      // the wall cloud under it: x, z, how far it hangs down, how wide
uniform mat4  uInvViewProj;
uniform vec3  uZenith;
uniform vec3  uHorizon;
uniform vec3  uGround;
uniform float uSkyBrightness;
uniform vec3  uSunDir;
uniform vec3  uSunColor;
uniform float uSunIntensity;
uniform float uSunSize;
uniform vec3  uAmbient;
uniform bool  uClouds;
uniform float uCloudCover;
uniform float uCloudSpeed;
uniform vec3  uCloudColor;
uniform int   uAirSteps;       // real air (Lighting.PhysicalSky): steps along the view ray, 0 = off
uniform bool  uStars;
uniform float uTime;
// A Sky object in Lighting (uSkyObj): a skybox (six pictures, when they all load),
// how many stars, and its own sun and moon (sizes in degrees, pictures or drawn here).
uniform bool  uSkyObj;
uniform bool  uSkybox;
uniform sampler2D uSkyBk, uSkyDn, uSkyFt, uSkyLf, uSkyRt, uSkyUp;
uniform float uStarDensity;    // StarCount / 3000
uniform bool  uCelestial;      // CelestialBodiesShown
uniform bool  uNight;          // uSunDir is the moon
uniform float uSunAngle;       // SunAngularSize
uniform float uMoonAngle;      // MoonAngularSize
uniform bool  uSunTexOn, uMoonTexOn;
uniform sampler2D uSunTex, uMoonTex;
out vec4 FragColor;
#pragma gb_common
// Which of the six skybox pictures a direction looks at, and where on it (v = up).
// Ft is -Z (the way things face), Bk +Z, Rt +X, Lf -X, Up +Y, Dn -Y.
vec3 skyboxAt(vec3 d) {
    vec3 a = abs(d);
    if (a.x >= a.y && a.x >= a.z) {
        if (d.x > 0.0) return lin(texture(uSkyRt, vec2(0.5 + 0.5 * d.z / a.x, 0.5 + 0.5 * d.y / a.x)).rgb);
        return lin(texture(uSkyLf, vec2(0.5 - 0.5 * d.z / a.x, 0.5 + 0.5 * d.y / a.x)).rgb);
    }
    if (a.y >= a.z) {
        if (d.y > 0.0) return lin(texture(uSkyUp, vec2(0.5 + 0.5 * d.x / a.y, 0.5 - 0.5 * d.z / a.y)).rgb);
        return lin(texture(uSkyDn, vec2(0.5 + 0.5 * d.x / a.y, 0.5 + 0.5 * d.z / a.y)).rgb);
    }
    if (d.z < 0.0) return lin(texture(uSkyFt, vec2(0.5 + 0.5 * d.x / a.z, 0.5 + 0.5 * d.y / a.z)).rgb);
    return lin(texture(uSkyBk, vec2(0.5 - 0.5 * d.x / a.z, 0.5 + 0.5 * d.y / a.z)).rgb);
}
// A picture of the sun or moon centred on L, `deg` degrees across (rgb, coverage).
vec4 bodyPicture(sampler2D tex, vec3 dir, vec3 L, float deg) {
    float facing = dot(dir, L);
    if (facing <= 0.0) return vec4(0.0);
    vec3 right = normalize(abs(L.y) > 0.99 ? cross(L, vec3(1, 0, 0)) : cross(L, vec3(0, 1, 0)));
    vec3 up = cross(right, L);
    float t = tan(radians(max(deg, 0.01)) * 0.5);
    vec2 q = vec2(dot(dir, right), dot(dir, up)) / facing / t;
    if (abs(q.x) > 1.0 || abs(q.y) > 1.0) return vec4(0.0);
    vec4 c = texture(tex, q * 0.5 + 0.5);
    return vec4(lin(c.rgb), c.a);
}
// ---- 3D clouds ----------------------------------------------------------------
float gBase, gTop, gLow;   // the layer: flat bottoms, highest tops, and the lowest anything hangs
float cn(vec3 p) { return texture(uCloudNoise, p).r; }
// Big soft shapes seen from above (0..1, about 0.5 on average).
float cloudMap(vec2 q, float size) {
    return cn(vec3(q / size, 0.13)) * 0.62 + cn(vec3(q.yx / (size * 0.37) + 0.31, 0.57)) * 0.38;
}
// How much cloud there is at a place (0 none .. 1 thick). fine = with the small lumps.
float cloudAt(vec3 p, bool fine) {
    if (p.y < gLow || p.y > gTop) return 0.0;
    float h = (p.y - gBase) / (gTop - gBase);
    vec2 q = p.xz + uCloudDrift;
    float want = mix(0.74, 0.34, clamp(uCloudCover, 0.0, 1.0));   // more cover = a lower bar
    float d = 0.0;
    if (uCloudShape == 1) {
        // Cumulus: heaps with flat bottoms; the fuller a heap the higher its top.
        float m = clamp((cloudMap(q, 2300.0) - want) * 5.0, 0.0, 1.0);
        float top = 0.18 + 0.82 * m;
        d = m * smoothstep(0.0, 0.07, h) * smoothstep(0.0, 0.3, top - h) * 1.4;
    } else if (uCloudShape == 2) {
        // Stratus: one low grey sheet, a little thinner here and there.
        float m = 0.55 + 0.45 * smoothstep(want - 0.25, want + 0.1, cloudMap(q, 3000.0));
        d = m * smoothstep(0.0, 0.2, h) * smoothstep(1.0, 0.55, h);
    } else if (uCloudShape == 3) {
        // Cumulonimbus: a dark deck, towers many times taller than wide that get
        // thinner on the way up, then spread out flat at the top (the anvil).
        float m = clamp((cloudMap(q, 5200.0) - want + 0.08) * 4.0, 0.0, 1.0);
        float tower = clamp((m - 0.22 - 0.42 * h) * 4.0, 0.0, 1.0) * smoothstep(0.0, 0.03, h);
        float anvil = clamp((m - 0.05) * 3.0, 0.0, 1.0) * smoothstep(0.76, 0.84, h) * smoothstep(1.0, 0.93, h);
        // (The deck's underside is never flat: it sags and lifts in slow waves.)
        float sag = (cn(vec3(q / 520.0, 0.71)) - 0.5) * 0.07;
        float deck = (0.5 + 0.5 * cloudMap(q, 1400.0)) * smoothstep(sag, sag + 0.02, h) * smoothstep(0.1, 0.05, h);
        d = max(max(tower, anvil * 0.5), deck);
    } else {
        // Supercell: one huge storm turning around its updraft. A stack of round
        // plates at the bottom, a tower, the anvil streaming off downwind, a broken
        // deck around it, and the wall cloud hanging underneath.
        vec2 c = p.xz - uStorm.xy;
        float r = length(c);
        float turn = uStorm.z * (1.0 - clamp(r / 1500.0, 0.0, 1.0));
        float cs = cos(turn), sn = sin(turn);
        vec2 rq = vec2(c.x * cs - c.y * sn, c.x * sn + c.y * cs);
        float lump = cloudMap(rq + 4000.0, 1700.0) - 0.5;
        float hh = clamp(h, 0.0, 1.0);
        // How wide the storm is at each height.
        float wide = mix(560.0, 330.0, smoothstep(0.0, 0.45, hh));
        wide += 26.0 * sin(hh * 70.0) * (1.0 - smoothstep(0.1, 0.3, hh));   // the plates
        vec2 ac = c - vec2(650.0, 150.0) * smoothstep(0.7, 1.0, hh);        // the anvil leans downwind
        float anvilWide = 1500.0 * smoothstep(0.72, 0.9, hh);
        float body = clamp((wide - r + lump * 260.0) / 120.0, 0.0, 1.0) * smoothstep(0.0, 0.02, h);
        float anvil = clamp((anvilWide - length(ac * vec2(0.6, 1.0)) + lump * 400.0) / 200.0, 0.0, 1.0) * smoothstep(1.0, 0.94, hh);
        float deck = clamp((cloudMap(q, 1900.0) - 0.5) * 4.0, 0.0, 1.0) * smoothstep(0.0, 0.015, h) * smoothstep(0.09, 0.04, h) * 0.7;
        d = max(max(body, anvil * 0.4), deck);
        // The wall cloud: a lowered, slowly turning block under the rain-free base.
        if (uWallCloud.z > 0.0 && p.y < gBase + 20.0) {
            vec2 w = p.xz - uWallCloud.xy;
            float rw = length(w) / uWallCloud.w;
            float down = uWallCloud.z * (1.0 - rw * rw) * (0.75 + 0.5 * cn(vec3(w / 300.0 + uStorm.z * 0.05, 0.4)));
            float wall = smoothstep(gBase - down, gBase - down + 26.0, p.y) * (1.0 - smoothstep(0.55, 1.0, rw));
            d = max(d, wall * 0.85);
        }
    }
    if (d <= 0.0) return 0.0;
    if (fine) {
        // Small lumps eat into the edges (the cauliflower look).
        vec3 f = vec3(q.x, p.y, q.y);
        // (Each size is turned a different way, and a slow third one varies how much is
        // eaten, so the repeating block never shows as a grid on a big flat anvil.)
        vec3 f2 = vec3(f.x * 0.8 - f.z * 0.6, f.y * 1.3, f.x * 0.6 + f.z * 0.8);
        vec3 f3 = vec3(f.x * 0.53 + f.z * 0.85, f.y, f.z * 0.53 - f.x * 0.85);
        float lumps = cn(f / 310.0) * 0.45 + cn(f2 / 131.0 + 0.4) * 0.3 + cn(f3 / 787.0 + 0.7) * 0.25;
        d = clamp((d - (1.0 - lumps) * (uCloudShape == 2 ? 0.25 : 0.6)) / 0.5, 0.0, 1.0);
    }
    return d;
}
// Walks the ray through the clouds. Returns the light they send (rgb) and how much of
// what is behind still shows (a).
vec4 clouds3D(vec3 dir, vec3 L, vec3 sunC, vec3 skyTop, vec3 haze) {
    gBase = uCloudShape == 2 ? 200.0 : uCloudShape == 1 ? 250.0 : 230.0;
    gTop  = uCloudShape == 2 ? 300.0 : uCloudShape == 1 ? 560.0 : uCloudShape == 3 ? 1150.0 : 1300.0;
    gLow  = uCloudShape == 4 ? gBase - max(uWallCloud.z * 1.3, 40.0) : uCloudShape == 3 ? gBase - 40.0 : gBase;
    if (abs(dir.y) < 1e-4) return vec4(0.0, 0.0, 0.0, 1.0);
    float ta = (gLow - uCamPos.y) / dir.y, tb = (gTop - uCamPos.y) / dir.y;
    float t0 = max(min(ta, tb), 0.0), t1 = min(max(ta, tb), 9000.0);
    if (t1 <= t0) return vec4(0.0, 0.0, 0.0, 1.0);
    int steps = max(uCloudSteps, 8);
    float stepLen = (t1 - t0) / float(steps);
    // (Every pixel starts a little further along, so the steps show as fine grain, not bands.)
    float t = t0 + stepLen * fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));
    float thick = uCloudShape >= 3 ? 0.02 : uCloudShape == 2 ? 0.011 : 0.016;   // how fast light dies in it (per stud)
    float toSun = dot(dir, L);
    // Looking towards the sun the edges glow (light keeps going forwards in cloud).
    float phase = 0.55 + 0.9 * pow(max(toSun, 0.0), 6.0) + 0.25 * (0.5 - 0.5 * toSun);
    vec3 sum = vec3(0.0);
    float through = 1.0;
    for (int i = 0; i < steps; ++i) {
        vec3 p = uCamPos + dir * t;
        float d = cloudAt(p, true);
        if (d > 0.01) {
            // How much cloud is between here and the sun: two feelers that way.
            float shade = cloudAt(p + L * 45.0, false) * 70.0 + cloudAt(p + L * 160.0, false) * 150.0;
            float sunIn = exp(-shade * thick) * 0.85 + exp(-shade * thick * 0.2) * 0.3;   // (some always gets round)
            sunIn *= 1.0 - exp(-d * 6.0) * 0.35 * (1.0 - clamp(toSun, 0.0, 1.0));           // darker creases
            float hh = clamp((p.y - gBase) / (gTop - gBase), 0.0, 1.0);
            // The sky lights the tops; under a thick storm the base is dark.
            float open = uCloudShape >= 3 ? mix(0.34, 1.0, smoothstep(0.0, 0.5, hh)) * (p.y < gBase ? 0.85 : 1.0)
                                          : mix(0.5, 1.0, hh);
            vec3 light = sunC * 0.42 * sunIn * phase + skyTop * open * 0.9;
            light += haze * 0.45 * (1.0 - smoothstep(0.0, 0.12, hh));   // the bottoms catch the glow from the horizon
            // (A thunderhead's top is far above the gloom it makes: up there it stands in full sun.)
            if (uCloudShape >= 3) light *= 1.0 + 1.3 * smoothstep(0.25, 0.85, hh) * (0.4 + 0.6 * sunIn);
            vec3 col = lin(uCloudColor) * light;
            col = mix(haze, col, exp(-t * 0.00028));          // far ones sink into the haze
            float a = 1.0 - exp(-d * thick * stepLen);
            sum += col * a * through;
            through *= 1.0 - a;
            if (through < 0.02) { through = 0.0; break; }
        }
        t += stepLen;
    }
    return vec4(sum, through);
}

// Real air: single scattering through a planet-sized atmosphere (the model used by
// Bruneton and Hillaire: air molecules scatter blue most (Rayleigh), haze scatters all
// colours mostly forwards (Mie), ozone soaks up a little orange). In metres.
const float kPlanetR = 6360e3, kAirTopR = 6460e3;
const vec3  kRayleigh = vec3(5.802, 13.558, 33.1) * 1e-6;
const float kMie = 3.996e-6, kMieExt = 4.4e-6;
const vec3  kOzone = vec3(0.650, 1.881, 0.085) * 1e-6;
// How far along a ray from inside the air it leaves the sphere of radius r.
float exitSphere(vec3 o, vec3 d, float r) {
    float b = dot(o, d), c = dot(o, o) - r * r;
    return -b + sqrt(max(b * b - c, 0.0));
}
// Thickness of air, haze and ozone at a height (metres).
vec3 airAt(float h) {
    return vec3(exp(-h / 8000.0), exp(-h / 1200.0), max(0.0, 1.0 - abs(h - 25000.0) / 15000.0));
}
// How much of each colour of sunlight survives from the top of the air down to p.
vec3 sunThrough(vec3 p, vec3 L) {
    float len = exitSphere(p, L, kAirTopR), ds = len / 4.0;
    vec3 depth = vec3(0.0);
    for (int i = 0; i < 4; ++i) depth += airAt(length(p + L * ds * (float(i) + 0.5)) - kPlanetR) * ds;
    return exp(-(kRayleigh * depth.x + kMieExt * depth.y + kOzone * depth.z));
}
// The sky's light in direction d, with the sun towards L: the real one (rgb out) and the
// same light spread evenly in every direction (`even`), so their ratio is the shape the
// phase functions give it (bright round the sun, darker opposite).
vec3 airGlow(vec3 d, vec3 L, int steps, out vec3 even) {
    vec3 o = vec3(0.0, kPlanetR + 200.0, 0.0);
    d.y = max(d.y, 0.0);   // (below the horizon: the horizon's own light)
    d = normalize(d);
    float len = min(exitSphere(o, d, kAirTopR), 400e3), ds = len / float(steps);
    vec3 depth = vec3(0.0), sumR = vec3(0.0), sumM = vec3(0.0);
    for (int i = 0; i < 16; ++i) {
        if (i >= steps) break;
        vec3 p = o + d * ds * (float(i) + 0.5);
        vec3 a = airAt(length(p) - kPlanetR) * ds;
        depth += a;
        vec3 t = exp(-(kRayleigh * depth.x + kMieExt * depth.y + kOzone * depth.z)) * sunThrough(p, L);
        sumR += t * a.x;
        sumM += t * a.y;
    }
    float mu = dot(d, L);
    float phR = 3.0 / (16.0 * 3.14159) * (1.0 + mu * mu);
    const float g = 0.8;   // (Cornette-Shanks: haze sends most light onwards)
    float phM = 3.0 / (8.0 * 3.14159) * ((1.0 - g * g) * (1.0 + mu * mu)) / ((2.0 + g * g) * pow(1.0 + g * g - 2.0 * g * mu, 1.5));
    even = (sumR * kRayleigh + sumM * kMie) / (4.0 * 3.14159);
    return sumR * kRayleigh * phR + sumM * kMie * phM;
}
void main() {
    vec4 near = uInvViewProj * vec4(vNdc, -1.0, 1.0);
    vec4 far  = uInvViewProj * vec4(vNdc,  1.0, 1.0);
    vec3 dir  = normalize(far.xyz / far.w - near.xyz / near.w);
    vec3 L    = normalize(uSunDir);

    vec3 sky = uSkybox ? skyboxAt(dir) * uSkyBrightness : lin(skyGradient(dir, uZenith, uHorizon, uGround)) * uSkyBrightness;
    // Real air: the painted colours, shaped by how the air really scatters sunlight
    // (brighter and whiter round the sun, the horizon under it glowing at sunset, deeper
    // blue on the far side). Fades out at night (the moon isn't bright enough to show it).
    float airK = 0.0;
    if (uAirSteps > 0 && !uSkybox && !uNight && L.y > -0.12) {
        vec3 even;
        vec3 real = airGlow(dir, L, uAirSteps, even);
        vec3 shape = clamp(real / max(even, vec3(1e-9)), vec3(0.2), vec3(6.0));
        airK = smoothstep(-0.12, 0.02, L.y);
        sky *= mix(vec3(1.0), shape, airK);
    }

    // Stars, fading in as the sky gets dark (a Sky's StarCount says how many).
    float density = uSkyObj ? uStarDensity : 1.0;
    if (uStars && dir.y > 0.0 && density > 0.0) {
        float dark = 1.0 - clamp(dot(lin(uZenith), vec3(0.3, 0.6, 0.1)) * 12.0, 0.0, 1.0);
        vec3 cell = floor(dir * 300.0);
        float h = hash13(cell);
        float edge = 1.0 - 0.0025 * density;
        if (h > edge) {
            float tw = 0.6 + 0.4 * sin(uTime * 3.0 + h * 400.0);
            sky += vec3(1.0, 0.95, 0.9) * (h - edge) / (0.0025 * density) * 2.25 * tw * dark * smoothstep(0.0, 0.2, dir.y);
        }
    }

    // Sun disc + glow.
    float d    = max(dot(dir, L), 0.0);
    float s2   = uSunSize * uSunSize;
    float disc = smoothstep(1.0 - 0.0009 * s2, 1.0 - 0.0004 * s2, d);
    float glow = pow(d, 300.0 / max(uSunSize, 0.1)) * 1.5 + pow(d, 10.0) * 0.12 * (1.0 - airK);
    // (The sun's disc is darker and redder at its edge: limb darkening.)
    float rim = clamp((1.0 - d) / max(0.0009 * s2, 1e-6), 0.0, 1.0);
    disc *= 1.0 - 0.45 * (1.0 - sqrt(max(1.0 - rim, 0.0)));
    vec3  sunC = lin(uSunColor) * uSunIntensity;

    // Clouds: animated noise on a flat layer above the world.
    float cover = 0.0;
    if (uClouds && !uSkybox && uCloudShape > 0) {
        vec3 haze = lin(skyGradient(normalize(vec3(dir.x, 0.04, dir.z)), uZenith, uHorizon, uGround)) * uSkyBrightness;
        vec3 skyTop = lin(uZenith) * uSkyBrightness * 0.7 + lin(uAmbient) * 0.6;
        vec4 c = clouds3D(dir, L, sunC, skyTop, haze);
        sky = sky * c.a + c.rgb;
        cover = 1.0 - c.a;
    } else if (uClouds && !uSkybox && dir.y > 0.0) {
        vec2 uv = dir.xz / (dir.y + 0.12) * 0.7 + uTime * 0.008 * uCloudSpeed * vec2(1.0, 0.35);
        float n = fbm(uv * 1.3);
        cover = smoothstep(1.05 - uCloudCover, 1.35 - uCloudCover, n + 0.25) * smoothstep(0.0, 0.2, dir.y);
        float thick = fbm(uv * 2.6 + 3.0);
        vec3 lit = sunC * 0.35 * (0.55 + 0.45 * pow(d, 2.0)) + lin(uAmbient) * 0.8;
        vec3 cloud = lin(uCloudColor) * lit * (0.75 + 0.35 * thick);
        cloud += sunC * pow(d, 12.0) * 0.6 * (1.0 - thick);            // silver lining
        sky = mix(sky, cloud, cover * 0.95);
    }

    if (!uSkyObj) {
        sky += sunC * (disc * 40.0 + glow) * (1.0 - cover * 0.9);
    } else if (uCelestial && !uNight) {
        // The Sky's sun: its picture, or the drawn disc scaled to SunAngularSize (21 = as usual).
        if (uSunTexOn) {
            vec4 p = bodyPicture(uSunTex, dir, L, uSunAngle);
            sky += p.rgb * p.a * sunC * 6.0 * (1.0 - cover * 0.9);
        } else {
            float k = uSunAngle / 21.0;
            float sd = smoothstep(1.0 - 0.0009 * s2 * k * k, 1.0 - 0.0004 * s2 * k * k, d);
            float sg = pow(d, 300.0 / max(uSunSize * k, 0.1)) * 1.5 + pow(d, 10.0) * 0.12;
            sky += sunC * (sd * 40.0 + sg) * (1.0 - cover * 0.9);
        }
    } else if (uCelestial) {
        // The moon (at night the light comes from it).
        float fade = 1.0 - cover * 0.9;
        if (uMoonTexOn) {
            vec4 p = bodyPicture(uMoonTex, dir, L, uMoonAngle);
            sky = mix(sky, p.rgb * 1.6, clamp(p.a * max(max(p.r, p.g), p.b) * 3.0, 0.0, 1.0) * fade);
        } else {
            float r = radians(uMoonAngle * 0.15);
            float ang = acos(clamp(dot(dir, L), -1.0, 1.0));
            float m = 1.0 - smoothstep(r * 0.92, r, ang);
            if (m > 0.0) {
                vec3 right = normalize(abs(L.y) > 0.99 ? cross(L, vec3(1, 0, 0)) : cross(L, vec3(0, 1, 0)));
                vec2 q = vec2(dot(dir, right), dot(dir, cross(right, L))) / max(r, 1e-4);
                float spots = 0.75 + 0.25 * vnoise(q * 3.0 + 7.0);
                sky = mix(sky, vec3(0.85, 0.87, 0.92) * spots * 1.4, m * fade);
            }
            sky += vec3(0.6, 0.65, 0.8) * 0.08 * pow(max(d, 0.0), 6000.0 / max(uMoonAngle, 0.5)) * fade;
        }
    }
    FragColor = vec4(sky, 1.0);
}
)";

// ---------------------------------------------------------------------------
// Editor grid / shadow depth
// ---------------------------------------------------------------------------

inline const char* gridVert = R"(#version 410 core
layout(location=0) in vec3 aPos;
uniform mat4 uView;
uniform mat4 uProj;
out float vDist;
void main() {
    vDist = length(aPos.xz);
    gl_Position = uProj * uView * vec4(aPos, 1.0);
}
)";

inline const char* gridFrag = R"(#version 410 core
in float vDist;
uniform vec3 uColor;
out vec4 FragColor;
void main() {
    float a = clamp(1.0 - vDist / 22.0, 0.0, 1.0);
    FragColor = vec4(uColor, a * 0.6);
}
)";

// Debug drawing on top of the world (Studio's navmesh view): see-through coloured
// triangles and lines, one colour per corner.
inline const char* overlayVert = R"(#version 410 core
layout(location=0) in vec3 aPos;
layout(location=1) in vec4 aColor;
uniform mat4 uView;
uniform mat4 uProj;
out vec4 vColor;
void main() {
    vColor = aColor;
    gl_Position = uProj * uView * vec4(aPos, 1.0);
}
)";

inline const char* overlayFrag = R"(#version 410 core
in vec4 vColor;
out vec4 FragColor;
void main() { FragColor = vec4(pow(vColor.rgb, vec3(2.2)), vColor.a); }
)";

// Explosion puffs (smoke, fire, dust, spray: see Blast.h): camera-facing soft balls
// with wispy edges, lit by the sun like a little sphere; fire glows (and blooms).
inline const char* puffVert = R"(#version 410 core
layout(location=0) in vec3 aCenter;
layout(location=1) in vec2 aCorner;   // -1..1
layout(location=2) in vec4 aColor;    // rgb, alpha
layout(location=3) in vec3 aInfo;     // radius, glow, seed
uniform mat4 uView;
uniform mat4 uProj;
out vec2 vCorner;
out vec4 vColor;
out vec2 vInfo;    // glow, seed
void main() {
    vCorner = aCorner;
    vColor = aColor;
    vInfo = aInfo.yz;
    vec4 c = uView * vec4(aCenter, 1.0);
    c.xy += aCorner * aInfo.x;
    gl_Position = uProj * c;
}
)";

inline const char* puffFrag = R"(#version 410 core
in vec2 vCorner;
in vec4 vColor;
in vec2 vInfo;
uniform vec3 uSunView;    // the sun's direction, in view space
uniform vec3 uSunColor;
uniform vec3 uAmbient;
out vec4 FragColor;
float hash(vec2 p) { vec3 q = fract(vec3(p.xyx) * 0.1031); q += dot(q, q.yzx + 33.33); return fract((q.x + q.y) * q.z); }
float noise(vec2 p) {
    vec2 i = floor(p), f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(hash(i), hash(i + vec2(1, 0)), f.x), mix(hash(i + vec2(0, 1)), hash(i + vec2(1, 1)), f.x), f.y);
}
void main() {
    float d2 = dot(vCorner, vCorner);
    if (d2 > 1.0) discard;
    vec2 q = vCorner * 2.3 + vec2(vInfo.y * 3.1, vInfo.y * 1.7);
    float n = noise(q) * 0.55 + noise(q * 2.1) * 0.3 + noise(q * 4.3) * 0.15;
    // Thick in the middle, wispy at the edge.
    float density = pow(1.0 - d2, 1.4) * (0.55 + 0.9 * n);
    float a = clamp(vColor.a * density, 0.0, 1.0);
    if (a < 0.01) discard;
    // Lit like a lumpy sphere.
    vec3 nrm = normalize(vec3(vCorner + (n - 0.5) * 0.6, sqrt(max(0.0, 1.0 - d2))));
    float lit = max(dot(nrm, normalize(uSunView)), 0.0);
    vec3 col = vColor.rgb * (uAmbient + uSunColor * lit * 0.9);
    // Fire: its own light, brightest in the middle.
    col += vColor.rgb * vInfo.x * (0.35 + 0.65 * (1.0 - d2)) * (0.7 + 0.6 * n);
    FragColor = vec4(col, a);
}
)";

inline const char* depthVert = R"(#version 410 core
layout(location=0) in vec3 aPos;
layout(location=8) in mat4 aIModel;   // (8-11) many copies of one mesh at once (Mesh::drawInstanced)
uniform mat4 uLightSpace;
uniform mat4 uModel;
uniform bool uInstanced;
void main() { gl_Position = uLightSpace * (uInstanced ? aIModel : uModel) * vec4(aPos, 1.0); }
)";

inline const char* depthFrag = R"(#version 410 core
void main() {}
)";

// Trails and Beams: flat ribbons, coloured along their length, with an optional
// picture (scrolling for beams). Not lit; LightEmission makes them glow.
inline const char* ribbonVert = R"(#version 410 core
layout(location=0) in vec3 aPos;
layout(location=1) in vec2 aUV;
layout(location=2) in vec4 aColor;
uniform mat4 uViewProj;
out vec2 vUV;
out vec4 vColor;
void main() {
    vUV = aUV;
    vColor = aColor;
    gl_Position = uViewProj * vec4(aPos, 1.0);
}
)";

inline const char* ribbonFrag = R"(#version 410 core
in vec2 vUV;
in vec4 vColor;
uniform sampler2D uTex;
uniform bool  uHasTex;
uniform float uGlow;          // LightEmission
uniform vec3  uLight;         // the scene's light (unlit ribbons still dim at night)
uniform int   uSoft;          // 0 hard edges; 1 fades out to both sides (rain, lightning); 2 a soft ring (a splash); 4 moving water
uniform float uExtra;         // extra brightness on top (lightning: bright enough to bloom)
uniform vec2  uFlow;          // uSoft 3: how far the pattern has turned and risen (a tornado, a rain shaft)
out vec4 FragColor;
#pragma gb_common
void main() {
    vec4 c = vec4(pow(vColor.rgb, vec3(2.2)), vColor.a);
    if (uSoft == 3) {
        // A column of cloud, dust or rain: wispy bands winding round it (u = round it, v = up it).
        float a = vUV.x * 6.2831853;
        float n = fbm(vec2(cos(a), sin(a)) * 2.2 + vec2(vUV.y * 5.0 + uFlow.x, uFlow.x * 0.6 - vUV.y * 9.0 + uFlow.y));
        c.a *= smoothstep(0.2, 0.75, n * 0.8 + 0.35);
        c.rgb *= 0.6 + 0.7 * n;
    }
    if (uSoft == 4) {
        // Moving water (a tsunami): streaks and foam drifting along it.
        float n = fbm(vUV * vec2(0.35, 0.6) + uFlow);
        float m = fbm(vUV * vec2(1.3, 2.1) - uFlow * 1.7);
        c.rgb *= 0.78 + 0.45 * n;
        c.rgb = mix(c.rgb, vec3(0.92), smoothstep(0.62, 0.8, m) * 0.35);
    }
    if (uSoft == 1) {
        float x = abs(vUV.x * 2.0 - 1.0);
        c.a *= (1.0 - x * x) * (1.0 - x * x);
    } else if (uSoft == 2) {
        float r = length(vUV * 2.0 - 1.0);
        c.a *= smoothstep(0.55, 0.82, r) * (1.0 - smoothstep(0.84, 1.0, r));
    }
    c.rgb *= 1.0 + uExtra;
    if (uHasTex) {
        vec4 t = texture(uTex, vUV);
        c *= vec4(pow(t.rgb, vec3(2.2)), t.a);
    }
    c.rgb *= mix(uLight, vec3(1.5), uGlow);
    if (c.a < 0.003) discard;
    FragColor = c;
}
)";

// ParticleEmitter / Fire / Smoke / Sparkles particles: camera-facing squares, turned by
// their Rotation. The built-in pictures are drawn right here (no image files): 0 a soft
// round glow, 1 a puff of smoke, 2 a lick of flame, 3 a four-pointed sparkle. Or a
// picture (a ParticleEmitter's Texture). The colour comes out multiplied by its alpha,
// and LightEmission turns "cover what's behind" into "add light to it".
inline const char* spriteVert = R"(#version 410 core
layout(location=0) in vec3 aCenter;
layout(location=1) in vec2 aCorner;   // -1..1
layout(location=2) in vec4 aColor;    // rgb, alpha
layout(location=3) in vec4 aInfo;     // half size, turn (radians), look, glow
layout(location=4) in float aSeed;
uniform mat4 uView;
uniform mat4 uProj;
out vec2 vCorner;
out vec4 vColor;
out vec3 vInfo;    // look, glow, seed
void main() {
    vCorner = aCorner;
    vColor = aColor;
    vInfo = vec3(aInfo.z, aInfo.w, aSeed);
    float c = cos(aInfo.y), s = sin(aInfo.y);
    vec4 p = uView * vec4(aCenter, 1.0);
    p.xy += mat2(c, s, -s, c) * aCorner * aInfo.x;
    gl_Position = uProj * p;
}
)";

inline const char* spriteFrag = R"(#version 410 core
in vec2 vCorner;
in vec4 vColor;
in vec3 vInfo;
uniform sampler2D uTex;
uniform bool  uHasTex;
uniform vec3  uLight;     // the scene's light (unlit particles still dim at night)
out vec4 FragColor;
float hash(vec2 p) { vec3 q = fract(vec3(p.xyx) * 0.1031); q += dot(q, q.yzx + 33.33); return fract((q.x + q.y) * q.z); }
float noise(vec2 p) {
    vec2 i = floor(p), f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(hash(i), hash(i + vec2(1, 0)), f.x), mix(hash(i + vec2(0, 1)), hash(i + vec2(1, 1)), f.x), f.y);
}
void main() {
    int look = int(vInfo.x + 0.5);
    float glow = vInfo.y, seed = vInfo.z;
    vec3 col = pow(vColor.rgb, vec3(2.2));
    float d2 = dot(vCorner, vCorner);
    float a;
    if (uHasTex) {
        vec4 t = texture(uTex, vec2(vCorner.x, -vCorner.y) * 0.5 + 0.5);
        col *= pow(t.rgb, vec3(2.2));
        a = t.a;
    } else if (look == 1) {          // smoke: a lumpy, wispy puff
        vec2 q = vCorner * 2.1 + vec2(seed * 9.1, seed * 5.3);
        float n = noise(q) * 0.55 + noise(q * 2.2) * 0.3 + noise(q * 4.5) * 0.15;
        a = pow(max(0.0, 1.0 - d2), 1.5) * (0.45 + 0.9 * n);
        col *= 0.85 + 0.3 * n;
    } else if (look == 2) {          // fire: a soft flame, white-hot in the middle
        vec2 q = vec2(vCorner.x * 1.3, vCorner.y * 0.9 + 0.15);
        float r2 = dot(q, q);
        float n = noise(vCorner * 3.0 + vec2(seed * 7.0, seed * 3.0));
        a = pow(max(0.0, 1.0 - r2), 1.6) * (0.6 + 0.6 * n);
        col = mix(col, vec3(1.0, 0.85, 0.5), pow(max(0.0, 1.0 - r2 * 2.5), 2.0) * 0.35);
    } else if (look == 3) {          // sparkle: a little four-pointed star
        vec2 q = abs(vCorner);
        float star = exp(-q.x * 14.0) * exp(-q.y * 2.2) + exp(-q.y * 14.0) * exp(-q.x * 2.2);
        a = clamp(star + exp(-d2 * 18.0), 0.0, 1.0);
        col = mix(col, vec3(1.0), exp(-d2 * 30.0) * 0.7);
    } else {                         // a soft round glow
        a = pow(max(0.0, 1.0 - d2), 2.0);
    }
    a *= vColor.a;
    if (a < 0.003) discard;
    col *= mix(uLight, vec3(1.25), glow);
    FragColor = vec4(col * a, a * (1.0 - glow));
}
)";

// Highlights, step 1: the highlighted parts' shape on screen. Red = covered, green =
// covered and not behind anything else (compared with the scene's depth).
inline const char* highlightMaskVert = R"(#version 410 core
layout(location=0) in vec3 aPos;
uniform mat4 uViewProj;
uniform mat4 uModel;
void main() { gl_Position = uViewProj * uModel * vec4(aPos, 1.0); }
)";

inline const char* highlightMaskFrag = R"(#version 410 core
uniform sampler2D uDepth;     // the scene's depth
uniform vec2  uSize;          // its size in pixels
uniform vec2  uDepthParams;   // (proj[3][2], proj[2][2]): depth -> distance
uniform bool  uOrtho;
out vec4 FragColor;
float dist(float d) { return uOrtho ? d : uDepthParams.x / (d * 2.0 - 1.0 + uDepthParams.y); }
void main() {
    float scene = texture(uDepth, gl_FragCoord.xy / uSize).r;
    // The part itself wrote that depth, so allow a little slack.
    float a = dist(gl_FragCoord.z), b = dist(scene);
    bool seen = uOrtho ? gl_FragCoord.z <= scene + 0.0005 : a <= b * 1.004 + 0.02;
    FragColor = vec4(1.0, seen ? 1.0 : 0.0, 0.0, 1.0);
}
)";

// Highlights, step 2: fill the shape, and draw an outline just outside it.
inline const char* highlightFrag = R"(#version 410 core
in vec2 vUV;
uniform sampler2D uMask;
uniform vec2  uTexel;         // one pixel of the screen, in uv
uniform bool  uOnTop;         // AlwaysOnTop: the whole shape; else only the parts you can see
uniform vec4  uFill;          // colour, opacity
uniform vec4  uOutline;
out vec4 FragColor;
float cover(vec2 uv) {
    vec2 m = texture(uMask, uv).rg;
    return uOnTop ? m.r : m.g;
}
void main() {
    float c = cover(vUV);
    if (c > 0.5) { FragColor = uFill; return; }
    // Near the edge? Look round in a little circle (about 2.5 pixels).
    float edge = 0.0;
    for (int i = 0; i < 12; ++i) {
        float a = float(i) * 0.5235988;
        vec2 d = vec2(cos(a), sin(a));
        edge = max(edge, cover(vUV + d * uTexel * 1.25));
        edge = max(edge, cover(vUV + d * uTexel * 2.5));
    }
    if (edge < 0.5) discard;
    FragColor = uOutline;
}
)";

// ---------------------------------------------------------------------------
// Post-processing (all fullscreen passes)
// ---------------------------------------------------------------------------

inline const char* fullscreenVert = R"(#version 410 core
out vec2 vUV;
void main() {
    vec2 p = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
    vUV = p;
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
)";

// Ground-truth ambient occlusion from the depth buffer (see Gtao.h for how it works).
inline const char* gtaoFrag = R"(#version 410 core
in vec2 vUV;
uniform sampler2D uDepth;
uniform mat4  uProj;
uniform mat4  uInvProj;
uniform vec2  uTexel;     // one pixel of uDepth
uniform float uRadius;    // how far it looks (studs)
uniform int   uSlices;
uniform int   uSteps;
out float FragAO;
vec3 viewPos(vec2 uv) {
    float d = texture(uDepth, uv).r;
    vec4 p = uInvProj * vec4(uv * 2.0 - 1.0, d * 2.0 - 1.0, 1.0);
    return p.xyz / p.w;
}
// Noise that repeats every 4 pixels with every value different inside a 4 x 4 block,
// so the 4 x 4 blur after this pass takes it all out again.
float noise4(vec2 px, float shift) {
    vec2 q = mod(floor(px), 4.0);
    return fract((q.x * 0.25 + q.y * 0.5625) + shift);
}
void main() {
    float depth = texture(uDepth, vUV).r;
    if (depth >= 1.0) { FragAO = 1.0; return; }
    vec3 P = viewPos(vUV);

    // Normal from neighbouring depths (pick the flatter side to avoid edges).
    vec3 r = viewPos(vUV + vec2(uTexel.x, 0)) - P, l = P - viewPos(vUV - vec2(uTexel.x, 0));
    vec3 u = viewPos(vUV + vec2(0, uTexel.y)) - P, b = P - viewPos(vUV - vec2(0, uTexel.y));
    vec3 dx = abs(r.z) < abs(l.z) ? r : l;
    vec3 dy = abs(u.z) < abs(b.z) ? u : b;
    vec3 N = normalize(cross(dx, dy));
    if (dot(N, -P) < 0.0) N = -N;
    bool flat_ = uProj[3][3] > 0.5;       // a camera with no perspective (Studio's side views)
    vec3 V = flat_ ? vec3(0.0, 0.0, 1.0) : normalize(-P);
    P += N * (0.01 + 0.002 * abs(P.z));   // (lifted a hair off the surface: depth isn't exact)

    // The look-radius on screen (in 0..1 of the picture). Too small to see: skip. Very
    // close to the camera it would cover the whole screen, so it's capped.
    vec2 rUV = uRadius * 0.5 * vec2(uProj[0][0], uProj[1][1]) / (flat_ ? 1.0 : max(-P.z, 1e-3));
    float rPx = rUV.y / uTexel.y;
    if (rPx < 1.5) { FragAO = 1.0; return; }
    rUV *= min(1.0, 96.0 / rPx);

    // Things further away than the radius fade out (so a far wall doesn't darken this).
    float fallRange = 0.6 * uRadius, fallMul = -1.0 / fallRange, fallAdd = (uRadius - fallRange) / fallRange + 1.0;

    float nA = noise4(gl_FragCoord.xy, 0.0), nS = noise4(gl_FragCoord.yx, 0.4375);
    float vis = 0.0;
    for (int i = 0; i < uSlices; ++i) {
        float phi = (float(i) + nA) / float(uSlices) * 3.14159265;
        vec2 om = vec2(cos(phi), sin(phi));
        vec3 dir = vec3(om, 0.0);
        vec3 ortho = dir - dot(dir, V) * V;
        vec3 axis = normalize(cross(dir, V));
        vec3 pn = N - axis * dot(N, axis);
        float pnLen = max(length(pn), 1e-4);
        float cosN = clamp(dot(pn, V) / pnLen, 0.0, 1.0);
        float n = sign(dot(ortho, pn)) * acos(cosN);
        // The lowest a horizon can be: lying on the surface itself.
        float low0 = cos(n + 1.5707963), low1 = cos(n - 1.5707963);
        float hc0 = low0, hc1 = low1;
        for (int j = 0; j < uSteps; ++j) {
            float s = (float(j) + fract(nS + float(i) * 0.618)) / float(uSteps);
            s = s * s + 0.5 / rPx;   // more reads close in, and never on this pixel itself
            vec2 off = s * om * rUV;
            vec3 d0 = viewPos(vUV + off) - P;
            vec3 d1 = viewPos(vUV - off) - P;
            float l0 = length(d0), l1 = length(d1);
            float c0 = mix(low0, dot(d0 / max(l0, 1e-4), V), clamp(l0 * fallMul + fallAdd, 0.0, 1.0));
            float c1 = mix(low1, dot(d1 / max(l1, 1e-4), V), clamp(l1 * fallMul + fallAdd, 0.0, 1.0));
            hc0 = max(hc0, c0);
            hc1 = max(hc1, c1);
        }
        float h0 = n + max(-acos(clamp(hc1, -1.0, 1.0)) - n, -1.5707963);
        float h1 = n + min( acos(clamp(hc0, -1.0, 1.0)) - n,  1.5707963);
        float sinN = sin(n);
        float a0 = (cosN + 2.0 * h0 * sinN - cos(2.0 * h0 - n)) * 0.25;
        float a1 = (cosN + 2.0 * h1 * sinN - cos(2.0 * h1 - n)) * 0.25;
        vis += pnLen * (a0 + a1);
    }
    // (A little deeper than the plain maths says: it only sees what's on screen and
    // within its radius, so it always lets in a bit too much.)
    FragAO = pow(clamp(vis / float(uSlices), 0.0, 1.0), 1.8);
}
)";

// Smooths the GTAO picture over 4 x 4 pixels (which takes its noise pattern out), but
// never across an edge: a pixel much nearer or further away doesn't count.
inline const char* gtaoBlurFrag = R"(#version 410 core
in vec2 vUV;
uniform sampler2D uAO;
uniform sampler2D uDepth;
uniform mat4  uInvProj;
uniform vec2  uTexel;     // one pixel of uAO
uniform bool  uWithDist;  // also keep how far each pixel is from the camera (g), for the next frame's lit shader
out vec4 FragAO;
float viewZ(vec2 uv) {
    float d = texture(uDepth, uv).r;
    vec4 p = uInvProj * vec4(0.0, 0.0, d * 2.0 - 1.0, 1.0);
    return -p.z / p.w;
}
void main() {
    float z0 = viewZ(vUV);
    // How far apart counts as "the same surface": more on a floor seen at a low angle,
    // where the pixel next door is much further away but still the same floor.
    float tol = 0.02 * z0 + 0.03 + 3.0 * fwidth(z0);
    float sum = 0.0, wsum = 0.0;
    for (int y = -2; y <= 1; ++y)
        for (int x = -2; x <= 1; ++x) {
            vec2 uv = vUV + vec2(float(x), float(y)) * uTexel;
            float w = max(0.0, 1.0 - abs(viewZ(uv) - z0) / tol) + 1e-4;
            sum += texture(uAO, uv).r * w;
            wsum += w;
        }
    float dist = 0.0;
    if (uWithDist) {
        float d = texture(uDepth, vUV).r;
        vec4 p = uInvProj * vec4(vUV * 2.0 - 1.0, d * 2.0 - 1.0, 1.0);
        dist = d >= 1.0 ? 60000.0 : length(p.xyz / p.w);
    }
    FragAO = vec4(sum / wsum, dist, 0.0, 1.0);
}
)";

// Bloom: keep only the bright parts.
inline const char* bloomPrefilterFrag = R"(#version 410 core
in vec2 vUV;
uniform sampler2D uSrc;
uniform float uThreshold;
uniform vec2  uTexel;     // one pixel of uSrc
out vec4 FragColor;
// Four pixels averaged, each weighted by 1 / (1 + its brightness) (the "Karis average",
// Call of Duty: Advanced Warfare): one tiny, very bright pixel (a glint) can't make a
// big blob of glow that pops on and off as it moves.
void main() {
    vec3 a = texture(uSrc, vUV + uTexel * vec2(-0.5, -0.5)).rgb, b = texture(uSrc, vUV + uTexel * vec2(0.5, -0.5)).rgb;
    vec3 d = texture(uSrc, vUV + uTexel * vec2(-0.5, 0.5)).rgb, e = texture(uSrc, vUV + uTexel * vec2(0.5, 0.5)).rgb;
    float wa = 1.0 / (1.0 + max(a.r, max(a.g, a.b))), wb = 1.0 / (1.0 + max(b.r, max(b.g, b.b)));
    float wd = 1.0 / (1.0 + max(d.r, max(d.g, d.b))), we = 1.0 / (1.0 + max(e.r, max(e.g, e.b)));
    vec3 c = (a * wa + b * wb + d * wd + e * we) / (wa + wb + wd + we);
    float br = max(c.r, max(c.g, c.b));
    float soft = clamp(br - uThreshold + 0.5, 0.0, 1.0);
    soft = soft * soft * 0.5;
    float contrib = max(soft, br - uThreshold) / max(br, 1e-4);
    FragColor = vec4(min(c * contrib, vec3(60.0)), 1.0);
}
)";

inline const char* bloomDownFrag = R"(#version 410 core
in vec2 vUV;
uniform sampler2D uSrc;
uniform vec2 uTexel;     // of the source
out vec4 FragColor;
// 13 reads in overlapping boxes (Jimenez, Call of Duty: Advanced Warfare, 2014): each
// smaller copy is a smooth blur of the last one, so bright things don't flicker or turn
// into squares as they move by less than a pixel.
vec3 tap(float x, float y) { return texture(uSrc, vUV + uTexel * vec2(x, y)).rgb; }
void main() {
    vec3 corners = tap(-2.0, -2.0) + tap(2.0, -2.0) + tap(-2.0, 2.0) + tap(2.0, 2.0);
    vec3 sides   = tap(0.0, -2.0) + tap(-2.0, 0.0) + tap(2.0, 0.0) + tap(0.0, 2.0);
    vec3 inner   = tap(-1.0, -1.0) + tap(1.0, -1.0) + tap(-1.0, 1.0) + tap(1.0, 1.0);
    FragColor = vec4(tap(0.0, 0.0) * 0.125 + corners * 0.03125 + sides * 0.0625 + inner * 0.125, 1.0);
}
)";

inline const char* bloomUpFrag = R"(#version 410 core
in vec2 vUV;
uniform sampler2D uSrc;
uniform vec2 uTexel;
out vec4 FragColor;
void main() {
    // 3x3 tent filter.
    vec3 s = texture(uSrc, vUV).rgb * 4.0;
    s += texture(uSrc, vUV + uTexel * vec2(-1, 0)).rgb * 2.0;
    s += texture(uSrc, vUV + uTexel * vec2( 1, 0)).rgb * 2.0;
    s += texture(uSrc, vUV + uTexel * vec2(0, -1)).rgb * 2.0;
    s += texture(uSrc, vUV + uTexel * vec2(0,  1)).rgb * 2.0;
    s += texture(uSrc, vUV + uTexel * vec2(-1, -1)).rgb;
    s += texture(uSrc, vUV + uTexel * vec2( 1, -1)).rgb;
    s += texture(uSrc, vUV + uTexel * vec2(-1,  1)).rgb;
    s += texture(uSrc, vUV + uTexel * vec2( 1,  1)).rgb;
    FragColor = vec4(s / 16.0, 1.0);
}
)";

// SunRaysEffect: light streaming out from the sun past whatever is in front of it.
// Small (a quarter of the screen): each pixel walks toward the sun and adds up how
// much open, bright sky it passes.
inline const char* sunRaysFrag = R"(#version 410 core
in vec2 vUV;
uniform sampler2D uHdr;
uniform sampler2D uDepth;
uniform vec2  uSun;          // where the sun is on screen (0..1, can be off it)
uniform float uSpread;       // how much of the way to the sun each pixel looks (0..1)
uniform float uStrength;
uniform float uAspect;       // width / height
uniform int   uSamples;
out vec4 FragColor;
float skyLight(vec2 uv) {
    if (uv.x < 0.0 || uv.y < 0.0 || uv.x > 1.0 || uv.y > 1.0) return 0.0;
    if (texture(uDepth, uv).r < 0.9999) return 0.0;              // something solid
    // Open sky round the sun (clouds in front of it dim it a little).
    vec3 c = texture(uHdr, uv).rgb;
    float l = dot(c, vec3(0.2126, 0.7152, 0.0722));
    vec2 d = (uv - uSun) * vec2(uAspect, 1.0);
    return (0.3 + 0.7 * clamp(l * 0.25, 0.0, 1.0)) * exp(-dot(d, d) * 10.0);
}
void main() {
    vec2 step = (uSun - vUV) * (0.15 + 0.85 * uSpread) / float(uSamples);
    // Each pixel starts a little further along (no stripes from the steps).
    vec3 hq = fract(vec3(gl_FragCoord.xyx) * 0.1031); hq += dot(hq, hq.yzx + 33.33);
    vec2 p = vUV + step * fract((hq.x + hq.y) * hq.z);
    float sum = 0.0, w = 1.0;
    for (int i = 0; i < 64; ++i) {
        if (i >= uSamples) break;
        sum += skyLight(p) * w;
        w *= 0.965;
        p += step;
    }
    FragColor = vec4(sum / float(uSamples) * uStrength, 0.0, 0.0, 1.0);
}
)";

// Eyes adjusting (Lighting.AutoExposure): how bright the picture is on average (the log
// average of a grid over the middle of the screen), blended into the 1x1 target a bit
// each frame (the alpha), so the eyes take a few seconds to get used to it.
inline const char* lumFrag = R"(#version 410 core
in vec2 vUV;
uniform sampler2D uHdr;
uniform float uRate;
out vec4 FragColor;
void main() {
    float s = 0.0;
    for (int y = 0; y < 12; ++y)
        for (int x = 0; x < 12; ++x) {
            vec2 uv = 0.1 + (vec2(float(x), float(y)) + 0.5) / 12.0 * 0.8;
            vec3 c = texture(uHdr, uv).rgb;
            s += log(max(dot(c, vec3(0.2126, 0.7152, 0.0722)), 1e-4));
        }
    FragColor = vec4(exp(s / 144.0), 0.0, 0.0, uRate);
}
)";

// Motion blur (Lighting.MotionBlur): where each pixel was on screen last frame (from its
// depth and last frame's camera), smeared along the way it moved. Turning the camera fast
// blurs; standing still is sharp.
inline const char* motionBlurFrag = R"(#version 410 core
in vec2 vUV;
uniform sampler2D uHdr;
uniform sampler2D uDepth;
uniform mat4  uInvViewProj;
uniform mat4  uPrevViewProj;
uniform float uAmount;
out vec4 FragColor;
void main() {
    float d = texture(uDepth, vUV).r;
    vec4 world = uInvViewProj * vec4(vUV * 2.0 - 1.0, min(d, 0.9999) * 2.0 - 1.0, 1.0);
    world /= world.w;
    vec4 prev = uPrevViewProj * world;
    vec2 was = prev.xy / max(prev.w, 1e-4) * 0.5 + 0.5;
    vec2 vel = (vUV - was) * uAmount;
    float len = length(vel);
    if (len > 0.04) vel *= 0.04 / len;
    if (len < 0.0008) { FragColor = vec4(texture(uHdr, vUV).rgb, 1.0); return; }
    vec3 c = vec3(0.0);
    for (int i = 0; i < 10; ++i) c += texture(uHdr, vUV + vel * (float(i) / 9.0 - 0.5)).rgb;
    FragColor = vec4(c / 10.0, 1.0);
}
)";

// Final image: AO, bloom, exposure, filmic tone mapping, colour grading.
inline const char* compositeFrag = R"(#version 410 core
in vec2 vUV;
uniform sampler2D uHdr;
uniform sampler2D uBloom;
uniform sampler2D uAO;
uniform bool  uUseBloom;
uniform bool  uUseAO;
uniform bool  uPost;
uniform vec2  uAOTexel;
uniform float uExposure;
uniform bool  uAutoExp;      // eyes adjusting: how bright it's been lately (uLum) sets the exposure
uniform sampler2D uLum;
uniform float uLumKey;
uniform float uBloomIntensity;
uniform float uAOIntensity;
uniform float uContrast;
uniform float uSaturation;
uniform float uVignette;
uniform vec3  uTint;
uniform bool  uLumaAlpha;   // store luma in alpha for the FXAA pass
uniform float uSharpen;     // after the temporal upscaler: how much to sharpen (0 = none)
// Underwater (the camera is in water): the view wobbles, and the further away
// something is the more the water hides it, red first (Beer's law), fading into
// the water's own colour.
uniform bool  uUnderwater;
uniform sampler2D uDepth;
uniform vec2  uDepthParams;    // proj[3][2], proj[2][2]: distance from the depth picture
uniform bool  uOrthoDepth;     // ...for an orthographic camera (depth is already even)
uniform vec3  uWaterSigma;     // how much each colour fades per stud
uniform vec3  uWaterFog;       // the colour far-away things fade into
uniform float uTime;
uniform mat4  uInvViewProj;    // (underwater: where each pixel is, for caustics)
uniform float uWaterTop;       // the surface above the camera
uniform float uCaustics;       // how strong the sun's caustics are down here
uniform float uDrip;           // just surfaced: water running down the screen (1 .. 0)
// Screen effects (Lighting / Camera): BlurEffect and DepthOfFieldEffect mix in blurrier
// copies of the picture (uBlur1..4, each about twice as blurry), SunRaysEffect adds
// light streaks (uRays), ColorCorrectionEffect changes the finished colours.
uniform bool  uBlurOn;
uniform sampler2D uBlur1, uBlur2, uBlur3, uBlur4;
uniform float uBlurLevel;      // BlurEffect: 0 = sharp .. 4 = the blurriest copy
uniform bool  uDof;
uniform vec4  uDofParams;      // FocusDistance, InFocusRadius, NearIntensity, FarIntensity
uniform bool  uRaysOn;
uniform sampler2D uRays;
uniform vec3  uRaysColor;
uniform bool  uGrade;
uniform int   uColorBlind;     // Settings > Accessibility: 0 off, 1 protanopia, 2 deuteranopia, 3 tritanopia
uniform vec4  uGradeParams;    // Brightness, Contrast (1 = same), Saturation (1 = same), unused
uniform int   uToneMapper;     // Lighting.ToneMapper: 0 AgX, 1 ACES, 2 Neutral
uniform vec3  uGradeTint;
out vec4 FragColor;

vec3 blurAt(vec2 uv, float lv) {
    // Between two neighbouring copies, so the blur grows smoothly.
    vec3 a, b;
    float f = fract(lv);
    if (lv < 1.0)      { a = texture(uHdr, uv).rgb;   b = texture(uBlur1, uv).rgb; }
    else if (lv < 2.0) { a = texture(uBlur1, uv).rgb; b = texture(uBlur2, uv).rgb; }
    else if (lv < 3.0) { a = texture(uBlur2, uv).rgb; b = texture(uBlur3, uv).rgb; }
    else if (lv < 4.0) { a = texture(uBlur3, uv).rgb; b = texture(uBlur4, uv).rgb; }
    else               { a = texture(uBlur4, uv).rgb; b = a; }
    return mix(a, b, f);
}

float causticsAt(vec2 x, float t) {
    float c = 0.0;
    for (int i = 0; i < 3; ++i) {
        float k = 1.0 + 0.6 * float(i);
        vec2 q = x * k + vec2(t * 0.35, -t * 0.27) * k;
        q += 0.7 * vec2(sin(q.y * 1.3 + t * 0.9), sin(q.x * 1.1 - t * 0.8));
        c += pow(1.0 - abs(sin(q.x) * sin(q.y)), 8.0);
    }
    return c / 3.0;
}
float h21(vec2 p) { vec3 q = fract(vec3(p.xyx) * 0.1031); q += dot(q, q.yzx + 33.33); return fract((q.x + q.y) * q.z); }
// Drops of water sliding down the screen after coming up for air: how much each pixel
// is bent (xy) and how much drop is there (z).
vec3 screenDrops(vec2 uv, float t) {
    vec3 r = vec3(0.0);
    for (int layer = 0; layer < 2; ++layer) {
        vec2 grid = vec2(10.0, 4.0) * (1.0 + float(layer) * 0.7);
        vec2 st = uv * grid;
        vec2 id = floor(st);
        float h = h21(id + float(layer) * 17.0);
        if (h < 0.4) continue;                                   // not every cell has a drop
        float x = fract(st.x) - 0.5 - (h - 0.5) * 0.5;
        float y = fract(st.y + t * (0.15 + h * 0.35) + h * 7.0) - 0.5;
        float d = length(vec2(x * 1.6, y));
        float drop = smoothstep(0.2, 0.1, d);
        float trail = smoothstep(0.05, 0.015, abs(x)) * smoothstep(-0.02, 0.45, y) * 0.35;
        r.xy += vec2(x, y) * drop * 0.9 / grid + vec2(x, 0.0) * trail * 0.4 / grid;
        r.z = max(r.z, max(drop, trail));
    }
    return r;
}

vec3 aces(vec3 x) {
    const float a = 2.51, b = 0.03, c = 2.43, d = 0.59, e = 0.14;
    return clamp((x * (a * x + b)) / (x * (c * x + d) + e), 0.0, 1.0);
}
// AgX (T. Sobotka; this fit by B. Wrensch): squeezes light in log space after mixing the
// colours a little towards each other, so very bright colours fade to white the way film
// and cameras do instead of turning into flat neon. Gives linear light back (the next
// step makes it sRGB). The 1.33 lines mid grey up with the old ACES look.
vec3 agx(vec3 v) {
    const mat3 inMat = mat3(0.842479062253094, 0.0423282422610123, 0.0423756549057051,
                            0.0784335999999992, 0.878468636469772, 0.0784336,
                            0.0792237451477643, 0.0791661274605434, 0.879142973793104);
    const mat3 outMat = mat3(1.19687900512017, -0.0528968517574562, -0.0529716355144438,
                             -0.0980208811401368, 1.15190312990417, -0.0980434501171241,
                             -0.0990297440797205, -0.0989611768448433, 1.15107367264116);
    const float lo = -12.47393, hi = 4.026069;
    v = inMat * (v * 1.33);
    v = (clamp(log2(max(v, vec3(1e-10))), lo, hi) - lo) / (hi - lo);
    vec3 x2 = v * v, x4 = x2 * x2;
    v = 15.5 * x4 * x2 - 40.14 * x4 * v + 31.96 * x4 - 6.868 * x2 * v + 0.4298 * x2 + 0.1191 * v - 0.00232;
    // A little "punch" (AgX's look step): plain AgX is flat and greyish; this gives back
    // contrast and colour without the neon of ACES.
    v = pow(max(v, vec3(0.0)), vec3(1.2));
    float luma = dot(v, vec3(0.2126, 0.7152, 0.0722));
    v = luma + 1.25 * (v - luma);
    return pow(max(outMat * v, vec3(0.0)), vec3(2.2));
}
// Khronos PBR Neutral: leaves colours alone below a bright level, then rolls only the
// highlights off (towards white), so a red car stays exactly that red.
vec3 neutralTone(vec3 c) {
    c *= 1.7;
    const float start = 0.76, desat = 0.15;
    float x = min(c.r, min(c.g, c.b));
    c -= x < 0.08 ? x - 6.25 * x * x : 0.04;
    float peak = max(c.r, max(c.g, c.b));
    if (peak < start) return c;
    const float d = 1.0 - start;
    float newPeak = 1.0 - d * d / (peak + d - start);
    c *= newPeak / peak;
    float g = 1.0 - 1.0 / (desat * (peak - newPeak) + 1.0);
    return mix(c, vec3(newPeak), g);
}
vec3 toneMap(vec3 c) {
    if (uToneMapper == 1) return aces(c);
    if (uToneMapper == 2) return clamp(neutralTone(c), 0.0, 1.0);
    return clamp(agx(c), 0.0, 1.0);
}

void main() {
    vec2 uv = vUV;
    vec3 drops = vec3(0.0);
    if (uDrip > 0.0) { drops = screenDrops(vUV, uTime) * uDrip; uv += drops.xy; }
    if (uUnderwater)
        uv += vec2(sin(vUV.y * 28.0 + uTime * 1.9), cos(vUV.x * 23.0 + uTime * 1.6)) * 0.0022;
    vec3 c;
    if (uUnderwater) {
        float ndc = texture(uDepth, uv).r * 2.0 - 1.0;
        float dist = ndc > 0.9999 ? 1e4 : uOrthoDepth ? (uDepthParams.x - ndc) / uDepthParams.y : uDepthParams.x / (ndc + uDepthParams.y);
        // Things further away go blurry, and the colours split a little at the edges of
        // the view (like looking through a diving mask).
        float blur = clamp(dist * 0.00035, 0.0, 0.004);
        vec2 ca = (uv - 0.5) * 0.006;
        c = vec3(0.0);
        const vec2 taps[5] = vec2[](vec2(0.0), vec2(1.0, 1.0), vec2(-1.0, 1.0), vec2(1.0, -1.0), vec2(-1.0, -1.0));
        for (int i = 0; i < 5; ++i) {
            vec2 o = taps[i] * blur;
            c += vec3(texture(uHdr, uv + o + ca).r, texture(uHdr, uv + o).g, texture(uHdr, uv + o - ca).b);
        }
        c /= 5.0;
        // Caustics on everything down here: where is this pixel in the world?
        if (ndc < 0.9999 && uCaustics > 0.0) {
            vec4 wp = uInvViewProj * vec4(uv * 2.0 - 1.0, ndc, 1.0);
            wp /= wp.w;
            if (wp.y < uWaterTop)
                c *= 1.0 + causticsAt(wp.xz * 1.4, uTime) * uCaustics * exp(-(uWaterTop - wp.y) * 0.12);
        }
        vec3 keep = exp(-min(dist, 400.0) * uWaterSigma);
        c = c * keep + uWaterFog * (1.0 - keep);
    } else {
        c = texture(uHdr, uv).rgb;
        if (uSharpen > 0.0) {
            // Sharpen what the upscaler made: push each pixel away from its neighbours, but
            // never past the brightest / darkest of them (so no bright halos on edges).
            vec2 t = 1.0 / vec2(textureSize(uHdr, 0));
            vec3 n = texture(uHdr, uv + vec2(0.0, t.y)).rgb, s = texture(uHdr, uv - vec2(0.0, t.y)).rgb;
            vec3 e = texture(uHdr, uv + vec2(t.x, 0.0)).rgb, w = texture(uHdr, uv - vec2(t.x, 0.0)).rgb;
            vec3 lo = min(c, min(min(n, s), min(e, w))), hi = max(c, max(max(n, s), max(e, w)));
            c = clamp(c + (4.0 * c - n - s - e - w) * uSharpen * 0.25, lo, hi);
        }
    }
    if (uBlurOn) {
        float lv = uBlurLevel;
        if (uDof) {
            float ndc = texture(uDepth, uv).r * 2.0 - 1.0;
            float dist = ndc > 0.9999 ? 1e4 : uOrthoDepth ? (uDepthParams.x - ndc) / uDepthParams.y : uDepthParams.x / (ndc + uDepthParams.y);
            float nearEdge = uDofParams.x - uDofParams.y, farEdge = uDofParams.x + uDofParams.y;
            float farK = clamp((dist - farEdge) / max(farEdge, 20.0), 0.0, 1.0) * uDofParams.w;
            float nearK = nearEdge > 0.0 ? clamp((nearEdge - dist) / max(nearEdge, 1.0), 0.0, 1.0) * uDofParams.z : 0.0;
            lv = max(lv, max(farK, nearK) * 3.5);
        }
        if (lv > 0.001) c = blurAt(uv, min(lv, 4.0));
    }
    if (uRaysOn) {   // (smoothed a little: it was worked out small)
        vec2 rt = 1.0 / vec2(textureSize(uRays, 0));
        float r = texture(uRays, vUV + rt * vec2(-0.75, -0.75)).r + texture(uRays, vUV + rt * vec2(0.75, -0.75)).r +
                  texture(uRays, vUV + rt * vec2(-0.75, 0.75)).r + texture(uRays, vUV + rt * vec2(0.75, 0.75)).r;
        c += r * 0.25 * uRaysColor;
    }
    c *= 1.0 + drops.z * 0.12;   // (the drops catch the light a little)
    if (uUseAO) {
        float ao = 0.0;
        ao += texture(uAO, vUV + uAOTexel * vec2(-1.5, -1.5)).r;
        ao += texture(uAO, vUV + uAOTexel * vec2( 1.5, -1.5)).r;
        ao += texture(uAO, vUV + uAOTexel * vec2(-1.5,  1.5)).r;
        ao += texture(uAO, vUV + uAOTexel * vec2( 1.5,  1.5)).r;
        ao *= 0.25;
        // Corners lose soft light, but a bright colour bounces some back in (so a white
        // corner doesn't go as grey as a dark one).
        vec3 alb = clamp(c / (1.0 + c), 0.0, 0.9);
        vec3 aoc = max(vec3(ao), ((ao * (2.0404 * alb - 0.3324) + (-4.7951 * alb + 0.6417)) * ao + (2.7552 * alb + 0.6903)) * ao);
        c *= mix(vec3(1.0), aoc, clamp(uAOIntensity, 0.0, 2.0) * 0.85);
    }
    if (uUseBloom) c += texture(uBloom, vUV).rgb * uBloomIntensity * 0.15;
    c *= uExposure;
    if (uAutoExp) {   // gently (night stays night): dark places brighten up to 1.3x, glare dims to 0.75x
        float lum = max(texture(uLum, vec2(0.5)).r, 1e-4);
        c *= clamp(pow(uLumKey / lum, 0.5), 0.75, 1.3);
    }

    if (uPost) {
        c = toneMap(c);
        c = pow(c, vec3(1.0 / 2.2));
        c = (c - 0.5) * uContrast + 0.5;
        float l = dot(c, vec3(0.2126, 0.7152, 0.0722));
        c = mix(vec3(l), c, uSaturation) * uTint;
        float v = length(vUV - 0.5) * 1.41421;
        c *= 1.0 - (uVignette + (uUnderwater ? 0.35 : 0.0)) * smoothstep(0.35, 1.1, v);
    } else {
        c = pow(clamp(c, 0.0, 1.0), vec3(1.0 / 2.2));
    }
    if (uGrade) {   // ColorCorrectionEffect(s)
        c = clamp(c + uGradeParams.x, 0.0, 1.0);
        c = (c - 0.5) * uGradeParams.y + 0.5;
        float gl = dot(c, vec3(0.2126, 0.7152, 0.0722));
        c = mix(vec3(gl), c, uGradeParams.z) * uGradeTint;
    }
    if (uColorBlind > 0) {
        // Daltonize: work out what someone with that colour blindness sees (Machado 2009), and move
        // the colour difference they'd miss into colours they can tell apart.
        vec3 r0, r1, r2;
        if (uColorBlind == 1)      { r0 = vec3(0.152286, 1.052583, -0.204868); r1 = vec3(0.114503, 0.786281, 0.099216); r2 = vec3(-0.003882, -0.048116, 1.051998); }
        else if (uColorBlind == 2) { r0 = vec3(0.367322, 0.860646, -0.227968); r1 = vec3(0.280085, 0.672501, 0.047413); r2 = vec3(-0.011820, 0.042940, 0.968881); }
        else                       { r0 = vec3(1.255528, -0.076749, -0.178779); r1 = vec3(-0.078411, 0.930809, 0.147602); r2 = vec3(0.004733, 0.691367, 0.303900); }
        vec3 seen = vec3(dot(r0, c), dot(r1, c), dot(r2, c));
        vec3 lost = c - seen;
        vec3 shift = uColorBlind == 3 ? vec3(lost.r + 0.7 * lost.b, lost.g + 0.7 * lost.b, 0.0)
                                      : vec3(0.0, 0.7 * lost.r + lost.g, 0.7 * lost.r + lost.b);
        c = c + shift;
    }
    // Dither: the picture ends up with only 256 steps per colour, which shows as stripes
    // in smooth gradients (sky, fog, dark rooms). A tiny bit of noise (triangle-shaped,
    // +-1 step, different every frame) hides them without looking noisy (Gjoel, INSIDE).
    {
        vec3 q1 = fract(vec3(gl_FragCoord.xyx + fract(uTime * 7.31) * 97.0) * 0.1031); q1 += dot(q1, q1.yzx + 33.33);
        vec3 q2 = fract(vec3(gl_FragCoord.yxy + fract(uTime * 3.17) * 89.0) * 0.1033); q2 += dot(q2, q2.yzx + 33.33);
        float n = fract((q1.x + q1.y) * q1.z) + fract((q2.x + q2.y) * q2.z) - 1.0;
        c += n / 255.0;
    }
    c = clamp(c, 0.0, 1.0);
    FragColor = vec4(c, uLumaAlpha ? dot(c, vec3(0.299, 0.587, 0.114)) : 1.0);
}
)";

inline const char* fxaaFrag = R"(#version 410 core
in vec2 vUV;
uniform sampler2D uSrc;
uniform vec2 uTexel;
out vec4 FragColor;
void main() {
    vec3 rgbNW = texture(uSrc, vUV + vec2(-1, -1) * uTexel).rgb;
    vec3 rgbNE = texture(uSrc, vUV + vec2( 1, -1) * uTexel).rgb;
    vec3 rgbSW = texture(uSrc, vUV + vec2(-1,  1) * uTexel).rgb;
    vec3 rgbSE = texture(uSrc, vUV + vec2( 1,  1) * uTexel).rgb;
    vec3 rgbM  = texture(uSrc, vUV).rgb;
    vec3 lw = vec3(0.299, 0.587, 0.114);
    float lNW = dot(rgbNW, lw), lNE = dot(rgbNE, lw), lSW = dot(rgbSW, lw), lSE = dot(rgbSE, lw);
    float lM = dot(rgbM, lw);
    float lMin = min(lM, min(min(lNW, lNE), min(lSW, lSE)));
    float lMax = max(lM, max(max(lNW, lNE), max(lSW, lSE)));

    vec2 dir = vec2(-((lNW + lNE) - (lSW + lSE)), ((lNW + lSW) - (lNE + lSE)));
    float reduce = max((lNW + lNE + lSW + lSE) * (0.25 / 8.0), 1.0 / 128.0);
    float rcpMin = 1.0 / (min(abs(dir.x), abs(dir.y)) + reduce);
    dir = clamp(dir * rcpMin, vec2(-8.0), vec2(8.0)) * uTexel;

    vec3 a = 0.5 * (texture(uSrc, vUV + dir * (1.0 / 3.0 - 0.5)).rgb +
                    texture(uSrc, vUV + dir * (2.0 / 3.0 - 0.5)).rgb);
    vec3 b = a * 0.5 + 0.25 * (texture(uSrc, vUV + dir * -0.5).rgb +
                               texture(uSrc, vUV + dir *  0.5).rgb);
    float lB = dot(b, lw);
    FragColor = vec4((lB < lMin || lB > lMax) ? a : b, 1.0);
}
)";

// ---------------------------------------------------------------------------
// Real liquid (Liquid.cpp), drawn the way film and Blender previews do it in
// real time: the drops are splatted as little spheres into a depth picture,
// which is smoothed until they melt into one surface; then that surface is lit
// with reflections of the sky, the scene bent through it and deeper = bluer.
// ---------------------------------------------------------------------------

inline const char* fluidVert = R"(#version 410 core
layout(location=0) in vec4 aDrop;   // position, w (kind x 4096 + neighbours x 64 + speed)
layout(location=1) in vec4 aShape;  // the axis it's squashed along, and how much (1 = round)
uniform mat4  uView;
uniform mat4  uProj;
uniform float uPointScale;
uniform float uRadius;
uniform vec3  uFluidColor[16];      // each kind of liquid's colour
uniform float uRenderDist;          // drops further away than this aren't drawn (0 = no limit)
out vec3  vCenter;
out float vSpeed;
out float vRadius;
out vec3  vColor;
out vec3  vAxis;     // (view space)
out float vFlat;     // radius along the axis, as a fraction
out float vLong;     // radius across it, as a fraction
void main() {
    vec4 vp = uView * vec4(aDrop.xyz, 1.0);
    vCenter = vp.xyz;
    // Squashed along its axis (a flat disc along a surface or a film on the floor),
    // and wider across it, so the discs overlap into one smooth sheet.
    float l = length(aShape.xyz);
    vAxis = l > 1e-4 ? mat3(uView) * (aShape.xyz / l) : vec3(0.0, 1.0, 0.0);
    vFlat = clamp(aShape.w, 0.2, 1.0);
    vLong = min(1.7, inversesqrt(vFlat));
    // w = kind of liquid x 4096 + neighbours x 64 + speed. A drop on its own is a
    // little droplet; one among others is drawn full size so they all melt into one surface.
    float kind = floor(aDrop.w / 4096.0);
    float rest = aDrop.w - kind * 4096.0;
    float nearby = floor(rest / 64.0);
    vSpeed = rest - nearby * 64.0;
    vColor = uFluidColor[int(clamp(kind, 0.0, 15.0))];
    vRadius = uRadius * mix(0.5, 1.0, clamp(nearby / 5.0, 0.0, 1.0));
    // The sprite sits at the drop's nearest possible depth (pulled towards the camera
    // along its own line of sight, so it stays in the same spot on the screen). The
    // real depth worked out per pixel is never nearer than that, so the graphics card
    // can skip pixels already covered by nearer liquid before running the drop's
    // maths (see "depth_greater" in the depth pass): much less work where lots of
    // drops overlap, like riding down a water slide.
    float reach = vRadius * vLong;
    float k = -vp.z > 0.12 ? max(-vp.z - reach, 0.12) / -vp.z : 1.0;
    gl_Position = uProj * vec4(vp.xyz * k, 1.0);
    gl_PointSize = clamp(2.1 * vRadius * vLong * uPointScale / max(0.05, -vp.z), 1.0, 256.0);
    if (uRenderDist > 0.0 && -vp.z > uRenderDist) gl_Position = vec4(2.0, 2.0, 2.0, 1.0);   // too far: skipped
}
)";

// Where the ray through this pixel goes into and out of the drop (a squashed ball),
// in view space: hit = ray * t0 .. ray * t1. For the drop passes below.
inline const char* fluidRay = R"(
bool hitDrop(out vec3 ray, out float t0, out float t1) {
    vec2 ndc = gl_FragCoord.xy * uTexel * 2.0 - 1.0;
    ray = normalize(vec3(ndc.x / uProj[0][0], ndc.y / uProj[1][1], -1.0));
    // Stretch space so the drop becomes a ball of radius 1, and hit that.
    float ia = 1.0 / (vRadius * vLong), ib = 1.0 / (vRadius * vFlat);
    vec3 oc = -vCenter;
    vec3 o2 = oc * ia + vAxis * (dot(oc, vAxis) * (ib - ia));
    vec3 d2 = ray * ia + vAxis * (dot(ray, vAxis) * (ib - ia));
    float A = dot(d2, d2), B = dot(o2, d2), C = dot(o2, o2) - 1.0;
    float disc = B * B - A * C;
    if (disc < 0.0) return false;
    float s = sqrt(disc);
    t0 = (-B - s) / A;
    t1 = (-B + s) / A;
    return t1 > 0.0;
}
)";

// Pass 1: how far away the nearest liquid is (in each pixel).
inline const char* fluidDepthFrag = R"(#version 410 core
#ifndef GL_ES
#extension GL_ARB_conservative_depth : enable
#endif
#ifdef GL_ARB_conservative_depth
layout(depth_greater) out float gl_FragDepth;
#endif
in vec3  vCenter;
in float vSpeed;
in float vRadius;
in vec3  vColor;
in vec3  vAxis;
in float vFlat;
in float vLong;
uniform mat4  uProj;
uniform sampler2D uSceneDepth;
uniform vec2  uTexel;
out vec4 FragColor;
#pragma gb_fluidray
void main() {
    vec3 ray; float t0, t1;
    if (!hitDrop(ray, t0, t1)) discard;
    vec3 pos = ray * max(t0, 0.0);
    vec4 clip = uProj * vec4(pos, 1.0);
    float z = clip.z / clip.w * 0.5 + 0.5;
    if (z > texture(uSceneDepth, gl_FragCoord.xy * uTexel).r) discard;   // behind something solid
    gl_FragDepth = z;
    FragColor = vec4(-pos.z, 0.0, 0.0, 1.0);
}
)";

// Pass 2: how much liquid there is along each pixel (added up), and how fast it's going.
inline const char* fluidThickFrag = R"(#version 410 core
in vec3  vCenter;
in float vSpeed;
in float vRadius;
in vec3  vColor;
in vec3  vAxis;
in float vFlat;
in float vLong;
uniform mat4  uProj;
uniform sampler2D uSceneDepth;
uniform vec2  uTexel;
out vec4 FragColor;
#pragma gb_fluidray
void main() {
    vec3 ray; float t0, t1;
    if (!hitDrop(ray, t0, t1)) discard;
    vec4 clip = uProj * vec4(ray * max(0.5 * (t0 + t1), 0.0), 1.0);
    if (clip.z / clip.w * 0.5 + 0.5 > texture(uSceneDepth, gl_FragCoord.xy * uTexel).r) discard;
    float t = (t1 - max(t0, 0.0)) * 0.6;   // how much water this drop puts along the ray (drops overlap)
    FragColor = vec4(t, vSpeed * t, t, 1.0);
}
)";

// Pass 2b (more than one kind of liquid): the colour along each pixel, weighted
// by how much of each liquid there is.
inline const char* fluidColorFrag = R"(#version 410 core
in vec3  vCenter;
in float vSpeed;
in float vRadius;
in vec3  vColor;
in vec3  vAxis;
in float vFlat;
in float vLong;
uniform mat4  uProj;
uniform sampler2D uSceneDepth;
uniform vec2  uTexel;
out vec4 FragColor;
#pragma gb_fluidray
void main() {
    vec3 ray; float t0, t1;
    if (!hitDrop(ray, t0, t1)) discard;
    vec4 clip = uProj * vec4(ray * max(0.5 * (t0 + t1), 0.0), 1.0);
    if (clip.z / clip.w * 0.5 + 0.5 > texture(uSceneDepth, gl_FragCoord.xy * uTexel).r) discard;
    float t = (t1 - max(t0, 0.0)) * 0.6;
    FragColor = vec4(vColor * t, t);
}
)";

// Pass 3: smooth the depth so the drops become one surface, keeping the edges
// sharp. An "a-trous" filter: a small 5x5 blur run several times with the gaps
// between its samples doubling each time (1, 2, 4, 8...), so it smooths a wide
// area without skipping any bumps. Nearby depths are averaged, but one far in
// front or behind (another stream) only counts as if it were at the edge of the
// range ("narrow range"), so steps stay steps.
inline const char* fluidBlurFrag = R"(#version 410 core
in vec2 vUV;
uniform sampler2D uSrc;
uniform vec2  uTexel;        // one pixel
uniform float uStep;         // this pass's gap between samples, in world units (doubles each pass)
uniform float uRange;        // depth differences bigger than this are edges
uniform float uPointScale;
out vec4 FragColor;
void main() {
    float d = texture(uSrc, vUV).r;
    if (d <= 0.0) {
        // A pinhole between drops: fill it if there's liquid on opposite sides of it.
        float a = texture(uSrc, vUV + vec2(uTexel.x, 0.0)).r, b = texture(uSrc, vUV - vec2(uTexel.x, 0.0)).r;
        float c = texture(uSrc, vUV + vec2(0.0, uTexel.y)).r, e = texture(uSrc, vUV - vec2(0.0, uTexel.y)).r;
        if (a > 0.0 && b > 0.0) d = 0.5 * (a + b);
        else if (c > 0.0 && e > 0.0) d = 0.5 * (c + e);
        else { FragColor = vec4(0.0); return; }
    }
    float px = clamp(uStep * uPointScale / d, 1.0, 24.0);   // the gap in pixels (nearer = wider)
    const float K[5] = float[](0.0625, 0.25, 0.375, 0.25, 0.0625);
    float sum = 0.0, wsum = 0.0;
    for (int y = -2; y <= 2; ++y)
        for (int x = -2; x <= 2; ++x) {
            float s = texture(uSrc, vUV + vec2(float(x), float(y)) * px * uTexel).r;
            if (s <= 0.0) continue;
            float dz = clamp(s - d, -uRange, uRange);
            float w = K[x + 2] * K[y + 2] * exp(-(dz * dz) / (uRange * uRange) * 3.0);
            sum += (d + dz) * w;
            wsum += w;
        }
    FragColor = vec4(sum / max(wsum, 1e-6), 0.0, 0.0, 1.0);
}
)";

// Pass 4: light the surface and put it into the picture.
// "#pragma gb_watersun" is replaced with this (Shader.cpp): the sun's shadow on water and
// liquid, from the same cascades as everything else (the sharp ones up close, so a
// railing's shadow on a pool is as crisp as on the deck), read through the graphics
// card's shadow filter with a few taps turned a different way every frame.
inline const char* waterSun = R"(
#define WS_MAX 4
uniform bool  uWaterShadows;
uniform float uShadowStrength;
uniform int   uCascadeCount;
uniform mat4  uCascadeSpace[WS_MAX];
uniform vec2  uCascadeInfo[WS_MAX];   // x: world size of a texel, y: world distance depth 0..1 covers
uniform vec4  uCascadeRect[WS_MAX];   // atlas tile (z < 0: the base map)
uniform sampler2DShadow uShadowMapCmp;
uniform sampler2DShadow uShadowAtlasCmp;
uniform float uFrame;
uniform bool  uTemporalNoise;   // frames are mixed (upscaler on): noise may change every frame
// Per-pixel noise 0..1: different every frame when the upscaler will average it away.
float wsNoise() { return ign(gl_FragCoord.xy, uTemporalNoise ? uFrame : 0.0); }
float wsCascade(int i, vec3 wp, out float edge) {
    vec4 lc = uCascadeSpace[i] * vec4(wp, 1.0);
    vec3 p = lc.xyz / lc.w * 0.5 + 0.5;
    edge = max(abs(p.x - 0.5), abs(p.y - 0.5)) * 2.0;
    if (p.z > 1.0 || p.z < 0.0 || edge > 1.0) { edge = 2.0; return 1.0; }
    vec4 r = uCascadeRect[i];
    bool base = r.z < 0.0;
    if (base) r = vec4(0.0, 0.0, 1.0, 1.0);
    vec2 size = vec2(base ? textureSize(uShadowMapCmp, 0) : textureSize(uShadowAtlasCmp, 0));
    vec2 texel = 1.0 / size;
    // Water is flat and faces up: a bias of about one texel (in this cascade's own depth
    // units) keeps the surface from shadowing itself without lifting shadows off it.
    float bias = uCascadeInfo[i].x * 1.2 / max(uCascadeInfo[i].y, 1e-3);
    float a = 6.2831853 * wsNoise();
    mat2 rot = mat2(cos(a), sin(a), -sin(a), cos(a));
    vec2 lo = r.xy + texel, hi = r.xy + r.zw - texel;
    float lit = 0.0;
    for (int k = 0; k < 4; ++k) {
        vec2 o = rot * (vec2(k == 0 || k == 3 ? 1.0 : -1.0, k < 2 ? 0.5 : -0.5) * 1.25);
        vec2 uv = clamp(r.xy + p.xy * r.zw + o * texel, lo, hi);
        lit += base ? texture(uShadowMapCmp, vec3(uv, p.z - bias)) : texture(uShadowAtlasCmp, vec3(uv, p.z - bias));
    }
    return lit * 0.25;
}
// How much sun reaches this bit of water (1 = all, 0 = in something's shadow).
float sunLight(vec3 wp) {
    if (!uWaterShadows || uCascadeCount <= 0) return 1.0;
    int pick = uCascadeCount - 1;
    for (int i = 0; i < WS_MAX; ++i) {
        if (i >= uCascadeCount) break;
        vec4 lc = uCascadeSpace[i] * vec4(wp, 1.0);
        vec3 p = lc.xyz / lc.w * 0.5 + 0.5;
        if (max(abs(p.x - 0.5), abs(p.y - 0.5)) * 2.0 < 0.93 && p.z <= 1.0 && p.z >= 0.0) { pick = i; break; }
    }
    float edge;
    float lit = wsCascade(pick, wp, edge);
    if (pick == uCascadeCount - 1) lit = mix(lit, 1.0, smoothstep(0.85, 1.0, min(edge, 1.0)));
    return mix(1.0, lit, uShadowStrength);
}
)";

inline const char* fluidShadeFrag = R"(#version 410 core
in vec2 vUV;
uniform sampler2D uDepth;       // smoothed depth
uniform sampler2D uThick;       // thickness, speed
uniform sampler2D uScene;       // what's behind the water
uniform sampler2D uSceneDepth;  // ... and how far away it is
uniform mat4  uProj;
uniform mat4  uInvView;
uniform vec2  uTexel;
uniform vec3  uSunDir;
uniform vec3  uSunColor;
uniform float uSunIntensity;
uniform vec3  uZenith;
uniform vec3  uHorizon;
uniform vec3  uGround;
uniform float uSkyBrightness;
uniform vec3  uAmbient;
uniform bool  uTinted;          // more than one kind: the colour comes from uColorTex
uniform sampler2D uColorTex;    // colour x thickness, thickness
uniform vec3  uTint;            // (one kind) its colour
uniform bool  uReflections;     // mirror the scene (not just the sky)
uniform float uTime;
out vec4 FragColor;
#pragma gb_common
#pragma gb_watersun
vec3 eyePos(vec2 uv, float d) {
    vec2 ndc = uv * 2.0 - 1.0;
    if (uProj[3][3] > 0.5) return vec3(ndc.x / uProj[0][0], ndc.y / uProj[1][1], -d);   // orthographic camera
    return vec3(ndc.x * d / uProj[0][0], ndc.y * d / uProj[1][1], -d);
}
// Distance to the solid scene in a pixel (from the depth picture).
float sceneDist(vec2 uv) {
    float ndc = texture(uSceneDepth, uv).r * 2.0 - 1.0;
    if (uProj[3][3] > 0.5) return (uProj[3][2] - ndc) / uProj[2][2];   // orthographic camera
    return uProj[3][2] / (ndc + uProj[2][2]);
}
const float kIor = 1.333;       // water bends light this much (Snell's law)
// Screen-space reflection: walk along the reflected ray through the picture until it
// goes behind something solid; that's what the water mirrors there. `found` says how
// sure it is (0 = nothing found: use the sky).
vec3 mirror(vec3 p, vec3 R, out float found) {
    found = 0.0;
    if (!uReflections) return vec3(0.0);
    float stepLen = 0.25;
    vec3 q = p + R * 0.1;
    for (int i = 0; i < 40; ++i) {
        q += R * stepLen;
        stepLen *= 1.12;
        if (q.z > -0.05) return vec3(0.0);                  // came back past the camera
        vec4 c = uProj * vec4(q, 1.0);
        vec2 uv = c.xy / c.w * 0.5 + 0.5;
        if (any(lessThan(uv, vec2(0.0))) || any(greaterThan(uv, vec2(1.0)))) return vec3(0.0);
        float behind = -q.z - sceneDist(uv);
        if (behind > 0.0) {
            if (behind > stepLen * 2.0 + 0.5) return vec3(0.0);   // went behind a thin thing, not into it
            // Fade out near the sides of the picture (where the answer suddenly runs out).
            vec2 e = smoothstep(vec2(0.0), vec2(0.08), uv) * smoothstep(vec2(0.0), vec2(0.08), 1.0 - uv);
            found = e.x * e.y * (1.0 - float(i) / 40.0);
            return texture(uScene, uv).rgb;
        }
    }
    return vec3(0.0);
}
// Caustics: the wavy surface bunches sunlight into bright moving lines on the floor
// below it. (Warped grid lines, a few layers drifting different ways.)
float caustics(vec2 x, float t) {
    float c = 0.0;
    for (int i = 0; i < 3; ++i) {
        float k = 1.0 + 0.6 * float(i);
        vec2 q = x * k + vec2(t * 0.35, -t * 0.27) * k;
        q += 0.7 * vec2(sin(q.y * 1.3 + t * 0.9), sin(q.x * 1.1 - t * 0.8));
        c += pow(1.0 - abs(sin(q.x) * sin(q.y)), 8.0);
    }
    return c / 3.0;
}
void main() {
    float d = texture(uDepth, vUV).r;
    if (d <= 0.0) discard;
    vec3 p = eyePos(vUV, d);
    // Normal from the neighbouring depths (whichever side is closer, so edges stay clean).
    // (Two pixels either side: steadier than the next pixel over.)
    vec2 tx = vec2(uTexel.x * 2.0, 0.0), ty = vec2(0.0, uTexel.y * 2.0);
    float dR = texture(uDepth, vUV + tx).r, dL = texture(uDepth, vUV - tx).r;
    float dU = texture(uDepth, vUV + ty).r, dD = texture(uDepth, vUV - ty).r;
    // At the edge of the liquid there's no neighbour on one side: treat it as flat there.
    if (dR <= 0.0) dR = d; if (dL <= 0.0) dL = d; if (dU <= 0.0) dU = d; if (dD <= 0.0) dD = d;
    // Both sides where the surface carries on smoothly (steady); only the nearer side
    // at an edge (so the edge of a stream doesn't bend towards what's behind it).
    vec3 ddx = eyePos(vUV + tx, dR) - p, ddx2 = p - eyePos(vUV - tx, dL);
    if (abs(ddx.z - ddx2.z) < 0.3) ddx = 0.5 * (ddx + ddx2);
    else if (abs(ddx2.z) < abs(ddx.z)) ddx = ddx2;
    vec3 ddy = eyePos(vUV + ty, dU) - p, ddy2 = p - eyePos(vUV - ty, dD);
    if (abs(ddy.z - ddy2.z) < 0.3) ddy = 0.5 * (ddy + ddy2);
    else if (abs(ddy2.z) < abs(ddy.z)) ddy = ddy2;
    vec3 n = normalize(cross(ddx, ddy));
    if (dot(n, -p) < 0.0) n = -n;

    vec4 th = texture(uThick, vUV);
    float thick = th.r;
    float speed = th.g / max(th.b, 1e-4);

    vec3 V = normalize(-p);
    vec3 nW = normalize(mat3(uInvView) * n);
    vec3 vW = normalize(mat3(uInvView) * -V);
    // Reflection of the sky, and the sun glinting off it.
    vec3 refl = reflect(vW, nW);
    vec3 sky = lin(skyGradient(refl, uZenith, uHorizon, uGround)) * uSkyBrightness;
    // Where the surface turns a lot within a pixel, the sun's sharp glint spreads
    // into a softer sheen (Toksvig): no single-pixel sparkles on small ripples.
    float wobble = clamp(length(fwidth(nW)) * 3.0, 0.0, 1.0);
    float shine = mix(600.0, 40.0, wobble);
    float sd = max(dot(refl, normalize(uSunDir)), 0.0);
    float sunSpec = pow(sd, shine) * 40.0 * (shine + 2.0) / 602.0 + pow(sd, 60.0) * 0.6;
    vec3 wp = (uInvView * vec4(p, 1.0)).xyz;
    float sun = sunLight(wp);
    float found;
    vec3 seen = mirror(p, reflect(-V, n), found);
    vec3 reflCol = mix(sky, seen, found) + uSunColor * uSunIntensity * sunSpec * sun;
    // Looking through it. How far the light goes through water before it hits
    // something solid: the water's thickness, or less if the ground is closer.
    // With the ground right behind the water (a pool), that's the distance from the
    // surface to the ground: smooth and exact. A stream in mid-air has nothing close
    // behind it: then it's the water's own thickness (added up from the drops).
    float solid = sceneDist(vUV);
    float gap = max(solid - d, 0.0);
    float path = clamp(gap < thick * 1.6 + 0.4 ? gap : thick, 0.0, 12.0);
    // Snell's law: the ray bends as it goes from air into water. Follow the bent
    // ray that far and look up what's there (the "warp" of things underwater).
    vec3 T = refract(-V, n, 1.0 / kIor);
    vec4 hitClip = uProj * vec4(p + T * max(path, 0.15), 1.0);
    vec2 bent = clamp(hitClip.xy / hitClip.w * 0.5 + 0.5, vec2(0.001), vec2(0.999));
    if (sceneDist(bent) < d) bent = vUV;          // (never show something that's in front of the water)
    vec3 behind = texture(uScene, bent).rgb;
    // Where we're looking at the pool floor, the sun's caustics play across it
    // (stronger in the sun and in shallow water, fading as it gets deeper).
    if (gap < thick * 1.6 + 0.4) {
        vec3 floorW = (uInvView * vec4(p + T * path, 1.0)).xyz;
        float amount = sun * uSunIntensity * smoothstep(0.05, 0.3, path) * exp(-path * 0.2) * max(normalize(uSunDir).y, 0.0);
        behind *= 1.0 + caustics(floorW.xz * 1.6, uTime) * 1.6 * amount;
    }
    // The liquid's colour here (a mix, where different liquids meet).
    vec3 tint = uTint;
    if (uTinted) { vec4 ct = texture(uColorTex, vUV); if (ct.a > 1e-4) tint = ct.rgb / ct.a; }
    vec3 deep = pow(clamp(tint, 0.0, 1.0), vec3(2.2));
    // Beer's law: the liquid soaks up the colours it isn't, the deeper the more. Water
    // soaks up red light first, then green, so deep water looks darker and bluer.
    // (Per stud. Real water is clearer still, but a little tint reads as "water" in a game.)
    vec3 sigma = 0.03 + 0.25 * -log(max(tint, vec3(0.02)));
    vec3 absorb = exp(-path * sigma);
    vec3 scatter = deep * uAmbient * 1.4 + deep * uSunColor * uSunIntensity * 0.25 * max(nW.y, 0.0) * sun;
    vec3 through = behind * absorb + scatter * (1.0 - absorb);
    // Fresnel (Schlick): a mirror at grazing angles, clear looking straight in.
    // Water's straight-on reflectance is ((1.333 - 1) / (1.333 + 1))^2 = 2%.
    float f0 = ((kIor - 1.0) / (kIor + 1.0)) * ((kIor - 1.0) / (kIor + 1.0));
    float fres = f0 + (1.0 - f0) * pow(1.0 - max(dot(n, V), 0.0), 5.0);
    vec3 col = mix(through, reflCol, fres);
    // White water where it's fast and thin (spray, the front of the stream).
    float foam = smoothstep(14.0, 30.0, speed) * clamp(1.4 - path, 0.0, 1.0);
    col = mix(col, (uAmbient * 1.6 + uSunColor * uSunIntensity * 0.5 * sun) * 0.9, foam * 0.7);
    // Where it's very thin (the edge of a puddle, a lone drop) it fades into what's
    // behind, instead of ending in a hard rim.
    col = mix(texture(uScene, vUV).rgb, col, smoothstep(0.02, 0.3, thick));
    vec4 clip = uProj * vec4(p, 1.0);
    gl_FragDepth = clip.z / clip.w * 0.5 + 0.5;
    FragColor = vec4(col, 1.0);
}
)";

// ---------------------------------------------------------------------------
// Water parts (pools, lakes, rivers, FluidVolumes)
// ---------------------------------------------------------------------------
// Drawn after the solid scene, reading a copy of its colour and depth:
//  * The ocean swell moves the surface: waves from an FFT (scene/OceanWaves.h, the same
//    ones the physics floats things on), read from pictures (renderer/OceanGpu.h).
//  * How deep the water is at each pixel = the distance from the surface to the
//    ground behind it, so it fades from crystal clear at the shore to dark blue in
//    the deep (Beer-Lambert), by its Clarity.
//  * What's under the water is bent by Snell's law (index of refraction 1.333).
//  * Fresnel reflections of the sky and the scene, the sun's glint, caustics on the
//    bottom, foam where it meets the shore and on breaking crests.
inline const char* waterVert = R"(#version 410 core
layout(location=0) in vec3 aPos;
layout(location=1) in vec3 aNormal;
layout(location=2) in vec2 aUV;      // wave meshes: x = foam from the ripples, y = 1 on the moving surface
uniform mat4  uModel;
uniform mat4  uView;
uniform mat4  uProj;
uniform mat3  uNormalMat;
uniform bool  uWaveMesh;             // the moving surface (while playing), not a plain box
uniform float uWaveAmp;              // the ocean swell's height (0 = calm), at most 1...
uniform float uOcStretch;            // ...on a sea this many times bigger (OceanWaves::stretch)
uniform float uChop;                 // how much the water bunches towards the crests
uniform float uCell;                 // how far apart this surface's points are (studs)
uniform sampler2D uOcD0, uOcD1;      // the two big bands' waves: sideways x, height, sideways z
uniform vec3  uOcLen;                // each band's square, in studs
uniform vec3  uOcTexel;              // ...and one of its pixels, in studs
uniform float uOcHalf;               // half a pixel (the pictures' grid points are pixel middles)
uniform float uTime;
uniform vec3  uBodyMin, uBodyMax;
out vec3  vWorldPos;
out vec3  vNormal;
out float vFoam;
out vec3  vOc;      // where this water sits when calm (x, z) and how far from the pool's sides (0..1)
out float vWaveH;   // how high the swell lifts it, for a swell of 1
void main() {
    vec3 w = (uModel * vec4(aPos, 1.0)).xyz;
    vec3 n = normalize(uNormalMat * aNormal);
    vOc = vec3(w.xz, 0.0);
    vWaveH = 0.0;
    if (uWaveMesh && uWaveAmp > 0.0 && aUV.y > 0.5) {
        // Near the sides the water only rises and falls (so it can't poke through walls).
        float edge = clamp(min(min(w.x - uBodyMin.x, uBodyMax.x - w.x), min(w.z - uBodyMin.z, uBodyMax.z - w.z)) * 0.5, 0.0, 1.0);
        // Waves smaller than the surface's own points would only make it jitter, so each
        // band is read from a blurrier copy when the points are far apart (a huge sea).
        vec2 len = uOcLen.xy * uOcStretch, texel = uOcTexel.xy * uOcStretch;
        float l0 = max(0.0, log2(uCell / texel.x) + 0.5), l1 = max(0.0, log2(uCell / texel.y) + 0.5);
        vec4 d = textureLod(uOcD0, w.xz / len.x + uOcHalf, l0) + textureLod(uOcD1, w.xz / len.y + uOcHalf, l1);
        vOc.z = edge;
        vWaveH = d.y;
        w.xz += d.xz * (uWaveAmp * uChop * edge * uOcStretch);
        w.y  += d.y * uWaveAmp * uOcStretch;
    }
    vWorldPos = w;
    vNormal = n;
    vFoam = uWaveMesh ? aUV.x : 0.0;
    gl_Position = uProj * uView * vec4(w, 1.0);
}
)";

inline const char* waterFrag = R"(#version 410 core
in vec3  vWorldPos;
in vec3  vNormal;
in float vFoam;
in vec3  vOc;
in float vWaveH;
uniform sampler2D uScene;        // the solid scene behind the water
uniform sampler2D uSceneDepth;   // ... and how far away it is
uniform mat4  uView;
uniform mat4  uProj;
uniform vec2  uTexel;
uniform vec3  uViewPos;
uniform vec3  uColor;            // the water's colour
uniform float uClarity;          // 1 crystal clear .. 0 murky
uniform float uRaining;          // how hard it is raining right now, 0..1 (rings where drops land)
uniform float uTime;
uniform vec3  uSunDir;
uniform vec3  uSunColor;
uniform float uSunIntensity;
uniform vec3  uZenith, uHorizon, uGround;
uniform float uSkyBrightness;
uniform vec3  uAmbient;
uniform bool  uReflections;
uniform bool  uFogEnabled;
uniform vec3  uFogColor;
uniform float uFogDensity;
uniform float uFogSunGlow;
uniform float uFogHeight;        // height fog (see the lit shader's fogAmount)
uniform float uFogFalloff;
uniform float uRenderDist;
uniform bool  uSelected;
// The current: a flow map (x, z speed per grid point, bent around rocks) or one
// direction for the whole body. The little ripples are carried along it.
uniform bool  uHasFlowMap;
uniform sampler2D uFlowMap;
uniform vec3  uFlowGrid;         // cell size, points across x, points across z
uniform vec2  uFlowBase;
uniform vec3  uBodyMin, uBodyMax;
// Colour hanging in the water (blood, oil: see WaterDye.h): a picture of the pool from
// above, the colour and how much of it (kept as a square root, 4 = the most).
uniform bool  uHasDye;
uniform sampler2D uDye;
uniform vec3  uDyeGrid;          // cell size, points across x, points across z
// The ocean swell's pictures (see OceanGpu.h): 2 bands from the processor, or 3 from
// the graphics card.
uniform float uWaveAmp;
uniform float uOcStretch;
uniform float uChop;
uniform int   uOcBands;
uniform sampler2D uOcD0, uOcD1, uOcD2;
uniform sampler2D uOcS0, uOcS1, uOcS2;
uniform vec3  uOcLen;
uniform float uOcHalf;
uniform float uOcFoamBlur;   // how many sizes smaller the pictures are read for foam
out vec4 FragColor;
#pragma gb_common
#pragma gb_watersun
const float kIor = 1.333;

// View-space distance to the solid scene in a pixel.
float sceneZ(vec2 uv) {
    float ndc = texture(uSceneDepth, uv).r * 2.0 - 1.0;
    if (uProj[3][3] > 0.5) return (uProj[3][2] - ndc) / uProj[2][2];   // orthographic camera
    return uProj[3][2] / (ndc + uProj[2][2]);
}
vec2 toScreen(vec3 w) {
    vec4 c = uProj * uView * vec4(w, 1.0);
    return clamp(c.xy / c.w * 0.5 + 0.5, vec2(0.001), vec2(0.999));
}
// Gradient noise with its slope worked out exactly (I. Quilez): smooth everywhere, no
// square grid showing through the way value noise read at nearby points did.
// Returns (height, d/dx, d/dz).
vec2 wHash22(vec2 p) {
    vec3 q = fract(vec3(p.xyx) * vec3(0.1031, 0.1030, 0.0973));
    q += dot(q, q.yzx + 33.33);
    return fract((q.xx + q.yz) * q.zy) * 2.0 - 1.0;
}
vec3 gnoised(vec2 p) {
    vec2 i = floor(p), f = fract(p);
    vec2 u = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);
    vec2 du = 30.0 * f * f * (f * (f - 2.0) + 1.0);
    vec2 ga = wHash22(i), gb = wHash22(i + vec2(1, 0)), gc = wHash22(i + vec2(0, 1)), gd = wHash22(i + vec2(1, 1));
    float va = dot(ga, f), vb = dot(gb, f - vec2(1, 0)), vc = dot(gc, f - vec2(0, 1)), vd = dot(gd, f - vec2(1, 1));
    return vec3(va + u.x * (vb - va) + u.y * (vc - va) + u.x * u.y * (va - vb - vc + vd),
                ga + u.x * (gb - ga) + u.y * (gc - ga) + u.x * u.y * (ga - gb - gc + gd) +
                du * (u.yx * (va - vb - vc + vd) + vec2(vb, vc) - va));
}
// Little ripples on top of the big waves (the "normal map", made up as we go): three
// layers turned different ways so no direction lines up. `drift` moves the layers
// (they drift different ways on still water).
const mat2 kRipRot1 = mat2(0.8, 0.6, -0.6, 0.8);
const mat2 kRipRot2 = mat2(-0.28, 0.96, -0.96, -0.28);
vec3 rippleNormal(vec2 p, vec2 driftA, vec2 driftB) {
    vec2 g = gnoised(p * 1.3 + driftA).yz * 1.3 * 0.6;
    g += (gnoised(kRipRot1 * p * 2.9 + driftB).yz * 2.9 * 0.4) * kRipRot1;
    g += (gnoised(kRipRot2 * p * 6.1 + (driftA - driftB) * 1.7).yz * 6.1 * 0.12) * kRipRot2;
    return normalize(vec3(-g.x * 0.1, 1.0, -g.y * 0.1));
}
vec2 flowHere(vec2 xz) {
    if (!uHasFlowMap) return uFlowBase;
    vec2 uv = ((xz - uBodyMin.xz) / uFlowGrid.x + 0.5) / uFlowGrid.yz;
    return texture(uFlowMap, uv).rg;
}
// Flow mapping: the ripples are carried along the current. Two copies of them slide
// along it, each restarting when the other is at its strongest, and blend, so they
// flow forever without stretching.
vec3 detailNormal(vec2 p, vec2 flow) {
    float t = uTime;
    if (dot(flow, flow) < 0.01) return rippleNormal(p, vec2(t * 0.35, t * 0.21), -vec2(t * 0.27, -t * 0.4));
    float ph0 = fract(t * 0.4), ph1 = fract(t * 0.4 + 0.5);
    float w0 = 1.0 - abs(2.0 * ph0 - 1.0);
    vec2 s0 = -flow * ph0 * 2.5, s1 = -flow * ph1 * 2.5 + vec2(3.7, 1.9);
    vec3 n0 = rippleNormal(p + s0, s0 * 0.3, s0 * 1.1);
    vec3 n1 = rippleNormal(p + s1, s1 * 0.3, s1 * 1.1);
    return normalize(mix(n1, n0, w0));
}
// Foam lace carried along by the current the same way.
float laceAt(vec2 p, vec2 flow) {
    float t = uTime;
    if (dot(flow, flow) < 0.01) return vnoise(p * 3.1 + t * 0.4) * 0.6 + vnoise(p * 7.3 - t * 0.3) * 0.4;
    float ph0 = fract(t * 0.4), ph1 = fract(t * 0.4 + 0.5);
    float w0 = 1.0 - abs(2.0 * ph0 - 1.0);
    vec2 q0 = p - flow * ph0 * 2.5, q1 = p - flow * ph1 * 2.5 + vec2(3.7, 1.9);
    float l0 = vnoise(q0 * 3.1) * 0.6 + vnoise(q0 * 7.3) * 0.4;
    float l1 = vnoise(q1 * 3.1) * 0.6 + vnoise(q1 * 7.3) * 0.4;
    return mix(l1, l0, w0);
}
// Screen-space reflection: walk along the reflected ray (view space) until it goes
// behind something solid.
vec2 projUV(vec3 q) { vec4 c = uProj * vec4(q, 1.0); return c.xy / c.w * 0.5 + 0.5; }
vec3 mirror(vec3 p, vec3 R, out float found) {
    found = 0.0;
    if (!uReflections) return vec3(0.0);
    // (A random start per pixel turns the steps' banding into fine noise.)
    float stepLen = 0.2 + 0.25 * wsNoise();
    vec3 q = p + R * 0.1, prev = q;
    for (int i = 0; i < 40; ++i) {
        prev = q;
        q += R * stepLen;
        stepLen *= 1.12;
        if (q.z > -0.05) return vec3(0.0);
        vec2 uv = projUV(q);
        if (any(lessThan(uv, vec2(0.0))) || any(greaterThan(uv, vec2(1.0)))) return vec3(0.0);
        float behind = -q.z - sceneZ(uv);
        if (behind > 0.0) {
            if (behind > stepLen * 2.0 + 0.5) return vec3(0.0);   // went behind a thin thing, not into it
            // Home in on where it went in (binary search between the last two steps).
            vec3 a = prev, b = q;
            for (int k = 0; k < 5; ++k) {
                vec3 m = (a + b) * 0.5;
                if (-m.z - sceneZ(projUV(m)) > 0.0) b = m; else a = m;
            }
            uv = projUV(b);
            vec2 e = smoothstep(vec2(0.0), vec2(0.08), uv) * smoothstep(vec2(0.0), vec2(0.08), 1.0 - uv);
            // (Fades out softly towards the last steps instead of stopping dead.)
            found = e.x * e.y * (1.0 - smoothstep(0.55, 1.0, float(i) / 40.0));
            return texture(uScene, uv).rgb;
        }
    }
    return vec3(0.0);
}
// Caustics: the bright web of lines where the waves above focus sunlight. Two drifting
// layers of cell edges (Voronoi: the distance to the second-nearest moving point minus the
// nearest), so the lines join up into a net with no square pattern, multiplied so only
// the places both layers agree on shine.
float causticLayer(vec2 x, float t) {
    vec2 i = floor(x), f = fract(x);
    float d1 = 8.0, d2 = 8.0;
    for (int y = -1; y <= 1; ++y)
        for (int k = -1; k <= 1; ++k) {
            vec2 c = vec2(float(k), float(y));
            vec2 h = wHash22(i + c);
            vec2 pt = c + 0.5 + 0.4 * sin(t * (0.6 + 0.4 * h) + 6.2831 * h);
            float d = length(pt - f);
            if (d < d1) { d2 = d1; d1 = d; } else if (d < d2) d2 = d;
        }
    return 1.0 - smoothstep(0.0, 0.22, d2 - d1);
}
float caustics(vec2 x, float t) {
    float a = causticLayer(x * 0.9 + vec2(t * 0.11, -t * 0.07), t);
    float b = causticLayer(kRipRot1 * x * 1.3 - vec2(t * 0.05, t * 0.09) + 4.3, t * 1.3);
    return pow(a * 0.6 + b * 0.4, 2.0) * 1.6 + a * b * 1.2;
}
// The colour in the water above (x, z): its colour and how much.
vec4 dyeAt(vec2 xz) {
    vec2 uv = ((xz - uBodyMin.xz) / uDyeGrid.x + 0.5) / uDyeGrid.yz;
    vec4 d = texture(uDye, uv);
    return vec4(clamp(d.rgb, 0.02, 1.0), d.a * d.a * 4.0);
}
// How much of each colour of light gets through that cloud.
vec3 dyeKeep(vec4 dye) {
    return exp(-dye.a * 1.5 * (0.35 - log(dye.rgb)));
}

void main() {
    vec2 uv = gl_FragCoord.xy * uTexel;
    vec3 wp = vWorldPos;
    vec3 N = normalize(vNormal);
    vec3 toEye = uViewPos - wp;
    float eyeDist = length(toEye);
    vec2 flow = flowHere(wp.xz);
    // The ocean swell: its slope at this pixel from every band (far away the pictures'
    // blurrier copies are read, so distant water is calm instead of sparkling), and how
    // squeezed the water is: where it's nearly folding over, a crest is breaking.
    float breaking = 0.0, linger = 0.0;
    bool swell = uWaveAmp > 0.0 && uOcBands > 0 && N.y > 0.3;
    if (swell) {
        vec2 q0 = vOc.xy / (uOcLen.x * uOcStretch) + uOcHalf, q1 = vOc.xy / (uOcLen.y * uOcStretch) + uOcHalf;
        vec4 s = texture(uOcS0, q0) + texture(uOcS1, q1);
        // (Tiny ripples don't get steeper just because the swell is huge.)
        if (uOcBands > 2) s.xy += texture(uOcS2, vOc.xy / uOcLen.z + uOcHalf).xy * min(1.0, 0.6 / uWaveAmp);
        // (The squeeze comes from the two big bands, read as coarsely as the processor's
        // grids, so foam sits on the same crests whoever worked the waves out.)
        vec2 jd = texture(uOcS0, q0, uOcFoamBlur).zw + texture(uOcS1, q1, uOcFoamBlur).zw;
        float jxz = texture(uOcD0, q0, uOcFoamBlur).a + texture(uOcD1, q1, uOcFoamBlur).a;
        float c = uWaveAmp * uChop * vOc.z;
        float jx = 1.0 + c * jd.x, jz = 1.0 + c * jd.y;
        float squeeze = jx * jz - c * c * jxz * jxz;   // 1 = calm, near 0 = folding over
        vec2 sl = uWaveAmp * s.xy / max(vec2(jx, jz), vec2(0.35));
        N = normalize(N + vec3(-sl.x, 0.0, -sl.y));
        breaking = (1.0 - smoothstep(0.3, 0.62, squeeze)) * smoothstep(0.3, 1.1, uWaveAmp * uOcStretch);
        // Foam doesn't vanish the moment a crest stops breaking: it spreads out behind it
        // in thinning patches. The squeeze read much blurrier stands in for where crests
        // broke over the last few seconds.
        {
            float b2 = uOcFoamBlur + 2.5;
            vec2 jd2 = texture(uOcS0, q0, b2).zw + texture(uOcS1, q1, b2).zw;
            float jxz2 = texture(uOcD0, q0, b2).a + texture(uOcD1, q1, b2).a;
            float sq2 = (1.0 + c * jd2.x) * (1.0 + c * jd2.y) - c * c * jxz2 * jxz2;
            linger = (1.0 - smoothstep(0.45, 0.85, sq2)) * smoothstep(0.3, 1.1, uWaveAmp * uOcStretch);
        }
    }
    // Little ripples close up; far away they're smaller than a pixel, so they'd only sparkle.
    // (The graphics card's third band is real ripples, so the made-up ones are only
    // needed without it, or to show a current.)
    if (N.y > 0.3 && (!swell || uOcBands < 3 || dot(flow, flow) >= 0.01))
        N = normalize(N + (detailNormal(wp.xz, flow) - vec3(0.0, 1.0, 0.0)) * clamp(1.0 - eyeDist / 70.0, 0.0, 1.0));
    // Rain: rings where the drops land (close up; far away they'd only sparkle).
    if (uRaining > 0.01 && N.y > 0.3) {
        vec2 rg = rainRings(wp.xz, uTime, uRaining) * 0.12 * uRaining * (1.0 - smoothstep(25.0, 50.0, eyeDist));
        N = normalize(N + vec3(rg.x, 0.0, rg.y));
    }
    vec3 V = toEye / eyeDist;
    bool below = dot(N, V) < 0.0;          // looking up at the surface from underwater
    if (below) N = -N;
    vec3 tint = clamp(uColor, vec3(0.03), vec3(1.0));
    vec3 deep = lin(tint);
    float sun = sunLight(wp);
    vec3 sunRad = uSunColor * uSunIntensity;
    // Light that bounces around inside the water: its own colour, the deep-water look.
    vec3 inscatter = deep * (uAmbient * 0.9 + sunRad * 0.22 * sun);
    float f0 = ((kIor - 1.0) / (kIor + 1.0)) * ((kIor - 1.0) / (kIor + 1.0));
    float cosV = max(dot(N, V), 0.0);
    vec3 col;
    vec4 pv = uView * vec4(wp, 1.0);
    float waterZ = -pv.z;
    if (!below) {
        // How far the light goes through water: from the surface to what's behind it.
        float rayScale = eyeDist / max(waterZ, 1e-3);
        float path = max(sceneZ(uv) - waterZ, 0.0) * rayScale;
        // Snell's law: follow the bent ray that far and see what's there.
        vec3 T = refract(-V, N, 1.0 / kIor);
        vec2 ruv = toScreen(wp + T * clamp(path, 0.2, 8.0));
        float rz = sceneZ(ruv);
        if (rz < waterZ) { ruv = uv; rz = sceneZ(uv); }        // (never something in front of the water)
        float rpath = max(rz - waterZ, 0.0) * rayScale;
        vec3 behind = texture(uScene, ruv).rgb;
        // Caustics dance on the bottom, strongest in shallow sunny water.
        vec3 floorW = wp + T * rpath;
        float amount = sun * uSunIntensity * smoothstep(0.05, 0.4, rpath) * exp(-rpath * 0.15) * max(normalize(uSunDir).y, 0.0);
        // The pattern is where the waves above focus the light: bent by the surface right
        // above, so it shifts in step with the waves (and drifts with the current).
        vec2 cp = floorW.xz * 1.4 + N.xz * (1.5 + rpath * 0.4) - flow * uTime * 0.3;
        behind *= 1.0 + caustics(cp, uTime) * 1.2 * amount;
        // Beer-Lambert: the deeper, the more of each colour is soaked up (red first).
        vec3 sigma = mix(0.35, 0.012, uClarity) * (0.4 + -log(tint));
        vec3 keep = exp(-min(rpath, 200.0) * sigma);
        vec3 through = behind * keep + inscatter * (1.0 - keep);
        // A cloud of blood (or oil) in the water: it soaks up the light coming through it
        // (Beer-Lambert again, with the cloud's own colour: blood lets red through and
        // eats green and blue) and glows faintly in its own colour where it's thick.
        if (uHasDye) {
            vec4 dye = dyeAt(wp.xz + T.xz * min(rpath, 1.5) * 0.5);
            if (dye.a > 0.002) {
                vec3 dk = mix(vec3(1.0), dyeKeep(dye), smoothstep(0.0, 0.4, rpath));   // (a film of water holds little)
                through = through * dk + lin(dye.rgb) * (uAmbient * 1.8 + sunRad * 0.7 * sun) * (1.0 - dk);
            }
        }
        // Reflections: the scene where we can find it, the sky everywhere else.
        vec3 R = reflect(-V, N);
        vec3 sky = lin(skyGradient(R, uZenith, uHorizon, uGround)) * uSkyBrightness;
        float found;
        vec3 seen = mirror(pv.xyz, normalize(mat3(uView) * R), found);
        // The sun's glint (Cook-Torrance: GGX highlights, Smith shadowing, Schlick
        // Fresnel): blinding sparkles on the crests facing the sun, breaking up over
        // choppy water. Rougher where the surface turns a lot within a pixel, so it's a
        // sheen instead of single-pixel sparkles.
        vec3 L = normalize(uSunDir);
        vec3 H = normalize(L + V);
        float NoL = max(dot(N, L), 0.0), NoH = max(dot(N, H), 0.0), VoH = max(dot(V, H), 0.0);
        // How rough the glint is: the ripples one pixel covers but can't show (smaller than
        // the pixel, or faded out with distance) still tilt the light about, so their
        // tilt goes into the roughness instead (it widens into a sheen, it doesn't sparkle).
        // (The pixel's size on the water changes smoothly, unlike fwidth of the normal,
        // which jumps between 2 x 2 blocks of pixels.)
        float foot = length(fwidth(wp));
        float unseen = max(smoothstep(0.03, 0.35, foot), clamp(eyeDist / 70.0, 0.0, 1.0));
        float far = swell ? min(uWaveAmp * uOcStretch, 1.0) * smoothstep(0.2, 3.0, foot) : 0.0;
        float a2 = 0.035 * 0.035 + 0.03 * unseen + 0.04 * far;
        float a = sqrt(a2);
        float dd = NoH * NoH * (a2 - 1.0) + 1.0;
        float D = a2 / (3.14159 * dd * dd);
        float k = a * 0.5;
        float G = (cosV / (cosV * (1.0 - k) + k)) * (NoL / (NoL * (1.0 - k) + k));
        float Fs = f0 + (1.0 - f0) * pow(1.0 - VoH, 5.0);
        vec3 spec = sunRad * sun * min(D * G * Fs / (4.0 * max(cosV, 0.05) * max(NoL, 1e-3) + 1e-4) * NoL, 80.0) * 3.14159;
        float fres = f0 + (1.0 - f0) * pow(1.0 - cosV, 5.0);
        col = mix(through, mix(sky, seen, found), fres) + spec;
        // Sunlight shining through the thin tops of waves when you look towards the sun:
        // the crests glow in the water's own colour.
        // Subsurface light (any water): sun that went into the side of a ripple or wave
        // and scatters back out towards you, in the water's own colour, strongest where
        // you look across the surface towards the sun (Barré-Brisebois's cheap version:
        // the view against the sun direction bent by the surface).
        {
            vec3 Lb = normalize(L + N * 0.55);
            float through = pow(clamp(dot(V, -Lb), 0.0, 1.0), 4.0) * 0.9 + 0.1 * max(N.y, 0.0);
            float lift = swell ? 0.6 + smoothstep(0.0, 1.0, vWaveH) : 0.6;
            col += deep * sunRad * sun * through * lift * (1.0 - fres) * 0.18 * max(L.y + 0.1, 0.0);
        }
        if (swell) {
            float towardsSun = pow(max(dot(-V, L), 0.0), 3.0);
            float thin = smoothstep(0.15, 1.0, vWaveH) * min(uWaveAmp * uOcStretch, 1.5);
            col += deep * sunRad * sun * towardsSun * thin * (1.0 - fres) * 0.7;
        }
        // Foam: a lacy band where the water meets the shore, on breaking crests and
        // where the surface was churned up.
        float lace = laceAt(wp.xz, flow);
        float foam = (1.0 - smoothstep(0.02, 0.25, path)) * smoothstep(0.4, 0.7, lace);
        // Swash at the shore: thin lines of foam washing in and fading, wider in big waves.
        {
            float reach = 0.4 + 1.6 * min(uWaveAmp * uOcStretch, 1.5);
            float wash = fract(path / reach * 1.5 - uTime * 0.35 + lace * 0.6);
            float lines = smoothstep(0.75, 0.95, wash) * (1.0 - smoothstep(0.0, reach, path));
            foam = max(foam, lines * smoothstep(0.35, 0.6, lace) * 0.8);
        }
        foam = max(foam, breaking * smoothstep(0.3, 0.7, lace) * 0.85);
        foam = max(foam, linger * smoothstep(0.55, 0.85, lace) * 0.5);
        foam = max(foam, clamp(vFoam, 0.0, 1.0) * smoothstep(0.3, 0.6, lace));
        // White water where the current is squeezed faster past a rock, or turned.
        float baseSpeed = length(uFlowBase);
        if (baseSpeed > 0.1) {
            float bent = length(flow - uFlowBase) / baseSpeed;
            foam = max(foam, smoothstep(0.45, 1.1, bent) * smoothstep(0.45, 0.8, lace) * 0.85);
        }
        col = mix(col, (uAmbient * 1.4 + sunRad * 0.6 * sun) * 0.95, clamp(foam, 0.0, 1.0) * 0.85);
        // Right at the waterline it fades into what's behind (no hard edge).
        col = mix(texture(uScene, uv).rgb, col, smoothstep(0.0, 0.06, path));
    } else {
        // From underwater: the world above is bent through the surface, and past the
        // critical angle the surface is a mirror of the deep (total internal reflection).
        vec3 T = refract(-V, N, kIor);
        float fres = f0 + (1.0 - f0) * pow(1.0 - cosV, 5.0);
        if (dot(T, T) < 1e-4) col = inscatter;
        else {
            vec3 above = texture(uScene, toScreen(wp + T * 6.0)).rgb;
            if (uHasDye) { vec4 dye = dyeAt(wp.xz); if (dye.a > 0.002) above *= dyeKeep(dye); }
            col = mix(above, inscatter, fres);
        }
    }
    if (uSelected) col = mix(col, vec3(2.0, 0.9, 0.2), pow(1.0 - cosV, 3.0) * 0.8);
    if (uFogEnabled) {
        float k = uFogDensity * eyeDist;
        if (uFogFalloff > 0.0) {   // height fog: thinner higher up (same as the lit shader's fogAmount)
            float t = uFogFalloff * (vWorldPos.y - uViewPos.y);
            k *= exp(min(-uFogFalloff * (uViewPos.y - uFogHeight), 8.0)) * (abs(t) > 0.01 ? (1.0 - exp(-t)) / t : 1.0 - t * 0.5);
        }
        float f = 1.0 - exp(-max(k, 0.0));
        vec3 fog = lin(uFogColor);
        float toward = pow(max(dot(-V, normalize(uSunDir)), 0.0), 8.0);
        fog += uSunColor * uSunIntensity   /* (already linear) */ * toward * uFogSunGlow * 0.6;
        col = mix(col, fog, clamp(f, 0.0, 1.0));
    }
    if (uRenderDist > 0.0) {
        float edge = smoothstep(uRenderDist * 0.8, uRenderDist, eyeDist);
        col = mix(col, lin(skyGradient(-V, uZenith, uHorizon, uGround)) * uSkyBrightness, edge);
    }
    FragColor = vec4(col, 1.0);
}
)";

// Phones without float pictures: each drop drawn as a shiny little ball.
inline const char* fluidSimpleFrag = R"(#version 410 core
in vec3  vCenter;
in float vSpeed;
in float vRadius;
in vec3  vColor;
in vec3  vAxis;
in float vFlat;
in float vLong;
uniform mat4  uProj;
uniform vec3  uLightDir;     // (view space)
uniform vec3  uAmbient;
out vec4 FragColor;
void main() {
    vec2 c = gl_PointCoord * 2.0 - 1.0;
    c.y = -c.y;
    float r2 = dot(c, c);
    if (r2 > 1.0) discard;
    vec3 n = vec3(c, sqrt(1.0 - r2));
    vec3 pos = vCenter + n * vRadius;
    vec4 clip = uProj * vec4(pos, 1.0);
    gl_FragDepth = clip.z / clip.w * 0.5 + 0.5;
    float diff = max(dot(n, uLightDir), 0.0);
    float spec = pow(max(dot(reflect(-uLightDir, n), vec3(0, 0, 1)), 0.0), 60.0);
    FragColor = vec4(pow(vColor, vec3(2.2)) * (uAmbient + diff) + vec3(spec), 0.75);
}
)";

// ---------------------------------------------------------------------------
// ViewportFrame: the parts inside a UI frame as a little 3D picture, lit the
// simple Roblox way (Ambient + LightColor from LightDirection), no post-processing.
// ---------------------------------------------------------------------------
inline const char* viewportVert = R"(#version 410 core
layout(location=0) in vec3 aPos;
layout(location=1) in vec3 aNormal;
uniform mat4 uModel;
uniform mat4 uViewProj;
uniform mat3 uNormalMat;
out vec3 vNormal;
void main() {
    vNormal = uNormalMat * aNormal;
    gl_Position = uViewProj * uModel * vec4(aPos, 1.0);
}
)";

inline const char* viewportFrag = R"(#version 410 core
in vec3 vNormal;
uniform vec3  uColor;
uniform vec3  uAmbient;
uniform vec3  uLightColor;
uniform vec3  uLightDir;    // the way the light travels (normalized)
uniform float uAlpha;
uniform int   uGlow;        // Neon: lit by itself
out vec4 FragColor;
void main() {
    vec3 n = normalize(vNormal);
    if (!gl_FrontFacing) n = -n;
    float d = max(dot(n, -uLightDir), 0.0);
    vec3 c = uGlow == 1 ? uColor : uColor * (uAmbient + uLightColor * d);
    FragColor = vec4(min(c, vec3(1.0)), uAlpha);
}
)";

} // namespace Shaders
