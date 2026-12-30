// Big game speed check: how Studio copes with a whole imported game.
//
// It builds a big game in memory the way an imported Roblox place looks (a city of
// buildings, each a Model holding floors of parts, windows, a few custom meshes, a light
// and a script), saves it as a Roblox place (.rbxlx) and imports it back, then times the
// things Studio does with a game that size:
//   - importing the place,
//   - checking for changes for undo: the full check (saving the whole game to compare it) and
//     the quick fingerprint Studio uses on big games instead (ChangeWatch.h),
//   - working out where every part is (drawing and picking do it all the time),
//   - a click in the 3D view (which part is under the mouse),
//   - drawing the Explorer,
//   - one step of the game after pressing Play.
// It prints the numbers, and fails if any of them is far over its budget, so Studio can't
// quietly get slow again with big games.
//
//   BigGameSpeedTests [parts, default 20000] [--report] [--keep <file.rbxlx>] [--play-frames N]
// The budgets are loose on purpose (a slow, shared test machine passes). --report only
// prints the numbers and never fails.
#include "editor/ChangeWatch.h"
#include "core/FrameProfile.h"
#include "game/GameSession.h"
#include "editor/panels/OutlinerPanel.h"
#include "renderer/Mesh.h"
#include "renderer/MeshLibrary.h"
#include "scene/Acoustics.h"
#include "scene/EditMesh.h"
#include "scene/Physics.h"
#include "scene/RobloxFile.h"
#include "scene/Scene.h"
#include "scene/SceneNode.h"
#include "scene/Serializer.h"

#include <glm/gtc/matrix_transform.hpp>
#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <cmath>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <functional>
#include <iostream>
#include <memory>
#include <random>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {

int failures = 0;
bool reportOnly = false;

using Clock = std::chrono::steady_clock;
double msSince(Clock::time_point t0) { return std::chrono::duration<double, std::milli>(Clock::now() - t0).count(); }

// The quickest of a few runs (the slow ones are other programs getting in the way).
double best(int runs, const std::function<void()>& fn) {
    double b = 1e30;
    for (int i = 0; i < runs; ++i) {
        const auto t0 = Clock::now();
        fn();
        b = std::min(b, msSince(t0));
    }
    return b;
}

void line(const char* what, double ms, double budget) {
    const bool ok = reportOnly || ms <= budget;
    std::printf("%s %-46s %9.2f ms   (budget %.0f ms)\n", ok ? "ok   " : "FAIL ", what, ms, budget);
    if (!ok) ++failures;
}

int countParts(SceneNode* n) {
    int c = n->isPart() ? 1 : 0;
    for (auto& k : n->children) c += countParts(k.get());
    return c;
}

// A small custom mesh, like a MeshPart from an imported game (a bevelled crate, ~200 faces).
std::shared_ptr<EditMesh> crateMesh() {
    auto m = std::make_shared<EditMesh>();
    const int n = 10;
    for (int y = 0; y <= n; ++y)
        for (int x = 0; x <= n; ++x) {
            const float fx = (float)x / n - 0.5f, fy = (float)y / n - 0.5f;
            m->verts.push_back({fx, fy, 0.5f - 0.05f * (fx * fx + fy * fy)});
        }
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x) {
            const uint32_t a = y * (n + 1) + x;
            m->faces.push_back({a, a + 1, a + n + 2, a + n + 1});
        }
    return m;
}

