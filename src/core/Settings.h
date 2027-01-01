#pragma once
#include <cstdlib>
#include <string>
#include "Scalability.h"

// Per-computer settings (not saved with games): performance and graphics
// quality. Stored in settings.json next to the program.
struct GraphicsSettings {
    // (The numbers are saved in settings.json, so new ones go on the end.)
    enum Quality { Low, Medium, High, Ultra, Custom, Auto, VeryLow, Cinematic, Level };   // (Ultra shows as "Epic")
    // The Quality menu, in the order it shows: Auto, Very Low, Low, Medium, High, Epic, Cinematic, Custom.
    static constexpr int kQualityChoices = 8;
    static const char* const* qualityNames();      // kQualityChoices names, in menu order
    static int qualityAt(int menuIndex);           // menu position -> Quality
    static int menuIndexOf(int quality);           // Quality -> menu position
    static const char* qualityHelp(int quality);   // one plain sentence about it

    // The graphics level, 1 to 10: the simple way to pick (Settings > Graphics: Automatic, or
    // Manual with a level). Each level down turns the costliest effects down a step (shadows,
    // bounced light, water, lights, how far you can see) and never draws fewer pixels, so the
    // game stays sharp on every level. 10 is Epic, 9 High, 7 Medium, 4 Low, 1 the lightest.
    // Auto walks the same levels by itself while you play (1 to 9).
    static constexpr int kGraphicsLevels = 10;
    int   graphicsLevel = 9;                         // (the level picked in Manual; saved)
    void  applyGraphicsLevel(int level);             // Manual at this level (quality = Level)
    int   shownLevel() const;                        // the level in use now (Auto's, Manual's or the preset's nearest)
    static const char* graphicsLevelHelp(int level); // what this level turns down, in a few words

    // Display
    bool  vsync       = true;   // match the monitor's refresh rate (no tearing)
    int   fpsCap      = 0;      // 0 = unlimited (only used when VSync is off)
    // Battery saver: 30 FPS and the cheaper versions of the costliest effects (3D clouds,
    // fog that catches light, mirror reflections, bounce light, big shadow maps, every
    // pixel), so a phone or laptop stays cooler and its battery lasts longer. Auto turns it
    // on by itself when the battery is low (20% or less) and not charging, and off again
    // once it's charging; computers without a battery never turn it on.
    enum BatterySaver { SaverAuto, SaverOn, SaverOff };
    int   batterySaver = SaverAuto;
    static constexpr int kSaverChoices = 3;
    static const char* const* batterySaverNames();   // "Auto (when the battery is low)", "On", "Off"
    static const char* batterySaverHelp();
    // The battery, as the device reports it (Battery.h), every half a minute or so:
    // percent -1 = no battery / unknown. True when battery saver turned on or off.
    bool  setBattery(int percent, bool charging);
    bool  setBatterySaver(int mode);                 // the menu; true when it turned on or off
    bool  saverActive() const { return m_saverActive; }
    int   batteryPercent() const { return m_batteryPct; }
    // The highest level each group may use while battery saver is on.
    static int saverCap(int group);
    // The frame-rate limit really used: the FPS limit (when VSync is off), or at most 30
    // while battery saver is on. 0 = no limit.
    int   frameCap() const;
    bool  showFps     = true;
    // The "this device can't run some features" notice (DeviceFeatures.h) was shown once.
    bool  sawDeviceNotice = false;

    // Content
    bool  allowGore   = true;   // false hides blood / gore in every game
    bool  seasonTheme = true;   // the Player dresses up for the season (its logo, and Gutstober colours in October)
    bool  checkUpdates = true;  // look for a newer version on GitHub at startup
    int   breakMinutes = 0;     // take-a-break reminder after this many minutes of playing (0 = off)
    static constexpr int kBreakChoices = 6;        // Off, 30 min, 45 min, 1 hour, 1.5 hours, 2 hours
    static const char* const* breakChoiceNames();
    static int breakChoiceMinutes(int choice);
    static int breakChoiceOf(int minutes);          // the menu position for a saved number
    char  language[16] = "";

