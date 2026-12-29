// Publishing a game with short numbers (Serializer::shortenNumbers / saveSceneShort): every
// number that came from a float is spelt as short as it can be, and reads back as exactly
// the same float, so a published game is smaller (more parts fit) and nothing moves.
//
//   ShortNumbersTests <a game file>
#include "renderer/Mesh.h"
#include "scene/Scene.h"
#include "scene/SceneNode.h"
#include "scene/Serializer.h"

#include <nlohmann/json.hpp>
#include <cmath>
#include <cstring>
#include <iostream>
#include <limits>
#include <random>
#include <string>
#include <vector>

namespace {
int failures = 0;
void check(bool ok, const std::string& what) {
    std::cout << (ok ? "ok    " : "FAIL  ") << what << "\n";
    if (!ok) ++failures;
}
bool sameBits(float a, float b) { return std::memcmp(&a, &b, sizeof a) == 0; }
} // namespace

int main(int argc, char** argv) {
    if (argc < 2) { std::cerr << "usage: ShortNumbersTests <game file>\n"; return 2; }
    Mesh::headless = true;

    // Floats of every size, and the awkward ones.
    {
        std::mt19937 rng(1234);
        std::vector<float> floats = {0.1f, 83.3f, -5.5f, 1.0f / 3.0f, 0.0f, -0.0f, 1e-30f, 3.4e38f, -2.5e-7f, 16777217.0f,
                                     std::numeric_limits<float>::denorm_min(), std::numeric_limits<float>::max(), 123456.789f};
        std::uniform_real_distribution<float> any(-5000.0f, 5000.0f);
        std::uniform_int_distribution<uint32_t> bits(0, 0xffffffffu);
        for (int i = 0; i < 20000; ++i) floats.push_back(any(rng));
        for (int i = 0; i < 20000; ++i) {   // (any bit pattern that's a finite number)
            uint32_t b = bits(rng);
            float f;
            std::memcpy(&f, &b, sizeof f);
            if (std::isfinite(f)) floats.push_back(f);
        }
        nlohmann::json j = nlohmann::json::array();
        for (float f : floats) j.push_back(f);
        const std::string before = j.dump();
        Serializer::shortenNumbers(j);
        const std::string after = j.dump();
        const nlohmann::json back = nlohmann::json::parse(after);
        bool exact = back.size() == floats.size();
        for (size_t i = 0; exact && i < floats.size(); ++i) exact = sameBits(back[i].get<float>(), floats[i]);
        check(exact, "every float reads back exactly (" + std::to_string(floats.size()) + " of them)");
        check(after.size() < before.size() * 0.75, "and the text is shorter (" + std::to_string(after.size()) + " vs " +
              std::to_string(before.size()) + " letters)");
        nlohmann::json p = {{"pos", {83.3f, 0.1f, -5.5f}}};
        Serializer::shortenNumbers(p);
        check(p.dump() == R"({"pos":[83.3,0.1,-5.5]})", "83.3f is saved as 83.3, not 83.30000305175781 (" + p.dump() + ")");
        // Real doubles, whole numbers, text and switches are left alone.
        nlohmann::json other = {{"d", 0.1}, {"third", 1.0 / 3.0}, {"n", 42}, {"big", 1798535935ll}, {"s", "0.10000000149011612"}, {"b", true}};
        const std::string o = other.dump();
        Serializer::shortenNumbers(other);
        check(other.dump() == o, "real doubles, whole numbers and text are left as they were");
    }

    // A whole game: published short, loaded back, it's the same game.
    {
        Scene scene;
        std::string err;
        if (!Serializer::loadGameFile(scene, argv[1], &err)) { std::cerr << "couldn't load: " << err << "\n"; return 1; }
        // Parts at odd places, turned and sized, like a game built by hand.
        std::mt19937 rng(99);
        std::uniform_real_distribution<float> at(-300.0f, 300.0f), turn(-180.0f, 180.0f), size(0.2f, 40.0f), col(0.0f, 1.0f);
        for (int i = 0; i < 500; ++i) {
            SceneNode* p = scene.addNode("Brick", PrimitiveType::Cube, nullptr);
            p->transform.position = {at(rng), at(rng), at(rng)};
            p->transform.rotation = {turn(rng), turn(rng), turn(rng)};
            p->transform.scale = {size(rng), size(rng), size(rng)};
            p->color = {col(rng), col(rng), col(rng)};
            p->transparency = (i % 2) ? col(rng) : 0.0f;
            // Half keep the usual settings (left out when published), the rest don't.
            if (i % 4 == 1) { p->anchored = false; p->canCollide = false; p->castShadow = false; p->material = Material::Neon; }
            if (i % 4 == 3) p->material = Material::Wood;
        }
        const std::string full = Serializer::saveScene(scene);
        const std::string small = Serializer::saveSceneShort(scene);
        check(small.size() < full.size(), "the published game is smaller (" + std::to_string(small.size() / 1024) + " KB vs " +
              std::to_string(full.size() / 1024) + " KB)");
        Scene back;
        check(Serializer::loadScene(back, small, &err), "it loads");
        check(Serializer::saveScene(back) == full, "and it's exactly the same game (every number, every part)");
        // A plain part leaves its usual settings out; a changed part keeps them.
        nlohmann::json plain = {{"kind", "Part"}, {"anchored", true}, {"canCollide", true}, {"castShadow", true},
                                {"transparency", 0.0}, {"material", "Plastic"}, {"children", nlohmann::json::array()}};
        nlohmann::json changed = {{"kind", "Part"}, {"anchored", false}, {"canCollide", false}, {"castShadow", false},
                                  {"transparency", 0.5}, {"material", "Neon"}};
        nlohmann::json notPart = {{"kind", "Light"}, {"castShadow", true}};
        nlohmann::json all = {plain, changed, notPart};
        Serializer::trimDefaults(all);
        check(all[0].dump() == R"({"children":[],"kind":"Part"})", "a plain part leaves its usual settings out (" + all[0].dump() + ")");
        check(all[1].size() == 6 && all[2].size() == 2, "a changed part, and things that aren't parts, keep theirs");
    }

    if (failures) { std::cout << failures << " failed\n"; return 1; }
    std::cout << "all passed\n";
    return 0;
}
