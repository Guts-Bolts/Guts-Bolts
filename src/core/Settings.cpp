#include "Settings.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <string>
#include "Paths.h"
#include "KeyBinds.h"

namespace {
std::string settingsFile() { return Paths::file("settings.json").string(); }
}

GraphicsSettings& GraphicsSettings::get() {
    static GraphicsSettings s;
    return s;
}

float GraphicsSettings::renderDistanceStuds() const {
    static const float kStuds[kMaxRenderDistance] = {60, 90, 130, 180, 250, 340, 450, 600, 800, 1e9f};
    return kStuds[std::clamp(renderDistance, 1, kMaxRenderDistance) - 1];
}

// What each group's level turns into. The cheaper levels are cheaper versions of the
// same thing (one shadow map instead of two, dark corners instead of bounced light, FXAA
// instead of the temporal upscaler), and tone mapping / colour grading stay on at every
// level, so the game keeps its look on Low.
void GraphicsSettings::applyGroups() {
    using namespace Scalability;
    const int sh = groupLevel(Shadow), gi = groupLevel(GlobalIllumination), rf = groupLevel(Reflection),
              pp = groupLevel(PostProcess), tx = groupLevel(Texture), vd = groupLevel(ViewDistance),
              aa = groupLevel(AntiAliasing), sp = groupLevel(ScreenPercentage);
    static const int   kShadowRes[kLevels] = {1024, 1024, 2048, 4096, 4096};
    static const int   kShadowStyle[kLevels] = {0, 1, 2, 2, 2};
    static const int   kLights[kLevels] = {6, 12, 32, 32, 32};
    // (Low still sees 340 studs and Medium 450: much less and a big map turns into sky
    // just past the player, which looks like everything went invisible.)
    static const int   kView[kLevels] = {6, 7, 8, kMaxRenderDistance, kMaxRenderDistance};
    static const float kScale[kLevels] = {0.6f, 0.75f, 1.0f, 1.0f, 1.5f};
    shadows = true;
    shadowRes = kShadowRes[sh];
    shadowQuality = kShadowStyle[sh];
    giQuality = gi;
    maxLights = kLights[gi];
    waterQuality = std::min(rf, 3);
    postQuality = pp;
    bloom = pp >= 1;
    postFx = true;
    textureQuality = tx;
    renderDistance = kView[vd];
    aaQuality = aa;
    renderScale = kScale[sp];
}

int GraphicsSettings::groupCap(int g) const {
    if (g < 0 || g >= Scalability::kGroups) return 3;
    int cap = std::min(m_device.cap[g], myCaps[g]);
    if (m_saverActive) cap = std::min(cap, saverCap(g));
    return std::clamp(cap, 0, Scalability::kLevels - 1);
}

// Battery saver's caps. The costly extras go first (each of these is a big share of a
// frame on a phone chip, see tools/perf/README.md): 3D clouds and light-catching fog
// (Effects above Medium), mirror reflections (Reflections above Medium), screen-traced
// bounce light (Lighting above Low), 2048+ shadow maps, and drawing every pixel (75% with
// temporal smoothing still looks sharp). The game keeps its colours and look, and every
// pixel: going down never makes it look fuzzy.
int GraphicsSettings::saverCap(int g) {
    using namespace Scalability;
    //                                 Shadow GI Refl Post Tex View AA Res
    static constexpr int caps[kGroups] = {1,   0,  1,   1,   2,  2,   1,  2};
    return g >= 0 && g < kGroups ? caps[g] : 4;
}

int GraphicsSettings::frameCap() const {
    const int mine = !vsync && fpsCap > 0 ? fpsCap : 0;
    if (!m_saverActive) return mine;
    return mine > 0 ? std::min(mine, 30) : 30;
}

const char* const* GraphicsSettings::batterySaverNames() {
    static const char* const names[kSaverChoices] = {"Auto (when the battery is low)", "On", "Off"};
    return names;
}

const char* GraphicsSettings::batterySaverHelp() {
    return "30 FPS and simpler clouds, fog, reflections and shadows, so your device stays cooler and the battery lasts longer.";
}