    // Controls
    enum TouchMode { TouchAuto, TouchOn, TouchOff };
    int   touchControls = TouchAuto;
    float touchSize     = 1.0f;
    bool  shiftLockSwitch = true;
    float mouseSensitivity = 1.0f;
    bool  invertCamera  = false;
    bool  studioSimpleLayout = true;   // Studio: the everyday buttons and panels only (VIEW > Advanced shows them all)
    bool  studioBlenderKeys = false;   // Studio: S scales, A picks all, Shift+D / Shift+A... (WASD flies only while right-dragging)
    // Your own keys (KeyBinds.h): one per KeyBinds::Action, 0 = the usual key.
    static constexpr int kKeyActions = 9;
    int   keys[kKeyActions] = {};

    // Accessibility
    enum ColorBlind { SeeNormal, Protanopia, Deuteranopia, Tritanopia };
    int   colorBlind    = SeeNormal;   // shift colours so reds / greens / blues are easier to tell apart
    float textSize      = 1.0f;        // everything written on the screen, bigger (1 = normal, up to 2)
    bool  captions      = false;       // show what you hear as words at the bottom of the screen

    // Clip recorder: keep the last 30 seconds of play so F3 can save them (about 40 MB of memory)
#if defined(GB_MOBILE) || defined(__EMSCRIPTEN__)
    bool  clipRecorder  = false;
#else
    bool  clipRecorder  = true;
#endif
    static const char* const* colorBlindNames();   // 4 names, for a menu

    // Sound and screen
    float volume        = 1.0f;
    bool  fullscreen    = false;

    // Voice chat
    bool  voiceChat     = false;
    bool  voiceOpenMic  = false;
    bool  voiceCaptions = true;    // what people say on voice chat, written out in the chat (core/Captions.h)
    float voiceVolume   = 1.0f;
    bool  translateChat = true;
    bool  touchEnabled() const;

    // Graphics
    int   quality       = Auto;   // (Auto starts on High's settings, below)
    bool  shadows       = true;   // false: no shadows at all (the biggest single saving on old computers)
    int   shadowRes     = 2048;
    int   shadowQuality = 2;
    // Light bouncing off things (Scalability::GlobalIllumination): -1 none, 0 ambient
    // occlusion only (dark corners), 1..3 screen-traced bounce light (more rays each level).
    int   giQuality     = 2;   // (4 = Cinematic: full size, the most rays)
    bool  bloom         = true;
    // Smoothing jagged edges: -1 off, 0 FXAA, 1 temporal anti-aliasing (TAA), 2 temporal
    // upscaling with sharpening (TSR), 3 TSR that keeps more of the past frames.
    int   aaQuality     = 2;   // (4 = Cinematic: keeps the most frames)
    int   postQuality   = 2;   // effects: 0 none (bloom off), 1 bloom, 2 + sun rays, depth of field, motion blur, 3 + more samples
    int   textureQuality = 2;  // 0 blurrier far away .. 3 16x anisotropic filtering
    bool  postFx        = true;   // tone mapping and colour grading (the game's look: on in every preset)
    float renderScale   = 1.0f;
    int   maxLights     = 32;
    int   waterQuality  = 2;
    int   renderDistance = 8;
    static constexpr int kMaxRenderDistance = 10;
    float renderDistanceStuds() const;

    enum GraphicsApi { ApiAuto, ApiNewest, ApiMiddle, ApiSafe };
    int   graphicsApi   = ApiAuto;
    static const char* const* apiNames();
    static std::string& activeApi();

