// Graphics quality: the menu's presets, and Auto stepping the graphics down when a
// game is laggy (and back up when it's smooth again).
//
//   GraphicsQualityTests
#include "core/Settings.h"

#include <iostream>
#include <string>

namespace {
int failures = 0;
void check(bool ok, const std::string& what) {
    std::cout << (ok ? "ok    " : "FAIL  ") << what << "\n";
    if (!ok) ++failures;
}

// Play `seconds` at `fps` frames a second.
int play(GraphicsSettings& s, float fps, float seconds) {
    int changes = 0;
    for (int i = 0; i < (int)(fps * seconds); ++i) changes += s.autoAdjust(1.0f / fps) ? 1 : 0;
    return changes;
}
} // namespace

int main() {
    // The menu: every choice maps to a preset and back.
    for (int i = 0; i < GraphicsSettings::kQualityChoices; ++i)
        check(GraphicsSettings::menuIndexOf(GraphicsSettings::qualityAt(i)) == i,
              std::string("menu choice ") + GraphicsSettings::qualityNames()[i] + " maps back to itself");
    check(std::string(GraphicsSettings::qualityNames()[0]) == "Auto", "Auto is first in the menu");

    GraphicsSettings s;
    check(s.quality == GraphicsSettings::Auto, "new computers start on Auto");

    s.applyPreset(GraphicsSettings::VeryLow);
    check(!s.shadows && s.renderScale == 1.0f && s.waterQuality == 0, "Very Low: no shadows, light water, still full sharpness");
    check(s.renderDistanceStuds() >= 250.0f, "Very Low still sees 250 studs (less and a big map turns into sky)");
    check(s.waterMaxDrops() < 10000, "Very Low keeps the liquid small");
    s.applyPreset(GraphicsSettings::High);
    check(s.shadows && s.renderScale == 1.0f, "High: shadows back on, full sharpness");

    // Auto: smooth at 60 FPS, it stays on its best level.
    s.applyPreset(GraphicsSettings::Auto);
    check(s.quality == GraphicsSettings::Auto && s.autoLevel() == GraphicsSettings::kAutoTop, "Auto starts at the top (level 9, High)");
    check(play(s, 60.0f, 20.0f) == 0 && s.autoLevel() == GraphicsSettings::kAutoTop, "smooth: Auto changes nothing");

    // 14 FPS (Mega Water Slide on a slow computer): a step down every two seconds.
    play(s, 14.0f, 4.5f);
    check(s.autoLevel() == GraphicsSettings::kAutoTop - 2, "laggy for 4 seconds: two levels down (level " + std::to_string(s.autoLevel()) + ")");
    check(s.quality == GraphicsSettings::Auto, "still Auto after stepping down");
    play(s, 14.0f, 60.0f);
    check(s.autoLevel() == 1, "still laggy: it goes all the way down to level 1");
    check(!s.shadows && s.renderScale == 1.0f, "the bottom is Very Low, still at full sharpness");
    check(s.lowEnd(), "Auto at the bottom counts as low-end");

    // Smooth again: it waits a bit, then steps up one at a time.
    play(s, 60.0f, 5.0f);
    check(s.autoLevel() == 1, "doesn't jump straight back up");
    play(s, 60.0f, 90.0f);
    check(s.autoLevel() > 1, "smooth for a while: steps back up");

    // One long hitch (loading a game) isn't lag.
    GraphicsSettings t;
    t.applyPreset(GraphicsSettings::Auto);
    t.autoAdjust(3.0f);
    play(t, 60.0f, 4.0f);
    check(t.autoLevel() == GraphicsSettings::kAutoTop, "a single long frame doesn't count");

    // Not on Auto: never touched.
    GraphicsSettings u;
    u.applyPreset(GraphicsSettings::Ultra);
    check(play(u, 10.0f, 30.0f) == 0 && u.quality == GraphicsSettings::Ultra, "Ultra stays Ultra even when slow");

    // The graphics levels (Manual, 1 to 10): each one lighter than the one above, all sharp.
    {
        GraphicsSettings g;
        bool sharp = true, lighter = true;
        int shadowsAt = 0, prevLights = 1000, prevView = 1000, prevGi = 100;
        for (int level = GraphicsSettings::kGraphicsLevels; level >= 1; --level) {
            g.applyGraphicsLevel(level);
            sharp = sharp && g.drawScale() == 1.0f && g.renderScale == 1.0f;
            lighter = lighter && g.maxLights <= prevLights && g.renderDistance <= prevView && g.giQuality <= prevGi;
            prevLights = g.maxLights; prevView = g.renderDistance; prevGi = g.giQuality;
            if (g.shadows) shadowsAt = level;
        }
        check(sharp, "every graphics level, 1 to 10, draws every pixel (never fuzzy)");
        check(lighter, "each level down has no more lamps, view distance or bounced light than the one above");
        check(shadowsAt == 4, "shadows go off under level 4");
        g.applyGraphicsLevel(10);
        check(g.quality == GraphicsSettings::Level && g.graphicsLevel == 10 && g.shownLevel() == 10 &&
              g.renderDistance == GraphicsSettings::kMaxRenderDistance, "level 10 is Epic: no limit on how far you can see");
        g.applyGraphicsLevel(1);
        check(g.lowEnd() && !g.shadows && g.renderDistanceStuds() >= 250.0f, "level 1 is the lightest, and still sees 250 studs");
        g.applyGraphicsLevel(42);
        check(g.graphicsLevel == 10, "a level over 10 is 10");
        check(play(g, 10.0f, 30.0f) == 0 && g.quality == GraphicsSettings::Level, "a level picked by hand stays, even when slow");
        // Lower presets keep every pixel too.
        bool presetsSharp = true;
        for (int q : {GraphicsSettings::VeryLow, GraphicsSettings::Low, GraphicsSettings::Medium, GraphicsSettings::High, GraphicsSettings::Ultra}) {
            g.applyPreset(q);
            presetsSharp = presetsSharp && g.renderScale == 1.0f;
        }
        check(presetsSharp, "Very Low, Low, Medium, High and Epic all draw every pixel");
        check(!GraphicsSettings().dynamicRes, "dynamic resolution (fewer pixels when slow) is off unless turned on");
    }

    std::cout << (failures ? "FAILED: " : "all passed") << (failures ? std::to_string(failures) : "") << "\n";
    return failures ? 1 : 0;
}