bool GraphicsSettings::updateSaver() {
    bool on = false;
    if (batterySaver == SaverOn) on = true;
    else if (batterySaver == SaverAuto && m_batteryPct >= 0 && !m_charging)
        // On at 20% or less; once on, it stays on until 25% (so it doesn't flicker at 20).
        on = m_batteryPct <= (m_saverActive ? 25 : 20);
    if (on == m_saverActive) return false;
    m_saverActive = on;
    // Work the settings out again with (or without) the caps. Auto keeps its place on
    // its ladder; Custom keeps your own mix (the caps still apply through groupLevel).
    if (quality == Auto) applyAutoLevel(m_autoLevel);
    else if (quality == Level) applyGraphicsLevel(graphicsLevel);
    else if (quality != Custom) applyPreset(quality);
    return true;
}

bool GraphicsSettings::setBattery(int percent, bool charging) {
    m_batteryPct = percent < 0 ? -1 : std::min(percent, 100);
    m_charging = charging;
    return updateSaver();
}

bool GraphicsSettings::setBatterySaver(int mode) {
    batterySaver = std::clamp(mode, 0, kSaverChoices - 1);
    return updateSaver();
}

int GraphicsSettings::groupLevel(int g) const {
    if (g < 0 || g >= Scalability::kGroups) return 0;
    return std::min(std::clamp(sg[g], 0, Scalability::kLevels - 1), groupCap(g));
}

void GraphicsSettings::setGroup(int g, int level) {
    if (g < 0 || g >= Scalability::kGroups) return;
    sg[g] = std::clamp(level, 0, Scalability::kLevels - 1);
    quality = Custom;
    applyGroups();
}

void GraphicsSettings::applyLevels(int level) {
    for (int& l : sg) l = level;
    // Every preset draws every pixel (Cinematic draws more): lower ones turn effects down
    // instead, so they never look fuzzy. (Custom can still pick a lower Resolution.)
    sg[Scalability::ScreenPercentage] = std::max(level, 2);
    applyGroups();
}

void GraphicsSettings::setDevice(const std::string& gpuName, Scalability::Platform platform) {
    m_device = Scalability::profileFor(gpuName, platform);
    m_softwareGpu = Scalability::isSoftwareGpu(gpuName);
    m_entryGpu = Scalability::entryLevelIntel(gpuName);
    // A preset picks again with the caps; Custom keeps your own mix (the renderer's
    // values still can't go over the caps: see groupLevel).
    if (quality == Level) applyGraphicsLevel(graphicsLevel);
    else if (quality != Custom) applyPreset(quality);
}

namespace {
// The benchmark's level -> the graphics level Auto starts on (High 9, Medium 7, Low 4, Very Low 1).
int autoStartFor(int benchLevel) { return benchLevel >= 2 ? 9 : benchLevel == 1 ? 7 : benchLevel == 0 ? 4 : 1; }
}

void GraphicsSettings::setBenchmark(const std::string& gpuName, float highMs, float budgetMs) {
    benchGpu = gpuName;
    benchMs = highMs;
    benchLevel = Scalability::pickLevel(highMs, budgetMs);
    m_autoStart = autoStartFor(benchLevel);
    if (quality == Auto) applyPreset(Auto);
}

void GraphicsSettings::setBenchmarkLevel(const std::string& gpuName, float highMs, int level) {
    benchGpu = gpuName;
    benchMs = highMs;
    benchLevel = std::clamp(level, -1, 2);
    m_autoStart = autoStartFor(benchLevel);
    if (quality == Auto) applyPreset(Auto);
}

void GraphicsSettings::applyPreset(int q) {
    if (q == Auto) {   // starts where the benchmark said (High if it never ran) and finds its own level while you play
        m_autoClock = 0.0f; m_autoFrames = 0; m_autoGood = 0; m_autoHold = 0.0f; m_autoBad = -1;
        // A chip capped at Medium (the small Intel ones) starts no higher than Medium.
        applyAutoLevel(m_entryGpu ? std::min(m_autoStart, 7) : m_autoStart);
        return;
    }
    if (q == Level) { applyGraphicsLevel(graphicsLevel); return; }
    quality = q;
    switch (q) {
        case VeryLow:   // under Low: for very old computers and phones (still every pixel)
            applyLevels(0);
            shadows = false; giQuality = -1; aaQuality = -1; bloom = false;
            maxLights = 2; renderDistance = 5; waterQuality = 0;
            break;
        case Low:    applyLevels(0); break;
        case Medium: applyLevels(1); break;
        case High:   applyLevels(2); break;
        case Ultra:  applyLevels(3); break;
        case Cinematic: applyLevels(Scalability::kCinematic); break;
        default: break;
    }
}

