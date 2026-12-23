// The Roblox import report (RobloxFile::Report) says what was left out: Terrain, Humanoids,
// Animation objects and classes we don't have are counted by class, and summary() lists them.
//
//   RobloxImportReportTests
#include "renderer/Mesh.h"
#include "scene/RobloxFile.h"
#include "scene/Scene.h"
#include "scene/SceneNode.h"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

namespace {
int failures = 0;
void check(bool ok, const std::string& what) {
    std::cout << (ok ? "ok    " : "FAIL  ") << what << "\n";
    if (!ok) ++failures;
}
std::string item(const std::string& cls, const std::string& name, const std::string& inside = "") {
    return "<Item class=\"" + cls + "\"><Properties><string name=\"Name\">" + name + "</string></Properties>" + inside + "</Item>";
}
} // namespace

int main() {
    Mesh::headless = true;   // (no graphics card needed)
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "gb-roblox-report";
    fs::create_directories(dir);
    const std::string xml = "<roblox version=\"4\">" +
        item("Model", "Stuff",
             item("Part", "Floor") + item("Terrain", "Terrain") + item("Humanoid", "Humanoid") +
             item("Animation", "Wave") + item("Animation", "Dance") + item("UIPageLayout", "Pages") +
             item("IntValue", "Score") + item("Camera", "Camera")) +
        "</roblox>";
    const fs::path file = dir / "stuff.rbxmx";
    { std::ofstream f(file); f << xml; }

    Scene scene;
    RobloxFile::Report report;
    std::string err;
    auto top = RobloxFile::importModel(scene, nullptr, file.string(), report, err);
    check(err.empty() && top.size() == 1, "the model imports: " + err);
    check(report.parts == 1, "the part comes across");
    auto count = [&](const char* cls) { auto it = report.skipped.find(cls); return it == report.skipped.end() ? 0 : it->second; };
    check(count("Terrain") == 1, "Terrain is listed as left out");
    check(count("Humanoid") == 1, "so is the Humanoid");
    check(count("Animation") == 2, "both Animation objects are counted");
    check(count("UIPageLayout") == 1, "a class we don't have is listed");
    check(count("IntValue") == 0, "an IntValue isn't left out (it becomes an attribute)");
    check(count("Camera") == 0, "nor is the Camera (we have our own)");
    check(report.skippedCount() == 5, "five things left out in all");
    const std::string s = report.summary();
    check(s.find("Left out: Animation x2") != std::string::npos && s.find("Terrain x1") != std::string::npos, "the summary lists them: " + s);
    bool terrainNote = false;
    for (const std::string& n : report.notes) if (n.find("Terrain") != std::string::npos) terrainNote = true;
    check(terrainNote, "and a note explains Terrain");

    std::error_code ec;
    fs::remove_all(dir, ec);
    std::cout << (failures ? "FAILED " : "all good ") << failures << "\n";
    return failures ? 1 : 0;
}