// A city of buildings: Workspace > City > Block > Building > Floor > parts. `parts` is roughly
// how many parts it ends up with.
void buildCity(Scene& scene, int parts) {
    std::mt19937 rng(7);
    std::uniform_real_distribution<float> u(0.0f, 1.0f);
    auto mesh = crateMesh();
    SceneNode* city = scene.insert(std::make_unique<SceneNode>("City", NodeKind::Model), scene.root());
    const int perBuilding = 60;
    const int buildings = std::max(1, parts / perBuilding);
    const int side = (int)std::ceil(std::sqrt((double)buildings));
    SceneNode* block = nullptr;
    int made = 0;
    for (int b = 0; b < buildings; ++b) {
        if (b % 10 == 0) block = scene.insert(std::make_unique<SceneNode>("Block" + std::to_string(b / 10), NodeKind::Model), city);
        auto building = std::make_unique<SceneNode>("Building" + std::to_string(b), NodeKind::Model);
        building->transform.position = {(float)(b % side) * 30.0f, 0.0f, (float)(b / side) * 30.0f};
        building->transform.rotation = {0.0f, 90.0f * (float)(b % 4), 0.0f};
        SceneNode* bld = scene.insert(std::move(building), block);
        const int floors = 4;
        for (int f = 0; f < floors; ++f) {
            auto floor = std::make_unique<SceneNode>("Floor" + std::to_string(f), NodeKind::Model);
            floor->transform.position = {0.0f, (float)f * 4.0f, 0.0f};
            SceneNode* fl = scene.insert(std::move(floor), bld);
            for (int p = 0; p < perBuilding / floors; ++p) {
                const int kind = p % 15;
                PrimitiveType shape = kind == 13 ? PrimitiveType::Cylinder : kind == 14 ? PrimitiveType::Sphere : PrimitiveType::Cube;
                auto part = std::make_unique<SceneNode>(kind < 4 ? "Wall" : kind < 10 ? "Window" : "Part");
                part->primitiveType = shape;
                part->mesh = MeshLibrary::get(shape);
                part->anchored = true;
                part->transform.position = {u(rng) * 20.0f - 10.0f, u(rng) * 3.0f, u(rng) * 20.0f - 10.0f};
                part->transform.rotation = {0.0f, u(rng) < 0.3f ? u(rng) * 90.0f : 0.0f, 0.0f};
                part->transform.scale = {1.0f + u(rng) * 4.0f, 1.0f + u(rng) * 2.0f, 0.5f + u(rng)};
                part->color = {u(rng), u(rng), u(rng)};
                part->transparency = kind >= 4 && kind < 10 ? 0.4f : 0.0f;
                SceneNode* placed = scene.insert(std::move(part), fl);
                if (kind == 12) MeshEdit::attach(*placed, mesh);   // a MeshPart
                ++made;
            }
        }
        auto lamp = std::make_unique<SceneNode>("Lamp", NodeKind::Light);
        lamp->transform.position = {0.0f, 14.0f, 0.0f};
        scene.insert(std::move(lamp), bld);
        auto script = std::make_unique<SceneNode>("DoorScript", NodeKind::Script);
        script->source = "local door = script.Parent\nprint(door.Name)\n";
        scene.insert(std::move(script), bld);
    }
    (void)made;
}

} // namespace