void GraphicsSettings::load() {
    std::ifstream f(settingsFile());
#ifdef GB_MOBILE
    if (!f) {
        // First run on a phone: Auto quality, starting low (the first-start benchmark
        // moves the start if this phone is quick), so it can still step down on a heavy
        // game and back up on a light one instead of being stuck on one preset. Battery
        // saver stays on Auto: 30 FPS and the simpler effects once the battery is low.
        m_autoStart = 4;   // (graphics level 4, Low)
        applyPreset(Auto);
        showFps = false;
        checkUpdates = false;
        return;
    }
#endif
    if (!f) return;
    nlohmann::json j = nlohmann::json::parse(f, nullptr, false);
    if (!j.is_object()) return;
    auto rd = [&](const char* k, auto& v) {
        if (j.contains(k)) try { v = j[k].get<std::decay_t<decltype(v)>>(); } catch (...) {}
    };
    rd("vsync", vsync); rd("fpsCap", fpsCap); rd("batterySaver", batterySaver);
    batterySaver = std::clamp(batterySaver, 0, kSaverChoices - 1);
    m_saverActive = batterySaver == SaverOn;   // (Auto waits for the battery's first reading)
    rd("showFps", showFps); rd("sawDeviceNotice", sawDeviceNotice);
    rd("quality", quality); rd("shadows", shadows); rd("shadowRes", shadowRes); rd("shadowQuality", shadowQuality);
    rd("bloom", bloom); rd("postFx", postFx);
    // (Before scalability: an on/off for ambient occlusion and for FXAA.)
    bool oldAo = true, oldFxaa = true;
    rd("ssao", oldAo); rd("fxaa", oldFxaa);
    giQuality = oldAo ? 0 : -1;
    aaQuality = oldFxaa ? 0 : -1;
    rd("giQuality", giQuality); rd("aaQuality", aaQuality); rd("postQuality", postQuality); rd("textureQuality", textureQuality);
    giQuality = std::clamp(giQuality, -1, 4); aaQuality = std::clamp(aaQuality, -1, 4);
    postQuality = std::clamp(postQuality, 0, 4); textureQuality = std::clamp(textureQuality, 0, 4);
    if (j.contains("groups") && j["groups"].is_array())
        for (int i = 0; i < Scalability::kGroups && i < (int)j["groups"].size(); ++i)
            if (j["groups"][(size_t)i].is_number_integer()) sg[i] = std::clamp(j["groups"][(size_t)i].get<int>(), 0, 4);
    if (j.contains("myCaps") && j["myCaps"].is_array())
        for (int i = 0; i < Scalability::kGroups && i < (int)j["myCaps"].size(); ++i)
            if (j["myCaps"][(size_t)i].is_number_integer()) myCaps[i] = std::clamp(j["myCaps"][(size_t)i].get<int>(), 0, 4);
    rd("benchGpu", benchGpu); rd("benchMs", benchMs); rd("benchLevel", benchLevel);
    benchLevel = std::clamp(benchLevel, -1, 2);
    m_autoStart = benchGpu.empty() ? kAutoTop : autoStartFor(benchLevel);
    rd("renderScale", renderScale); rd("maxLights", maxLights); rd("allowGore", allowGore); rd("checkUpdates", checkUpdates); rd("seasonTheme", seasonTheme);
    if (j.contains("language") && j["language"].is_string())
        std::snprintf(language, sizeof language, "%s", j["language"].get<std::string>().c_str());
    rd("touchControls", touchControls); rd("touchSize", touchSize);
    rd("shiftLockSwitch", shiftLockSwitch); rd("mouseSensitivity", mouseSensitivity); rd("invertCamera", invertCamera);
    rd("volume", volume); rd("fullscreen", fullscreen);
    rd("voiceChat", voiceChat); rd("voiceOpenMic", voiceOpenMic); rd("voiceCaptions", voiceCaptions); rd("voiceVolume", voiceVolume);
    rd("translateChat", translateChat);
    // (Dynamic resolution is saved as "dynamicResolution" since it became off by default:
    // the old "dynamicRes" was saved as on for everyone, so it's left behind.)
    rd("dynamicResolution", dynamicRes); rd("studioBlenderKeys", studioBlenderKeys); rd("studioSimpleLayout", studioSimpleLayout);
    if (j.contains("keys")) KeyBinds::fromJson(j["keys"], keys);
    rd("breakMinutes", breakMinutes);
    breakMinutes = std::clamp(breakMinutes, 0, 24 * 60);
    rd("colorBlind", colorBlind); rd("textSize", textSize); rd("captions", captions); rd("clipRecorder", clipRecorder);
    colorBlind = std::clamp(colorBlind, 0, 3);
    textSize = std::clamp(textSize, 1.0f, 2.0f);
    rd("waterQuality", waterQuality); rd("graphicsApi", graphicsApi); rd("renderDistance", renderDistance);
    renderDistance = std::clamp(renderDistance, 1, kMaxRenderDistance);
    waterQuality = std::clamp(waterQuality, 0, 3);
    renderScale = std::clamp(renderScale, 0.5f, 2.0f);
    maxLights = std::clamp(maxLights, 0, 32);
    rd("graphicsLevel", graphicsLevel);
    graphicsLevel = std::clamp(graphicsLevel, 1, kGraphicsLevels);
    if (quality < Low || quality > Level) quality = High;
    if (quality == Auto) applyPreset(Auto);   // starts again from the benchmark's level: this computer may be faster today
    else if (quality != Custom) applyPreset(quality);   // a preset: worked out again (newer versions add to them)
}

