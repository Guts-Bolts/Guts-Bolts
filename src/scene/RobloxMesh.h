#pragma once
#include <memory>
#include <string>
#include <vector>
#include <glm/glm.hpp>
#include "EditMesh.h"

// Roblox's own 3D model files (the ".mesh" behind every hat, gear and MeshPart),
// and fetching them (and their pictures) from Roblox's public asset server.
namespace RobloxMesh {

struct Bone {
    std::string name;
    int parent = -1;                 // -1 = root; otherwise index in this array
    glm::vec3 position{0.0f};        // FileMesh-local position, before centering/scaling
    glm::mat3 rotation{1.0f};
};

struct Shape {
    std::shared_ptr<EditMesh> mesh;   // points squeezed into the -0.5..0.5 box, like every part
    glm::vec3 center{0.0f};           // where the shape sat in the file (Roblox studs)...
    glm::vec3 size{1.0f};             // ...and how big it was
    std::vector<Bone> bones;          // embedded v4/v5 or chunked v6/v7 rig metadata, when present
};

// Read a mesh file: every version, from the old text "version 1.00" ones to the
// newer binary 2.00 - 7.00 ones. Uses the most detailed level of detail. Keeps the
// texture coordinates, so the item's picture wraps the shape the way it does on Roblox.
// Empty mesh (and `error` filled in) if the file can't be read.
Shape parse(const std::string& bytes, std::string* error = nullptr);

// The two readers behind parse() (docs/engine/rust.md). parse() uses the Rust one when the
// engine was built with Rust, and the C++ one for what Rust hands back (Draco-compressed
// shapes, hexadecimal numbers in the old text files) or when Rust isn't built in.
// tests/RustMeshReaderTests.cpp checks they give exactly the same shapes and errors.
Shape parseWithCpp(const std::string& bytes, std::string* error = nullptr);
// *handled = false (and nothing read) when the C++ reader has to do this file.
Shape parseWithRust(const std::string& bytes, std::string* error, bool* handled);

// Resolve a Roblox mesh asset ID, use the on-disk cache or fetch it, then decode it.
// This is the common entry point for importers; it never treats a failed download as a valid mesh.
Shape loadAsset(const std::string& content, std::string* error = nullptr);

// The number in "rbxassetid://123", "http://www.roblox.com/asset/?id=123" and
// friends; "" for anything else (like built-in "rbxasset://" files).
std::string assetId(const std::string& content);

// Download asset `id` into the games folder ("roblox/<id><ext>"), unless we already
// have it. Returns the short path (relative to the games folder), or "" if it failed.
std::string fetch(const std::string& id, const char* ext);

// A picture (a decal, a GUI image, a sky face) by its asset ID: fetch() it as a .png, and
// if the asset server sent a decal's description instead of the picture (an XML file that
// points at the real image), fetch the image it points at. Returns the short path of a
// real picture (PNG, JPEG, GIF, BMP or TGA), or "" if there isn't one.
std::string fetchPicture(const std::string& id);
// The other way round, for saving back to a Roblox file: "roblox/123.png" -> "rbxassetid://123".
// Anything else comes back as it is.
std::string pictureLink(const std::string& file);

} // namespace RobloxMesh
