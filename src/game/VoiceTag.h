#pragma once
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string>

// Voice chat's speaker icon: it floats over the head of whoever is talking and glows
// green with how loud they are, and the same icon sits next to each name in the player
// list and the menu's Players tab. Click or tap it to mute that person (only for you;
// they aren't told), and again to unmute.
//
// The small sums behind it live here, away from the drawing, so they can be tested.
namespace VoiceTag {

// The glow follows how loud they are right now (0..1): up quickly, down a little slower,
// so it pulses with their words without flickering.
inline float glowStep(float shown, float level, float dt) {
    level = std::clamp(level, 0.0f, 1.0f);
    const float rate = level > shown ? 22.0f : 7.0f;
    const float k = 1.0f - std::exp(-rate * std::max(0.0f, dt));
    return std::clamp(shown + (level - shown) * k, 0.0f, 1.0f);
}

// How far the green glow reaches around an icon of radius `r`: further the louder.
inline float glowRadius(float r, float glow) { return r * (1.2f + 0.8f * std::clamp(glow, 0.0f, 1.0f)); }

// How strong the glow is (0..255): a soft green even when quiet, bright when loud.
// `fade` (1..0) is the icon going away after they stop.
inline int glowAlpha(float glow, float fade) {
    const float a = std::clamp(0.25f + 0.65f * std::clamp(glow, 0.0f, 1.0f), 0.0f, 1.0f) * std::clamp(fade, 0.0f, 1.0f);
    return (int)std::lround(255.0f * a);
}

// Clicks and taps: the icon counts as at least a finger wide, even when it's drawn small.
constexpr float kMinHitRadius = 22.0f;
inline bool hits(float cx, float cy, float r, float px, float py) {
    const float R = std::max(r, kMinHitRadius), dx = px - cx, dy = py - cy;
    return dx * dx + dy * dy <= R * R;
}

// A point in clip space (x, y, w from viewProj * position) to pixels in the box
// (x0, y0)-(x1, y1). False when it's behind the camera or well off the screen.
inline bool toScreen(float cx, float cy, float cw, float x0, float y0, float x1, float y1, float& sx, float& sy) {
    if (cw <= 0.1f) return false;
    const float nx = cx / cw, ny = cy / cw;
    if (std::abs(nx) > 1.1f || std::abs(ny) > 1.1f) return false;
    sx = x0 + (nx * 0.5f + 0.5f) * (x1 - x0);
    sy = y0 + (0.5f - ny * 0.5f) * (y1 - y0);
    return true;
}

// The glow each name had is remembered; past 256 names the ones not drawn for a while
// (kTidyEvery frames) are cleared out, but only once in a while, not on every draw.
constexpr int kTidyEvery = 600;
inline bool timeToTidy(size_t names, int frame, int lastTidied) {
    return names > 256 && frame - lastTidied >= kTidyEvery;
}

// The name voice chat knows someone by. The player list calls the host "Name (host)",
// but their voice comes in as just "Name".
inline std::string voiceName(const std::string& listName) {
    static const std::string kHost = " (host)";
    if (listName.size() > kHost.size() && listName.compare(listName.size() - kHost.size(), kHost.size(), kHost) == 0)
        return listName.substr(0, listName.size() - kHost.size());
    return listName;
}

// A joining player's name with any " (host)" taken off the end: that mark is only for the
// host on the player list, so nobody else can look like the host (or like you, if you host).
inline std::string joinName(std::string name) {
    for (std::string bare = voiceName(name); bare != name; bare = voiceName(name)) name = bare;
    if (name == " (host)" || name.find_first_not_of(' ') == std::string::npos) return "Player";
    return name;
}

} // namespace VoiceTag