const char* const* GraphicsSettings::breakChoiceNames() {
    static const char* const names[kBreakChoices] = {"Off", "After 30 minutes", "After 45 minutes", "After 1 hour", "After 1.5 hours", "After 2 hours"};
    return names;
}
int GraphicsSettings::breakChoiceMinutes(int choice) {
    static const int minutes[kBreakChoices] = {0, 30, 45, 60, 90, 120};
    return minutes[std::clamp(choice, 0, kBreakChoices - 1)];
}
int GraphicsSettings::breakChoiceOf(int minutes) {
    for (int i = 0; i < kBreakChoices; ++i) if (breakChoiceMinutes(i) == minutes) return i;
    return minutes <= 0 ? 0 : 3;   // (a hand-edited number shows as "1 hour"; it still uses its own)
}

const char* const* GraphicsSettings::qualityNames() {
    static const char* const names[kQualityChoices] = {"Auto", "Very Low", "Low", "Medium", "High", "Epic", "Cinematic", "Custom"};
    return names;
}

int GraphicsSettings::qualityAt(int menuIndex) {
    static const int order[kQualityChoices] = {Auto, VeryLow, Low, Medium, High, Ultra, Cinematic, Custom};
    return order[std::clamp(menuIndex, 0, kQualityChoices - 1)];
}

int GraphicsSettings::menuIndexOf(int q) {
    for (int i = 0; i < kQualityChoices; ++i) if (qualityAt(i) == q) return i;
    return menuIndexOf(High);
}

const char* GraphicsSettings::qualityHelp(int q) {
    switch (q) {
        case Auto:    return "Watches your frame rate while you play and turns the graphics down when the game gets laggy (and back up when it can).";
        case VeryLow: return "For old or slow computers and phones: no shadows or glow, the fewest lights, the least water and a shorter view. Still full sharpness.";
        case Low:     return "Fast: one simple shadow map, dark corners instead of bounced light, FXAA and a shorter view. Still full sharpness.";
        case Medium:  return "A balance of looks and speed: soft shadows, some bounced light and temporal anti-aliasing, at full sharpness.";
        case Level:   return "Your graphics level, from 1 (lightest) to 10 (Epic). Lower levels turn effects down and never look fuzzy.";
        case High:    return "Soft shadows, bounced light, temporal upscaling (TSR), full sharpness and nice water.";
        case Ultra:   return "Epic: everything turned up. The sharpest, softest shadows, the most bounced light, the most water and an unlimited view. Needs a strong graphics card.";
        case Cinematic: return "Not for playing: for screenshots, photo mode and trailers. Draws 1.5x the pixels and shrinks them, traces many more rays and keeps far more of the past frames. Very slow; hold still a moment for the cleanest picture.";
        default:      return "Your own mix of the settings below.";
    }
}

