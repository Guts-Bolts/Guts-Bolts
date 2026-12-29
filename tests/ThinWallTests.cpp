// Thin Walls (0.8.4): lamps and bounce glow stop at the nearest wall instead of shining
// through it, and the main shader shrinks to fit phones that have less room.
//
//   ThinWallTests
#include "renderer/LitLights.h"
#include "renderer/Mesh.h"
#include "renderer/MeshLibrary.h"
#include "renderer/Shaders.h"
#include "scene/BounceLight.h"
#include "scene/Environment.h"
#include "scene/Scene.h"
#include "scene/SceneNode.h"

#include <cmath>
#include <iostream>
#include <map>
#include <sstream>
#include <string>

namespace {
int failures = 0;
void check(bool ok, const std::string& what) {
    std::cout << (ok ? "ok    " : "FAIL  ") << what << "\n";
    if (!ok) ++failures;
}
bool has(const char* text, const char* what) { return std::string(text).find(what) != std::string::npos; }

SceneNode* addPart(Scene& scene, const std::string& name, glm::vec3 at, glm::vec3 size) {
    SceneNode* p = scene.addNode(name, PrimitiveType::Cube, MeshLibrary::get(PrimitiveType::Cube));
    p->transform.position = at;
    p->transform.scale = size;
    return p;
}
bool none(const glm::vec4& c) { return glm::dot(glm::vec3(c), glm::vec3(c)) < 0.25f; }
// Which side of the plane a spot is on (> 0 the light's side), like the shader's wallCut.
float side(const glm::vec4& c, glm::vec3 p) { return glm::dot(glm::vec3(c), p) + c.w; }

// Roughly how many uniform vectors the lit shader asks for (each float, int, bool, vec
// takes one; a mat4 four; textures none), the same way most phone drivers count them.
int uniformVectors(const std::string& src, int lights, int& perLight) {
    const std::map<std::string, int> sizes = {{"MAX_LIGHTS", lights}, {"MAX_CASCADES", 4}};
    int total = 0;
    perLight = 0;
    std::istringstream in(src);
    std::string line;
    while (std::getline(in, line)) {
        if (line.rfind("uniform ", 0) != 0) continue;
        std::istringstream w(line.substr(8));
        std::string type;
        w >> type;
        if (type.find("sampler") != std::string::npos) continue;
        const int each = type == "mat4" ? 4 : type == "mat3" ? 3 : 1;
        std::string rest;
        std::getline(w, rest);
        rest = rest.substr(0, rest.find(';'));
        std::istringstream names(rest);
        std::string name;
        while (std::getline(names, name, ',')) {
            int count = 1;
            const size_t lb = name.find('['), rb = name.find(']');
            if (lb != std::string::npos && rb != std::string::npos) {
                const std::string n = name.substr(lb + 1, rb - lb - 1);
                count = sizes.count(n) ? sizes.at(n) : std::atoi(n.c_str());
                if (n == "MAX_LIGHTS") perLight += each;
            }
            total += each * count;
        }
    }
    return total;
}
} // namespace

