// Play in big games without walking every part for every check (Breathing Space, 0.8.4):
//  * Scene::findById only lists the game again when something went into or out of it;
//  * Scene::ofKind / forEachOfKind keep their lists (sounds, joints...) until the game changes;
//  * a stepParts straight after a gather that found nothing loose skips its own walk, but
//    still moves a part added in between;
//  * the character only looks near itself for seats: one it bumps into still seats it,
//    a template kept in a hidden folder doesn't;
//  * liquid taps are found from the list of the last full walk while nothing is added or
//    taken away: hiding or renaming one stops it at once, a part renamed into a tap starts
//    within kRewalk scans.
// (The speed itself is checked by BigGameSpeedTests.)
//
//   QuickStepTests <a game file with a baseplate and a player>
#include "game/GameSession.h"
#include "renderer/Mesh.h"
#include "renderer/MeshLibrary.h"
#include "scene/Liquid.h"
#include "scene/Physics.h"
#include "scene/Player.h"
#include "scene/Scene.h"
#include "scene/SceneNode.h"
#include "scene/Serializer.h"

#include <imgui.h>
#include <cstdio>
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

SceneNode* addPart(Scene& scene, const std::string& name, glm::vec3 at, glm::vec3 size, bool anchored, SceneNode* parent = nullptr) {
    auto node = std::make_unique<SceneNode>(name);
    node->primitiveType = PrimitiveType::Cube;
    node->mesh = MeshLibrary::get(PrimitiveType::Cube);
    node->transform.position = at;
    node->transform.scale = size;
    node->anchored = anchored;
    return scene.insert(std::move(node), parent);
}

SceneNode* addSound(SceneNode* in, const std::string& name) {
    auto s = std::make_unique<SceneNode>(name, NodeKind::Sound);
    return in->addChild(std::move(s));
}

void play(GameSession& session, float seconds) {
    for (int i = 0; i < (int)(seconds * 60.0f); ++i) {
        ImGui::NewFrame();
        session.update(1.0f / 60.0f, 0.0f, false);
        ImGui::EndFrame();
    }
}
} // namespace