// The graphics levels, 10 (best) to 1 (lightest). Each is a preset with a few things changed;
// every one draws every pixel, so going down never makes the game look fuzzy.
void GraphicsSettings::applyStep(int level) {
    switch (std::clamp(level, 1, kGraphicsLevels)) {
        case 10: applyPreset(Ultra); break;
        case 9:  applyPreset(High); break;
        case 8:  applyPreset(High); shadowQuality = std::min(shadowQuality, 1); waterQuality = std::min(waterQuality, 1); break;
        case 7:  applyPreset(Medium); break;
        case 6:  applyPreset(Medium); waterQuality = 0; maxLights = std::min(maxLights, 8); break;
        case 5:  applyPreset(Low); renderDistance = std::max(renderDistance, 7); break;
        case 4:  applyPreset(Low); break;
        case 3:  applyPreset(Low); shadows = false; break;
        case 2:  applyPreset(Low); shadows = false; giQuality = -1; bloom = false; maxLights = std::min(maxLights, 4); break;
        default: applyPreset(VeryLow); break;
    }
}

void GraphicsSettings::applyGraphicsLevel(int level) {
    graphicsLevel = std::clamp(level, 1, kGraphicsLevels);
    applyStep(graphicsLevel);
    quality = Level;
}

// Auto's steps: the same graphics levels, 9 (High) down to 1.
void GraphicsSettings::applyAutoLevel(int level) {
    m_autoLevel = std::clamp(level, 1, kAutoTop);
    applyStep(m_autoLevel);
    quality = Auto;
}

int GraphicsSettings::shownLevel() const {
    switch (quality) {
        case Auto:    return m_autoLevel;
        case Level:   return graphicsLevel;
        case VeryLow: return 1;
        case Low:     return 4;
        case Medium:  return 7;
        case High:    return 9;
        case Ultra: case Cinematic: return 10;
        default:      return graphicsLevel;
    }
}

const char* GraphicsSettings::autoLevelName(int level) {
    static const char* const names[kGraphicsLevels] = {"1 (the lightest)", "2", "3", "4 (Low)", "5", "6", "7 (Medium)", "8",
                                                       "9 (High)", "10 (Epic)"};
    return names[std::clamp(level, 1, kGraphicsLevels) - 1];
}

const char* GraphicsSettings::graphicsLevelHelp(int level) {
    switch (std::clamp(level, 1, kGraphicsLevels)) {
        case 10: return "Epic: everything turned up, and no limit on how far you can see. Needs a strong graphics card.";
        case 9:  return "High: soft shadows, bounced light, shiny reflections, 3D clouds and nice water.";
        case 8:  return "High with simpler shadows and lighter water.";
        case 7:  return "Medium: soft shadows, some bounced light and lighter effects.";
        case 6:  return "Medium with the simplest water and fewer lamps lit.";
        case 5:  return "Low, but you still see 450 studs away.";
        case 4:  return "Low: one simple shadow map, dark corners instead of bounced light, 340 studs away.";
        case 3:  return "Low without shadows.";
        case 2:  return "No shadows, no glow, no shading in corners, fewer lamps.";
        default: return "The lightest: no shadows or glow, two lamps at most, the least water, 250 studs away.";
    }
}

float GraphicsSettings::dynFloor() const {
    // Never under half the screen in each direction (a quarter of the pixels).
    return std::clamp(0.5f / std::max(renderScale, 0.01f), 0.0f, 1.0f);
}

