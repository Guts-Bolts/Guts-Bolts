#pragma once
#include <string>

// How many lamps the main (lit) shader can hold at once. Each lamp costs 4 "uniform
// vectors" (its place, colour, direction and wall/shadow slot) and the rest of the shader
// needs about 170 more. Computers have room for 1000+, but many phones only have 256
// (some only 224, the least OpenGL ES 3 allows), and with 32 lamps the shader needs
// about 300: on those phones it failed to build and the game couldn't draw at all.
// So the shader is built with as many lamps as fit (32, 16, 8 or 4), and if the driver
// still says no, with fewer.
namespace LitLights {

constexpr int kMost       = 32;
constexpr int kBase       = 186;   // everything but the lamps (measured 170 in WebKit, plus room)
constexpr int kPerLight   = 4;

// The most lamps that fit in `fragmentVectors` (GL_MAX_FRAGMENT_UNIFORM_VECTORS).
inline int fit(int fragmentVectors) {
    for (int n : {32, 16, 8})
        if (kBase + kPerLight * n <= fragmentVectors) return n;
    return 4;
}

// The next smaller size to try after `n` failed (0 = nothing smaller).
inline int smaller(int n) { return n > 16 ? 16 : n > 8 ? 8 : n > 4 ? 4 : 0; }

// The lit shader's text built for `n` lamps.
inline std::string source(const char* litFrag, int n) {
    std::string s = litFrag;
    const std::string def = "#define MAX_LIGHTS 32";
    const size_t at = s.find(def);
    if (at != std::string::npos) s.replace(at, def.size(), "#define MAX_LIGHTS " + std::to_string(n));
    return s;
}

} // namespace LitLights
