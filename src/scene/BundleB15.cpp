#include "BundleB15.h"
#include "BundleRig.h"
#include "EditMesh.h"
#include "SceneNode.h"
#include "PlayerModel.h"
#include "../renderer/MeshLibrary.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <functional>
#include <map>
#include <set>
#include <tuple>
#include <vector>

namespace BundleB15 {

namespace {

// Each B6 part and its B15 pieces, top to bottom.
struct Chain { const char* b6; const char* pieces[3]; int count; };
const Chain kChains[] = {
    {"Torso", {"UpperTorso", "LowerTorso", nullptr}, 2},
    {"Left Arm", {"LeftUpperArm", "LeftLowerArm", "LeftHand"}, 3},
    {"Right Arm", {"RightUpperArm", "RightLowerArm", "RightHand"}, 3},
    {"Left Leg", {"LeftUpperLeg", "LeftLowerLeg", "LeftFoot"}, 3},
    {"Right Leg", {"RightUpperLeg", "RightLowerLeg", "RightFoot"}, 3},
};

// Slices reach this far past each cut (studs), so a bent elbow or knee doesn't open a gap.
constexpr float kOverlap = 0.03f;

const Chain* chainOf(const std::string& b6) {
    for (const Chain& c : kChains) if (b6 == c.b6) return &c;
    return nullptr;
}

// A corner of a face while it's being cut: where it is, its UV, and which point it is
// (a point of the whole mesh, or one made on a cut) so faces that share it still share it.
struct Corner { glm::vec3 p; glm::vec2 uv; uint64_t key; };

} // namespace

const char* sourceOf(const std::string& b15Part) {
    for (const Chain& c : kChains)
        for (int i = 0; i < c.count; ++i) if (b15Part == c.pieces[i]) return c.b6;
    return nullptr;
}

bool isPiece(const std::string& name) { return sourceOf(name) != nullptr; }

bool isB15(const SceneNode* rig) {
    if (!rig) return false;
    for (const auto& c : rig->children) if (c->name == "UpperTorso" && c->isPart()) return true;
    return false;
}

std::shared_ptr<EditMesh> slice(const EditMesh& whole, const glm::vec3& wholePos, const glm::vec3& wholeSize, float lo, float hi,
                                const glm::vec3& piecePos, const glm::vec3& pieceSize) {
    auto out = std::make_shared<EditMesh>();
    out->smooth = whole.smooth;
    const bool hasUV = whole.uvs.size() == whole.faces.size();
    const uint64_t firstNew = (uint64_t)whole.verts.size();
    uint64_t nextKey = firstNew;
    std::map<std::tuple<uint64_t, uint64_t, int>, uint64_t> made;   // (a, b, which cut) -> the point made there
    std::map<uint64_t, uint32_t> index;                                // a point -> its number in `out`
    std::map<uint64_t, int> cutOf;                                     // a point made on a cut -> which cut
    struct Rim { uint32_t a, b; glm::vec2 ua, ub; int cut; };
    std::vector<Rim> rims;                                             // the edges each cut left open
    auto world = [&](uint32_t i) { return wholePos + whole.verts[i] * wholeSize; };
    const glm::vec3 size = glm::max(pieceSize, glm::vec3(1e-4f));

    // Keep the part of a face on one side of a level cut (Sutherland-Hodgman).
    auto clip = [&](const std::vector<Corner>& in, float h, bool keepAbove, int cut) {
        std::vector<Corner> res;
        const size_t n = in.size();
        for (size_t i = 0; i < n; ++i) {
            const Corner& a = in[i];
            const Corner& b = in[(i + 1) % n];
            const bool ia = keepAbove ? a.p.y >= h : a.p.y <= h;
            const bool ib = keepAbove ? b.p.y >= h : b.p.y <= h;
            if (ia) res.push_back(a);
            if (ia != ib) {
                const float t = (h - a.p.y) / (b.p.y - a.p.y);
                const auto k = std::make_tuple(std::min(a.key, b.key), std::max(a.key, b.key), cut);
                auto it = made.find(k);
                if (it == made.end()) { it = made.emplace(k, nextKey++).first; cutOf[it->second] = cut; }
                // (worked out from the lower key's end, so both faces get the very same point)
                const Corner& from = a.key < b.key ? a : b;
                const Corner& to = a.key < b.key ? b : a;
                const float s = from.key == a.key ? t : 1.0f - t;
                res.push_back({from.p + (to.p - from.p) * s, a.uv + (b.uv - a.uv) * t, it->second});
            }
        }
        return res;
    };

    for (size_t f = 0; f < whole.faces.size(); ++f) {
        const auto& face = whole.faces[f];
        if (face.size() < 3) continue;
        float top = -1e30f, bottom = 1e30f;
        std::vector<Corner> poly;
        poly.reserve(face.size());
        for (size_t c = 0; c < face.size(); ++c) {
            const uint32_t i = face[c];
            if (i >= whole.verts.size()) { poly.clear(); break; }
            const glm::vec3 p = world(i);
            top = std::max(top, p.y);
            bottom = std::min(bottom, p.y);
            poly.push_back({p, hasUV && c < whole.uvs[f].size() ? whole.uvs[f][c] : glm::vec2(0.0f), i});
        }
        if (poly.empty() || top < lo || bottom > hi) continue;
        if (bottom < lo) poly = clip(poly, lo, true, 0);
        if (poly.size() >= 3 && top > hi) poly = clip(poly, hi, false, 1);
        if (poly.size() < 3) continue;
        std::vector<uint32_t> ids;
        std::vector<glm::vec2> uvs;
        for (const Corner& c : poly) {
            auto it = index.find(c.key);
            if (it == index.end()) {
                it = index.emplace(c.key, (uint32_t)out->verts.size()).first;
                out->verts.push_back((c.p - piecePos) / size);   // into the piece's own box
            }
            if (!ids.empty() && ids.back() == it->second) continue;   // (a corner exactly on the cut)
            ids.push_back(it->second);
            uvs.push_back(c.uv);
        }
        if (ids.size() >= 2 && ids.front() == ids.back()) { ids.pop_back(); uvs.pop_back(); }
        if (ids.size() < 3) continue;
        // Edges along a cut (both ends made on it): the opening there, to be closed below.
        for (size_t c = 0; c < poly.size(); ++c) {
            const Corner& a = poly[c];
            const Corner& b = poly[(c + 1) % poly.size()];
            auto ca = cutOf.find(a.key), cb = cutOf.find(b.key);
            if (ca != cutOf.end() && cb != cutOf.end() && ca->second == cb->second && a.key != b.key)
                rims.push_back({index[a.key], index[b.key], a.uv, b.uv, ca->second});
        }
        out->faces.push_back(std::move(ids));
        out->uvs.push_back(std::move(uvs));
    }
    // Close each opening with a fan round its middle, so a bent joint doesn't show the
    // inside of a hollow sleeve. (Each ring of open edges on its own: a clamp's two
    // fingers make two rings.)
    if (!out->faces.empty() && !rims.empty()) {
        std::vector<uint32_t> group(out->verts.size());
        for (uint32_t i = 0; i < group.size(); ++i) group[i] = i;
        std::function<uint32_t(uint32_t)> root = [&](uint32_t i) { return group[i] == i ? i : group[i] = root(group[i]); };
        for (const Rim& r : rims) group[root(r.a)] = root(r.b);
        struct Ring { glm::vec3 sum{0.0f}; glm::vec2 uv{0.0f}; int n = 0; uint32_t middle = 0; };
        std::map<std::pair<uint32_t, int>, Ring> rings;
        for (const Rim& r : rims) {
            Ring& g = rings[{root(r.a), r.cut}];
            g.sum += out->verts[r.a]; g.uv += r.ua; ++g.n;
        }
        for (auto& [k, g] : rings) {
            g.middle = (uint32_t)out->verts.size();
            out->verts.push_back(g.sum / (float)g.n);
        }
        // (the cap's own copies of the rim's points: shared ones would smooth the sleeve's
        // shading into the cap and draw a dark line round every joint)
        std::map<std::pair<uint32_t, int>, uint32_t> own;
        auto copyOf = [&](uint32_t i, int cut) {
            auto it = own.find({i, cut});
            if (it != own.end()) return it->second;
            out->verts.push_back(out->verts[i]);
            return own[{i, cut}] = (uint32_t)out->verts.size() - 1;
        };
        for (const Rim& r : rims) {
            const Ring& g = rings[{root(r.a), r.cut}];
            out->faces.push_back({g.middle, copyOf(r.b, r.cut), copyOf(r.a, r.cut)});   // (the other way round to the face it came from: facing out)
            out->uvs.push_back({g.uv / (float)g.n, r.ub, r.ua});
        }
    }
    if (!hasUV) out->uvs.clear();
    if (out->faces.empty()) return nullptr;
    return out;
}

int wear(SceneNode* rig, const std::string& b6Part, const EditMesh& whole, const glm::vec3& pos, const glm::vec3& size,
         const std::unordered_map<uint64_t, Transform>* rest) {
    const Chain* chain = chainOf(b6Part);
    if (!rig || !chain) return 0;
    SceneNode* parts[3] = {nullptr, nullptr, nullptr};
    Transform at[3];
    for (int i = 0; i < chain->count; ++i) {
        parts[i] = rig->findChild(chain->pieces[i]);
        if (!parts[i] || !parts[i]->isPart()) continue;
        at[i] = parts[i]->transform;
        if (rest) if (auto it = rest->find(parts[i]->id); it != rest->end()) at[i] = it->second;
    }
    int done = 0;
    for (int i = 0; i < chain->count; ++i) {
        if (!parts[i]) continue;
        // The cuts: at the joints, where each piece meets the next one down (its top).
        // The top piece takes everything above, the bottom one everything below.
        float hi = 1e30f, lo = -1e30f;
        if (i > 0 && parts[i - 1]) hi = at[i].position.y + at[i].scale.y * 0.5f + kOverlap;
        if (i + 1 < chain->count && parts[i + 1]) lo = at[i + 1].position.y + at[i + 1].scale.y * 0.5f - kOverlap;
        auto mesh = slice(whole, pos, size, lo, hi, at[i].position, at[i].scale);
        if (!mesh) continue;
        SceneNode& p = *parts[i];
        BundleRig::clear(p);   // (bones in a bundle part are for the whole B6 part: not carried over)
        MeshEdit::attach(p, mesh);
        ++done;
    }
    return done;
}

bool hasSlice(const SceneNode& part) {
    return isPiece(part.name) && part.primitiveType == PrimitiveType::Mesh && part.editMesh && !part.editMesh->uvs.empty() &&
           part.editMesh->uvs.size() == part.editMesh->faces.size() && !isDressedBlock(part);
}

namespace {
// Dressed blocks, one per piece and share of the picture: every character with the same
// body shares them (and their GPU copy), like the B6 body parts (PlayerModel::apply).
struct Block { std::shared_ptr<EditMesh> mesh; std::shared_ptr<Mesh> gpu; };
std::map<std::string, Block>& blocks() { static std::map<std::string, Block> b; return b; }
std::set<const EditMesh*>& blockMeshes() { static std::set<const EditMesh*> s; return s; }
} // namespace

bool isDressedBlock(const SceneNode& part) {
    return part.editMesh && blockMeshes().count(part.editMesh.get()) > 0;
}

bool dressBlock(SceneNode* rig, SceneNode& piece) {
    if (!rig || !piece.isPart()) return false;
    const char* from = sourceOf(piece.name);
    const Chain* chain = from ? chainOf(from) : nullptr;
    if (!chain) return false;
    if (!isDressedBlock(piece) && (piece.primitiveType != PrimitiveType::Cube || piece.editMesh)) return false;
    // Where this piece sits in its B6 part, top to bottom: the heights of the pieces above
    // and below it (only the ones the character has), measured in this piece's own height.
    int at = -1;
    for (int i = 0; i < chain->count; ++i) if (piece.name == chain->pieces[i]) at = i;
    const float h = std::max(piece.transform.scale.y, 1e-4f);
    float above = 0.0f, below = 0.0f;
    for (int i = 0; i < chain->count; ++i) {
        if (i == at) continue;
        const SceneNode* n = rig->findChild(chain->pieces[i]);
        if (!n || !n->isPart()) continue;
        (i < at ? above : below) += std::max(n->transform.scale.y, 0.0f);
    }
    const glm::vec3 lo(-0.5f, -0.5f - below / h, -0.5f), hi(0.5f, 0.5f + above / h, 0.5f);
    char key[96];
    std::snprintf(key, sizeof(key), "%s|%.3f|%.3f", piece.name.c_str(), lo.y, hi.y);
    Block& b = blocks()[key];
    if (!b.mesh) {
        b.mesh = MeshEdit::fromPrimitive(PrimitiveType::Cube);
        PlayerModel::clothingUVsIn(*b.mesh, from, lo, hi);
        blockMeshes().insert(b.mesh.get());
    }
    piece.primitiveType = PrimitiveType::Mesh;
    piece.editMesh = b.mesh;
    if (!b.gpu) {
        MeshEdit::refresh(piece);
        b.gpu = piece.mesh;
    }
    piece.mesh = b.gpu;
    return true;
}

bool undressBlock(SceneNode& piece) {
    if (!isDressedBlock(piece)) return false;
    piece.editMesh.reset();
    piece.primitiveType = PrimitiveType::Cube;
    piece.mesh = MeshLibrary::get(PrimitiveType::Cube);
    return true;
}

int takeOff(SceneNode* rig, const std::string& b6Part) {
    if (!rig) return 0;
    int done = 0;
    for (auto& c : rig->children) {
        SceneNode& p = *c;
        if (!p.isPart() || !hasSlice(p)) continue;
        if (!b6Part.empty() && b6Part != sourceOf(p.name)) continue;
        BundleRig::clear(p);
        p.editMesh.reset();
        p.primitiveType = PrimitiveType::Cube;   // (the B15 body is blocks)
        p.mesh = MeshLibrary::get(PrimitiveType::Cube);
        p.texture.clear();
        ++done;
    }
    return done;
}

} // namespace BundleB15