bool GraphicsSettings::dynamicAdjust(float dt, float gpu) {
    if (gpu >= 0.0f) { m_autoGpuSum += gpu; ++m_autoGpuFrames; }   // (for Auto's two-second look)
    if (dt <= 0.0f || dt > 1.0f) return false;   // (a long hitch, like loading, doesn't count)
    m_dynHold = std::max(0.0f, m_dynHold - dt);
    if (gpu < 0.0f) return false;   // no timing from this graphics chip: nothing to go on
    m_dynClock += dt;
    m_dynGpuSum += gpu;
    ++m_dynFrames;
    if (m_dynClock < 0.5f) return false;   // judge half a second at a time
    m_gpuAvg = m_dynGpuSum / (float)std::max(1, m_dynFrames);
    m_dynClock = 0.0f;
    m_dynGpuSum = 0.0f;
    m_dynFrames = 0;
    if (!dynamicResOn()) { m_dynScale = 1.0f; return false; }
    // The graphics chip's share of a frame: 60 FPS (or the FPS limit if that's lower),
    // with some room left so it isn't always right at the edge.
    const int cap = frameCap();
    const float fps = cap > 0 ? std::min(60.0f, (float)cap) : 60.0f;
    const float budget = 1000.0f / fps * 0.85f;
    const float lo = dynFloor();
    float next = m_dynScale;
    if (m_gpuAvg > budget && m_dynScale > lo + 0.001f) {
        // Too slow: the drawing time goes with the number of pixels (the square of the
        // scale), so straight to the size that should fit, in 5% steps.
        next = m_dynScale * std::sqrt(budget / m_gpuAvg);
        next = std::floor(next * 20.0f) / 20.0f;
        if (next >= m_dynScale - 0.001f) next = m_dynScale - 0.05f;
        next = std::max(lo, next);
    } else if (m_gpuAvg < budget * 0.6f && m_dynScale < 1.0f && m_dynHold <= 0.0f) {
        next = std::min(1.0f, m_dynScale + 0.05f);   // time to spare: a little sharper
    }
    if (std::abs(next - m_dynScale) < 0.001f) return false;
    // After going down, wait a couple of seconds before trying sharper again (no flicker).
    m_dynHold = next < m_dynScale ? 2.0f : 1.0f;
    m_dynScale = next;
    return true;
}

bool GraphicsSettings::autoAdjust(float dt) {
    if (quality != Auto || dt <= 0.0f || dt > 1.0f) return false;   // (a long hitch, like loading, doesn't count)
    m_autoClock += dt;
    ++m_autoFrames;
    m_autoHold = std::max(0.0f, m_autoHold - dt);
    m_autoBadTime = std::max(0.0f, m_autoBadTime - dt);
    if (m_autoBadTime <= 0.0f) m_autoBad = -1;
    if (m_autoClock < 2.0f) return false;   // judge two seconds at a time
    m_autoFps = m_autoFrames / m_autoClock;
    // How long the graphics chip took a frame in these two seconds (-1: it can't say).
    const float gpuAvg = m_autoGpuFrames > 0 ? m_autoGpuSum / (float)m_autoGpuFrames : -1.0f;
    m_autoClock = 0.0f;
    m_autoFrames = 0;
    m_autoGpuSum = 0.0f;
    m_autoGpuFrames = 0;
    // What "smooth" means here: 60 FPS, or the FPS limit if that's lower (30 on battery saver).
    const int cap = frameCap();
    const float target = cap > 0 ? std::min(60.0f, (float)cap) : 60.0f;
    // Slow because of the game itself (scripts, physics, lots of water), not the drawing:
    // the graphics chip is idle for most of each frame, so lower graphics wouldn't help.
    // Stay as it is instead of making the game look worse for nothing.
    const float frameMs = 1000.0f / std::max(m_autoFps, 0.1f);
    const bool gameBound = gpuAvg >= 0.0f && gpuAvg < frameMs * 0.55f;
    // Dynamic resolution goes first: while it can still draw fewer pixels, that's a
    // smoother change than turning effects off. Only when it's as low as it goes does
    // Auto step down.
    const bool pixelsLeft = dynamicResOn() && gpuAvg >= 0.0f && m_dynScale > dynFloor() + 0.001f;
    if (m_autoFps < target * 0.8f && m_autoLevel > 1 && !gameBound && !pixelsLeft) {   // laggy: a level down
        m_autoBad = m_autoLevel;
        m_autoBadTime = 90.0f;
        m_autoGood = 0;
        m_autoHold = 20.0f;
        applyAutoLevel(m_autoLevel - 1);
        return true;
    }
    if (m_autoFps >= target * 0.95f) ++m_autoGood; else m_autoGood = 0;
    // Smooth for 10 seconds: try one step up (unless that step was too slow lately).
    // (Not while dynamic resolution is drawing fewer pixels: no time to spare yet.)
    const bool fullSize = !dynamicResOn() || m_dynScale >= 0.999f;
    if (m_autoGood >= 5 && m_autoHold <= 0.0f && m_autoLevel < kAutoTop && m_autoLevel + 1 != m_autoBad && fullSize) {
        m_autoGood = 0;
        m_autoHold = 10.0f;
        applyAutoLevel(m_autoLevel + 1);
        return true;
    }
    return false;
}

