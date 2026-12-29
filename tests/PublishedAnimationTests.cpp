// Animations by ID: Studio's Animation Editor publishes an animation to Guts&Bolts and
// gives its ID; a script sets Animation.AnimationId = "gb:<ID>" (or the bare number) and
// LoadAnimation plays that published animation, fetched once per game. Here the published
// file is already on this computer (the downloads folder), like after a first download.
#include "core/Log.h"
#include "core/Paths.h"
#include "game/GameSession.h"
#include "renderer/Mesh.h"
#include "renderer/MeshLibrary.h"
#include "scene/Animation.h"
#include "scene/Scene.h"

#include <imgui.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

namespace {
int failures = 0;
void check(bool ok, const std::string& what) {
    std::cout << (ok ? "ok    " : "FAIL  ") << what << "\n";
    if (!ok) ++failures;
}
bool has(const std::vector<Log::Entry>& lines, const std::string& text) {
    for (const Log::Entry& e : lines) if (e.text.find(text) != std::string::npos) return true;
    return false;
}
SceneNode* part(Scene& scene, SceneNode* parent, const char* name, glm::vec3 at) {
    SceneNode* p = scene.addNode(name, PrimitiveType::Cube, MeshLibrary::get(PrimitiveType::Cube));   // (posed parts have a shape)
    scene.reparent(p, parent);
    p->transform.position = at;
    p->transform.scale = {1, 1, 1};
    p->anchored = true;
    return p;
}
// A published animation, as Studio's Publish writes it: the Left Arm rises 5 studs in 1 second.
const char* kPublished = R"({"format":"gbanim","version":1,"name":"Rise","clip":{"loop":false,"priority":"Action",
  "keys":[{"t":0,"poses":{"Left Arm":{"pos":[0,0,0],"rot":[0,0,0]}}},{"t":1,"poses":{"Left Arm":{"pos":[0,5,0],"rot":[0,0,0]}}}]}})";
} // namespace

int main() {
    Mesh::headless = true;
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = ImVec2(1280, 720);
    io.IniFilename = nullptr;
    unsigned char* pixels = nullptr;
    int fw = 0, fh = 0;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &fw, &fh);

    // The reading helpers.
    check(Anim::publishedId("gb:4821") == "4821", "gb:4821 is published animation 4821");
    check(Anim::publishedId(" 4821 ") == "4821", "a bare number works too");
    check(Anim::publishedId("").empty(), "empty means the Animation's own keyframes");
    check(Anim::publishedId("http://example.com/a?id=5").empty(), "a web link isn't an animation ID");
    check(Anim::publishedId("gb:../../x").empty(), "an ID can't climb out of the downloads folder");
    Anim::Clip c;
    std::string name;
    check(Anim::parseFile(kPublished, c, &name) && name == "Rise" && c.keys.size() == 2 && c.length() == 1.0f,
          "a .gbanim file reads (name and keyframes)");
    check(!Anim::parseFile("{\"nodes\":[]}", c), "a model file isn't an animation");

    // Put the "downloaded" animation where a download would leave it.
    const std::string id = "9904821";
    const std::filesystem::path file = Paths::downloadsFolder() / (id + ".json");
    { std::ofstream out(file, std::ios::binary | std::ios::trunc); out << kPublished; }
    const std::filesystem::path notAnim = Paths::downloadsFolder() / "9904822.json";
    { std::ofstream out(notAnim, std::ios::binary | std::ios::trunc); out << "{\"nodes\":[]}"; }

    std::vector<Log::Entry> lines;
    Log::setCapture(&lines);
    {
        Scene scene;
        SceneNode* rig = scene.insert(std::make_unique<SceneNode>("Dummy", NodeKind::Model), nullptr);
        part(scene, rig, "Torso", {0, 3, 0});
        part(scene, rig, "Left Arm", {2, 3, 0});
        auto s = std::make_unique<SceneNode>("Dance", NodeKind::Script);
        s->source = R"(
local rig = workspace.Dummy
local anim = Instance.new("Animation")
print("TEST empty [" .. anim.AnimationId .. "]")
anim.AnimationId = 9904821
print("TEST id " .. anim.AnimationId)
local track = rig:LoadAnimation(anim)
print(string.format("TEST length %.1f", track.Length))
local y0 = rig["Left Arm"].Position.Y
track:Play(0)
task.wait(0.6)   -- (halfway: a finished animation lets go, and the part goes back)
print(string.format("TEST rose %.1f", rig["Left Arm"].Position.Y - y0))
local again = Instance.new("Animation")
again.AnimationId = "gb:9904821"
print(string.format("TEST second %.1f", rig:LoadAnimation(again).Length))
local wrong = Instance.new("Animation")
wrong.AnimationId = "gb:9904822"
print(string.format("TEST wrong %.1f", rig:LoadAnimation(wrong).Length))
local missing = Instance.new("Animation")
missing.AnimationId = "gb:9904823"
print(string.format("TEST missing %.1f", rig:LoadAnimation(missing).Length))
local link = Instance.new("Animation")
link.AnimationId = "http://example.com/x"
print(string.format("TEST link %.1f", rig:LoadAnimation(link).Length))
anim.AnimationId = ""
print("TEST cleared [" .. anim.AnimationId .. "]")
print("TEST done")
)";
        scene.insert(std::move(s), nullptr);
        GameSession session(&scene);
        session.start();
        for (int i = 0; i < 3 * 60; ++i) {
            ImGui::NewFrame();
            session.update(1.0f / 60.0f, 0.0f, false);
            ImGui::EndFrame();
        }
        session.stop();
    }
    Log::setCapture(nullptr);
    std::error_code ec;
    std::filesystem::remove(file, ec);
    std::filesystem::remove(notAnim, ec);
    for (const Log::Entry& e : lines)
        if (e.text.rfind("TEST", 0) == 0 || e.level != Log::Level::Info) std::cout << "      " << e.text << "\n";

    check(has(lines, "TEST empty []"), "a new Animation has no AnimationId");
    check(has(lines, "TEST id gb:9904821"), "a number becomes gb:<ID>");
    check(has(lines, "TEST length 1.0"), "LoadAnimation gets the published keyframes (1 second long)");
    bool rose = false;
    for (const Log::Entry& e : lines)
        if (e.text.rfind("TEST rose ", 0) == 0) { const double d = std::stod(e.text.substr(10)); rose = d > 1.5 && d < 4.5; }
    check(rose, "playing it moves the part the way the published animation says (about 3 of the 5 studs at 0.6 s)");
    check(has(lines, "TEST second 1.0"), "a second Animation with the same ID gets it too");
    check(has(lines, "TEST wrong 0.0") && has(lines, "gb:9904822 isn't an animation"), "an ID that isn't an animation says so and plays nothing");
    check(has(lines, "TEST missing 0.0") && has(lines, "gb:9904823"), "an ID it can't fetch says so in Output and plays nothing");
    check(has(lines, "TEST link 0.0") && has(lines, "isn't a Guts&Bolts animation ID"), "a link from somewhere else says it isn't an animation ID");
    check(has(lines, "TEST cleared []"), "setting \"\" goes back to its own keyframes");
    check(has(lines, "TEST done"), "the script ran to the end");
    bool errors = false;
    for (const Log::Entry& e : lines) if (e.level == Log::Level::Error) errors = true;
    check(!errors, "no script errors");
    std::cout << (failures ? "FAILED: " + std::to_string(failures) : std::string("all passed")) << "\n";
    return failures ? 1 : 0;
}