    // Water budgets are deliberately conservative at lower quality levels.
    // Particle count is a simulation cost as well as a rendering cost.
    float waterScale() const  { return waterQuality <= 0 ? 0.5f : waterQuality == 1 ? 0.75f : 1.0f; }
    int   waterBlurPasses() const { return waterQuality <= 0 ? 1 : waterQuality == 1 ? 2 : waterQuality == 2 ? 3 : 4; }
    bool  waterReflections() const { return waterQuality >= 1; }
    // Shiny parts (metal, glass, ice, wet floors...) mirror the world around them, not just
    // the sky: screen-space reflections, from High up (0 = sky only). Each level walks the
    // reflected ray further: High 20 steps, Epic 32, Cinematic 48.
    int   shinyReflections() const { int l = groupLevel(Scalability::Reflection); return l >= 2 ? l - 1 : 0; }
    // Volumetric fog: fog that takes light (sun shafts, glowing lamps) and drifts in wisps,
    // from High up (0 = the simple fog). High 20 steps a ray, Epic 32, Cinematic 56 at full size.
    int   volumetricFog() const { int l = groupLevel(Scalability::PostProcess); return l >= 2 ? l - 1 : 0; }
    // Real 3D clouds (cumulus heaps, thunderheads with anvils, the supercell), from High
    // up (0 = the painted flat clouds). High 28 steps a ray, Epic 44, Cinematic 72.
    // (Never when the processor is doing the drawing, with no real graphics chip: walking
    // a ray for every pixel of sky is far too slow there. GB_FORCE_3D_CLOUDS=1 for pictures.)
    int   volumetricClouds() const {
        static const bool force = std::getenv("GB_FORCE_3D_CLOUDS") != nullptr;
        if (m_softwareGpu && !force) return 0;
        int l = groupLevel(Scalability::PostProcess);
        return l >= 2 ? l - 1 : 0;
    }
    // Detail levels for meshes (MeshLod.h): far-away meshes are drawn as simpler copies.
    // How soon they swap, from the View distance group: Low 1.6x sooner, Medium 1.3x,
    // High as designed (a grid cell is about 3 pixels), Epic later, Cinematic never.
    float meshDetailBias() const {
        static constexpr float bias[Scalability::kLevels] = {1.6f, 1.3f, 1.0f, 0.7f, 0.0f};
        const int l = groupLevel(Scalability::ViewDistance);
        return bias[l < 0 ? 0 : l >= Scalability::kLevels ? Scalability::kLevels - 1 : l];
    }
    int   waterMaxDrops() const { return waterQuality <= 0 ? 5000 : waterQuality == 1 ? 20000 : waterQuality == 2 ? 60000 : 150000; }

    void applyPreset(int q);

    // Dynamic resolution: when the graphics chip can't keep up, the game draws fewer pixels
    // for a while (down to half of them, in small steps) and the upscaler fills them in, so
    // it stays smooth instead of stuttering; when there's time to spare it goes sharper
    // again. Off by default: going down in graphics turns effects down instead, so the game
    // never looks fuzzy (people can still turn it on; never in Cinematic: pictures should be
    // exact). It only reacts to the graphics chip's own time, so a game that's slow because
    // of its scripts or physics doesn't go blurry for nothing.
    bool  dynamicRes    = false;
    float dynScale() const { return dynamicResOn() ? m_dynScale : 1.0f; }
    bool  dynamicResOn() const { return dynamicRes && quality != Cinematic; }
    float drawScale() const { return renderScale * dynScale(); }   // what the renderer really uses
    // The lowest dynScale may go: never under half the screen's pixels in each direction
    // (and not at all when the preset already draws that few).
    float dynFloor() const;
    // Call once a frame with the frame's time and how long the graphics chip took to draw
    // it (GpuTimer, -1 = unknown). True when the drawing size changed. Not in tests with a
    // fixed clock.
    bool  dynamicAdjust(float dt, float gpuMs);
    float gpuMs() const { return m_gpuAvg; }    // the graphics chip's time a frame lately (-1 unknown)

