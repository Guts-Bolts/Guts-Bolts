#pragma once
// Files a game uses that are only on its maker's computer.
//
// A picture or sound in a game is "gb:<id>" (uploaded to Guts&Bolts, so everyone gets it), a
// built-in name, or a file. A file that came with Guts&Bolts (games/shipped-files.txt) is on
// everyone's computer too. Any other file, like "C:/Users/me/Downloads/jump.wav" written by an
// AI agent, only works on the computer that made the game: everyone else sees nothing and hears
// nothing. Studio uploads those when a game is published (Editor::publishGame) and the
// upload_asset AI tool uploads them on request; both servers refuse a game that still points at
// a file on someone's computer (publishProblem).
//
// Nothing here touches the disk: the caller says which files exist.
#include <map>
#include <set>
#include <string>
#include <vector>
#include <nlohmann/json.hpp>

namespace LocalAssets {

enum class Kind { Picture, Sound, Mesh, Video, Other };

// By the file's extension ("jump.WAV" -> Sound). Other = no extension we know.
Kind kindOf(const std::string& path);
// What Guts&Bolts can upload as it is: .png / .jpg / .jpeg pictures (decals) and .mp3 / .wav /
// .ogg / .flac sounds (audio).
bool uploadable(const std::string& path);
// The upload kind for it: "decal" or "audio" ("" = can't be uploaded as it is).
std::string uploadKind(const std::string& path);
// The lower-case extension without the dot ("" = none).
std::string extension(const std::string& path);
// The file's own name, without any folders ("C:\\a\\b\\jump.wav" -> "jump.wav").
std::string fileName(const std::string& path);

// A full path on somebody's computer: "C:\\..." "C:/...", "\\\\server\\...", "file:...", "~/...",
// "/Users/...", "/home/...". (One line, at most 1024 characters.)
bool isAbsoluteLocal(const std::string& s);
// Already fine for everyone: "gb:<id>", "builtin:...", web addresses and Roblox ids.
bool isRemote(const std::string& s);
// A file reference: a full local path, or a relative path ending in a picture / sound / mesh /
// video extension ("Ball Bearing Bash/ramp.png"). Not uploaded yet.
bool isLocalRef(const std::string& s);

// The string literals in a script, decoded ("a\\\\b" -> "a\\b"), comments skipped.
struct LuaString {
    size_t      start = 0, end = 0;   // the literal's contents in the source: [start, end)
    std::string value;                // decoded
    bool        escaped = false;      // its contents use backslash escapes
    char        quote = '"';          // '"', '\'', '`', or '[' for a long string ([[...]])
    int         line = 1;
};
std::vector<LuaString> luaStrings(const std::string& source);

// One file reference in a game.
struct Ref {
    std::string value;            // the reference itself
    std::string where;            // the object it's on ("Workspace.Marbles.Ruby"), or the script
    bool        inScript = false; // a string in a script (else a property)
    int         line = 0;         // the script line (inScript)
    bool        folder = false;   // a full path ending in / or \\ (a folder a script adds file names to)
};
// Every file reference in a saved game (or one object), each value once (the first place it's at).
std::vector<Ref> find(const nlohmann::json& scene);

// Puts the new value in for each old one: whole property values, and whole string literals in
// scripts. Returns how many it changed.
int swap(nlohmann::json& j, const std::map<std::string, std::string>& to);
// The same for one script's source.
std::string swapInScript(const std::string& source, const std::map<std::string, std::string>& to, int* changed = nullptr);

// The files that came with Guts&Bolts, from games/shipped-files.txt (one path a line, relative to
// the games folder, '#' starts a comment). Paths compare with forward slashes.
std::set<std::string> parseShipped(const std::string& text);
bool isShipped(const std::set<std::string>& shipped, const std::string& rel);

// Why the server won't take this game ("" = it's fine): it still points at a file on its maker's
// computer. Names only the file, never the folders (they often hold the maker's name).
// worker/local-paths.js says the same words.
std::string publishProblem(const std::string& gameJson);

} // namespace LocalAssets
