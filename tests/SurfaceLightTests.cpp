// SurfaceLight (scene/LightShape.h): one side of a part glows, out of that side. Where the
// light comes from, saving and loading, old games' stand-in surface lights, Roblox files,
// scripts, and real light in the path tracer.
//
//   SurfaceLightTests <game file>
#include "core/Log.h"
#include "game/GameSession.h"
#include "renderer/Mesh.h"
#include "renderer/MeshLibrary.h"
#include "renderer/PathTracer.h"
#include "scene/Environment.h"
#include "scene/LightShape.h"
#include "scene/RobloxFile.h"
#include "scene/Scene.h"
#include "scene/SceneNode.h"
#include "scene/Serializer.h"

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <imgui.h>

#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <string>

namespace {
int failures = 0;
void check(bool ok, const std::string& what, const std::string& got = "") {
    std::cout << (ok ? "ok    " : "FAIL  ") << what;
    if (!ok && !got.empty()) std::cout << "   (got: " << got << ")";
    std::cout << "\n";
    if (!ok) ++failures;
}
bool near(glm::vec3 a, glm::vec3 b, float e = 1e-3f) { return glm::length(a - b) < e; }
std::string str(glm::vec3 v) { return std::to_string(v.x) + " " + std::to_string(v.y) + " " + std::to_string(v.z); }

SceneNode* find(Scene& scene, const std::string& name) {
    SceneNode* found = nullptr;
    scene.forEach([&](SceneNode* n) { if (!found && n->name == name) found = n; });
    return found;
}
SceneNode* addPart(Scene& scene, const std::string& name, glm::vec3 at, glm::vec3 size) {
    SceneNode* p = scene.addNode(name, PrimitiveType::Cube, MeshLibrary::get(PrimitiveType::Cube));
    p->transform.position = at;
    p->transform.scale = size;
    p->color = {0.7f, 0.7f, 0.7f};
    return p;
}
SceneNode* addLight(Scene& scene, SceneNode* in, LightType type, Face face = Face::Front) {
    auto l = std::make_unique<SceneNode>(lightClassName(type), NodeKind::Light);
    l->lightType = type;
    l->face = face;
    l->color = {1, 1, 1};
    l->brightness = 6.0f;
    l->range = 16.0f;
    l->spotAngle = type == LightType::Surface ? 180.0f : 90.0f;
    return scene.insert(std::move(l), in);
}

std::string run(GameSession& session, const std::string& code) {
    std::vector<Log::Entry> lines;
    Log::setCapture(&lines);
    std::string err;
    const bool ok = session.scripts().runCommand(code, err);
    Log::setCapture(nullptr);
    std::string out = ok ? "" : "ERROR " + err;
    for (const Log::Entry& e : lines) {
        if (e.level == Log::Level::Error) out += "ERROR " + e.text;
        else if (e.text.rfind("> ", 0) != 0) out += (out.empty() ? "" : "\n") + e.text;
    }
    return out;
}

// How bright the floor straight below the panel comes out in the path tracer.
float floorUnderPanel(Face face, LightType type = LightType::Surface) {
    Scene scene;
    while (!scene.root()->children.empty()) scene.removeNode(scene.root()->children.back().get());   // (no starter map or player)
    scene.environment().sunElevation = -30.0f;   // (night: only the lamp lights things)
    scene.environment().ambientIntensity = 0.0f;
    scene.environment().showSky = false;
    addPart(scene, "Floor", {0, -0.5f, 0}, {40, 1, 40});
    SceneNode* panel = addPart(scene, "Panel", {0, 4, 0}, {4, 0.4f, 4});
    if (type == LightType::Spot) addLight(scene, nullptr, type)->transform.position = {0, 3, 0};
    else addLight(scene, panel, type, face);
    PathTracer pt;
    pt.build(scene);
    const int W = 64, H = 48;
    const glm::mat4 view = glm::lookAt(glm::vec3(0, 3, 9), glm::vec3(0, 0, 0), glm::vec3(0, 1, 0));
    const glm::mat4 proj = glm::perspective(glm::radians(60.0f), (float)W / H, 0.1f, 200.0f);
    pt.setCamera(view, proj, W, H);
    while (pt.samples() < 24) pt.work(0.0f);
    // Where the floor's middle lands in the picture.
    glm::vec4 c = proj * view * glm::vec4(0, 0, 0, 1);
    c /= c.w;
    const int cx = (int)((c.x * 0.5f + 0.5f) * W), cy = (int)((0.5f - c.y * 0.5f) * H);
    glm::vec3 s(0.0f);
    int n = 0;
    for (int y = cy - 2; y <= cy + 2; ++y)
        for (int x = cx - 2; x <= cx + 2; ++x) { s += pt.pixel(x, y); ++n; }
    s /= (float)n;
    return 0.2126f * s.r + 0.7152f * s.g + 0.0722f * s.b;
}
} // namespace