    // Scalability (Scalability.h): each group's level, 0 Low .. 3 Epic. A preset sets them
    // all the same; setGroup() changes one (and makes the quality Custom). applyGroups()
    // turns the levels into the settings above, capped by this device's profile.
    int   sg[Scalability::kGroups] = {2, 2, 2, 2, 2, 2, 2, 2};
    void  setGroup(int group, int level);
    void  applyGroups();
    int   groupLevel(int group) const;   // the level really used (after the device's cap)
    int   groupCap(int group) const;     // the highest level this device allows
    // This device's profile, from the graphics chip's name (called once the window is
    // open). Re-applies the current preset so its caps take effect.
    void  setDevice(const std::string& gpuName, Scalability::Platform platform);
    const Scalability::DeviceProfile& device() const { return m_device; }
    // Your own caps for this computer (saved), on top of the built-in profile: 4 = no limit.
    int   myCaps[Scalability::kGroups] = {4, 4, 4, 4, 4, 4, 4, 4};

    // The quick benchmark (PlayerApp runs it once per graphics chip, on Auto): which chip,
    // how long a test frame took at High, and the level it picked (Scalability::pickLevel).
    std::string benchGpu;
    float benchMs = 0.0f;
    int   benchLevel = 2;
    bool  needsBenchmark(const std::string& gpuName) const { return quality == Auto && benchGpu != gpuName; }
    void  setBenchmark(const std::string& gpuName, float highMs, float budgetMs);
    // The same, with the level already found by drawing each one (GraphicsBenchmark::pickLevel).
    void  setBenchmarkLevel(const std::string& gpuName, float highMs, int level);

    // Auto quality: while you play, it watches the frame rate. Too slow for a few
    // seconds and it steps the graphics down (sharpness, water, shadows...); smooth
    // for a while and it tries one step up again. Only while quality is Auto.
    // Call once a frame with how long the frame took; true when it changed something.
    bool autoAdjust(float dt);
    // Low, Very Low, or Auto / Manual down at those (level 4 or under): skip the extras (depth of field...).
    bool lowEnd() const {
        return quality == Low || quality == VeryLow || ((quality == Auto || quality == Level) && shownLevel() <= 4);
    }
    static constexpr int kAutoTop = 9;              // Auto goes up to High (10, Epic, is Manual's)
    int  autoLevel() const { return m_autoLevel; }  // the graphics level Auto is on (1..kAutoTop)
    static const char* autoLevelName(int level);    // "7 (Medium)"...
    float autoFps() const { return m_autoFps; }    // the frame rate it measured last
private:
    void applyAutoLevel(int level);
    void applyStep(int level);                      // what graphics level `level` turns into (no quality change)
    float m_dynScale = 1.0f;
    float m_dynClock = 0.0f, m_dynHold = 0.0f, m_dynGpuSum = 0.0f;
    int   m_dynFrames = 0;
    float m_gpuAvg = -1.0f;                         // average GPU ms over the last half second
    float m_autoGpuSum = 0.0f;                      // (Auto's two-second window: GPU ms added up...)
    int   m_autoGpuFrames = 0;                      // (...and the frames that had a GPU time)
    void applyLevels(int level);                    // every group at `level` (no quality change)
    Scalability::DeviceProfile m_device;
    bool m_softwareGpu = false;   // llvmpipe, SwiftShader...: the processor draws
    bool m_entryGpu = false;      // a Celeron / Pentium Silver's small Intel chip (Medium at most)
    int   m_autoStart = kAutoTop;                   // the level Auto starts on (from the benchmark)
    int   m_autoLevel = kAutoTop;
    float m_autoClock = 0.0f, m_autoFps = 0.0f;
    int   m_autoFrames = 0, m_autoGood = 0;
    float m_autoHold = 0.0f;                        // seconds before it may step up again
    int   m_autoBad = -1;                           // a level that was too slow (not retried for a while)
    float m_autoBadTime = 0.0f;
    bool  m_saverActive = false;                    // battery saver is on right now
    int   m_batteryPct = -1;
    bool  m_charging = false;
    bool  updateSaver();                            // works out m_saverActive again; true if it changed
public:

    static GraphicsSettings& get();
    void load();
    void save() const;
    // Studio's phone test swaps in a phone's settings for a while: they mustn't be saved.
    static void holdSaving(bool on);
};