const char* const* GraphicsSettings::colorBlindNames() {
    static const char* const names[] = {"Off", "Red-blind (protanopia)", "Green-blind (deuteranopia)", "Blue-blind (tritanopia)"};
    return names;
}

const char* const* GraphicsSettings::apiNames() {
#ifdef GB_GLES
    static const char* const names[] = {"Auto (best for this device)", "OpenGL ES 3.2", "OpenGL ES 3.1",
                                        "OpenGL ES 3.0 (safe mode)"};
#else
    static const char* const names[] = {"Auto (best for this computer)", "OpenGL 4.6 (newest)", "OpenGL 4.3",
                                        "OpenGL 4.1 (safe mode)"};
#endif
    return names;
}

std::string& GraphicsSettings::activeApi() {
    static std::string s;
    return s;
}

bool GraphicsSettings::touchEnabled() const {
    if (touchControls == TouchOn) return true;
    if (touchControls == TouchOff) return false;
#if defined(__ANDROID__) || defined(GB_MOBILE)
    return true;
#else
    return false;
#endif
}

static bool s_holdSaving = false;
void GraphicsSettings::holdSaving(bool on) { s_holdSaving = on; }

void GraphicsSettings::save() const {
    if (s_holdSaving) return;
    nlohmann::json j = {
        {"vsync", vsync}, {"fpsCap", fpsCap}, {"batterySaver", batterySaver}, {"showFps", showFps}, {"sawDeviceNotice", sawDeviceNotice},
        {"quality", quality}, {"shadows", shadows}, {"shadowRes", shadowRes}, {"shadowQuality", shadowQuality},
        {"bloom", bloom}, {"postFx", postFx},
        {"giQuality", giQuality}, {"aaQuality", aaQuality}, {"postQuality", postQuality}, {"textureQuality", textureQuality},
        {"groups", std::vector<int>(sg, sg + Scalability::kGroups)}, {"myCaps", std::vector<int>(myCaps, myCaps + Scalability::kGroups)},
        {"benchGpu", benchGpu}, {"benchMs", benchMs}, {"benchLevel", benchLevel},
        {"renderScale", renderScale}, {"maxLights", maxLights}, {"allowGore", allowGore}, {"checkUpdates", checkUpdates}, {"seasonTheme", seasonTheme}, {"language", std::string(language)},
        {"touchControls", touchControls}, {"touchSize", touchSize},
        {"shiftLockSwitch", shiftLockSwitch}, {"mouseSensitivity", mouseSensitivity}, {"invertCamera", invertCamera},
        {"volume", volume}, {"fullscreen", fullscreen},
        {"voiceChat", voiceChat}, {"voiceOpenMic", voiceOpenMic}, {"voiceCaptions", voiceCaptions}, {"voiceVolume", voiceVolume}, {"translateChat", translateChat},
        {"colorBlind", colorBlind}, {"textSize", textSize}, {"captions", captions}, {"clipRecorder", clipRecorder},
        {"waterQuality", waterQuality}, {"graphicsApi", graphicsApi}, {"renderDistance", renderDistance},
        {"dynamicResolution", dynamicRes}, {"graphicsLevel", graphicsLevel}, {"studioBlenderKeys", studioBlenderKeys}, {"studioSimpleLayout", studioSimpleLayout}, {"breakMinutes", breakMinutes},
    };
    if (nlohmann::json k = KeyBinds::toJson(keys); !k.empty()) j["keys"] = k;
    std::ofstream f(settingsFile());
    if (f) f << j.dump(2);
}
