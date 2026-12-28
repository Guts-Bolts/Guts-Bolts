// Medium on any computer (an Intel Celeron included): dynamic resolution, Auto that
// doesn't lower graphics when the game itself is the slow part, and the small Intel
// chips' profile.
//
//   DynamicResolutionTests
#include "core/Scalability.h"
#include "core/Settings.h"

#include <cmath>
#include <iostream>
#include <string>

namespace {
int failures = 0;
void check(bool ok, const std::string& what) {
    std::cout << (ok ? "ok    " : "FAIL  ") << what << "\n";
    if (!ok) ++failures;
}
// `seconds` of play at `fps`, the graphics chip taking `gpuMs` a frame (or a function of the
// drawing scale: a frame's drawing time goes with the number of pixels).
template <class Gpu>
void play(GraphicsSettings& s, float fps, float seconds, Gpu gpu, bool autoQ = true) {
    for (int i = 0; i < (int)(fps * seconds); ++i) {
        s.dynamicAdjust(1.0f / fps, gpu(s));
        if (autoQ) s.autoAdjust(1.0f / fps);
    }
}
} // namespace

int main() {
    using GS = GraphicsSettings;
    using namespace Scalability;

    // --- The small Intel chips ------------------------------------------------------
    check(entryLevelIntel("Intel(R) UHD Graphics 600"), "Celeron N4000's chip (Windows name) is entry-level");
    check(entryLevelIntel("Mesa Intel(R) UHD Graphics 605 (GLK 3)"), "Pentium Silver's chip (Linux name) is entry-level");
    check(entryLevelIntel("Mesa Intel(R) HD Graphics 500 (APL 2)"), "Celeron N3350's chip is entry-level");
    check(entryLevelIntel("Mesa DRI Intel(R) HD Graphics (BYT)"), "a Bay Trail Atom/Celeron is entry-level");
    check(entryLevelIntel("Intel(R) UHD Graphics"), "the plain Windows name (Celeron N4500 / N100) is entry-level");
    check(!entryLevelIntel("Intel(R) UHD Graphics 620"), "a Core i5's UHD 620 isn't");
    check(!entryLevelIntel("Intel(R) Iris(R) Xe Graphics"), "Iris Xe isn't");
    check(!entryLevelIntel("NVIDIA GeForce GTX 1650/PCIe/SSE2"), "an NVIDIA card isn't");
    {
        const DeviceProfile p = profileFor("Intel(R) UHD Graphics 600", Desktop);
        bool medium = true;
        for (int g = 0; g < kGroups; ++g)
            if (g != Texture && g != ViewDistance && p.cap[g] > 1) medium = false;
        check(medium, "an entry-level chip is capped at Medium (textures and view distance excepted)");
    }
    {
        GS s;
        s.setDevice("Intel(R) UHD Graphics 600", Desktop);
        s.applyPreset(GS::Auto);
        check(s.autoLevel() >= 2, "Auto starts no higher than Medium on a Celeron (even before the benchmark)");
        s.setBenchmarkLevel("Intel(R) UHD Graphics 600", 40.0f, 2);
        check(s.autoLevel() >= 2, "...and still Medium when the benchmark thought High fits");
        s.setBenchmarkLevel("Intel(R) UHD Graphics 600", 120.0f, 0);
        check(s.autoLevel() == 4, "the benchmark's own answer wins when it's lower (Low)");
    }
    {
        GS s;
        s.setDevice("NVIDIA GeForce RTX 3060", Desktop);
        s.setBenchmarkLevel("NVIDIA GeForce RTX 3060", 6.0f, 2);
        s.applyPreset(GS::Auto);
        check(s.autoLevel() == 0, "a fast card still starts at High");
    }

    // --- Dynamic resolution ---------------------------------------------------------
    {
        GS s;
        s.setDevice("NVIDIA GeForce RTX 3060", Desktop);
        s.applyPreset(GS::Medium);
        check(s.dynamicRes && s.dynScale() == 1.0f, "dynamic resolution is on, at full size to start");
        const float base = s.renderScale;
        check(std::abs(s.dynFloor() * base - 0.5f) < 1e-3f, "it never goes under half the screen");
        // The chip takes 30 ms at full size: too slow for 60 FPS.
        auto heavy = [](const GS& g) { return 30.0f * g.dynScale() * g.dynScale(); };
        play(s, 33.0f, 4.0f, heavy, false);
        check(s.dynScale() < 0.999f, "a heavy scene: it draws fewer pixels");
        const float drawMs = heavy(s);
        check(drawMs <= 1000.0f / 60.0f, "...enough to fit a 60 FPS frame (" + std::to_string(drawMs) + " ms)");
        check(s.dynScale() >= s.dynFloor() - 1e-4f, "...but not under the floor");
        check(s.quality == GS::Medium, "...and the quality is still Medium");
        // The scene gets light: back to full sharpness.
        play(s, 60.0f, 12.0f, [](const GS&) { return 3.0f; }, false);
        check(s.dynScale() == 1.0f, "a light scene: back to every pixel");
        // Off: always full size.
        s.dynamicRes = false;
        play(s, 33.0f, 4.0f, heavy, false);
        check(s.dynScale() == 1.0f && s.drawScale() == s.renderScale, "switched off: always full size");
        // No timing from this chip (phones): nothing changes.
        GS p;
        p.applyPreset(GS::Medium);
        play(p, 20.0f, 4.0f, [](const GS&) { return -1.0f; }, false);
        check(p.dynScale() == 1.0f, "no GPU timing (phones, web): stays at full size");
        // Cinematic: exact pictures.
        GS c;
        c.applyPreset(GS::Cinematic);
        play(c, 10.0f, 4.0f, [](const GS&) { return 90.0f; }, false);
        check(c.dynScale() == 1.0f, "Cinematic never changes size");
    }

    // --- Auto: resolution first, effects later, nothing when the game is the slow part ---
    {
        GS s;
        s.setDevice("NVIDIA GeForce RTX 3060", Desktop);
        s.applyPreset(GS::Auto);
        check(s.autoLevel() == 0, "Auto starts at High");
        // 25 FPS, but the chip only takes 6 ms: the game's scripts / physics are the slow part.
        play(s, 25.0f, 12.0f, [](const GS&) { return 6.0f; });
        check(s.autoLevel() == 0, "the game is slow, not the drawing: Auto keeps High");
        check(s.dynScale() == 1.0f, "...and stays sharp");

        // Now the drawing really is too much (the frame time is the chip's time).
        GS d;
        d.setDevice("NVIDIA GeForce RTX 3060", Desktop);
        d.applyPreset(GS::Auto);
        auto draw = [](const GS& g) { return 34.0f * g.drawScale() * g.drawScale(); };
        // A simple loop: the frame rate is whatever the chip allows.
        for (int i = 0; i < 40 * 30; ++i) {
            const float ms = std::max(draw(d), 1000.0f / 60.0f);
            d.dynamicAdjust(ms / 1000.0f, draw(d));
            d.autoAdjust(ms / 1000.0f);
        }
        check(d.dynScale() < 0.999f || d.autoLevel() > 0, "a heavy scene on Auto: it does something");
        check(draw(d) <= 1000.0f / 60.0f * 1.05f, "...and ends up smooth (" + std::to_string(draw(d)) + " ms a frame)");
        // Without GPU timing it still steps down as before (phones).
        GS o;
        o.applyPreset(GS::Auto);
        for (int i = 0; i < 25 * 8; ++i) { o.dynamicAdjust(1.0f / 25.0f, -1.0f); o.autoAdjust(1.0f / 25.0f); }
        check(o.autoLevel() > 0, "no GPU timing: Auto steps down when laggy, like before");
    }

    std::cout << (failures ? "FAILED: " + std::to_string(failures) : std::string("all passed")) << "\n";
    return failures ? 1 : 0;
}
