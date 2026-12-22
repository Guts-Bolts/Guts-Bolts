// Studio's Path Traced view (renderer/PathTracer.h): rays hit the right things, light
// and shadow come out where they should, glowing Neon lights things up, and the
// picture gets cleaner with more samples.
//
//   PathTracerTests [picture.png]   (with a file name: also saves the test scene's picture)
#include "renderer/Mesh.h"
#include "renderer/MeshLibrary.h"
#include "renderer/PathTracer.h"
#include "scene/EditMesh.h"
#include "scene/Environment.h"
#include "scene/Scene.h"
#include "scene/SceneNode.h"

#include <stb_image_write.h>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <cmath>
#include <iostream>
#include <string>
#include <vector>

namespace {
int failures = 0;
void check(bool ok, const std::string& what) {
    std::cout << (ok ? "ok    " : "FAIL  ") << what << "\n";
    if (!ok) ++failures;
}
std::string num(float v) { return std::to_string(v); }

SceneNode* addPart(Scene& scene, const std::string& name, PrimitiveType type, glm::vec3 at, glm::vec3 size, glm::vec3 color,
                   Material mat = Material::Plastic) {
    SceneNode* p = scene.addNode(name, type, MeshLibrary::get(type));
    p->transform.position = at;
    p->transform.scale = size;
    p->color = color;
    p->material = mat;
    return p;
}

float lum(const glm::vec3& c) { return 0.2126f * c.r + 0.7152f * c.g + 0.0722f * c.b; }

// The average of a small square of pixels (less noisy than one pixel).
glm::vec3 patch(const PathTracer& pt, int cx, int cy, int r = 2) {
    glm::vec3 s(0.0f);
    int n = 0;
    for (int y = cy - r; y <= cy + r; ++y)
        for (int x = cx - r; x <= cx + r; ++x) { s += pt.pixel(x, y); ++n; }
    return s / (float)n;
}

// Where a world point lands in the picture.
glm::ivec2 project(const glm::mat4& vp, glm::vec3 p, int w, int h) {
    glm::vec4 c = vp * glm::vec4(p, 1.0f);
    c /= c.w;
    return {(int)((c.x * 0.5f + 0.5f) * w), (int)((0.5f - c.y * 0.5f) * h)};
}

void sampleUntil(PathTracer& pt, int n) {
    while (pt.samples() < n) pt.work(0.0f);   // (one band of rows at a time: stops right at n)
}
} // namespace