int main(int argc, char** argv) {
    int parts = 20000;
    int playFrames = 60;   // --play-frames: steps of Play to time
    std::string keep;   // --keep: also leave the test place here (to open it in Studio)
    for (int i = 1; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--report")) reportOnly = true;
        else if (!std::strcmp(argv[i], "--keep") && i + 1 < argc) keep = argv[++i];
        else if (!std::strcmp(argv[i], "--play-frames") && i + 1 < argc) playFrames = std::max(1, std::atoi(argv[++i]));
        else parts = std::max(100, std::atoi(argv[i]));
    }
    Mesh::headless = true;
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = ImVec2(1600, 900);
    io.IniFilename = nullptr;
    unsigned char* pixels = nullptr;
    int pw = 0, ph = 0;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &pw, &ph);

    // 1. Build the game and save it as a Roblox place.
    Scene made;
    buildCity(made, parts);
    const fs::path place = !keep.empty() ? fs::path(keep) : fs::temp_directory_path() / ("gb-big-game-" + std::to_string(parts) + ".rbxlx");
    std::string err;
    if (!RobloxFile::exportPlace(made, place.string(), err)) { std::cerr << "couldn't save the test place: " << err << "\n"; return 1; }
    const double scale = parts / 20000.0;   // budgets are for 20000 parts

    // 2. Import it, the way File > Open / dropping a .rbxlx does.
    Scene scene;
    RobloxFile::Report report;
    auto t0 = Clock::now();
    if (!RobloxFile::importPlace(scene, place.string(), report, err)) { std::cerr << "couldn't import: " << err << "\n"; return 1; }
    const double importMs = msSince(t0);
    std::error_code ec;
    if (keep.empty()) fs::remove(place, ec);
    const int imported = countParts(scene.root());
    std::printf("Big game: %d parts imported (%s)\n\n", imported, report.summary().c_str());
    if (imported < parts * 0.9) { std::cout << "FAIL  the import lost parts\n"; return 1; }

    line("import the place", importMs, 20000 * scale);

    // 3. Studio's undo check, every frame while you build.
    std::string saved;
    const double saveMs = best(3, [&] { saved = Serializer::saveScene(scene); });
    std::printf("      (the saved game is %.1f MB)\n", saved.size() / (1024.0 * 1024.0));
    {   // What's published (short numbers): smaller, and exactly the same game once loaded.
        std::string published;
        const double shortMs = best(1, [&] { published = Serializer::saveSceneShort(scene); });
        const double mb = published.size() / (1024.0 * 1024.0);
        std::printf("      (published, with short numbers: %.1f MB, %.0f%% of it; %.0f parts fit in the 24 MB limit)\n",
                    mb, 100.0 * published.size() / std::max<size_t>(saved.size(), 1), imported * 24.0 / std::max(mb, 1e-6));
        line("save the game to publish", shortMs, 6000 * scale);
        Scene back;
        const bool loaded = Serializer::loadScene(back, published);
        const bool same = loaded && Serializer::saveScene(back) == saved;
        std::printf("%s the published game loads back exactly the same\n", same ? "ok   " : "FAIL ");
        if (!same) ++failures;
    }
    // (Only when something changed now, so it's reported but has a loose budget.)
    line("full check for changes (undo)", saveMs, 2000 * scale);

    // 3b. The quick fingerprint that stands in for it on big games, and that it notices edits.
    uint64_t print = 0;
    const double printMs = best(5, [&] { print = ChangeWatch::fingerprint(scene); });
    line("fingerprint the game, once a frame", printMs, 8 * scale);
    {
        auto changed = [&](const char* what, const std::function<void()>& edit) {
            edit();
            const uint64_t now = ChangeWatch::fingerprint(scene);
            const bool ok = now != print;
            std::printf("%s fingerprint notices: %s\n", ok ? "ok   " : "FAIL ", what);
            if (!ok) ++failures;
            print = now;
        };
        const bool same = ChangeWatch::fingerprint(scene) == print;
        std::printf("%s fingerprint stays the same when nothing changes\n", same ? "ok   " : "FAIL ");
        if (!same) ++failures;
        SceneNode* part = nullptr;
        SceneNode* script = nullptr;
        scene.forEach([&](SceneNode* n) {
            if (!part && n->isPart() && n->name == "Wall") part = n;
            if (!script && n->isScript()) script = n;
        });
        changed("a part moved", [&] { part->transform.position.x += 0.25f; });
        changed("a part turned", [&] { part->transform.rotation.y += 5.0f; });
        changed("a part resized", [&] { part->transform.scale.z += 0.5f; });
        changed("a part recoloured", [&] { part->color.r = 1.0f - part->color.r; });
        changed("a part renamed", [&] { part->name = "Wall2"; });
        changed("Anchored switched off", [&] { part->anchored = false; });
        changed("a material changed", [&] { part->material = Material::Wood; });
        changed("an attribute added", [&] { Attribute a; a.name = "Speed"; a.n = 3; part->attributes.push_back(a); });
        changed("an attribute changed", [&] { part->attributes.back().n = 4; });
        changed("a script edited", [&] { script->source += "print('hi')\n"; });
        changed("a part deleted", [&] { scene.removeNode(part); });
        changed("a part added", [&] { scene.insert(std::make_unique<SceneNode>("New"), scene.root()); });
        changed("a light's brightness (selected, Properties panel)", [&] {
            SceneNode* lamp = nullptr;
            scene.forEach([&](SceneNode* n) { if (!lamp && n->isLight()) lamp = n; });
            scene.select(lamp);
            print = ChangeWatch::fingerprint(scene);
            lamp->brightness += 1.0f;
        });
        changed("the sky's settings", [&] { scene.environment().fogDensity += 0.01f; });
    }

    {   // When Studio does the full check (ChangeWatch::due), on a small game and on a big one.
        Scene small;
        ChangeWatch w;
        bool ok = w.due(small, 0.0, false);                  // nothing known yet: check
        w.checked(small, 0.0, 0.5);                          // a quick check: every frame, as always
        ok = ok && w.due(small, 0.02, false) && w.due(small, 0.04, false);
        ChangeWatch big;
        big.due(scene, 0.0, false);
        big.checked(scene, 0.0, 150.0);                      // a slow one (a whole imported game)
        const double wait = ChangeWatch::safetyInterval(150.0);
        ok = ok && !big.due(scene, 0.02, false);             // nothing changed: no full check
        ok = ok && !big.due(scene, wait + 1.0, false);       // ... not even later, while you use the mouse
        ok = ok && !big.due(scene, 1.0, true);               // ... or soon after, while you don't
        ok = ok && big.due(scene, wait + 1.0, true);         // the safety net, now and then while you don't
        big.checked(scene, wait + 1.0, 150.0);
        SceneNode* any = nullptr;
        scene.forEach([&](SceneNode* n) { if (!any && n->isPart()) any = n; });
        any->transform.position.y += 1.0f;
        ok = ok && big.due(scene, wait + 1.1, false);        // something changed: check now
        std::printf("%s Studio checks for changes every frame on small games, only when needed on big ones\n", ok ? "ok   " : "FAIL ");
        if (!ok) ++failures;
        any->transform.position.y -= 1.0f;
    }

    // 4. Where every part is (drawing, shadows and picking do this every frame).
    std::vector<SceneNode*> all;
    scene.forEach([&](SceneNode* n) { if (n->isPart()) all.push_back(n); });
    float sink = 0.0f;
    const double worldMs = best(5, [&] { for (SceneNode* n : all) sink += n->worldMatrix()[3][0]; });
    line("place every part once", worldMs, 12 * scale);

    {   // (Transform::matrix is written out by hand for speed: the same matrix glm builds)
        std::mt19937 rng(3);
        std::uniform_real_distribution<float> u(-400.0f, 400.0f);
        float worst = 0.0f;
        for (int i = 0; i < 20000; ++i) {
            Transform t;
            t.position = {u(rng), u(rng), u(rng)};
            t.rotation = i % 4 == 0 ? glm::vec3(0.0f) : glm::vec3(u(rng), u(rng), u(rng));
            t.scale = glm::abs(glm::vec3(u(rng), u(rng), u(rng))) * 0.05f + 0.01f;
            glm::mat4 ref = glm::translate(glm::mat4(1.0f), t.position);
            ref = glm::rotate(ref, glm::radians(t.rotation.z), {0, 0, 1});
            ref = glm::rotate(ref, glm::radians(t.rotation.y), {0, 1, 0});
            ref = glm::rotate(ref, glm::radians(t.rotation.x), {1, 0, 0});
            ref = glm::scale(ref, t.scale);
            const glm::mat4 got = t.matrix();
            for (int c = 0; c < 4; ++c)
                for (int r = 0; r < 4; ++r)
                    worst = std::max(worst, std::fabs(got[c][r] - ref[c][r]) / std::max(1.0f, std::fabs(ref[c][r])));
        }
        const bool same = worst < 1e-5f;
        std::printf("%s a part's place works out the same as before (worst difference %.1e)\n", same ? "ok   " : "FAIL ", worst);
        if (!same) ++failures;
    }

    // 5. A click in the 3D view: which part is under the mouse.
    const double rayMs = best(5, [&] {
        float d = 0.0f;
        if (Physics::raycast(scene, {5.0f, 60.0f, 5.0f}, glm::normalize(glm::vec3(0.3f, -1.0f, 0.4f)), &d)) sink += d;
    });
    line("find the part under the mouse", rayMs, 15 * scale);
    // Rays still hit exactly what they did. A plain check of every box part against each
    // ray (the slow way: each part's own matrix and inverse) is the answer to match, and
    // the room's 18 echo rays cast together must match them cast one at a time.
    {
        auto boxes = [](const SceneNode* n) {   // (only box-shaped parts, so the plain check is short)
            return !n->isPart() || n->primitiveType == PrimitiveType::Cube;
        };
        auto plain = [&](const glm::vec3& ro, const glm::vec3& rd, float& best) {
            SceneNode* hit = nullptr;
            best = 1e30f;
            std::function<void(SceneNode*)> walk = [&](SceneNode* n) {
                if (!n->shown() || !boxes(n) || n->isViewportFrame()) return;
                for (auto& c : n->children) walk(c.get());
                if (!n->isPart() || n->internal) return;
                const glm::mat4 world = n->worldMatrix(), inv = glm::inverse(world);
                const glm::vec3 lro(inv * glm::vec4(ro, 1.0f)), lrd(inv * glm::vec4(rd, 0.0f));
                float t0 = -1e30f, t1 = 1e30f;
                for (int i = 0; i < 3; ++i) {
                    if (std::fabs(lrd[i]) < 1e-8f) {
                        if (lro[i] < -0.5f || lro[i] > 0.5f) return;
                        continue;
                    }
                    float ta = (-0.5f - lro[i]) / lrd[i], tb = (0.5f - lro[i]) / lrd[i];
                    if (ta > tb) std::swap(ta, tb);
                    t0 = std::max(t0, ta);
                    t1 = std::min(t1, tb);
                    if (t0 > t1) return;
                }
                const float t = t0 >= 0.0f ? t0 : t1;
                if (t < 0.0f) return;
                const float d = glm::dot(glm::vec3(world * glm::vec4(lro + lrd * t, 1.0f)) - ro, rd);
                if (d > 0.0f && d < best) { best = d; hit = n; }
            };
            walk(scene.root());
            return hit;
        };
        const std::vector<glm::vec3>& rays = Acoustics::roomRays();
        int checked = 0, differ = 0, hits = 0;
        for (const glm::vec3 from : {glm::vec3(5, 3, 5), glm::vec3(-40, 12, 30), glm::vec3(80, 2, -60), glm::vec3(0, 60, 0)}) {
            std::vector<SceneNode*> together(rays.size());
            std::vector<float> togetherDist(rays.size());
            Physics::raycastManyIf(scene, from, rays.data(), (int)rays.size(), together.data(), togetherDist.data(), boxes);
            for (size_t i = 0; i < rays.size(); ++i) {
                float one = 0.0f, slow = 0.0f;
                SceneNode* alone = Physics::raycastIf(scene, from, rays[i], &one, boxes);
                SceneNode* reference = plain(from, rays[i], slow);
                if (reference && scene.terrainNode() && alone == scene.terrainNode()) continue;   // (a hill nearer)
                ++checked;
                if (reference) ++hits;
                if (alone != reference || together[i] != alone || togetherDist[i] != one ||
                    (reference && std::fabs(one - slow) > 1e-3f * std::max(1.0f, slow)))
                    ++differ;
            }
        }
        std::printf("%s rays hit the same parts as before, one at a time or together (%d rays, %d hit, %d different)\n",
                    differ ? "FAIL " : "ok   ", checked, hits, differ);
        if (differ) ++failures;
    }

    // 6. The Explorer, with the imported game opened out (as it is after an import).
    OutlinerPanel outliner(&scene, [](SceneNode*) {}, [](SceneNode*) {});
    auto frame = [&] {
        io.DeltaTime = 1.0f / 60.0f;
        ImGui::NewFrame();
        outliner.render();
        ImGui::Render();
    };
    // How tall the list is (its scroll bar): only the rows in sight are drawn, but the list
    // must stay exactly as tall as with every row drawn, or scrolling would jump.
    auto listHeight = [] {
        for (ImGuiWindow* w : GImGui->Windows)
            if (std::strstr(w->Name, "##tree")) return w->ContentSize.y;
        return -1.0f;
    };
    frame();   // (the first frame draws every row and measures one)
    frame();   // (ImGui sizes a window from the frame before: this is the first frame's size)
    const float fullHeight = listHeight();
    const double explorerMs = best(5, frame);
    line("draw the Explorer, once a frame", explorerMs, 6 * scale);
    {
        const bool same = fullHeight > 1000.0f && std::fabs(listHeight() - fullHeight) < 1.0f;
        std::printf("%s the Explorer's list stays the same height (%.0f, %.0f)\n", same ? "ok   " : "FAIL ", fullHeight, listHeight());
        if (!same) ++failures;
        // Scrolled to the bottom: still the same, and the last rows are really drawn there.
        for (ImGuiWindow* w : GImGui->Windows)
            if (std::strstr(w->Name, "##tree")) ImGui::SetScrollY(w, w->ScrollMax.y > 0 ? 1e9f : 0.0f);
        frame();
        frame();
        const bool bottom = std::fabs(listHeight() - fullHeight) < 1.0f;
        std::printf("%s ... and when scrolled to the bottom\n", bottom ? "ok   " : "FAIL ");
        if (!bottom) ++failures;
    }
    outliner.setFilter("Window");
    const double searchMs = best(3, frame);
    line("search the Explorer (\"Window\"), once a frame", searchMs, 60 * scale);
    outliner.setFilter("");

    // 7. Pressing Play: one step of the game (physics, the character, water, sounds...), with
    //    every part anchored, as in most imported maps. (GB_FRAME_PROFILE=1 also prints each
    //    part of the step.)
    {
        GameSession session(&scene);
        session.start();
        std::vector<double> steps;
        for (int i = 0; i < playFrames + 20; ++i) {
            ImGui::NewFrame();
            const auto t0 = Clock::now();
            session.update(1.0f / 60.0f, 0.0f, false);
            if (i >= 20) steps.push_back(msSince(t0));   // (the first few settle in)
            ImGui::EndFrame();
        }
        std::sort(steps.begin(), steps.end());
        line("one step of Play (the middle one)", steps[steps.size() / 2], 40 * scale);
        // The slowest one: a check that runs now and then (the echo of the room, twice a
        // second) shows up as a stutter, even when the middle step is fast.
        line("one step of Play (the slowest one)", steps.back(), 100 * scale);
        FrameProfile::report();
    }

    volatile float used = sink;   // (so the timed work isn't optimised away)
    (void)used;
    std::printf("\n");
    ImGui::DestroyContext();
    if (failures) { std::printf("%d too slow\n", failures); return 1; }
    std::printf("all within budget\n");
    return 0;
}