int main(int argc, char** argv) {
    if (argc < 2) { std::cerr << "usage: QuickStepTests <game file>\n"; return 2; }
    Mesh::headless = true;

    // --- Finding parts by id ---
    {
        Scene scene;
        SceneNode* a = addPart(scene, "A", {0, 5, 0}, {2, 2, 2}, true);
        const uint64_t aId = a->id;
        check(scene.findById(aId) == a, "a part is found by its id");
        const uint64_t edits = SceneNode::treeEdits();
        check(scene.findById(987654321ull) == nullptr, "an id that was never used isn't found");
        check(SceneNode::treeEdits() == edits, "looking doesn't count as a change");
        scene.markDirty();
        check(scene.findById(aId) == a, "still found after the scene was only marked as changed");
        // Added straight under another part (not through the Scene): still found.
        auto child = std::make_unique<SceneNode>("Inside");
        SceneNode* inside = a->addChild(std::move(child));
        check(SceneNode::treeEdits() != edits, "adding something counts as a change");
        check(scene.findById(inside->id) == inside, "a part added after the last lookup is found");
        const uint64_t insideId = inside->id;
        a->removeChild(inside);
        check(scene.findById(insideId) == nullptr, "a part taken away isn't found any more");
        std::unique_ptr<SceneNode> held = scene.detach(a);
        check(held && scene.findById(aId) == nullptr, "nor is one taken out of the game (Parent = nil)");
        scene.insert(std::move(held));
        check(scene.findById(aId) == a, "and it's found again once put back");
    }

    // --- Objects of one kind ---
    {
        Scene scene;
        SceneNode* p1 = addPart(scene, "P1", {0, 1, 0}, {1, 1, 1}, true);
        SceneNode* p2 = addPart(scene, "P2", {3, 1, 0}, {1, 1, 1}, true);
        addSound(p2, "S2");
        addSound(p1, "S1a");
        addSound(p1, "S1b");
        auto names = [&] {
            std::string out;
            scene.forEachOfKind(NodeKind::Sound, [&](SceneNode* n) { out += n->name + " "; });
            return out;
        };
        std::string walked;
        scene.forEach([&](SceneNode* n) { if (n->isSound()) walked += n->name + " "; });
        check(names() == walked, "sounds come in the order a walk of the game finds them (" + names() + ")");
        SceneNode* added = addSound(p2, "S2b");
        check(names().find("S2b") != std::string::npos, "a sound added later is in the list");
        p2->removeChild(added);
        check(names().find("S2b") == std::string::npos, "and gone once it's taken away");
        int calls = 0;
        scene.forEachOfKind(NodeKind::Sound, [&](SceneNode*) {
            if (calls++ == 0) addSound(p1, "AddedDuring");   // (changing the game while going through)
        });
        check(calls == 3, "something added while going through the list shows up next time, not this time");
        check(names().find("AddedDuring") != std::string::npos, "...and it does show up next time");
        check(scene.ofKind(NodeKind::IKControl).empty(), "a kind with none is an empty list");
    }

    // --- Liquid: taps found without walking the whole game every frame ---
    {
        Scene scene;
        addPart(scene, "Floor", {0, -0.5f, 0}, {60, 1, 60}, true);
        SceneNode* folder = scene.addNode("Folder", PrimitiveType::None, nullptr);
        Liquid liquid;
        liquid.begin(scene);
        auto run = [&](int frames) { for (int i = 0; i < frames; ++i) liquid.update(1.0f / 60.0f, scene); };
        run(20);
        check(liquid.count() == 0, "no tap, no liquid");
        SceneNode* tap = addPart(scene, "FluidSource", {0, 6, 0}, {1, 1, 1}, true, folder);
        run(10);
        const size_t first = liquid.count();
        check(first > 0, "a tap added during Play pours straight away (" + std::to_string(first) + " drops)");
        folder->visible = false;
        run(2);
        const size_t hidden = liquid.count();
        run(10);
        check(liquid.count() == hidden, "hiding the folder it's in stops it at once, with nothing added or taken away");
        folder->visible = true;
        run(10);
        check(liquid.count() > hidden, "showing it again starts it again");
        tap->name = "Tap";   // (renamed by a script: no longer a tap)
        run(2);
        const size_t renamed = liquid.count();
        run(10);
        check(liquid.count() == renamed, "a tap renamed to something else stops at once");
        SceneNode* other = addPart(scene, "Pipe", {8, 6, 0}, {1, 1, 1}, true);
        run(30);   // (a full walk comes round within kRewalk scans)
        const size_t before = liquid.count();
        other->name = "FluidSource";   // (renamed into a tap, nothing added or taken away)
        run(30);
        check(liquid.count() > before, "a part renamed to FluidSource starts pouring within half a second");
        liquid.end();
    }

    // --- Part physics after a gather ---
    {
        Scene scene;
        addPart(scene, "Floor", {0, -0.5f, 0}, {100, 1, 100}, true);
        SceneNode* wall = addPart(scene, "Wall", {5, 5, 0}, {1, 10, 10}, true);
        Physics phys;
        std::vector<uint64_t> fallen;
        phys.gather(scene);
        phys.stepParts(scene, 1.0f / 60.0f, fallen);
        check(wall->transform.position.y == 5.0f, "with every part anchored, nothing moves");
        // A loose part dropped in between the gather and the step (a script would): it falls.
        phys.gather(scene);
        SceneNode* box = addPart(scene, "Box", {0, 10, 0}, {2, 2, 2}, false);
        phys.stepParts(scene, 1.0f / 60.0f, fallen);
        check(box->transform.position.y < 10.0f, "a loose part added after the gather still falls");
        // Unanchored after the gather: the step after the next gather moves it.
        for (int i = 0; i < 30; ++i) { phys.gather(scene); phys.stepParts(scene, 1.0f / 60.0f, fallen); }
        const float before = wall->transform.position.y;
        wall->anchored = false;
        wall->transform.position.y = 20.0f;
        phys.gather(scene);
        phys.stepParts(scene, 1.0f / 60.0f, fallen);
        check(wall->transform.position.y < 20.0f && before == 5.0f, "a part unanchored before the gather falls");
    }

    // --- The gather keeps last frame's boxes for parts that didn't move ---
    {
        Scene scene;
        SceneNode* group = scene.addNode("Group", PrimitiveType::None, nullptr);
        std::vector<SceneNode*> parts;
        for (int i = 0; i < 40; ++i)
            parts.push_back(addPart(scene, "P" + std::to_string(i), {i * 3.0f, 1, 0}, {1, 2, 1}, true, i % 2 ? group : nullptr));
        Physics kept;   // gathers every frame, like Play
        auto boxes = [&](const Physics& ph) {
            std::string out;
            ph.forEachGathered(scene, [&](const Physics::GatheredPart& g) {
                char buf[160];
                std::snprintf(buf, sizeof buf, "%llu %a %a %a %a %a %a;", (unsigned long long)g.node->id, g.box->min.x, g.box->min.y,
                              g.box->min.z, g.box->max.x, g.box->max.y, g.box->max.z);
                out += buf;
            });
            return out;
        };
        bool same = true;
        auto compare = [&](const char* what) {
            kept.gather(scene);
            Physics fresh;
            fresh.gather(scene);
            const bool ok = boxes(kept) == boxes(fresh);
            if (!ok) std::cout << "      (differs after: " << what << ")\n";
            same = same && ok;
        };
        compare("first gather");
        compare("nothing changed");
        parts[4]->transform.position.x += 0.25f;                                   compare("a part moved");
        parts[6]->transform.rotation.y = 30.0f;                                    compare("a part turned");
        parts[8]->transform.scale = {3, 1, 3};                                     compare("a part resized");
        parts[10]->primitiveType = PrimitiveType::Sphere;                          compare("a part's shape changed");
        group->transform.position = {0, 5, 2};                                     compare("the model holding half of them moved");
        group->transform.rotation = {0, 45, 0};                                    compare("...and turned");
        parts[12]->visible = false;                                                compare("a part hidden");
        parts[12]->visible = true;                                                 compare("...and shown again");
        scene.removeNode(parts[14]); parts[14] = nullptr;                          compare("a part removed");
        addPart(scene, "New", {1, 1, 1}, {1, 1, 1}, true, group);                  compare("a part added");
        { Scene other; addPart(other, "Elsewhere", {0, 0, 0}, {1, 1, 1}, true); kept.gather(other); }
        compare("a gather of another game in between");
        check(same, "the boxes kept from last frame always match a fresh gather");
    }

    // --- The character finds seats near it ---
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
        Player* p = scene.player();
        if (!p || !p->root()) { std::cerr << "no player in that game\n"; return 1; }
        play(session, 1.0f);
        const glm::vec3 at = p->position();
        // A seat template in a hidden folder (like ServerStorage), right where the character is.
        auto folder = std::make_unique<SceneNode>("Templates", NodeKind::Model);
        folder->visible = false;
        SceneNode* hidden = scene.insert(std::move(folder));
        SceneNode* stored = addPart(scene, "Seat", at + glm::vec3(0.0f, 0.5f, 0.0f), {2, 1, 2}, true, hidden);
        stored->canCollide = false;
        play(session, 0.5f);
        check(p->seatId() == 0, "a seat kept in a hidden folder doesn't seat the character");
        // A real seat dropped right onto the character: it sits.
        SceneNode* seat = addPart(scene, "Seat", p->position() + glm::vec3(0.0f, 0.5f, 0.0f), {2, 1, 2}, true);
        seat->canCollide = false;
        play(session, 0.5f);
        check(p->seatId() == seat->id, "a seat the character bumps into seats it");
        ImGui::DestroyContext();
    }

    if (failures) { std::cout << failures << " failed\n"; return 1; }
    std::cout << "all passed\n";
    return 0;
}