int main(int argc, char** argv) {
    Mesh::headless = true;
    Scene scene;
    Environment& env = scene.environment();
    env.sunElevation = 50.0f;
    env.sunAzimuth = 120.0f;
    addPart(scene, "Floor", PrimitiveType::Cube, {0, -0.5f, 0}, {80, 1, 80}, {0.7f, 0.7f, 0.7f});
    addPart(scene, "Red", PrimitiveType::Cube, {-3, 2, 0}, {4, 4, 4}, {0.85f, 0.1f, 0.1f});
    addPart(scene, "Ball", PrimitiveType::Sphere, {3, 1.5f, 0}, {3, 3, 3}, {0.2f, 0.4f, 0.9f}, Material::Metal);
    addPart(scene, "Glow", PrimitiveType::Cylinder, {0, 0.5f, 4}, {1, 1, 1}, {0.1f, 1.0f, 0.2f}, Material::Neon);
    SceneNode* gem = addPart(scene, "Gem", PrimitiveType::Cube, {0, 1, -5}, {2, 2, 2}, {0.9f, 0.8f, 0.2f});
    MeshEdit::attach(*gem, MeshEdit::fromPrimitive(PrimitiveType::Sphere));
    gem->transform.position = {0, 1, -5};
    gem->transform.scale = {2, 2, 2};

    PathTracer pt;
    pt.build(scene);
    check(pt.parts() >= 5, "copies the parts (" + std::to_string(pt.parts()) + ")");
    check(pt.triangles() > 50, "the mesh part becomes triangles (" + std::to_string(pt.triangles()) + ")");

    // --- rays hit the real shapes ---
    PathTracer::Hit h;
    check(pt.trace({-3, 20, 0}, {0, -1, 0}, h) && std::abs(h.t - 16.0f) < 1e-3f && h.n.y > 0.99f, "a ray hits the red box's top (t " + num(h.t) + ")");
    check(pt.trace({3, 20, 0}, {0, -1, 0}, h) && std::abs(h.t - 17.0f) < 1e-3f, "...and the ball's top (t " + num(h.t) + ")");
    check(pt.trace({4.4f, 20, 1.4f}, {0, -1, 0}, h) && std::abs(h.t - 20.0f) < 1e-3f, "a ray past the ball's round side reaches the floor");
    check(pt.trace({0, 0.5f, 10}, {0, 0, -1}, h) && std::abs(h.t - 5.5f) < 1e-3f, "...and the cylinder's round side (t " + num(h.t) + ")");
    check(pt.trace({0, 10, -5}, {0, -1, 0}, h) && h.t > 7.9f && h.t < 8.1f, "...and the mesh's top (t " + num(h.t) + ")");
    check(pt.trace({0.95f, 10, -4.05f}, {0, -1, 0}, h) && h.t > 9.9f, "...not the empty corner of the mesh's box");

    // --- a picture ---
    const int W = 160, H = 90;
    const glm::mat4 view = glm::lookAt(glm::vec3(0, 7, 16), glm::vec3(0, 1, 0), glm::vec3(0, 1, 0));
    const glm::mat4 proj = glm::perspective(glm::radians(60.0f), (float)W / H, 0.1f, 500.0f);
    pt.setCamera(view, proj, W, H);
    check(pt.samples() == 0, "a new camera starts from nothing");
    sampleUntil(pt, 48);
    check(pt.samples() >= 48, "48 samples drawn");

    const glm::mat4 vp = proj * view;
    const glm::ivec2 red = project(vp, {-3, 2, 2}, W, H);
    const glm::vec3 redC = patch(pt, red.x, red.y);
    check(redC.r > redC.g * 2.0f && redC.r > redC.b * 2.0f, "the red box looks red (" + num(redC.r) + ", " + num(redC.g) + ", " + num(redC.b) + ")");
    const glm::ivec2 glow = project(vp, {0, 0.5f, 4.5f}, W, H);
    const glm::vec3 glowC = patch(pt, glow.x, glow.y, 1);
    check(glowC.g > 1.5f && glowC.g > glowC.r * 2.0f, "Neon glows bright green (" + num(glowC.g) + ")");
    const glm::ivec2 sky = project(vp, {0, 60, -200}, W, H);
    const glm::vec3 skyC = patch(pt, sky.x, std::max(2, sky.y));
    check(skyC.b > skyC.r, "the sky is blue at the top");

    // The sun is up and to the right-ish: the floor right behind the red box (away from the
    // sun) is in its shadow; open floor at the front is lit.
    const glm::vec3 sunDir = env.sunDirection();
    const glm::vec3 shadowSpot = glm::vec3(-3, 0, 0) - glm::vec3(sunDir.x, 0, sunDir.z) / glm::length(glm::vec2(sunDir.x, sunDir.z)) * 3.0f;
    const glm::ivec2 sh = project(vp, shadowSpot, W, H), lit = project(vp, {6, 0, 6}, W, H);
    const float shadowL = lum(patch(pt, sh.x, sh.y)), litL = lum(patch(pt, lit.x, lit.y));
    check(shadowL < litL * 0.6f, "the red box casts a shadow (" + num(shadowL) + " vs lit " + num(litL) + ")");

    // More samples, less noise: an 8-sample picture is closer to the 48-sample one than a 1-sample one.
    {
        std::vector<glm::vec3> ref(W * H);
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x) ref[y * W + x] = pt.pixel(x, y);
        auto err = [&](int n) {
            PathTracer q;
            q.build(scene);
            q.setCamera(view, proj, W, H);
            sampleUntil(q, n);
            double e = 0.0;
            for (int y = 0; y < H; ++y)
                for (int x = 0; x < W; ++x) e += std::abs(lum(q.pixel(x, y)) - lum(ref[y * W + x]));
            return e / (W * H);
        };
        const double e1 = err(1), e8 = err(8);
        check(e8 < e1 * 0.7, "the picture gets cleaner with more samples (" + std::to_string(e1) + " -> " + std::to_string(e8) + ")");
    }

    const std::vector<uint8_t>& img = pt.image();
    check(img.size() == (size_t)W * H * 4 && img[3] == 255, "image() is RGBA, one per pixel");

    // Picture saving (for the PR / docs): a bigger, cleaner version.
    if (argc > 1) {
        PathTracer big;
        big.build(scene);
        big.setCamera(view, glm::perspective(glm::radians(60.0f), 16.0f / 9.0f, 0.1f, 500.0f), 960, 540);
        sampleUntil(big, 128);
        const auto& px = big.image();
        stbi_write_png(argv[1], 960, 540, 4, px.data(), 960 * 4);
        std::cout << "saved " << argv[1] << "\n";
    }

    std::cout << (failures ? "FAILED" : "all passed") << "\n";
    return failures ? 1 : 0;
}
