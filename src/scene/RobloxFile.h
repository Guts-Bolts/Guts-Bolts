#pragma once
#include <map>
#include <string>
#include <vector>

class Scene;
class SceneNode;
namespace RobloxAnim { struct Clip; }

// Roblox place and model files: .rbxl / .rbxm (binary) and .rbxlx / .rbxmx (XML).
//
// Importing turns Roblox objects into Guts and Bolts ones (Parts, MeshParts, Models,
// Scripts, lights, sounds, attachments, constraints and the older joints (Weld,
// Motor6D...), GUIs, attributes and tags). See README.md for what doesn't come yet.
// Roblox is measured in studs and its characters are twice the size of ours,
// so everything is scaled by 1/2 on the way in and by 2 on the way out.
// Exporting writes XML (.rbxlx / .rbxmx), which Roblox Studio opens directly.
namespace RobloxFile {

struct Report {
    int parts = 0, models = 0, scripts = 0, lights = 0, sounds = 0, constraints = 0, other = 0;
    std::vector<std::string> notes;   // things that couldn't come across exactly
    std::map<std::string, int> skipped;   // Roblox classes left out (or kept only as a folder), how many of each
    int skippedCount() const;
    std::string summary() const;          // counts, then what was left out ("Terrain x1, Animation x3")
};

bool isRobloxFile(const std::string& path);   // by extension
bool isPlace(const std::string& path);         // .rbxl / .rbxlx

// Replace the scene with a Roblox place (.rbxl / .rbxlx).
bool importPlace(Scene& scene, const std::string& path, Report& report, std::string& error);
// Add a Roblox model (.rbxm / .rbxmx, or a place's Workspace) under `parent`.
// Returns the new top-level objects.
std::vector<SceneNode*> importModel(Scene& scene, SceneNode* parent, const std::string& path,
                                    Report& report, std::string& error);

// Save the whole game as a Roblox place (.rbxlx).
bool exportPlace(Scene& scene, const std::string& path, std::string& error);
// Save some objects as a Roblox model (.rbxmx).
bool exportModel(Scene& scene, const std::vector<SceneNode*>& nodes, const std::string& path, std::string& error);

// The animations in a Roblox file: every KeyframeSequence in a .rbxm / .rbxmx (as
// Roblox wrote it; RobloxAnim::convert makes them fit our characters). False with
// a reason if there are none (or it's only a link to one on Roblox's site).
bool readAnimations(const std::string& path, std::vector<RobloxAnim::Clip>& out, std::string& error);

// For tests/RustPlaceChunksTests.cpp (docs/engine/rust.md): what the C++ (rust = false) or
// Rust (rust = true) way of unpacking a binary file's chunks makes of it. describeChunks
// lists each chunk ("KIND:<its bytes in hex>"), describeBinary every object and property
// read; both end with "error: ..." if the file can't be read. *handled = false when Rust
// isn't built in or handed the file back.
std::string describeChunks(const std::string& bytes, bool rust, bool* handled = nullptr);
std::string describeBinary(const std::string& bytes, bool rust, bool* handled = nullptr);

} // namespace RobloxFile
