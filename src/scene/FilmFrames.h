#pragma once
// Rendering a camera move out to pictures (Studio's Cutscene Maker > Render to pictures):
// which moments become frames, what the files are called, and the command that joins
// them into a video when ffmpeg is on this computer. Kept apart from the drawing so the
// tests can check it without a graphics card.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <string>

namespace FilmFrames {

// Frames for `seconds` at `fps`: the first at 0 s and the last at the very end.
inline int frameCount(double seconds, int fps) {
    if (fps <= 0 || !(seconds >= 0.0)) return 0;
    return (int)std::floor(seconds * fps + 1e-6) + 1;
}
// When frame `i` is (seconds from the start).
inline double frameTime(int i, int fps) { return fps > 0 ? (double)i / fps : 0.0; }
// frame_00001.png, frame_00002.png... (counting from 1, like video editors expect).
inline std::string fileName(int i) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "frame_%05d.png", i + 1);
    return buf;
}
inline constexpr const char* kFilePattern = "frame_%05d.png";   // (for ffmpeg)

// A cutscene's name made safe for a folder: letters, digits, spaces, - and _ (others become _).
inline std::string safeName(const std::string& name) {
    std::string out;
    for (unsigned char c : name) {
        if (out.size() >= 60) break;
        out += (std::isalnum(c) || c == ' ' || c == '-' || c == '_') ? (char)c : '_';
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    while (!out.empty() && out.front() == ' ') out.erase(out.begin());
    return out.empty() ? std::string("Cutscene") : out;
}

// A folder path that can safely go between quotes in a shell command.
inline bool quotable(const std::string& path) {
    return !path.empty() && path.find_first_of("\"$`\\\n\r%!") == std::string::npos;
}
#ifdef _WIN32
inline bool quotableHere(const std::string& path) {   // (Windows paths have backslashes)
    return !path.empty() && path.find_first_of("\"$`\n\r%!") == std::string::npos;
}
#else
inline bool quotableHere(const std::string& path) { return quotable(path); }
#endif

// The ffmpeg command that joins the frames in `folder` into `video` (an .mp4 that plays
// everywhere: H.264, yuv420p). "" if a path can't be put in a command safely.
inline std::string videoCommand(const std::string& folder, int fps, const std::string& video) {
    if (!quotableHere(folder) || !quotableHere(video) || fps <= 0 || fps > 240) return {};
    const char sep =
#ifdef _WIN32
        '\\';
#else
        '/';
#endif
    std::string cmd = "ffmpeg -y -loglevel error -framerate " + std::to_string(fps) + " -i \"" + folder + sep +
                      kFilePattern + "\" -c:v libx264 -pix_fmt yuv420p -crf 18 \"" + video + "\"";
#ifdef _WIN32
    cmd += " >NUL 2>&1";
#else
    cmd += " >/dev/null 2>&1";
#endif
    return cmd;
}

} // namespace FilmFrames