int main(int argc, char** argv) {
    if (argc < 2) { std::cerr << "usage: SurfaceLightTests <game file>\n"; return 2; }
    Mesh::headless = true;
    namespace fs = std::filesystem;
    std::error_code ec;

    // --- where the light comes from ---
    {
        Scene scene;
        SceneNode* part = addPart(scene, "Box", {0, 5, 0}, {4, 2, 6});
        SceneNode* top = addLight(scene, part, LightType::Surface, Face::Top);
        LightShape s = lightShape(*top);
        check(s.surface, "a SurfaceLight is a surface");
        check(near(s.dir, {0, 1, 0}), "Face Top shines up", str(s.dir));
        check(near(s.pos, {0, 6.0f + LightShape::kLift, 0}), "from the middle of the top side", str(s.pos));
        const float area = glm::length(glm::cross(s.halfU, s.halfV)) * 4.0f;
        check(std::abs(area - 24.0f) < 1e-3f, "the glowing side is the whole 4 x 6 top", std::to_string(area));
        check(glm::dot(glm::cross(s.halfU, s.halfV), s.dir) > 0.0f, "its edges turn the way it shines");

        top->face = Face::Front;
        s = lightShape(*top);
        check(near(s.dir, {0, 0, -1}) && near(s.pos, {0, 5, -3.0f - LightShape::kLift}), "Face Front shines out of the front (-Z)", str(s.pos));
        check(std::abs(glm::length(s.halfU) * glm::length(s.halfV) * 4.0f - 8.0f) < 1e-3f, "and the front side is 4 x 2");

        part->transform.rotation = {0, 90, 0};   // (turned a quarter: the front now faces -X)
        s = lightShape(*top);
        check(near(s.dir, {-1, 0, 0}, 1e-3f), "it turns with its part", str(s.dir));

        SceneNode* lone = addLight(scene, nullptr, LightType::Surface, Face::Bottom);
        lone->transform.position = {3, 4, 0};
        s = lightShape(*lone);
        check(near(s.dir, {0, -1, 0}) && std::abs(glm::length(s.halfU) - 0.5f) < 1e-4f,
              "outside a part it's a 1 x 1 square at the light");

        SceneNode* spot = addLight(scene, nullptr, LightType::Spot);
        check(near(lightShape(*spot).dir, {0, -1, 0}), "spot lights still point down");
        check(std::string(lightClassName(LightType::Surface)) == "SurfaceLight", "its class name is SurfaceLight");
    }

    // --- saving and loading; old games ---
    {
        Scene scene;
        SceneNode* part = addPart(scene, "Panel", {0, 3, 0}, {4, 1, 4});
        SceneNode* l = addLight(scene, part, LightType::Surface, Face::Left);
        l->name = "Glow";
        l->spotAngle = 120.0f;
        // An old game's stand-in: a spot light marked as a SurfaceLight with a Face attribute.
        auto old = std::make_unique<SceneNode>("OldGlow", NodeKind::Light);
        old->lightType = LightType::Spot;
        Attribute cls;
        cls.name = "RobloxClass"; cls.type = Attribute::String; cls.s = "SurfaceLight";
        Attribute face;
        face.name = "Face"; face.type = Attribute::String; face.s = "Top";
        old->attributes = {cls, face};
        scene.insert(std::move(old), part);

        const std::string text = Serializer::saveScene(scene);
        Scene back;
        std::string err;
        check(Serializer::loadScene(back, text, &err), "the game loads again: " + err);
        SceneNode* g = find(back, "Glow");
        check(g && g->lightType == LightType::Surface && g->face == Face::Left && std::abs(g->spotAngle - 120.0f) < 1e-4f,
              "a surface light keeps its type, side and angle");
        SceneNode* o = find(back, "OldGlow");
        check(o && o->lightType == LightType::Surface && o->face == Face::Top, "an old stand-in becomes a real surface light");
        check(o && o->attributes.empty(), "and loses the stand-in attributes");
    }

    // --- Roblox files ---
    {
        const fs::path dir = fs::temp_directory_path() / "gb-surface-lights";
        fs::create_directories(dir, ec);
        const std::string xml =
            "<roblox version=\"4\"><Item class=\"Part\"><Properties><string name=\"Name\">Lamp</string></Properties>"
            "<Item class=\"SurfaceLight\"><Properties><string name=\"Name\">Panel</string><token name=\"Face\">1</token>"
            "<float name=\"Angle\">120</float><float name=\"Brightness\">3</float></Properties></Item></Item></roblox>";
        const fs::path file = dir / "lamp.rbxmx";
        { std::ofstream f(file); f << xml; }
        Scene scene;
        RobloxFile::Report report;
        std::string err;
        auto top = RobloxFile::importModel(scene, nullptr, file.string(), report, err);
        SceneNode* p = find(scene, "Panel");
        check(err.empty() && p && p->lightType == LightType::Surface, "a Roblox SurfaceLight imports as one: " + err);
        check(p && p->face == Face::Top && std::abs(p->spotAngle - 120.0f) < 1e-4f, "with its Face and Angle");
        const fs::path out = dir / "lamp-out.rbxmx";
        check(RobloxFile::exportModel(scene, top, out.string(), err), "it saves back to a Roblox file: " + err);
        std::ifstream in(out);
        const std::string saved((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        check(saved.find("class=\"SurfaceLight\"") != std::string::npos, "as a SurfaceLight");
        check(saved.find("<token name=\"Face\">1</token>") != std::string::npos, "with its Face");
        fs::remove_all(dir, ec);
    }

    // --- scripts ---
    {
        ImGui::CreateContext();
        ImGui::GetIO().DisplaySize = ImVec2(1280, 720);
        unsigned char* pixels = nullptr;
        int pw = 0, ph = 0;
        ImGui::GetIO().Fonts->GetTexDataAsRGBA32(&pixels, &pw, &ph);
        Scene scene;
        GameSession session(&scene);
        std::string err;
        if (!Serializer::loadGameFile(scene, argv[1], &err)) { std::cerr << "couldn't load: " << err << "\n"; return 1; }
        session.start();
        std::string got = run(session,
            "local p = Instance.new('Part') p.Size = Vector3.new(4, 1, 4) p.Parent = workspace "
            "local s = Instance.new('SurfaceLight') s.Parent = p "
            "print(s.ClassName, s:IsA('Light'), s.Face, s.Angle, s.Range)");
        check(got == "SurfaceLight true Front 90 16", "Instance.new('SurfaceLight') has Roblox's defaults", got);
        got = run(session, "local s = workspace:FindFirstChildWhichIsA('Part', true) "
                           "for _, p in ipairs(workspace:GetDescendants()) do if p:IsA('SurfaceLight') then s = p end end "
                           "s.Face = Enum.NormalId.Top s.Angle = 200 print(s.Face, s.Angle)");
        check(got == "Top 180", "a script can change its Face, and Angle stops at 180", got);
        bool real = false;
        scene.forEach([&](SceneNode* n) { if (n->isLight() && n->lightType == LightType::Surface && n->face == Face::Top) real = true; });
        check(real, "and it's a real surface light underneath");
        session.stop();
        ImGui::DestroyContext();
    }

    // --- real light ---
    {
        const float down = floorUnderPanel(Face::Bottom);
        const float up = floorUnderPanel(Face::Top);
        check(down > 0.05f, "a panel glowing out of its bottom lights the floor below (" + std::to_string(down) + ")");
        check(up < down * 0.2f, "one glowing out of its top doesn't (" + std::to_string(up) + ")");
        const float spot = floorUnderPanel(Face::Front, LightType::Spot);
        check(spot > 0.05f, "a spot light lights the floor below it in path-traced pictures too (" + std::to_string(spot) + ")");
    }

    std::cout << (failures ? "FAILED: " + std::to_string(failures) : std::string("all passed")) << "\n";
    return failures ? 1 : 0;
}
