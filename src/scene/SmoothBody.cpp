#include "SmoothBody.h"
#include "BundleB15.h"
#include "EditMesh.h"
#include "../renderer/MeshLibrary.h"
#include "PlayerModel.h"
#include "Scene.h"
#include "SceneNode.h"

#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <memory>
#include <unordered_map>

namespace SmoothBody {

namespace {

// The skin's box is much bigger than the body (the corners sit in its middle), so arms
// raised over the head or legs kicked out still fit inside it (it's what culling looks at).
constexpr float kBox = 8.0f;

glm::mat4 rigid(const Transform& t) {
    glm::mat4 m = glm::translate(glm::mat4(1.0f), t.position);
    m = glm::rotate(m, glm::radians(t.rotation.z), {0, 0, 1});
    m = glm::rotate(m, glm::radians(t.rotation.y), {0, 1, 0});
    m = glm::rotate(m, glm::radians(t.rotation.x), {1, 0, 0});
    return m;
}

float smooth01(float x) {
    x = std::clamp(x, 0.0f, 1.0f);
    return x * x * (3.0f - 2.0f * x);
}

struct Piece {
    std::string name;
    uint64_t    id = 0;
    glm::mat4   restInv{1.0f};       // rig space -> the part's own space, as built
    glm::vec3   scale{1.0f};
    const void* mesh = nullptr;      // (a part given another shape: the skin steps aside)
};

// Two joined parts, and where they meet in each one's own space.
struct Joint { int parent = 0, child = 0; glm::vec3 inParent{0.0f}, inChild{0.0f}; };

// A corner of the skin: pulled by part a, and by part b by `t` (0 = all a).
struct Pull { uint8_t a = 0, b = 0; float t = 0.0f; };

// One piece of the skin (the torso, or one arm or leg), drawn as its own part so it can
// wear its own clothing picture (shirt on the torso and arms, pants on the legs). The
// pieces meet edge to edge, so together they still look like one seamless body.
struct Layer {
    uint64_t               id = 0;
    int                    anchor = 0;        // the part it turns with (its top part)
    glm::vec3              restCentre{0.0f};  // the middle of its box, as built (rig space)
    glm::vec3              size{1.0f};        // its box (the torso's is exactly the torso, for T-shirts)
    std::vector<glm::vec3> rest;              // the corners as built, in rig space
    std::vector<Pull>      pulls;
    std::vector<uint8_t>   colourOf;          // which part's colour each corner takes
    std::vector<glm::vec3> placed;            // where the corners went last time (rig space)
};

struct Body {
    Scene*                 scene = nullptr;
    uint64_t               rig = 0, skin = 0;   // skin: the torso piece (what skinOf gives)
    std::vector<Piece>     pieces;
    std::vector<Joint>     joints;
    std::vector<Layer>     layers;
    std::vector<int>       layerOf;   // which layer (tube) each piece belongs to
    std::vector<bool>      bundled;   // layers stepped aside for a body bundle's slices
    std::vector<float>     sig;       // what the parts looked like last time (skip when unchanged)
    float                  gap = 0.35f;
    bool                   shown = false;
};

std::unordered_map<uint64_t, Body>& bodies() {   // by skin id
    static std::unordered_map<uint64_t, Body> b;
    return b;
}

// The four limbs and the torso, top to bottom (each one a tube of skin).
const char* const kChains[5][3] = {
    {"UpperTorso", "LowerTorso", nullptr},
    {"LeftUpperArm", "LeftLowerArm", "LeftHand"},
    {"RightUpperArm", "RightLowerArm", "RightHand"},
    {"LeftUpperLeg", "LeftLowerLeg", "LeftFoot"},
    {"RightUpperLeg", "RightLowerLeg", "RightFoot"},
};
// Each tube's own part name (after kSkinName), and which clothing template boxes it uses.
const char* const kLayerSuffix[5] = {"", "LeftArm", "RightArm", "LeftLeg", "RightLeg"};
const char* const kClothingPart[5] = {"Torso", "Left Arm", "Right Arm", "Left Leg", "Right Leg"};

// A ring of the tube at one height.
struct Ring {
    float     y = 0.0f;
    glm::vec2 centre{0.0f};   // x, z
    glm::vec2 half{0.5f};     // half width (x), half depth (z)
    Pull      pull;
    uint8_t   colour = 0;
};

// Build one tube: rings down the chain, close together near each joint (where it bends).
void addTube(EditMesh& m, std::vector<Pull>& pulls, std::vector<uint8_t>& colours, const std::vector<const SceneNode*>& chain,
             const std::vector<int>& index, float roundness, float scale) {
    const size_t n = chain.size();
    std::vector<float> top(n), bot(n);
    for (size_t k = 0; k < n; ++k) {
        top[k] = chain[k]->transform.position.y + chain[k]->transform.scale.y * 0.5f;
        bot[k] = chain[k]->transform.position.y - chain[k]->transform.scale.y * 0.5f;
    }
    std::vector<float> joint(n > 0 ? n - 1 : 0), reach(joint.size());
    for (size_t k = 0; k + 1 < n; ++k) {
        joint[k] = (bot[k] + top[k + 1]) * 0.5f;
        const float hA = top[k] - bot[k], hB = top[k + 1] - bot[k + 1];
        reach[k] = std::min(0.11f * scale, 0.42f * std::min(hA, hB));   // how far the bend spreads each way
    }
    const float yTop = top.front(), yBot = bot.back();
    std::vector<float> ys{yTop, yBot};
    for (size_t k = 0; k < joint.size(); ++k)
        for (float d : {0.0f, 0.25f, 0.5f, 0.75f, 1.0f, 1.5f})
            for (float s : {-1.0f, 1.0f}) ys.push_back(joint[k] + s * d * reach[k]);
    std::sort(ys.begin(), ys.end(), std::greater<float>());
    std::vector<float> rows;
    for (float y : ys) {
        if (y > yTop + 1e-4f || y < yBot - 1e-4f) continue;
        y = std::clamp(y, yBot, yTop);
        if (!rows.empty() && rows.back() - y < 1e-3f) continue;
        // Long straight stretches get a ring now and then too (so the shading stays even).
        while (!rows.empty() && rows.back() - y > 0.2f * scale) rows.push_back(rows.back() - 0.2f * scale);
        rows.push_back(y);
    }

    auto sizeOf = [&](size_t k) {
        return std::make_pair(glm::vec2(chain[k]->transform.position.x, chain[k]->transform.position.z),
                              glm::vec2(chain[k]->transform.scale.x, chain[k]->transform.scale.z) * 0.5f);
    };
    std::vector<Ring> rings;
    for (float y : rows) {
        size_t k = 0;   // the part this height is in
        while (k + 1 < n && y < joint[k]) ++k;
        Ring r;
        r.y = y;
        auto [c, h] = sizeOf(k);
        r.centre = c;
        r.half = h;
        r.pull = {(uint8_t)index[k], (uint8_t)index[k], 0.0f};
        r.colour = (uint8_t)index[k];
        // Near a joint: pulled by both parts, and the size eases from one to the other.
        auto blendWith = [&](size_t a, size_t b, float t) {
            auto [ca, ha] = sizeOf(a);
            auto [cb, hb] = sizeOf(b);
            r.centre = glm::mix(ca, cb, t);
            r.half = glm::mix(ha, hb, t);
            r.pull = {(uint8_t)index[a], (uint8_t)index[b], t};
        };
        if (k < joint.size() && y > joint[k] - reach[k] && y >= joint[k])
            blendWith(k, k + 1, smooth01((joint[k] + reach[k] - y) / (2.0f * reach[k])));
        else if (k > 0 && y < joint[k - 1] + reach[k - 1])
            blendWith(k - 1, k, smooth01((joint[k - 1] + reach[k - 1] - y) / (2.0f * reach[k - 1])));
        else if (k < joint.size() && y > joint[k] - reach[k])
            blendWith(k, k + 1, smooth01((joint[k] + reach[k] - y) / (2.0f * reach[k])));
        rings.push_back(r);
    }

    // A rounded rectangle: four quarter circles joined by straight sides.
    constexpr int kArc = 3;   // steps per quarter circle
    auto outline = [&](const Ring& r) {
        std::vector<glm::vec3> pts;
        const float rad = roundness * std::min(r.half.x, r.half.y);
        const glm::vec2 inner = glm::max(r.half - glm::vec2(rad), glm::vec2(0.0f));
        const glm::vec2 sign[4] = {{1, 1}, {-1, 1}, {-1, -1}, {1, -1}};
        for (int q = 0; q < 4; ++q)
            for (int s = 0; s <= kArc; ++s) {
                const float a = glm::radians(90.0f * (float)q + 90.0f * (float)s / (float)kArc);
                const glm::vec2 p = r.centre + sign[q] * inner + glm::vec2(std::cos(a), std::sin(a)) * rad;
                pts.push_back({p.x, r.y, p.y});
            }
        return pts;
    };
    // Faces are put in the right way round by checking they face out.
    auto face = [&](std::vector<uint32_t> f, const glm::vec3& out) {
        if (glm::dot(MeshEdit::faceNormal(m, f), out) < 0.0f) std::reverse(f.begin(), f.end());
        m.faces.push_back(std::move(f));
    };
    auto addVert = [&](const glm::vec3& p, const Ring& r) {
        m.verts.push_back(p);
        pulls.push_back(r.pull);
        colours.push_back(r.colour);
        return (uint32_t)m.verts.size() - 1;
    };
    std::vector<std::vector<uint32_t>> ids;
    for (const Ring& r : rings) {
        std::vector<uint32_t> row;
        for (const glm::vec3& p : outline(r)) row.push_back(addVert(p, r));
        ids.push_back(std::move(row));
    }
    const size_t per = ids.empty() ? 0 : ids[0].size();
    for (size_t i = 0; i + 1 < ids.size(); ++i)
        for (size_t j = 0; j < per; ++j) {
            const size_t jn = (j + 1) % per;
            std::vector<uint32_t> f{ids[i][j], ids[i][jn], ids[i + 1][jn], ids[i + 1][j]};
            const glm::vec3 mid = MeshEdit::faceCenter(m, f);
            const glm::vec2 c = glm::mix(rings[i].centre, rings[i + 1].centre, 0.5f);
            face(std::move(f), glm::vec3(mid.x - c.x, 0.0f, mid.z - c.y));
        }
    // Flat ends (their own corners, so the shading doesn't round over the edge).
    for (int end = 0; end < 2 && !rings.empty(); ++end) {
        const Ring& r = end == 0 ? rings.front() : rings.back();
        std::vector<uint32_t> cap;
        for (const glm::vec3& p : outline(r)) cap.push_back(addVert(p, r));
        face(std::move(cap), glm::vec3(0.0f, end == 0 ? 1.0f : -1.0f, 0.0f));
    }
}

SceneNode* childPart(SceneNode* rig, const std::string& name) {
    for (auto& c : rig->children)
        if (c->name == name && c->isPart() && !c->internal) return c.get();
    return nullptr;
}

const glm::vec3& colourOf(const SceneNode* n) { return n->color; }

// Hide the parts under the skin (covered), or draw them again. A layer stepped aside for a
// body bundle (b.bundled) always has its parts drawn: they wear the bundle's slices.
void showPieces(Scene& scene, Body& b, bool covered) {
    SceneNode* rig = scene.findById(b.rig);
    for (size_t k = 0; k < b.pieces.size(); ++k) {
        const int l = k < b.layerOf.size() ? b.layerOf[k] : 0;
        const bool aside = l < (int)b.bundled.size() && b.bundled[l];
        if (SceneNode* n = rig ? scene.findById(b.pieces[k].id) : nullptr) n->skinCovered = covered && !aside;
    }
}

// Do the parts still look like the body the skin was made for? `bundled` comes back with
// the layers that have a body bundle cut onto their parts (BundleB15.h): those layers step
// aside and their parts are drawn (with the bundle's shape and clothes), while the rest of
// the body stays one smooth skin.
bool healthy(Scene& scene, const Body& b, SceneNode* rig, std::vector<SceneNode*>& nodes, std::vector<bool>& bundled) {
    nodes.clear();
    bundled.assign(b.layers.size(), false);
    for (size_t k = 0; k < b.pieces.size(); ++k) {
        const Piece& p = b.pieces[k];
        SceneNode* n = scene.findById(p.id);
        if (!n || n->parent != rig || n->name != p.name || !n->shown()) return false;
        if (glm::length(n->transform.scale - p.scale) > 1e-3f) return false;
        if (BundleB15::hasSlice(*n)) {   // a bundle slice (with its clothing picture): its layer steps aside
            if (k < b.layerOf.size() && b.layerOf[k] < (int)bundled.size()) bundled[b.layerOf[k]] = true;
        } else if (BundleB15::isDressedBlock(*n)) {
            // a plain block wearing the shirt / pants (for when the skin steps aside): still the body
        } else if (n->mesh.get() != p.mesh || !n->texture.empty()) {
            return false;
        }
        nodes.push_back(n);
    }
    if (nodes.empty()) return false;
    const SceneNode* torso = nodes[0];
    for (const SceneNode* n : nodes)
        if (std::abs(n->transparency - torso->transparency) > 0.01f || n->material != torso->material ||
            n->materialVariant != torso->materialVariant)
            return false;
    for (const Joint& j : b.joints) {   // still joined (not cut off, thrown or pulled apart)
        const glm::vec3 a(rigid(nodes[j.parent]->transform) * glm::vec4(j.inParent, 1.0f));
        const glm::vec3 c(rigid(nodes[j.child]->transform) * glm::vec4(j.inChild, 1.0f));
        if (glm::length(a - c) > b.gap) return false;
    }
    return true;
}

} // namespace

const std::vector<std::string>& coveredParts() {
    static const std::vector<std::string> names = [] {
        std::vector<std::string> v;
        for (const auto& chain : kChains)
            for (const char* n : chain) if (n) v.push_back(n);
        return v;
    }();
    return names;
}

SceneNode* skinOf(SceneNode* rig) {
    if (!rig) return nullptr;
    for (auto& c : rig->children)
        if (c->internal && c->name == kSkinName) return c.get();
    return nullptr;
}

SceneNode* add(Scene& scene, SceneNode* rig) {
    if (!rig || skinOf(rig)) return skinOf(rig);
    Body body;
    body.scene = &scene;
    body.rig = rig->id;
    std::map<std::string, int> index;
    std::vector<const SceneNode*> nodes;
    for (const std::string& name : coveredParts()) {
        SceneNode* n = childPart(rig, name);
        // Only a body standing as built: every part there, upright, not already moved about.
        if (!n || !n->mesh || glm::length(n->transform.rotation) > 1e-3f) return nullptr;
        index[name] = (int)body.pieces.size();
        // (a piece already wearing a bundle slice is a plain block underneath: that's what
        // it goes back to when the bundle comes off, see BundleB15::takeOff)
        const void* shape = BundleB15::hasSlice(*n) || BundleB15::isDressedBlock(*n) ? MeshLibrary::get(PrimitiveType::Cube).get() : n->mesh.get();
        body.pieces.push_back({name, n->id, glm::inverse(rigid(n->transform)), n->transform.scale, shape});
        nodes.push_back(n);
    }
    const float scale = std::max(0.2f, nodes[index["UpperTorso"]]->transform.scale.y / 0.8f);   // (bodies made bigger or smaller)
    body.gap = 0.35f * scale;

    std::shared_ptr<EditMesh> meshes[5];
    body.layers.resize(5);
    body.bundled.assign(5, false);
    for (int c = 0; c < 5; ++c)
        for (const char* n : kChains[c]) if (n) { body.layerOf.resize(body.pieces.size()); body.layerOf[index[n]] = c; }
    for (int c = 0; c < 5; ++c) {
        std::vector<const SceneNode*> chain;
        std::vector<int> idx;
        for (const char* n : kChains[c]) if (n) { chain.push_back(nodes[index[n]]); idx.push_back(index[n]); }
        meshes[c] = std::make_shared<EditMesh>();
        meshes[c]->smooth = true;
        body.layers[c].anchor = idx[0];
        addTube(*meshes[c], body.layers[c].pulls, body.layers[c].colourOf, chain, idx, c == 0 ? 0.28f : 0.5f, scale);
        for (size_t k = 0; k + 1 < chain.size(); ++k) {   // the joints along it (where the parts touch)
            const glm::vec3 meet = glm::vec3(chain[k + 1]->transform.position.x,
                                             chain[k + 1]->transform.position.y + chain[k + 1]->transform.scale.y * 0.5f,
                                             chain[k + 1]->transform.position.z);
            Joint j;
            j.parent = idx[k];
            j.child = idx[k + 1];
            j.inParent = glm::vec3(body.pieces[j.parent].restInv * glm::vec4(meet, 1.0f));
            j.inChild = glm::vec3(body.pieces[j.child].restInv * glm::vec4(meet, 1.0f));
            body.joints.push_back(j);
        }
    }
    // Arms and legs to the torso (shoulders at the top of the arm, hips at the top of the leg).
    for (int c = 1; c < 5; ++c) {
        const SceneNode* limb = nodes[index[kChains[c][0]]];
        const int torso = index[c <= 2 ? "UpperTorso" : "LowerTorso"];
        const glm::vec3 meet = limb->transform.position + glm::vec3(0.0f, limb->transform.scale.y * 0.5f, 0.0f);
        Joint j;
        j.parent = torso;
        j.child = index[kChains[c][0]];
        j.inParent = glm::vec3(body.pieces[torso].restInv * glm::vec4(meet, 1.0f));
        j.inChild = glm::vec3(body.pieces[j.child].restInv * glm::vec4(meet, 1.0f));
        body.joints.push_back(j);
    }
    SceneNode* first = nullptr;
    for (int c = 0; c < 5; ++c) {
        const EditMesh& em = *meshes[c];
        Layer& L = body.layers[c];
        glm::vec3 lo(1e30f), hi(-1e30f);
        for (const glm::vec3& v : em.verts) { lo = glm::min(lo, v); hi = glm::max(hi, v); }
        L.restCentre = (lo + hi) * 0.5f;
        // The torso's box is the torso itself (a T-shirt is painted across its front, in its
        // own -0.5..0.5 space). An arm or leg gets a much bigger box than itself, so raised
        // or kicked out it still fits (the box is what culling looks at).
        L.size = c == 0 ? glm::max(hi - lo, glm::vec3(1e-3f)) : glm::vec3(kBox * scale);
        L.rest = em.verts;
        meshes[c]->colors.assign(em.verts.size(), glm::vec4(1.0f));
        for (glm::vec3& v : meshes[c]->verts) v = (v - L.restCentre) / L.size;
        PlayerModel::clothingUVs(*meshes[c], kClothingPart[c]);   // laid out on the shirt / pants picture

        auto skin = std::make_unique<SceneNode>(std::string(kSkinName) + kLayerSuffix[c]);
        skin->internal = true;        // (not in the Explorer, scripts, physics or raycasts)
        skin->anchored = true;
        skin->canCollide = false;
        skin->canTouch = false;
        skin->canQuery = false;
        skin->color = glm::vec3(1.0f);  // (each corner has its part's colour)
        skin->material = nodes[0]->material;
        skin->transform.position = L.restCentre;
        skin->transform.scale = L.size;
        skin->primitiveType = PrimitiveType::Mesh;
        skin->editMesh = meshes[c];
        SceneNode* s = rig->addChild(std::move(skin));
        L.id = s->id;
        if (c == 0) first = s;
    }
    body.skin = first->id;
    bodies()[first->id] = std::move(body);
    update(scene);
    return first;
}

bool active(const SceneNode* skin) {
    if (!skin) return false;
    auto it = bodies().find(skin->id);
    return it != bodies().end() && it->second.shown;
}

int blendedCorners(const SceneNode* skin) {
    if (!skin) return 0;
    auto it = bodies().find(skin->id);
    if (it == bodies().end()) return 0;
    int n = 0;
    for (const Layer& L : it->second.layers)
        for (const Pull& p : L.pulls) if (p.a != p.b && p.t > 0.02f && p.t < 0.98f) ++n;
    return n;
}

std::vector<glm::vec3> corners(const SceneNode* skin) {
    std::vector<glm::vec3> out;
    auto it = skin ? bodies().find(skin->id) : bodies().end();
    if (it != bodies().end())
        for (const Layer& L : it->second.layers) out.insert(out.end(), L.placed.begin(), L.placed.end());
    return out;
}

std::vector<glm::vec3> cornerColours(const SceneNode* skin) {
    std::vector<glm::vec3> out;
    auto it = skin ? bodies().find(skin->id) : bodies().end();
    if (it == bodies().end() || !it->second.scene) return out;
    for (const Layer& L : it->second.layers)
        if (const SceneNode* n = it->second.scene->findById(L.id); n && n->editMesh)
            for (const glm::vec4& c : n->editMesh->colors) out.push_back(glm::vec3(c));
    return out;
}

std::vector<SceneNode*> skins(SceneNode* rig) {
    std::vector<SceneNode*> out;
    SceneNode* first = skinOf(rig);
    auto it = first ? bodies().find(first->id) : bodies().end();
    if (it == bodies().end() || !it->second.scene) return out;
    for (const Layer& L : it->second.layers)
        if (SceneNode* n = it->second.scene->findById(L.id)) out.push_back(n);
    return out;
}

bool isSkin(const SceneNode* n) {
    return n && n->internal && n->name.rfind(kSkinName, 0) == 0;
}

bool dress(SceneNode* rig, const std::string& shirt, const std::string& pants, const std::string& tshirt) {
    std::vector<SceneNode*> s = skins(rig);
    if (s.size() != 5) return false;
    // Like a B6 body: the shirt on the torso and arms (pants on the torso if there's no
    // shirt), pants on the legs, the T-shirt on the front of the torso.
    s[0]->texture = shirt.empty() ? pants : shirt;
    s[0]->tshirt = tshirt;
    s[1]->texture = shirt; s[2]->texture = shirt;
    s[3]->texture = pants; s[4]->texture = pants;
    return true;
}

void update(Scene& scene) {
    auto& all = bodies();
    std::vector<SceneNode*> nodes;
    std::vector<glm::mat4> moves;
    std::vector<glm::vec3> posed;
    std::vector<SceneNode*> layerNodes;
    for (auto it = all.begin(); it != all.end();) {
        Body& b = it->second;
        if (b.scene != &scene) { ++it; continue; }
        SceneNode* rig = scene.findById(b.rig);
        bool gone = !rig;
        layerNodes.clear();
        for (const Layer& L : b.layers) {
            SceneNode* n = scene.findById(L.id);
            if (!n || n->parent != rig) gone = true;
            layerNodes.push_back(n);
        }
        if (gone) {   // the character (or its skin) went away
            if (rig) showPieces(scene, b, false);
            for (SceneNode* n : layerNodes) if (n && n->parent == rig) n->visible = false;
            it = all.erase(it);
            continue;
        }
        std::vector<bool> bundled;
        const bool ok = healthy(scene, b, rig, nodes, bundled);
        if (ok != b.shown || (ok && bundled != b.bundled)) {
            b.shown = ok;
            if (ok) b.bundled = bundled;
            showPieces(scene, b, ok);
        }
        for (size_t l = 0; l < layerNodes.size(); ++l) layerNodes[l]->visible = ok && !(l < b.bundled.size() && b.bundled[l]);
        if (!ok) { ++it; continue; }
        // It looks like its parts: the torso's see-through-ness (and the camera's fade on
        // your own character), material and shadow setting.
        const SceneNode* torso = nodes[0];
        for (SceneNode* n : layerNodes) {
            n->transparency = torso->transparency;
            n->localTransparency = torso->localTransparency;
            n->material = torso->material;
            n->materialVariant = torso->materialVariant;
            n->castShadow = torso->castShadow;
        }

        // Only bend it again when a part moved or changed colour.
        std::vector<float> sig;
        sig.reserve(nodes.size() * 9);
        for (const SceneNode* n : nodes) {
            for (int i = 0; i < 3; ++i) sig.push_back(n->transform.position[i]);
            for (int i = 0; i < 3; ++i) sig.push_back(n->transform.rotation[i]);
            for (int i = 0; i < 3; ++i) sig.push_back(colourOf(n)[i]);
        }
        bool same = sig.size() == b.sig.size();
        for (size_t i = 0; same && i < sig.size(); ++i) same = std::abs(sig[i] - b.sig[i]) < 1e-5f;
        bool built = true;
        for (SceneNode* n : layerNodes) built = built && n->mesh;
        if (same && built) { ++it; continue; }
        const bool recolour = b.sig.size() != sig.size() || [&] {
            for (size_t k = 0; k < nodes.size(); ++k)
                for (int i = 0; i < 3; ++i) if (std::abs(sig[k * 9 + 6 + i] - b.sig[k * 9 + 6 + i]) > 1e-5f) return true;
            return false;
        }();
        b.sig = std::move(sig);

        moves.resize(nodes.size());
        for (size_t k = 0; k < nodes.size(); ++k) moves[k] = rigid(nodes[k]->transform) * b.pieces[k].restInv;
        for (size_t l = 0; l < b.layers.size(); ++l) {
            Layer& L = b.layers[l];
            SceneNode* skin = layerNodes[l];
            // Each piece of skin turns with its top part (so a T-shirt stays on the chest);
            // its corners are where the parts pull them.
            skin->transform.position = glm::vec3(moves[L.anchor] * glm::vec4(L.restCentre, 1.0f));
            skin->transform.rotation = nodes[L.anchor]->transform.rotation;
            const glm::mat4 toLocal = glm::inverse(rigid(skin->transform));
            posed.resize(L.rest.size());
            L.placed.resize(L.rest.size());
            for (size_t v = 0; v < L.rest.size(); ++v) {
                const Pull& p = L.pulls[v];
                const glm::vec4 r(L.rest[v], 1.0f);
                glm::vec3 at(moves[p.a] * r);
                if (p.t > 0.0f && p.b != p.a) at = glm::mix(at, glm::vec3(moves[p.b] * r), p.t);
                L.placed[v] = at;
                posed[v] = glm::vec3(toLocal * glm::vec4(at, 1.0f)) / L.size;
            }
            if (recolour || !skin->mesh) {
                EditMesh& m = MeshEdit::own(*skin);
                m.colors.resize(m.verts.size());
                for (size_t v = 0; v < m.verts.size() && v < L.colourOf.size(); ++v)
                    m.colors[v] = glm::vec4(colourOf(nodes[L.colourOf[v]]), 1.0f);
            }
            MeshEdit::refresh(*skin, &posed);
        }
        ++it;
    }
    // A copy of a character (a script's Clone) carries a copy of the skin that nothing bends:
    // it's taken away, and that copy is drawn in its parts.
    static int sweep = 0;
    if (++sweep % 30 == 0) {
        std::unordered_map<uint64_t, bool> owned;
        for (auto& [id, b] : all)
            for (const Layer& L : b.layers) owned[L.id] = true;
        std::vector<SceneNode*> lost;
        scene.forEach([&](SceneNode* n) {
            if (isSkin(n) && !owned.count(n->id)) lost.push_back(n);
        });
        for (SceneNode* n : lost) scene.removeNode(n);
    }
}

}  // namespace SmoothBody