int main() {
    Mesh::headless = true;
    Scene scene;

    // --- A lamp near a long thin wall: the wall is found, and the room behind is cut off.
    {
        SceneNode* wall = addPart(scene, "Wall", {3, 5, 0}, {0.2f, 10, 30});
        const glm::vec3 lamp(0, 4, 0);
        const glm::vec4 c = BounceLight::wallPlane(scene, lamp, 16.0f);
        check(!none(c), "a lamp 3 studs from a long thin wall finds it");
        check(!none(c) && c.x < -0.9f, "...and the plane faces back at the lamp");
        check(side(c, {0, 0, 5}) > 0.0f, "the lamp's own room stays lit");
        check(side(c, {2.89f, 3, 0}) > -0.03f, "the wall's own lit face stays lit");
        check(side(c, {3.11f, 3, 0}) < -0.12f && side(c, {6, 0, 4}) < -0.12f, "the back of the wall and the room behind it are cut off");

        // The lamp inside a little glass-less housing: looked past, the wall is still found.
        SceneNode* housing = addPart(scene, "Housing", lamp, {1, 1, 1});
        check(none(BounceLight::wallPlane(scene, lamp, 16.0f, housing)) == false, "a lamp inside its own housing still finds the wall");
        scene.removeNode(housing);

        // Too far away for the lamp's light to reach: nothing to cut.
        check(none(BounceLight::wallPlane(scene, lamp, 2.0f)), "a wall out of the lamp's range isn't used");
        scene.removeNode(wall);
    }

    // --- A narrow post: light goes round it, so it mustn't cut anything off.
    {
        SceneNode* post = addPart(scene, "Post", {3, 5, 0}, {0.2f, 10, 0.6f});
        check(none(BounceLight::wallPlane(scene, {0, 4, 0}, 16.0f)), "a narrow post doesn't cut the light (it goes round)");
        scene.removeNode(post);
    }

    // --- See-through walls (glass) let the light through.
    {
        SceneNode* glass = addPart(scene, "Glass", {3, 5, 0}, {0.2f, 10, 30});
        glass->transparency = 0.9f;
        check(none(BounceLight::wallPlane(scene, {0, 4, 0}, 16.0f)), "light goes through see-through glass");
        scene.removeNode(glass);
    }

    // --- Open space: nothing.
    check(none(BounceLight::wallPlane(scene, {0, 4, 0}, 16.0f)), "nothing near: no wall");

    // --- A thin ceiling over the lamp (a room upstairs).
    {
        SceneNode* ceiling = addPart(scene, "Ceiling", {0, 6, 0}, {40, 0.2f, 40});
        const glm::vec4 c = BounceLight::wallPlane(scene, {0, 4, 0}, 16.0f);
        check(!none(c) && c.y < -0.9f && side(c, {0, 8, 0}) < -0.12f, "a thin ceiling keeps the light out of the room upstairs");
        scene.removeNode(ceiling);
    }

    // --- Bounce glow from a red floor next to a thin wall gets the same cut.
    {
        Environment env;
        env.sunElevation = 60.0f;
        env.bounceLight = 1.0f;
        SceneNode* floor = addPart(scene, "RedFloor", {0, -0.5f, 0}, {60, 1, 60});
        floor->color = {0.9f, 0.05f, 0.05f};
        SceneNode* wall = addPart(scene, "Wall", {1.5f, 5, 0}, {0.2f, 10, 60});
        const auto points = BounceLight::gather(scene, env, {0, 0, 0}, {});
        int cut = 0, nearWall = 0;
        for (const auto& p : points) {
            if (std::abs(p.pos.x - 1.5f) < p.range) {
                ++nearWall;
                if (!none(p.clip) && side(p.clip, {p.pos.x < 1.5f ? 3.0f : 0.0f, 1, p.pos.z}) < 0.0f) ++cut;
            }
        }
        check(nearWall > 0 && cut == nearWall, "bounce glow near a thin wall stays on its own side (" + std::to_string(cut) + "/" + std::to_string(nearWall) + ")");
        scene.removeNode(wall);
        scene.removeNode(floor);
    }

    // --- The shader side.
    using namespace Shaders;
    check(has(litFrag, "uniform vec4      uLightClip[MAX_LIGHTS];") && !has(litFrag, "uLampShadowSlot"),
          "the lamp shadow slot and wall plane share one vec4 per lamp (no extra room used)");
    check(has(litFrag, "fall *= wallCut(i);") && has(litFrag, ")) * wallCut(i);"),
          "lamps without Shadows and bounce glow are cut at their wall");
    check(has(litFrag, "#define MAX_LIGHTS 32"), "the lit shader starts at 32 lamps");

    // --- Phones: the shader shrinks to fit.
    check(LitLights::fit(1024) == 32, "computers (1024 uniform vectors) keep 32 lamps");
    check(LitLights::fit(256) == 16, "phones with 256 get 16 lamps");
    check(LitLights::fit(224) == 8, "the smallest OpenGL ES 3 phones (224) get 8");
    check(LitLights::smaller(32) == 16 && LitLights::smaller(8) == 4 && LitLights::smaller(4) == 0, "fewer and fewer if the driver still says no");
    check(has(LitLights::source(litFrag, 16).c_str(), "#define MAX_LIGHTS 16"), "the shader text is rebuilt with the smaller number");
    {
        int per = 0;
        const int at32 = uniformVectors(LitLights::source(litFrag, 32), 32, per);
        int per16 = 0;
        const int at16 = uniformVectors(LitLights::source(litFrag, 16), 16, per16);
        std::cout << "      lit shader: about " << at32 << " uniform vectors with 32 lamps, " << at16 << " with 16 (" << per << " per lamp)\n";
        check(per == LitLights::kPerLight, "each lamp costs " + std::to_string(LitLights::kPerLight) + " vectors");
        check(at32 - LitLights::kPerLight * 32 <= LitLights::kBase,
              "everything but the lamps fits in LitLights::kBase (raise it if the shader grows)");
        check(at16 <= 256, "with 16 lamps it fits a 256-vector phone");
    }

    std::cout << (failures ? "FAILED: " : "all passed") << (failures ? std::to_string(failures) : "") << "\n";
    return failures ? 1 : 0;
}
