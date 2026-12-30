#include "Storms.h"
#include "Player.h"
#include "SmoothBody.h"
#include "BundleRig.h"
#include "BundleB15.h"
#include "Gore.h"
#include "SoftTissue.h"
#include "CharacterFooting.h"
#include "LegacyJoints.h"
#include "Scene.h"
#include "SceneNode.h"
#include "Physics.h"
#include "Npc.h"
#include "Terrain.h"
#include "PlayerModel.h"
#include "../renderer/MeshLibrary.h"
#include "../renderer/Textures.h"
#include "../core/Audio.h"
#include "../core/Paths.h"
#include "Serializer.h"
#include "Animation.h"
#include "Emotes.h"
#include "Movers.h"
#include "EditMesh.h"
#include "../online/Protocol.h"
#include <fstream>
#include <sstream>
#include <nlohmann/json.hpp>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtx/euler_angles.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <random>

namespace {

const glm::vec3 kYellow = {1.00f, 0.84f, 0.30f};
const glm::vec3 kBlue   = {0.20f, 0.45f, 0.85f};
const glm::vec3 kGreen  = {0.32f, 0.60f, 0.26f};
const glm::vec3 kBlack  = {0.05f, 0.05f, 0.05f};

const char* kLimbs[] = {"Left Arm", "Right Arm", "Left Leg", "Right Leg"};
// The same four limbs on a B15 body (StarterCharacter.h): each one is three parts.
const char* const kB15Limbs[4][3] = {{"LeftUpperArm", "LeftLowerArm", "LeftHand"}, {"RightUpperArm", "RightLowerArm", "RightHand"},
                                     {"LeftUpperLeg", "LeftLowerLeg", "LeftFoot"}, {"RightUpperLeg", "RightLowerLeg", "RightFoot"}};

bool startsWith(const std::string& s, const char* prefix) {
    return s.rfind(prefix, 0) == 0;
}

float approach(float cur, float target, float rate, float dt) {
    return cur + (target - cur) * std::min(1.0f, rate * dt);
}

std::mt19937& rng() { static std::mt19937 r{1234u}; return r; }
float rand01() { return std::uniform_real_distribution<float>(0.0f, 1.0f)(rng()); }

} // namespace

// ---------------------------------------------------------------------------
// Building the rig
// ---------------------------------------------------------------------------

void Player::resetSettings() {
    m_humanoid = Humanoid{};
    m_hat = HatStyle::None;
}

SceneNode* Player::root() const {
    return m_rootId ? m_scene->findById(m_rootId) : nullptr;
}

SceneNode* Player::part(const char* name) const {
    SceneNode* r = root();
    return r ? r->findChild(name) : nullptr;
}

void Player::build() {
    if (SceneNode* old = root()) m_scene->removeNode(old);
    SceneNode* r = buildRig(*m_scene, "Player", m_spawn);
    m_rootId = r->id;
    addAnimateScript(*m_scene, r);
    setHat(m_hat, m_hatTint);
    applyBody(*m_scene, r, m_body, m_bodyParts);
    applyClothing(r, m_shirt, m_pants, m_tshirt);   // (after the body: on B15 it goes on the bundle's pieces)
    applyAccessories(*m_scene, r, m_accessories);
    applyFace(*m_scene, r, m_face);
    applyHeadless(r, m_headless);
    BodyScale::apply(r, m_scale);
    m_scene->markDirty();
}

void Player::setAccessories(const Accessories& acc) {
    m_accessories = acc;
    if (SceneNode* r = root()) applyAccessories(*m_scene, r, acc);
    rememberWornRest();
}

void Player::rememberWornRest() {
    // Hats and accessories turn with the head when it's animated, from how they
    // sat when put on (also when that happens in the middle of Play).
    if (m_rest.empty()) return;
    for (SceneNode* p : Anim::wornParts(root())) m_rest.try_emplace(p->id, p->transform);
}

void Player::setFace(const std::string& face) {
    m_face = face;
    if (SceneNode* r = root()) applyFace(*m_scene, r, face);
}

namespace {
std::string readSource(const std::string& src) {   // "gb:<id>" (downloaded) or a file
    std::filesystem::path p = src.rfind("gb:", 0) == 0 ? Paths::downloaded(src.substr(3)) : std::filesystem::path(src);
    if (p.empty()) return {};
    std::ifstream f(p, std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}
// Bundle feet on the floor (Player::bundleFootLift): how far the body is moved now, kept on
// the character so the next change of body can put it back first.
constexpr const char* kFootLift = "BundleFootLift";
float footLiftOf(const SceneNode* r) {
    for (const Attribute& a : r->attributes) if (a.name == kFootLift && a.type == Attribute::Number) return (float)a.n;
    return 0.0f;
}
void setFootLift(SceneNode* r, float lift) {
    auto it = std::find_if(r->attributes.begin(), r->attributes.end(), [](const Attribute& a) { return a.name == kFootLift; });
    if (std::abs(lift) < 1e-4f) { if (it != r->attributes.end()) r->attributes.erase(it); return; }
    Attribute a;
    a.name = kFootLift;
    a.type = Attribute::Number;
    a.n = lift;
    if (it != r->attributes.end()) *it = a; else r->attributes.push_back(a);
}
// The body's own parts (not what's worn: Player::fitWorn takes those along).
bool bodyNode(const SceneNode& c) {
    return c.isPart() && (c.name == "HumanoidRootPart" || BundleB15::isPiece(c.name) ||
                          std::find(std::begin(Online::kBodyParts), std::end(Online::kBodyParts), c.name) != std::end(Online::kBodyParts));
}
// Moves them up by `dy`; `keep(part)` says which to leave where they are.
void liftBody(SceneNode* r, float dy, std::unordered_map<uint64_t, Transform>* rest, const std::function<bool(const SceneNode&)>& keep = {}) {
    if (std::abs(dy) < 1e-6f) return;
    for (auto& c : r->children) {
        if (!bodyNode(*c) || (keep && keep(*c))) continue;
        c->transform.position.y += dy;
        if (rest) if (auto it = rest->find(c->id); it != rest->end()) it->second.position.y += dy;
    }
}
} // namespace

float Player::bundleFootLift(const nlohmann::json& parts) {
    if (!parts.is_object() || (!parts.contains("Left Leg") && !parts.contains("Right Leg"))) return 0.0f;
    float lowest = 1e30f;
    for (const char* leg : {"Left Leg", "Right Leg"}) {
        if (!parts.contains(leg)) { lowest = std::min(lowest, 0.0f); continue; }   // (the normal leg reaches the floor)
        const auto& p = parts[leg];
        if (!p.contains("v") || !p["v"].is_array() || !p.contains("pos") || !p.contains("size")) continue;
        const auto& v = p["v"];
        float lo = 1e30f;
        for (size_t i = 1; i < v.size(); i += 3) if (v[i].is_number()) lo = std::min(lo, v[i].get<float>());
        if (lo > 1e29f) continue;
        lowest = std::min(lowest, p["pos"][1].get<float>() + lo * p["size"][1].get<float>());
    }
    if (lowest > 1e29f || std::abs(lowest) < 0.005f) return 0.0f;   // (a hair off: leave it)
    return std::clamp(-lowest, -8.0f, 8.0f);
}

std::unique_ptr<SceneNode> Player::accessoryFrom(const std::string& text) {
    nlohmann::json j = nlohmann::json::parse(text, nullptr, false);
    if (!j.is_object() || j.value("format", std::string()) != "gbaccessory" || !j.contains("node")) return nullptr;
    auto n = Serializer::nodeFromString(j["node"].dump(), true);
    if (!n) return nullptr;
    if (n->kind != NodeKind::Model) {
        // One Part on its own (an imported hat): put it in a Model like the Accessory window
        // makes. Left as a bare part it wasn't known as a hat at all: it didn't turn with the
        // head, and a ragdoll carried it on the chest, floating beside the head.
        auto model = std::make_unique<SceneNode>(n->name, NodeKind::Model);
        model->addChild(std::move(n));
        n = std::move(model);
    }
    // Worn things don't bump into anything or fall off.
    std::vector<SceneNode*> stack{n.get()};
    while (!stack.empty()) {
        SceneNode* c = stack.back(); stack.pop_back();
        c->canCollide = false;
        c->anchored = true;
        for (auto& k : c->children) stack.push_back(k.get());
    }
    return n;
}

void Player::applyAccessories(Scene& scene, SceneNode* r, const Accessories& acc) {
    std::vector<SceneNode*> old;
    for (auto& c : r->children) if (c->name.rfind("Accessory (", 0) == 0) old.push_back(c.get());
    for (auto* o : old) scene.removeNode(o);
    for (const auto& [kind, src] : acc) {
        if (src.empty()) continue;
        auto n = accessoryFrom(readSource(src));
        if (!n) continue;   // not downloaded yet
        n->name = "Accessory (" + kind + ")";
        SceneNode* worn = r->addChild(std::move(n));   // placed relative to the feet, like the classic hats
        // ...for the normal head and torso: fitted to this character's.
        const bool onBody = kind == "neck" || kind == "shoulder" || kind == "waist";
        const char* on = onBody ? "Torso" : "Head";
        if (SceneNode* bp = r->findChild(on))
            fitWorn(r, onBody ? "body" : "head", standardPlace(on), bp->transform,
                    [worn](const SceneNode* p) { return worn->isAncestorOf(p); });
    }
    hideBuiltInHat(r);
    scene.markDirty();
}

void Player::hideBuiltInHat(SceneNode* r) {
    // A hat or hair from the catalog takes the place of the built-in hat.
    bool worn = r->findChild("Accessory (hat)") || r->findChild("Accessory (hair)");
    for (auto& c : r->children)
        if (c->name.rfind("Hat", 0) == 0) c->visible = !worn;
}

void Player::applyFace(Scene& scene, SceneNode* r, const std::string& face) {
    SceneNode* head = r->findChild("Head");
    if (!head) return;
    const bool picture = !face.empty() && !readSource(face).empty();
    removeOldFace(scene, head);
    head->texture = picture ? face : std::string(Textures::kClassicFace);
    scene.markDirty();
}

void Player::setHeadless(bool on) {
    m_headless = on;
    if (SceneNode* r = root()) { applyHeadless(r, on); m_scene->markDirty(); }
}

void Player::applyHeadless(SceneNode* r, bool on) {
    if (SceneNode* head = r->findChild("Head")) head->transparency = on ? 1.0f : 0.0f;
}

void Player::setBody(const std::string& body) {
    m_body = body;
    if (SceneNode* r = root()) {
        applyBody(*m_scene, r, m_body, m_bodyParts, m_rest.empty() ? nullptr : &m_rest);
        if (BundleB15::isB15(r)) applyClothing(r, m_shirt, m_pants, m_tshirt);   // (B15: clothing follows the bundle's pieces)
    }
}

void Player::setBodyParts(const std::map<std::string, std::string>& parts) {
    m_bodyParts = parts;
    if (SceneNode* r = root()) {
        applyBody(*m_scene, r, m_body, m_bodyParts, m_rest.empty() ? nullptr : &m_rest);
        if (BundleB15::isB15(r)) applyClothing(r, m_shirt, m_pants, m_tshirt);
    }
}

nlohmann::json Player::bodyPartJson(const SceneNode& part) {
    nlohmann::json v = nlohmann::json::array(), f = nlohmann::json::array();
    if (!part.editMesh) return nullptr;
    const EditMesh& m = *part.editMesh;
    for (const glm::vec3& p : m.verts) { v.push_back(p.x); v.push_back(p.y); v.push_back(p.z); }
    for (const auto& face : m.faces) f.push_back(face);
    const glm::vec3 s = part.transform.scale, at = part.transform.position;
    nlohmann::json j = {{"v", v}, {"f", f}, {"smooth", m.smooth}, {"size", {s.x, s.y, s.z}}, {"pos", {at.x, at.y, at.z}}};
    if (m.uvs.size() == m.faces.size()) {
        nlohmann::json uv = nlohmann::json::array();
        for (const auto& face : m.uvs) {
            nlohmann::json c = nlohmann::json::array();
            for (const glm::vec2& t : face) { c.push_back(t.x); c.push_back(t.y); }
            uv.push_back(std::move(c));
        }
        j["uv"] = std::move(uv);
    }
    BundleRig::toJson(part, j);   // bones inside it (jiggly hair, a tail...) and their weights
    return j;
}

std::shared_ptr<EditMesh> Player::bodyPartMesh(const nlohmann::json& j, const std::string& rigPart) {
    auto m = std::make_shared<EditMesh>();
    const auto& v = j["v"];
    for (size_t i = 0; i + 2 < v.size(); i += 3) m->verts.push_back({v[i].get<float>(), v[i + 1].get<float>(), v[i + 2].get<float>()});
    for (const auto& face : j["f"]) m->faces.push_back(face.get<std::vector<uint32_t>>());
    if (j.contains("uv"))
        for (const auto& face : j["uv"]) {
            std::vector<glm::vec2> c;
            for (size_t k = 0; k + 1 < face.size(); k += 2) c.push_back({face[k].get<float>(), face[k + 1].get<float>()});
            m->uvs.push_back(std::move(c));
        }
    m->smooth = j.value("smooth", false);
    if (m->faces.empty()) return nullptr;
    // No UV map of its own (like bundles made before Studio's automatic clothing map):
    // lay it out on the clothing template now, so shirts and pants still fit it.
    if (m->uvs.size() != m->faces.size()) PlayerModel::clothingUVs(*m, rigPart);
    return m;
}

bool Player::setBodyPart(SceneNode& part, const nlohmann::json& j) {
    auto m = bodyPartMesh(j, part.name);
    if (!m) return false;
    part.primitiveType = PrimitiveType::Mesh;
    MeshEdit::attach(part, m);
    part.transform.scale = {j["size"][0].get<float>(), j["size"][1].get<float>(), j["size"][2].get<float>()};
    part.transform.position = {j["pos"][0].get<float>(), j["pos"][1].get<float>(), j["pos"][2].get<float>()};
    BundleRig::apply(part, j);   // its bones (or none: any from the last bundle go)
    return true;
}

void Player::resetBodyPart(SceneNode& part) {
    BundleRig::clear(part);
    glm::vec3 pos, size;
    // Only a part a body bundle changed (a mesh, but not the normal one); blocky old characters stay blocky.
    if (part.primitiveType != PrimitiveType::Mesh || PlayerModel::nameOf(part.editMesh.get())) return;
    if (!PlayerModel::placement(part.name, pos, size) || !PlayerModel::apply(part)) return;
    part.transform.position = pos;
    part.transform.scale = size;
}

void Player::applyBody(Scene& scene, SceneNode* r, const std::string& body, const std::map<std::string, std::string>& bodyParts,
                       std::unordered_map<uint64_t, Transform>* rest) {
    // (New parts come in their normal sizes: put the body's own size back on afterwards.)
    const BodyScale sized = BodyScale::of(r);
    BodyScale::apply(r, BodyScale{}, rest);
    // Where the head and torso are before (at rest, in Play: not mid-animation).
    auto placeOf = [&](const char* n, Transform& t) {
        SceneNode* p = r->findChild(n);
        if (!p) return false;
        t = p->transform;
        if (rest) if (auto it = rest->find(p->id); it != rest->end()) { t.position = it->second.position; t.scale = it->second.scale; }
        return true;
    };
    Transform headWas, torsoWas;
    const bool hadHead = placeOf("Head", headWas), hadTorso = placeOf("Torso", torsoWas);
    // (Back down to where the body's parts would be with no lift: the new body works its own out.)
    liftBody(r, -footLiftOf(r), rest);
    setFootLift(r, 0.0f);
    // Checked like the server checks it (a file someone handed us could say anything).
    nlohmann::json j = body.empty() ? nlohmann::json() : nlohmann::json::parse(readSource(body), nullptr, false);
    nlohmann::json parts;
    if (!j.is_object() || j.value("format", std::string()) != "gbbundle" || !j.contains("body") ||
        !Online::bundleBody(j["body"], parts).empty())
        parts = nlohmann::json::object();   // none, or not downloaded yet: the normal body
    // Standalone parts override only their own slot, layered over the selected full-body bundle.
    for (const auto& [name, src] : bodyParts) {
        if (src.empty() || std::find(std::begin(Online::kBodyParts), std::end(Online::kBodyParts), name) == std::end(Online::kBodyParts)) continue;
        nlohmann::json item = nlohmann::json::parse(readSource(src), nullptr, false);
        if (item.is_object() && item.value("format", std::string()) == "gbbundle" && item.contains("body") && item["body"].is_object()) {
            nlohmann::json one;
            if (Online::bundleBody(item["body"], one).empty() && one.contains(name)) parts[name] = one[name];
        }
    }
    // Feet on the floor: the bundle's parts are moved up or down by as much as its legs miss
    // the floor (before a B15 character's pieces are cut from them), and the normal parts
    // it doesn't change go with them (below).
    const float lift = bundleFootLift(parts);
    if (lift != 0.0f)
        for (auto& [name, p] : parts.items()) p["pos"][1] = p["pos"][1].get<float>() + lift;
    // A B15 character: each B6 part of the bundle is cut into its B15 pieces (BundleB15.h).
    if (BundleB15::isB15(r))
        for (const char* name : Online::kBodyParts) {
            if (std::string(name) == "Head") continue;   // (the same Head on both bodies: done below)
            BundleB15::takeOff(r, name);
            if (!parts.contains(name)) continue;
            auto mesh = bodyPartMesh(parts[name], name);   // (with the clothing layout, worked out if it has none)
            const auto& sz = parts[name]["size"];
            const auto& at = parts[name]["pos"];
            if (mesh) BundleB15::wear(r, name, *mesh, {at[0].get<float>(), at[1].get<float>(), at[2].get<float>()},
                                      {sz[0].get<float>(), sz[1].get<float>(), sz[2].get<float>()}, rest);
        }
    for (const char* name : Online::kBodyParts) {
        SceneNode* part = r->findChild(name);
        if (!part) continue;
        if (parts.contains(name)) setBodyPart(*part, parts[name]);
        else resetBodyPart(*part);
        if (rest) if (auto it = rest->find(part->id); it != rest->end()) {   // (its new rest spot)
            it->second.position = part->transform.position;
            it->second.scale = part->transform.scale;
        }
    }
    if (lift != 0.0f) {
        liftBody(r, lift, rest, [&](const SceneNode& c) {   // (the bundle's own parts and pieces have it already)
            const char* from = BundleB15::sourceOf(c.name);
            return parts.contains(from ? std::string(from) : c.name);
        });
        setFootLift(r, lift);
    }
    // Hats and accessories follow the head / torso to its new spot and size (a bigger
    // bundle head used to leave them floating, or sunk into it).
    if (SceneNode* head = r->findChild("Head"); head && hadHead) fitWorn(r, "head", headWas, head->transform, {}, rest);
    if (SceneNode* torso = r->findChild("Torso"); torso && hadTorso) fitWorn(r, "body", torsoWas, torso->transform, {}, rest);
    BodyScale::apply(r, sized, rest);
    scene.markDirty();
}

Transform Player::standardPlace(const char* part) {
    Transform t;
    glm::vec3 pos(0.0f), size(1.0f);
    if (std::string(part) == "Head") { pos = {0.0f, 2.325f, 0.0f}; size = {0.72f, 0.65f, 0.72f}; }
    else if (std::string(part) == "Torso") { pos = {0.0f, 1.5f, 0.0f}; size = {1.0f, 1.0f, 0.5f}; }
    PlayerModel::placement(part, pos, size);
    t.position = pos;
    t.scale = size;
    return t;
}

void Player::fitWorn(SceneNode* r, const std::string& on, const Transform& from, const Transform& to,
                     const std::function<bool(const SceneNode*)>& only, std::unordered_map<uint64_t, Transform>* rest) {
    if (!r) return;
    const glm::vec3 ratio = glm::clamp(to.scale / glm::max(from.scale, glm::vec3(1e-4f)), glm::vec3(0.25f), glm::vec3(4.0f));
    if (glm::length(to.position - from.position) < 1e-4f && glm::length(ratio - glm::vec3(1.0f)) < 1e-4f) return;
    const float grow = (ratio.x + ratio.z) * 0.5f;   // (sizes grow evenly: a hat stays hat-shaped)
    for (SceneNode* p : Anim::wornParts(r)) {
        const std::string w = Anim::wornOn(p, r);
        if ((on == "head") != (w == "head")) continue;
        if (only && !only(p)) continue;
        // Between the character and the part: the accessory model (and any group in it).
        glm::mat4 chain(1.0f);
        for (const SceneNode* c = p->parent; c && c != r; c = c->parent) chain = c->transform.matrix() * chain;
        const glm::mat4 back = glm::inverse(chain);
        auto fit = [&](Transform& t) {
            const glm::vec3 at = glm::vec3(chain * glm::vec4(t.position, 1.0f));   // in the character's space
            const glm::vec3 moved = to.position + (at - from.position) * ratio;
            t.position = glm::vec3(back * glm::vec4(moved, 1.0f));
            t.scale *= grow;
        };
        fit(p->transform);
        if (rest) if (auto it = rest->find(p->id); it != rest->end()) fit(it->second);
    }
}

void Player::removeOldFace(Scene& scene, SceneNode* head) {
    // Faces used to be little 3D shapes (eyes, a smile) or a flat card stuck in front
    // of the head. Now a face is a picture painted onto the head itself.
    std::vector<SceneNode*> old;
    for (auto& c : head->children)
        if (c->name == "FaceDecal" || c->name.rfind("Eye", 0) == 0 || c->name.rfind("Smile", 0) == 0) old.push_back(c.get());
    for (SceneNode* o : old) scene.removeNode(o);
}

void Player::setClothing(const std::string& shirt, const std::string& pants, const std::string& tshirt) {
    m_shirt = shirt;
    m_pants = pants;
    m_tshirt = tshirt;
    if (SceneNode* r = root()) applyClothing(r, shirt, pants, tshirt);
}

void Player::applyClothing(SceneNode* r, const std::string& shirt, const std::string& pants, const std::string& tshirt) {
    auto set = [&](const char* n, const std::string& t) { if (SceneNode* p = r->findChild(n)) p->texture = t; };
    set("Torso", shirt.empty() ? pants : shirt);
    if (SceneNode* torso = r->findChild("Torso")) torso->tshirt = tshirt;
    set("Left Arm", shirt); set("Right Arm", shirt);
    set("Left Leg", pants); set("Right Leg", pants);
    // B15: the pieces a body bundle was cut into keep the bundle's clothing layout; the
    // plain blocks get the template laid over them, each its share of the B6 part's
    // picture (BundleB15::dressBlock), so the shirt isn't squashed onto every side.
    // Other shapes (a custom StarterCharacter's meshes) are left bare.
    for (auto& c : r->children) {
        if (!c->isPart() || !BundleB15::isPiece(c->name)) continue;
        const std::string from = BundleB15::sourceOf(c->name);
        const std::string& pic = from == "Torso" ? (shirt.empty() ? pants : shirt) : from.find("Arm") != std::string::npos ? shirt : pants;
        if (BundleB15::hasSlice(*c)) { c->texture = pic; continue; }
        if (!pic.empty() && BundleB15::dressBlock(r, *c)) { c->texture = pic; continue; }
        BundleB15::undressBlock(*c);
        c->texture.clear();
    }
    // The T-shirt on the front of the chest (a B6 body's whole torso).
    if (SceneNode* chest = r->findChild("UpperTorso")) if (chest->isPart()) chest->tshirt = tshirt;
    // A smooth B15 body wears them on its skin (SmoothBody.h): the same pictures, laid out
    // over its torso, arms and legs.
    SmoothBody::dress(r, shirt, pants, tshirt);
}

SceneNode* Player::buildRig(Scene& scene, const std::string& name, const glm::vec3& feet) {
    // Container node for the whole character (origin at the feet).
    auto model = std::make_unique<SceneNode>(name, NodeKind::Model);
    model->transform.position = feet;
    SceneNode* r = scene.insert(std::move(model));

    auto addPart = [&](SceneNode* parent, const std::string& partName, PrimitiveType shape,
                       glm::vec3 pos, glm::vec3 scale, glm::vec3 col,
                       bool internal = false, bool visible = true) -> SceneNode* {
        auto node = std::make_unique<SceneNode>(partName);
        node->primitiveType      = shape;
        node->mesh               = MeshLibrary::get(shape);
        node->transform.position = pos;
        node->transform.scale    = scale;
        node->color    = col;
        node->internal = internal;
        node->visible  = visible;
        return parent->addChild(std::move(node));
    };
    const auto Cube = PrimitiveType::Cube;

    // Roblox part order. HumanoidRootPart is an invisible reference part.
    addPart(r, "HumanoidRootPart", Cube, {0.0f, 1.5f, 0.0f}, {1.0f, 1.0f, 0.5f}, kBlue, false, false);
    addPart(r, "Torso",            Cube, {0.0f, 1.5f, 0.0f}, {1.0f, 1.0f, 0.5f}, kBlue);
    // The classic Roblox head is a rounded cylinder.
    SceneNode* head =
    addPart(r, "Head", PrimitiveType::Cylinder, {0.0f, 2.325f, 0.0f}, {0.72f, 0.65f, 0.72f}, kYellow);
    addPart(r, "Left Arm",         Cube, {-0.75f, 1.5f, 0.0f}, {0.5f, 1.0f, 0.5f}, kYellow);
    addPart(r, "Right Arm",        Cube, { 0.75f, 1.5f, 0.0f}, {0.5f, 1.0f, 0.5f}, kYellow);
    addPart(r, "Left Leg",         Cube, {-0.25f, 0.5f, 0.0f}, {0.5f, 1.0f, 0.5f}, kGreen);
    addPart(r, "Right Leg",        Cube, { 0.25f, 0.5f, 0.0f}, {0.5f, 1.0f, 0.5f}, kGreen);
    // Then give them the default character model's shapes (assets/models/player.obj).
    for (auto& c : r->children) usePlayerModel(*c);

    addFace(head);
    LegacyJoints::addCharacterJoints(scene, r);   // Neck, Right Shoulder... (the classic B6 joints)
    scene.markDirty();
    return r;
}

// The classic smiley: a flat picture painted onto the front (+Z) of the head
// (see Textures::kClassicFace and the lit shader's uFace).
void Player::addFace(SceneNode* head) {
    head->texture = Textures::kClassicFace;
}

void Player::upgradeFace() {
    // Characters saved with a 3D face (eye and smile parts): swap in the flat picture.
    SceneNode* r = root();
    SceneNode* head = r ? r->findChild("Head") : nullptr;
    if (!head) return;
    bool old = false;
    for (auto& c : head->children)
        if (c->name.rfind("Eye", 0) == 0 || c->name.rfind("Smile", 0) == 0) old = true;
    if (!old && !head->texture.empty()) return;
    removeOldFace(*m_scene, head);
    if (head->texture.empty()) addFace(head);
    m_scene->markDirty();
}

bool Player::usePlayerModel(SceneNode& part) {
    glm::vec3 pos, size;
    if (part.primitiveType == PrimitiveType::Mesh && PlayerModel::nameOf(part.editMesh.get())) return false;   // already
    if (!PlayerModel::placement(part.name, pos, size) || !PlayerModel::apply(part)) return false;
    part.transform.position = pos;
    part.transform.scale = size;
    return true;
}

void Player::upgradeRig(SceneNode* rig) {
    // Characters saved before the new model: swap the blocky parts for the model's.
    // (The face still fits: both heads are round with the same radius.)
    if (!rig) return;
    for (auto& c : rig->children)
        if (c->primitiveType == PrimitiveType::Cube || c->primitiveType == PrimitiveType::Cylinder) usePlayerModel(*c);
}

glm::vec3 Player::position() const {
    SceneNode* r = root();
    if (!m_dead && m_ragdoll.active()) return m_ragdoll.center() - glm::vec3(0.0f, 0.6f, 0.0f);   // knocked over: where the body lies
    return r ? r->transform.position : glm::vec3(0.0f);
}

glm::vec3 Player::focusPoint() const {
    if (m_ragdoll.active()) return m_ragdoll.center();   // (dead, or knocked over)
    if (m_dead)
        if (SceneNode* t = part("Torso")) return glm::vec3(t->worldMatrix()[3]);
    // Like Roblox, the camera looks at (and in first person, sits in) the head.
    // (Where the head is on the body, not how it bobs, so the view stays steady.)
    if (SceneNode* r = root())
        if (SceneNode* h = part("Head")) {
            auto it = m_rest.find(h->id);
            glm::vec3 local = it != m_rest.end() ? it->second.position : h->transform.position;
            const float turn = glm::radians(r->transform.rotation.y);
            const glm::vec3 o = m_humanoid.cameraOffset;   // (turns with the body)
            const glm::vec3 offset(o.x * std::cos(turn) + o.z * std::sin(turn), o.y, o.z * std::cos(turn) - o.x * std::sin(turn));
            return glm::vec3(r->worldMatrix() * glm::vec4(local, 1.0f)) + offset;
        }
    return position() + glm::vec3(0.0f, 2.3f, 0.0f);
}

// ---------------------------------------------------------------------------
// Appearance
// ---------------------------------------------------------------------------

BodyColors Player::bodyColors() const {
    // (A B15 body: the upper part of each.)
    auto col = [&](const char* n, const char* b15, glm::vec3 fallback) {
        SceneNode* p = part(n);
        if (!p) p = part(b15);
        return p ? p->color : fallback;
    };
    return {col("Head", "Head", kYellow), col("Torso", "UpperTorso", kBlue), col("Left Arm", "LeftUpperArm", kYellow),
            col("Right Arm", "RightUpperArm", kYellow), col("Left Leg", "LeftUpperLeg", kGreen), col("Right Leg", "RightUpperLeg", kGreen)};
}

void Player::setBodyColors(const BodyColors& c) {
    if (SceneNode* r = root()) applyColors(r, c);
}

void Player::applyColors(SceneNode* r, const BodyColors& c) {
    auto set = [&](const char* n, glm::vec3 v) { if (SceneNode* p = r->findChild(n)) p->color = v; };
    set("Head", c.head);      set("Torso", c.torso);
    set("Left Arm", c.leftArm); set("Right Arm", c.rightArm);
    set("Left Leg", c.leftLeg); set("Right Leg", c.rightLeg);
    set("HumanoidRootPart", c.torso);
    // A B15 body (StarterCharacter.h): the same colours on its fifteen parts.
    set("UpperTorso", c.torso); set("LowerTorso", c.torso);
    for (const char* n : {"LeftUpperArm", "LeftLowerArm", "LeftHand"}) set(n, c.leftArm);
    for (const char* n : {"RightUpperArm", "RightLowerArm", "RightHand"}) set(n, c.rightArm);
    for (const char* n : {"LeftUpperLeg", "LeftLowerLeg", "LeftFoot"}) set(n, c.leftLeg);
    for (const char* n : {"RightUpperLeg", "RightLowerLeg", "RightFoot"}) set(n, c.rightLeg);
}

void Player::useRig(SceneNode* rig, bool dress) {
    if (!rig) return;
    SceneNode* old = root();
    if (old == rig) return;
    if (old) {
        const BodyColors colors = bodyColors();
        rig->name = old->name;
        // Scripts inside the old character (StarterCharacterScripts, its Animate script)
        // come along, unless the new body has its own with that name.
        std::vector<SceneNode*> carry;
        for (auto& c : old->children)
            if (c->isScript() && !rig->findChild(c->name)) carry.push_back(c.get());
        for (SceneNode* c : carry) m_scene->reparent(c, rig);
        m_scene->removeNode(old);
        m_rootId = rig->id;
        if (dress) {   // your look on the new body (a body bundle is cut into the B15 pieces, see BundleB15.h)
            applyColors(rig, colors);
            applyBody(*m_scene, rig, m_body, m_bodyParts);
            applyClothing(rig, m_shirt, m_pants, m_tshirt);   // (also dresses a smooth B15 skin)
            setHat(m_hat, m_hatTint);
            applyAccessories(*m_scene, rig, m_accessories);
            applyFace(*m_scene, rig, m_face);
            applyHeadless(rig, m_headless);
            BodyScale::apply(rig, m_scale);
        }
    }
    m_rootId = rig->id;
    addAnimateScript(*m_scene, rig);
    m_scene->markDirty();
}

std::vector<std::pair<const char*, BodyColors>> Player::colorPresets() {
    const glm::vec3 skin  = {0.96f, 0.80f, 0.65f};
    const glm::vec3 grey  = {0.64f, 0.64f, 0.66f};
    const glm::vec3 dark  = {0.12f, 0.12f, 0.14f};
    return {
        {"Classic Noob", {kYellow, kBlue, kYellow, kYellow, kGreen, kGreen}},
        {"Guest",        {grey, dark, grey, grey, {0.85f,0.85f,0.87f}, {0.85f,0.85f,0.87f}}},
        {"Builder",      {skin, {0.93f,0.55f,0.16f}, skin, skin, {0.35f,0.27f,0.20f}, {0.35f,0.27f,0.20f}}},
        {"Ninja",        {dark, dark, dark, dark, dark, dark}},
        {"Red Team",     {skin, {0.80f,0.18f,0.16f}, skin, skin, dark, dark}},
        {"Blue Team",    {skin, {0.16f,0.36f,0.85f}, skin, skin, dark, dark}},
        {"Robot",        {{0.72f,0.74f,0.78f}, {0.45f,0.48f,0.53f}, {0.72f,0.74f,0.78f},
                          {0.72f,0.74f,0.78f}, {0.45f,0.48f,0.53f}, {0.45f,0.48f,0.53f}}},
    };
}

const char* Player::hatName(HatStyle s) {
    switch (s) {
        case HatStyle::TopHat: return "Top Hat";
        case HatStyle::Cap:    return "Cap";
        case HatStyle::Crown:  return "Crown";
        case HatStyle::Ponytail: return "Ponytail";
        default:               return "None";
    }
}

void Player::setHat(HatStyle style, glm::vec3 tint) {
    m_hat = style;
    m_hatTint = tint;
    if (SceneNode* r = root()) applyHat(*m_scene, r, style, tint);
    rememberWornRest();
}

void Player::applyHat(Scene& scene, SceneNode* r, HatStyle style, glm::vec3 tint) {
    const bool tinted = tint.x >= 0.0f;
    auto main = [&](glm::vec3 normal) { return tinted ? tint : normal; };
    // Remove the old hat pieces.
    std::vector<SceneNode*> old;
    for (auto& c : r->children)
        if (startsWith(c->name, "Hat")) old.push_back(c.get());
    for (auto* o : old) scene.removeNode(o);

    auto add = [&](const char* name, PrimitiveType shape, glm::vec3 pos, glm::vec3 scale,
                   glm::vec3 col, Material mat = Material::Plastic) {
        auto n = std::make_unique<SceneNode>(name);
        n->primitiveType      = shape;
        n->mesh               = MeshLibrary::get(shape);
        n->transform.position = pos;
        n->transform.scale    = scale;
        n->color              = col;
        n->material           = mat;
        r->addChild(std::move(n));
    };
    // Top of the head, and how much narrower it is than the hats were made for (0.72 wide).
    glm::vec3 headPos{0.0f, 2.325f, 0.0f}, headSize{0.72f, 0.65f, 0.72f};
    PlayerModel::placement("Head", headPos, headSize);
    const float top = headPos.y + headSize.y * 0.5f;
    const float w = headSize.x / 0.72f;
    auto addW = [&](const char* name, PrimitiveType shape, glm::vec3 pos, glm::vec3 scale, glm::vec3 col,
                    Material mat = Material::Plastic) {
        add(name, shape, {pos.x * w, pos.y, pos.z * w}, {scale.x * w, scale.y, scale.z * w}, col, mat);
    };
    switch (style) {
        case HatStyle::TopHat:
            addW("Hat Brim", PrimitiveType::Cylinder, {0, top + 0.025f, 0}, {1.0f, 0.05f, 1.0f}, main(kBlack));
            addW("Hat",      PrimitiveType::Cylinder, {0, top + 0.325f, 0}, {0.62f, 0.55f, 0.62f}, main(kBlack));
            addW("Hat Band", PrimitiveType::Cylinder, {0, top + 0.11f, 0}, {0.64f, 0.1f, 0.64f}, {0.75f, 0.12f, 0.12f});
            break;
        case HatStyle::Cap:
            addW("Hat",       PrimitiveType::Sphere, {0, top - 0.05f, 0}, {0.78f, 0.5f, 0.78f}, main({0.85f, 0.15f, 0.15f}));
            addW("Hat Visor", PrimitiveType::Cube,   {0, top - 0.03f, 0.46f}, {0.52f, 0.04f, 0.36f}, main({0.85f, 0.15f, 0.15f}));
            break;
        case HatStyle::Crown:
            addW("Hat",       PrimitiveType::Cylinder, {0, top + 0.14f, 0}, {0.74f, 0.28f, 0.74f}, main({1.0f, 0.78f, 0.2f}), Material::Metal);
            addW("Hat Jewel", PrimitiveType::Cube, {0, top + 0.14f, 0.37f}, {0.12f, 0.12f, 0.05f}, {0.9f, 0.1f, 0.2f}, Material::Neon);
            break;
        case HatStyle::Ponytail: {   // hair: a cap over the top and back of the head, a bun and a tail
            const glm::vec3 hair = main({0.86f, 0.2f, 0.62f});
            addW("Hat",       PrimitiveType::Sphere, {0, top - 0.1f, -0.05f}, {0.8f, 0.46f, 0.82f}, hair);
            addW("Hat Back",  PrimitiveType::Cube,   {0, top - 0.3f, -0.3f}, {0.74f, 0.42f, 0.16f}, hair);
            addW("Hat Bun",   PrimitiveType::Sphere, {0, top + 0.12f, -0.3f}, {0.36f, 0.34f, 0.36f}, hair);
            addW("Hat Tail",  PrimitiveType::Sphere, {0, top - 0.14f, -0.5f}, {0.26f, 0.56f, 0.26f}, hair);
            break;
        }
        default: break;
    }
    // Made for the normal head: fitted to this one (a bundle's bigger or taller head).
    if (SceneNode* head = r->findChild("Head"))
        fitWorn(r, "head", standardPlace("Head"), head->transform,
                [r](const SceneNode* p) { return p->parent == r && p->name.rfind("Hat", 0) == 0; });
    hideBuiltInHat(r);
    scene.markDirty();
}

namespace {
// A model hung on the character that is worn (a Roblox-style Accessory): by its first part.
bool wornModel(const SceneNode* r, const SceneNode* m) {
    std::vector<const SceneNode*> stack{m};
    while (!stack.empty()) {
        const SceneNode* n = stack.back(); stack.pop_back();
        if (n != m && n->isPart()) return !Anim::wornOn(n, r).empty();
        for (const auto& k : n->children) stack.push_back(k.get());
    }
    return false;
}
} // namespace

CharacterPose Player::capturePose(const SceneNode* r) {
    CharacterPose pose;
    pose.root = r->transform;
    pose.forceField = r->hasForceField();
    for (auto& c : r->children) {
        if (c->isPart()) pose.parts.push_back({c->name, c->transform});
        // Accessories' parts too, so they turn with the head for everyone ("Accessory (hat)/Brim"),
        // however deep in the accessory they are ("Accessory (hat)/Feather/Quill"). Only the
        // top ones used to be sent: parts in a group inside an accessory stayed where they
        // were on everyone else's screen, floating in the air when the body fell over.
        // (Roblox-style Accessories too: any model worn on the head or body, Anim::wornOn.)
        if (c->kind == NodeKind::Model && (c->name.rfind("Accessory (", 0) == 0 || wornModel(r, c.get()))) {
            std::function<void(const SceneNode*, const std::string&)> add = [&](const SceneNode* m, const std::string& path) {
                for (auto& k : m->children) {
                    if (k->isPart()) pose.parts.push_back({path + "/" + k->name, k->transform});
                    if (k->isPart() || k->kind == NodeKind::Model) add(k.get(), path + "/" + k->name);
                }
            };
            add(c.get(), c->name);
        }
    }
    return pose;
}

void Player::applyPose(SceneNode* r, const CharacterPose& pose) {
    r->transform = pose.root;
    // Show / hide the ForceField to match.
    if (pose.forceField && !r->hasForceField()) {
        r->addChild(std::make_unique<SceneNode>("ForceField", NodeKind::ForceField));
    } else if (!pose.forceField && r->hasForceField()) {
        for (auto& c : r->children)
            if (c->kind == NodeKind::ForceField) { r->removeChild(c.get()); break; }
    }
    for (const auto& [name, t] : pose.parts) {
        // "Accessory (hat)/Feather/Quill": down the path, one name at a time.
        SceneNode* c = r;
        size_t from = 0;
        while (c) {
            const size_t slash = name.find('/', from);
            c = c->findChild(name.substr(from, slash == std::string::npos ? std::string::npos : slash - from));
            if (slash == std::string::npos) break;
            from = slash + 1;
        }
        if (c) c->transform = t;
    }
}

// ---------------------------------------------------------------------------
// Play mode
// ---------------------------------------------------------------------------

namespace {
void collectSpawns(SceneNode* node, std::vector<SceneNode*>& out) {
    if (node->isSpawnLocation() && node->visible) out.push_back(node);
    for (auto& c : node->children) collectSpawns(c.get(), out);
}
bool sameTeamColor(const glm::vec3& a, const glm::vec3& b) { return glm::length(a - b) < 0.02f; }
} // namespace

// Like Roblox: a Neutral SpawnLocation is for anybody, a team one only for players on
// the team with its TeamColor; one of those at random. A random spot on top of it, so
// players in multiplayer don't all appear inside each other.
bool Player::findSpawn(Scene& scene, bool neutral, const glm::vec3& teamColor, glm::vec3& out) {
    std::vector<SceneNode*> all, usable;
    collectSpawns(scene.root(), all);
    if (all.empty()) return false;
    for (SceneNode* s : all)
        if (s->spawnNeutral || (!neutral && sameTeamColor(s->teamColor, teamColor))) usable.push_back(s);
    SceneNode* spawn = usable.empty() ? all.front()
                                      : usable[std::min(usable.size() - 1, (size_t)(rand01() * (float)usable.size()))];
    AABB b = Physics::worldBounds(spawn);
    glm::vec3 c = (b.min + b.max) * 0.5f;
    glm::vec3 half = glm::max((b.max - b.min) * 0.5f - glm::vec3(0.6f), glm::vec3(0.0f));
    out = {c.x + (rand01() * 2 - 1) * half.x, b.max.y + 0.001f, c.z + (rand01() * 2 - 1) * half.z};
    return true;
}

glm::vec3 Player::spawnSpot() const {
    glm::vec3 spawnAt = m_spawn;
    findSpawn(*m_scene, m_neutral, m_teamColor, spawnAt);
    if (SceneNode* cp = m_checkpoint ? m_scene->findById(m_checkpoint) : nullptr) {   // a checkpoint you reached
        AABB b = Physics::worldBounds(cp);
        spawnAt = glm::vec3((b.min.x + b.max.x) * 0.5f, b.max.y + 0.05f, (b.min.z + b.max.z) * 0.5f);
    }
    return spawnAt;
}

void Player::placeAtSpawn() {
    SceneNode* r = root();
    if (!r || m_dead) return;
    standUp(false);
    r->transform.position = spawnSpot();
    m_velocity = glm::vec3(0.0f);
    m_grounded = false;
    m_groundId = 0;
}

void Player::moveTo(const glm::vec3& p) {
    SceneNode* r = root();
    if (!r || m_dead) return;
    if (m_seatId) standUp(false);
    r->transform.position = p;
    m_velocity = glm::vec3(0.0f);
    m_grounded = false;
    m_groundId = 0;
}

void Player::beginPlay() {
    m_nativeControlsEnabled = true; // reset a legacy ControlScript toggle from the previous play session
    m_seatId = 0;   // (off any seat)
    m_sitHere = m_sitPending = false;
    m_checkpoint = 0;
    m_rest.clear();
    m_debris.clear();
    SceneNode* r = root();
    if (r) {
        addAnimateScript(*m_scene, r);   // (games made before it existed)
        m_customClips.clear();
        m_rootRest = r->transform;
        for (auto& c : r->children) m_rest[c->id] = c->transform;
        rememberWornRest();
    }
    m_dead = m_diedFlag = false;
    respawn(true);
}

void Player::endPlay() {
    m_nativeControlsEnabled = true;
    footsteps(false, glm::vec3(0.0f));
    m_checkpoint = 0;
    m_dead = false;
    m_debris.clear();
    m_rest.clear();
    if (m_ownLook.is_object()) restoreOwnLook();
}

void Player::respawn(bool firstSpawn) {
    if (!firstSpawn && onRespawning) onRespawning();   // (Player.CharacterRemoving: still where it died)
    m_aliveTime = 0.0f;
    m_seatId = 0;   // (off any seat)
    m_sitHere = m_sitPending = false;
    m_tilt = m_tiltVel = m_tripTime = m_getUp = 0.0f;   // back on your feet
    stopEmote(0.0f);
    m_scriptMove = glm::vec3(0.0f);
    m_humanoid.platformStand = false;
    SceneNode* r = root();
    if (!r) return;
    m_scene->particles().wipe(*m_scene, r);   // a clean body (no blood stains from the last life)
    m_injuries.clear();
    m_stamina.reset();
    m_feet.reset();
    m_humanoid.artery.clear();   // (a fresh body: no open artery)
    m_stagger.reset();
    m_staggerBlend = 0.0f;
    for (auto& c : r->children) {
        auto it = m_rest.find(c->id);
        if (it != m_rest.end()) c->transform = it->second;
    }
    for (SceneNode* p : Anim::wornParts(r))
        if (auto it = m_rest.find(p->id); it != m_rest.end()) p->transform = it->second;
    const glm::vec3 spawnAt = spawnSpot();
    r->transform = m_rootRest;
    r->transform.position = spawnAt;

    m_humanoid.health = m_humanoid.maxHealth;
    m_respawnedFlag = true;
    {   // a splat when you arrive in the game, a bass hit when you come back to life
        glm::vec3 at = r->transform.position + glm::vec3(0, 2, 0);
        Audio::play(firstSpawn ? "spawn" : "respawn", 0.7f, 1.0f, false, &at);
    }
    m_velocity  = glm::vec3(0.0f);
    m_grounded  = false;
    m_groundId  = 0;
    m_walkPhase = m_swing = m_airBlend = 0.0f;
    m_dead      = false;
    m_debris.clear();
    m_ragdoll.unhide(*m_scene);   // (blown to pieces last time)
    m_ragdoll.release(*m_scene);
    m_knockTool = 0;
    m_heldState.clear();
    JointRagdoll::restore(*m_scene, r);   // (a script switched its Motor6Ds off: new ones)
    m_joints.update(r);
    m_knockTime = 0.0f;
    m_pendingForce = 0.0f;
    m_pendingImpulse = glm::vec3(0.0f);
    m_lastHealth = m_humanoid.health;

    m_hadHead = part("Head") != nullptr;
    m_hadNeck = r->findChild("Neck", true) != nullptr;
    m_blockedTime = 0.0f;

    // A few seconds of ForceField after spawning.
    if (SceneNode* old = m_scene->findById(m_spawnFF)) m_scene->removeNode(old);
    m_spawnFF = 0;
    m_spawnFFTime = m_scene->world().spawnForceField;
    if (m_spawnFFTime > 0.0f) {
        auto ff = std::make_unique<SceneNode>("ForceField", NodeKind::ForceField);
        m_spawnFF = m_scene->insert(std::move(ff), r)->id;
    }
}

bool Player::hasForceField() const {
    SceneNode* r = root();
    return r && r->hasForceField();
}

void Player::kill(float force, const glm::vec3& impulse) {
    if (m_dead) return;
    m_pendingForce   = std::max(m_pendingForce, glm::clamp(force, 0.0f, 1.0f));
    m_pendingImpulse += impulse;
    m_humanoid.health = 0.0f;
}

void Player::hurt(float damage, float force, const glm::vec3& impulse) {
    if (m_dead || damage <= 0.0f) return;
    if (hasForceField()) {   // shielded: just a shove (a big one still knocks you over)
        if (sitting() && glm::length(impulse) > 8.0f) standUp(false);
        launch(m_velocity + impulse * 0.5f);
        if (glm::length(impulse) > 16.0f) trip(1.0f, glm::vec3(glm::length(impulse) * 15.0f, 0, 0));
        return;
    }
    m_humanoid.health = std::max(0.0f, m_humanoid.health - damage);
    if (m_humanoid.health <= 0.0f) { kill(force, impulse); return; }
    if (sitting() && glm::length(impulse) > 4.0f) standUp(false);   // blown off the seat
    launch(m_velocity + impulse);
    // A big blast knocks you off your feet and spins you (2011 style).
    if (glm::length(impulse) > 8.0f) trip(1.4f, glm::vec3(glm::length(impulse) * 30.0f * (impulse.x + impulse.z >= 0.0f ? 1.0f : -1.0f), 0, 0));
}

// Positional damage is used by collision-aware weapons. Keep the impact attached to
// the struck body part so blood and deformation originate at the actual contact.
void Player::hurtAt(SceneNode* hitPart, const glm::vec3& point, const glm::vec3& normal,
                    const glm::vec3& projectileVelocity, float damage, float force,
                    const glm::vec3& bodyImpulse) {
    SceneNode* rig = root();
    if (!hitPart || !rig || !rig->isAncestorOf(hitPart) || hasForceField() || m_dead || damage <= 0.0f) {
        hurt(damage, force, bodyImpulse);
        return;
    }
    const glm::vec3 hitNormal = glm::length(normal) > 1e-5f ? glm::normalize(normal) : glm::vec3(0, 1, 0);
    if (m_pendingImpacts.size() < 16) m_pendingImpacts.push_back({hitPart->id, point, hitNormal, projectileVelocity});
    deformPartAtImpact(hitPart, point, hitNormal, projectileVelocity, m_scene);
    if (m_scene->world().injuries) m_injuries.add(Realism::limbOf(hitPart->name), damage);
    // A blunt hit (a bat, a fall, a thrown brick) leaves a bruise rather than a wound.
    if (glm::length(projectileVelocity) < 40.0f && m_scene->goreEnabled())
        m_scene->particles().bruise(hitPart, point, std::clamp(0.25f + damage * 0.015f, 0.25f, 0.7f));
    hurt(damage, force, bodyImpulse);
    bleed(damage);  // also runs for lethal impacts, before the death update returns
    m_lastHealth = m_humanoid.health;
    if (m_humanoid.health > 0.0f) Audio::play("hit", 0.6f, 1.0f, false, &point);
}

// Persistent localized dent in the rest mesh. Bone weights remain intact, so
// Skin::update reapplies the live rig pose over the modified rest surface.
bool Player::deformPartAtImpact(SceneNode* hitPart, const glm::vec3& point, const glm::vec3& normal,
                                const glm::vec3& projectileVelocity, Scene* scene) {
    if (!hitPart || !hitPart->isPart()) return false;
    // A dent where it landed; with soft tissue on it springs back out (SoftTissue.h),
    // and too deep a dent tears.
    const bool springBack = !scene || scene->world().softTissue;
    const bool tore = SoftTissue::dent(*hitPart, point, normal, projectileVelocity, springBack);
    if (tore && scene) Gore::tear(*scene, hitPart, point, normal, projectileVelocity);
    return tore;
}

// Blood is emitted at the collision point when one is available; legacy damage
// (explosions, hazards and direct health changes) retains its torso fallback.
void Player::bleed(float damage) {
    if (!m_scene->goreEnabled()) { m_pendingImpacts.clear(); return; }
    if (!m_pendingImpacts.empty()) {
        for (const PendingImpact& impact : m_pendingImpacts) {
            SceneNode* where = m_scene->findById(impact.partId);
            if (!where || !where->isPart()) continue;
            Gore::hit(*m_scene, where, impact.point, impact.normal, impact.velocity, damage);   // (and out the other side)
        }
        m_pendingImpacts.clear();
        return;
    }
    SceneNode* torso = part("Torso");
    if (!torso) return;
    Gore::Scope look(*m_scene, torso);   // (this character's own blood, if it has one)
    if (!look.on()) return;
    const glm::vec3 at = glm::vec3(torso->worldMatrix()[3]);
    const int count = std::clamp((int)(damage * 0.5f), 3, 30);
    m_scene->particles().spray(look.kind(), at, glm::vec3(0, 0.5f, 0), count, 2.5f);
    m_scene->particles().stain(look.kind(), torso, at,
                               std::clamp(0.3f + damage * 0.02f, 0.3f, 1.0f));
    if (look.kind() == GoreKind::Oil) m_scene->particles().sparks(at, count / 2);
}

bool Player::consumeRespawned() {
    bool r = m_respawnedFlag;
    m_respawnedFlag = false;
    return r;
}

// ---------------------------------------------------------------------------
// Tools
// ---------------------------------------------------------------------------

SceneNode* Player::backpackOf(Scene& scene, SceneNode* r) {
    if (!r) return nullptr;
    if (SceneNode* b = r->findChild("Backpack")) return b;
    auto b = std::make_unique<SceneNode>("Backpack", NodeKind::Model);
    b->visible = false;      // tools in here aren't drawn and don't collide
    b->internal = true;      // (and don't show in the Explorer)
    SceneNode* raw = r->addChild(std::move(b));
    scene.markDirty();
    return raw;
}

SceneNode* Player::heldTool(const SceneNode* r) {
    if (!r) return nullptr;
    for (auto& c : r->children) if (c->isTool()) return c.get();
    return nullptr;
}

uint64_t Player::backpackId() {
    SceneNode* b = backpackOf(*m_scene, root());
    return b ? b->id : 0;
}

SceneNode* Player::equippedTool() const { return heldTool(root()); }

void Player::syncSlotList(Scene& scene, std::vector<uint64_t>& slots, SceneNode* r) {
    // Keep the hotbar order stable: tools keep their slot while they're held,
    // new ones go at the end, gone ones leave a gap that closes up.
    std::vector<uint64_t> have;
    if (SceneNode* t = heldTool(r)) have.push_back(t->id);
    if (SceneNode* b = r ? backpackOf(scene, r) : nullptr)
        for (auto& c : b->children) if (c->isTool()) have.push_back(c->id);
    slots.erase(std::remove_if(slots.begin(), slots.end(), [&](uint64_t id) {
        return std::find(have.begin(), have.end(), id) == have.end();
    }), slots.end());
    for (uint64_t id : have)
        if (std::find(slots.begin(), slots.end(), id) == slots.end()) slots.push_back(id);
}

void Player::syncSlots() { syncSlotList(*m_scene, m_slots, root()); }

std::vector<SceneNode*> Player::tools() {
    syncSlots();
    std::vector<SceneNode*> out;
    for (uint64_t id : m_slots) if (SceneNode* t = m_scene->findById(id)) out.push_back(t);
    return out;
}

bool Player::give(SceneNode* tool) {
    if (!tool || !tool->isTool() || !root()) return false;
    SceneNode* bag = m_scene->findById(backpackId());
    if (!bag || tool->parent == bag) return false;
    auto owned = m_scene->detach(tool);
    if (!owned) return false;
    owned->transform = Transform{};
    bag->addChild(std::move(owned));
    m_scene->markDirty();
    syncSlots();
    return true;
}

void Player::equip(uint64_t toolId) {
    SceneNode* r = root();
    if (!r || m_dead) return;
    SceneNode* held = equippedTool();
    if (held && held->id == toolId) return;
    SceneNode* bag = m_scene->findById(backpackId());
    if (held) {   // put the one in your hand away first
        uint64_t id = held->id;
        auto owned = r->detachChild(held);
        owned->transform = Transform{};
        bag->addChild(std::move(owned));
        if (onToolEquip) onToolEquip(id, false);
    }
    if (toolId) {
        SceneNode* t = m_scene->findById(toolId);
        if (t && t->isTool() && t->parent != bag) give(t);   // (humanoid:EquipTool on one lying about, like Roblox)
        if (t && t->isTool() && t->parent == bag) {
            r->addChild(bag->detachChild(t));
            updateGrip();
            if (onToolEquip) onToolEquip(toolId, true);
        }
    }
    m_scene->markDirty();
}

void Player::toggleSlot(int slot) {
    auto list = tools();
    if (slot < 0 || slot >= (int)list.size()) return;
    SceneNode* held = equippedTool();
    equip(held == list[(size_t)slot] ? 0 : list[(size_t)slot]->id);
}

SceneNode* Player::layDown(Scene& scene, SceneNode* r) {
    SceneNode* held = heldTool(r);
    if (!r || !held) return nullptr;
    auto owned = r->detachChild(held);
    float yaw = glm::radians(r->transform.rotation.y);
    glm::vec3 front = r->transform.position + glm::vec3(std::sin(yaw), 0.0f, std::cos(yaw)) * 2.5f;   // (facing = atan2(x, z))
    owned->transform = Transform{};
    owned->transform.position = glm::vec3(front.x, r->transform.position.y + 0.6f, front.z);
    owned->transform.rotation = glm::vec3(90.0f, r->transform.rotation.y, 0.0f);   // lying on its side
    return scene.insert(std::move(owned));
}

void Player::equipOn(Scene& scene, SceneNode* r, uint64_t toolId, const std::function<void(uint64_t, bool)>& events) {
    SceneNode* bag = backpackOf(scene, r);
    if (!bag) return;
    SceneNode* held = heldTool(r);
    if (held && held->id == toolId) return;
    if (held) {   // put the one in their hand away first
        const uint64_t id = held->id;
        auto owned = r->detachChild(held);
        owned->transform = Transform{};
        bag->addChild(std::move(owned));
        if (events) events(id, false);
    }
    if (SceneNode* t = toolId ? scene.findById(toolId) : nullptr; t && t->isTool() && t->parent == bag) {
        r->addChild(bag->detachChild(t));
        placeInHand(r, t);
        if (events) events(toolId, true);
    }
    scene.markDirty();
}

SceneNode* Player::drop() {
    SceneNode* held = equippedTool();
    if (!root() || !held || !held->canBeDropped) return nullptr;
    uint64_t id = held->id;
    SceneNode* raw = layDown(*m_scene, root());
    if (onToolEquip) onToolEquip(id, false);
    syncSlots();
    return raw;
}

void Player::clearTools() {
    std::vector<SceneNode*> gone = tools();
    for (SceneNode* t : gone) m_scene->removeNode(t);
    m_slots.clear();
}

void Player::updateGrip() {
    SceneNode* r = root();
    SceneNode* tool = equippedTool();
    SceneNode* arm = gripPart(r);
    if (!r || !arm) return;
    SceneNode* weld = arm->findChild("RightGrip");
    if (!tool) {   // nothing in the hand: no RightGrip
        if (weld) m_scene->removeNode(weld);
        m_gripMade = 0;
        return;
    }
    SceneNode* handle = tool->findChild("Handle");
    if (!handle) { tool->transform = Transform{}; return; }
    // Like Roblox: the arm holds the tool through a weld called RightGrip (a script
    // can look for it; deleting it lets go of the tool, like in Roblox).
    if (!weld) {
        if (m_gripMade == tool->id) {   // it was there and a script deleted it: drop the tool
            m_gripMade = 0;
            const bool could = tool->canBeDropped;
            tool->canBeDropped = true;
            drop();
            tool->canBeDropped = could;
            return;
        }
        auto w = std::make_unique<SceneNode>("RightGrip", NodeKind::Constraint);
        w->constraintType = ConstraintType::Weld;
        w->enabled = false;   // (shows how they're joined; the hand itself moves the tool)
        w->visible = false;
        weld = arm->addChild(std::move(w));
        m_gripMade = tool->id;
    }
    weld->ref0 = arm->id;
    weld->ref1 = handle->id;
    placeInHand(r, tool);
}

// What holds a tool: the right arm, or on a B15 body (no "Right Arm") the right hand. Its
// bottom is the hand either way, and it points the way the arm does, so the grip maths is the
// same. (Before, gear wasn't held at all on B15: it stayed at the character's feet.)
SceneNode* Player::gripPart(SceneNode* r) {
    if (!r) return nullptr;
    if (SceneNode* arm = r->findChild("Right Arm")) return arm;
    return r->findChild("RightHand");
}

void Player::placeInHand(SceneNode* r, SceneNode* tool) {
    SceneNode* arm = gripPart(r);
    SceneNode* handle = tool ? tool->findChild("Handle") : nullptr;
    if (!arm || !handle) { if (tool) tool->transform = Transform{}; return; }
    // Roblox's maths: Handle = RightArm * RightGrip.C0 * Tool.Grip:Inverse(), where C0
    // is the hand (the bottom of the arm) turned so +Y points the way the arm's front
    // faces. Our characters face +Z where Roblox's face -Z, hence the arm's -X / +Z / +Y.
    glm::mat4 a = arm->worldMatrix();
    glm::vec3 x = glm::normalize(glm::vec3(a[0])), y = glm::normalize(glm::vec3(a[1])), z = glm::normalize(glm::vec3(a[2]));
    float len = glm::length(glm::vec3(a[1]));
    glm::vec3 hand = glm::vec3(a[3]) - y * (len * 0.5f);
    glm::mat4 c0(1.0f);
    c0[0] = glm::vec4(-x, 0.0f);
    c0[1] = glm::vec4(z, 0.0f);
    c0[2] = glm::vec4(y, 0.0f);
    c0[3] = glm::vec4(hand, 1.0f);
    glm::mat4 gripM(tool->gripRot);
    gripM[3] = glm::vec4(tool->gripPos, 1.0f);
    glm::mat4 grip = c0 * glm::inverse(gripM);
    // Where the Handle sits inside the tool (without its size).
    Transform h = handle->transform;
    h.scale = glm::vec3(1.0f);
    glm::mat4 local = glm::inverse(r->worldMatrix()) * grip * glm::inverse(h.matrix());
    float rz, ry, rx;
    glm::extractEulerAngleZYX(local, rz, ry, rx);
    tool->transform.position = glm::vec3(local[3]);
    tool->transform.rotation = glm::degrees(glm::vec3(rx, ry, rz));
    // Tools keep their own size in a bigger or smaller character's hand.
    const glm::vec3 body = BodyScale::of(r).body();
    tool->transform.scale = glm::vec3(1.0f);
    if (body != glm::vec3(1.0f)) {
        glm::mat3 way = glm::mat3(glm::transpose(glm::mat3(r->worldMatrix()))) * glm::mat3(grip * glm::inverse(h.matrix()));
        for (int i = 0; i < 3; ++i) way[i] = glm::normalize(way[i] / body);
        glm::extractEulerAngleZYX(glm::mat4(way), rz, ry, rx);
        tool->transform.rotation = glm::degrees(glm::vec3(rx, ry, rz));
        for (int i = 0; i < 3; ++i) tool->transform.scale[i] = 1.0f / std::max(1e-3f, glm::length(way[i] * body));
    }
}

bool Player::consumeDied() {
    bool d = m_diedFlag;
    m_diedFlag = false;
    return d;
}

namespace {
bool flagged(const SceneNode* n, const char* what) {
    if (std::find(n->tags.begin(), n->tags.end(), what) != n->tags.end()) return true;
    const Attribute* a = n->findAttribute(what);
    return a && ((a->type == Attribute::Bool && a->b) || (a->type == Attribute::Number && a->n != 0));
}
bool nameHas(const SceneNode* n, const char* word) { return n->name.find(word) != std::string::npos; }
// Each part that could be inside `area`: from the physics world's list of this frame's parts
// when it's current, skipping the anchored ones whose box (worked out at the gather, and they
// haven't moved since) is nowhere near; otherwise every part in the game. With tens of
// thousands of parts, looking at each one's name and tags for every check, every frame, took
// a good share of the step. (The list leaves out hidden folders like ServerStorage, which
// hold templates that aren't in the world: a seat or ladder kept there doesn't count.)
template <typename F> void eachPartNear(Scene& scene, const Physics* physics, const AABB& area, F&& f) {
    const AABB near = area.inflated(0.5f);   // (overlaps() leaves out boxes that only touch)
    if (physics && physics->forEachGathered(scene, [&](const Physics::GatheredPart& g) {
            if (!g.mayMove && !g.box->overlaps(near)) return;
            f(g.node);
        }))
        return;
    scene.forEach([&](SceneNode* n) { f(n); });
}
bool insideBox(const AABB& b, const glm::vec3& p, float pad = 0.0f) {
    return p.x >= b.min.x - pad && p.x <= b.max.x + pad && p.y >= b.min.y - pad && p.y <= b.max.y + pad &&
           p.z >= b.min.z - pad && p.z <= b.max.z + pad;
}
} // namespace

bool Player::isClimbable(const SceneNode* n) {
    return n->isPart() && n->canCollide && (nameHas(n, "Truss") || nameHas(n, "Ladder") || flagged(n, "Climbable"));
}
bool Player::isSeat(const SceneNode* n) {
    return n->isPart() && (n->name == "Seat" || flagged(n, "Seat") || Vehicles::isVehicleSeat(n));
}
bool Player::seatDisabled(const SceneNode* n) {
    const Attribute* a = n->findAttribute("Disabled");
    return a && a->type == Attribute::Bool && a->b;
}

// The top middle of a seat, and which way its front faces (flat).
static void seatFrame(const SceneNode* seat, glm::vec3& top, float& yawDeg) {
    const glm::mat4 m = seat->worldMatrix();
    top = glm::vec3(m * glm::vec4(0.0f, 0.5f, 0.0f, 1.0f));
    glm::vec3 front = -glm::vec3(m[2]);   // like Roblox: a seat faces its Front (-Z)
    front.y = 0.0f;
    yawDeg = glm::length(front) > 1e-4f ? glm::degrees(std::atan2(front.x, front.z)) : 0.0f;
}

void Player::sit(SceneNode* seat) {
    if (!seat || m_dead || !isSeat(seat) || seatDisabled(seat)) return;
    m_seatId = seat->id;
    m_velocity = glm::vec3(0.0f);
    m_seatVel = glm::vec3(0.0f);
    m_seatTracked = false;
    m_climbing = m_swimming = false;
    footsteps(false, glm::vec3(0.0f));
}

void Player::sitDown() {
    if (m_dead || sitting() || m_climbing || m_swimming || tripped()) return;
    SceneNode* r = root();
    if (!r) return;
    if (!m_grounded) { m_sitPending = true; return; }
    m_sitPending = false;
    m_sitHere = true;
    m_sitSpot = r->transform.position - glm::vec3(0.0f, m_stepShown, 0.0f);
    m_velocity = glm::vec3(0.0f);
    stopEmote(0.2f);
    footsteps(false, glm::vec3(0.0f));
}

void Player::standUp(bool jumpOff, bool thrown) {
    m_sitPending = false;
    if (m_sitHere) {   // up off the floor
        m_sitHere = false;
        if (SceneNode* r = root()) r->transform.position = m_sitSpot;
        m_grounded = !jumpOff;
        if (jumpOff) { m_velocity.y = m_humanoid.launchSpeed(m_scene->world().gravity); m_groundId = 0; }
        return;
    }
    if (!m_seatId) return;
    SceneNode* r = root();
    SceneNode* seat = m_scene->findById(m_seatId);
    m_seatId = 0;
    m_seatCooldown = 1.0f;   // (or you'd sit straight back down)
    // Thrown out of a seat that tipped over: the body tumbles out from where it sits (not
    // first popped up on top of a seat that is now on its side).
    if (r && seat && !thrown) {
        glm::vec3 top; float yaw;
        seatFrame(seat, top, yaw);
        r->transform.position = top + glm::vec3(0.0f, 0.05f, 0.0f);   // up on top of the seat
    }
    // We were going as fast as the car: we keep going (a driver thrown from a crash flies on
    // with it, instead of stopping dead in the air while the car carries on without them).
    m_velocity = m_seatTracked ? m_seatVel : glm::vec3(0.0f);
    m_seatVel = glm::vec3(0.0f);
    m_seatTracked = false;
    m_grounded = false;
    m_groundId = 0;
    if (jumpOff) m_velocity.y = std::max(m_velocity.y, 0.0f) + m_humanoid.launchSpeed(m_scene->world().gravity);
}

// Sitting isn't glued on: a big enough shove (something crashing into you, a car hitting
// the bench) knocks you off, and a seat tipping right over throws you out.
bool Player::knockedOffSeat(Physics& physics) {
    SceneNode* r = root();
    if (!r) return false;
    if (SceneNode* seat = m_seatId ? m_scene->findById(m_seatId) : nullptr)
        if (glm::normalize(glm::vec3(seat->worldMatrix()[1])).y < 0.3f) {   // tipped over (more than ~70 degrees)
            standUp(false, true);
            trip(1.2f, glm::vec3(150.0f, 0.0f, 0.0f));
            // Thrown out of the car: the body starts inside it, so for a moment it passes
            // through the car's parts instead of being batted about by the roll cage.
            if (m_ragdoll.active()) {
                const SceneNode* car = seat;
                while (car->parent && car->parent->parent) car = car->parent;   // (the whole car model)
                m_ragdoll.clearOf(*m_scene, car, 0.6f);
            }
            return true;
        }
    const glm::vec3 at = m_seatId || m_sitHere ? r->transform.position + glm::vec3(0.0f, 0.75f * tall(), 0.0f) : r->transform.position;
    for (const Physics::Shove& s : physics.shoves(at, r->transform.rotation.y, kBodyMass, physics.groupOf(r), Physics::bodyOf(r))) {
        glm::vec3 dir(s.dir.x, 0.0f, s.dir.z);
        const float l = glm::length(dir);
        if (l < 1e-3f || s.speed < 6.0f) continue;
        dir /= l;
        standUp(false);
        m_velocity += dir * s.speed + glm::vec3(0.0f, s.speed * 0.35f * m_scene->world().launchScale(), 0.0f);
        m_grounded = false;
        m_groundId = 0;
        const float fwd = glm::dot(dir, glm::vec3(std::sin(glm::radians(r->transform.rotation.y)), 0.0f,
                                                  std::cos(glm::radians(r->transform.rotation.y))));
        trip(1.0f + s.speed * 0.04f, glm::vec3((fwd >= 0.0f ? 1.0f : -1.0f) * std::max(120.0f, s.speed * 22.0f), 0, 0));
        return true;
    }
    return false;
}

void Player::sitStep(float dt, bool jump, Physics& physics) {
    SceneNode* r = root();
    SceneNode* seat = m_scene->findById(m_seatId);
    if (!r || !seat || jump || seatDisabled(seat)) { standUp(jump); return; }
    if (knockedOffSeat(physics)) return;
    glm::vec3 top; float yaw;
    seatFrame(seat, top, yaw);
    // How fast the seat is going (smoothed a little: one bumpy frame isn't the car's speed).
    if (dt > 0.0f) {
        if (m_seatTracked) {
            glm::vec3 v = (top - m_seatLast) / dt;
            if (glm::length(v) > 400.0f) v = m_seatVel;   // (moved by a script: not a speed)
            m_seatVel = glm::mix(m_seatVel, v, std::min(1.0f, dt * 30.0f));
        }
        m_seatLast = top;
        m_seatTracked = true;
    }
    // The hips on the seat (the root is at the feet; standing, the hips are 1 up),
    // a little sunk in, facing the seat's front. The seat carries us if it moves.
    r->transform.position = top - glm::vec3(0.0f, 0.75f * tall(), 0.0f);
    r->transform.rotation.y = yaw;
    m_velocity = glm::vec3(0.0f);
    m_grounded = true;
    m_groundSpeed = 0.0f;
    animate(dt, 0.0f, true);
    footsteps(false, glm::vec3(0.0f));
    updateGrip();
}

void Player::sitHereStep(float dt, bool jump, Physics& physics) {
    SceneNode* r = root();
    if (!r || jump) { standUp(jump); return; }
    if (knockedOffSeat(physics)) return;
    // Sitting on something that moves (a boat, a train): ride along with it.
    if (m_groundId)
        if (SceneNode* g = m_scene->findById(m_groundId)) {
            float turn = 0.0f;
            m_sitSpot = CharacterFooting::carry(m_groundPrevM, g->worldMatrix(), m_sitSpot, &turn);
            r->transform.rotation.y += turn;
            m_groundPrevM = g->worldMatrix();
        }
    // The hips on the floor, legs out in front (the feet would be under the floor).
    r->transform.position = m_sitSpot - glm::vec3(0.0f, 0.75f * tall(), 0.0f);
    m_velocity = glm::vec3(0.0f);
    m_grounded = true;
    m_groundSpeed = 0.0f;
    animate(dt, 0.0f, true);
    footsteps(false, glm::vec3(0.0f));
    updateGrip();
}

void Player::characterMovers(float dt) {
    using namespace Movers;
    m_gyro = false;
    m_moverDriven = false;
    SceneNode* r = root();
    if (!r || dt <= 0.0f) return;
    std::vector<SceneNode*> movers;
    float mass = 0.0f;
    std::vector<SceneNode*> stack{r};
    while (!stack.empty()) {
        SceneNode* n = stack.back();
        stack.pop_back();
        if (n->isMover() && n->enabled) movers.push_back(n);
        if (n->isPart()) mass += Physics::densityOf(n) * n->transform.scale.x * n->transform.scale.y * n->transform.scale.z;
        for (auto& c : n->children) stack.push_back(c.get());
    }
    if (movers.empty()) return;
    const float M = std::max(mass, 0.5f), I = M;   // (a character spins about as easily as it moves)
    const glm::vec3 feet = r->transform.position;
    for (SceneNode* mn : movers) {
        const MoverProps& m = mn->mover;
        SceneNode* part = mn->parent;
        SceneNode* att0 = nullptr, *att1 = nullptr;
        if (!isBodyMover(m.type)) {
            att0 = mn->ref0 ? m_scene->findById(mn->ref0) : nullptr;
            att1 = mn->ref1 ? m_scene->findById(mn->ref1) : nullptr;
            if (att0 && !att0->isAttachment()) att0 = nullptr;
            if (att1 && !att1->isAttachment()) att1 = nullptr;
            if (att0) part = att0->parent;
        }
        if (!part) continue;
        const glm::vec3 at = att0 ? glm::vec3(att0->worldMatrix()[3]) : glm::vec3(part->worldMatrix()[3]);
        const glm::quat rot = att0 ? worldRot(att0) : worldRot(part);
        const glm::vec3 lift = at - feet;   // (we steer the feet; the mover sits higher up the body)
        // A script mover flies the character itself (a jetpack, a board): walking
        // must not steer or brake that, so the footing below leaves it alone.
        if (m.type == MoverType::BodyForce || m.type == MoverType::BodyThrust || m.type == MoverType::VectorForce ||
            m.type == MoverType::BodyVelocity || m.type == MoverType::LinearVelocity ||
            m.type == MoverType::BodyPosition || m.type == MoverType::AlignPosition)
            m_moverDriven = true;
        switch (m.type) {
            case MoverType::BodyForce:   m_velocity += m.value * dt / M; break;
            case MoverType::BodyThrust:  m_velocity += (worldRot(part) * m.value) * dt / M; break;
            case MoverType::VectorForce: m_velocity += (m.relativeToAttachment ? rot * m.value : m.value) * dt / M; break;
            case MoverType::BodyVelocity:
                m_velocity += clampAxes(m.value - m_velocity, m.maxAxes * dt / M);
                break;
            case MoverType::LinearVelocity: {
                const glm::vec3 want = m.relativeToAttachment ? rot * m.value : m.value;
                m_velocity += clampLength(want - m_velocity, m.maxForce * dt / M);
                break;
            }
            case MoverType::BodyPosition: {
                const glm::vec3 x = m.value - at;
                glm::vec3 dv;
                for (int i = 0; i < 3; ++i) dv[i] = springDv(x[i], m_velocity[i], m.p, m.d, M, dt);
                m_velocity += clampAxes(dv, m.maxAxes * dt / M);
                break;
            }
            case MoverType::AlignPosition: {
                const glm::vec3 target = att1 ? glm::vec3(att1->worldMatrix()[3]) : m.value;
                glm::vec3 want = (target - at) * (m.rigid ? 0.5f / dt : m.responsiveness);
                if (m.maxVelocity > 0.0f && !m.rigid) want = clampLength(want, m.maxVelocity);
                m_velocity += clampLength(want - m_velocity, (m.rigid ? 1e30f : m.maxForce) * dt / M);
                break;
            }
            case MoverType::BodyGyro:
            case MoverType::AlignOrientation: {
                // A character stays upright-ish: it turns to face the way the target faces
                // and leans forward or back with it.
                const glm::quat target = m.type == MoverType::AlignOrientation && att1 ? worldRot(att1) : eulerQuat(m.rotation);
                const glm::vec3 f = target * glm::vec3(0.0f, 0.0f, -1.0f);   // (its LookVector)
                const bool yaw = m.type == MoverType::AlignOrientation || m.maxAxes.y > 0.0f;
                const bool tilt = m.type == MoverType::AlignOrientation || m.maxAxes.x > 0.0f || m.maxAxes.z > 0.0f;
                const float rate = std::min(1.0f, dt * (m.type == MoverType::BodyGyro ? std::sqrt(std::max(m.p, 0.0f) / M) : m.responsiveness));
                if (yaw && f.x * f.x + f.z * f.z > 1e-6f) {
                    const float want = glm::degrees(std::atan2(f.x, f.z)), cur = r->transform.rotation.y;
                    r->transform.rotation.y = cur + (std::fmod(want - cur + 540.0f, 360.0f) - 180.0f) * rate;
                }
                if (tilt) { m_gyro = true; m_gyroTilt = glm::degrees(std::asin(std::clamp(-f.y, -1.0f, 1.0f))); }
                break;
            }
            case MoverType::BodyAngularVelocity:
                if (m.maxAxes.y > 0.0f) r->transform.rotation.y += glm::degrees(m.value.y) * dt;
                break;
            case MoverType::AngularVelocity:
                r->transform.rotation.y += glm::degrees((m.relativeToAttachment ? rot * m.value : m.value).y) * dt;
                break;
            case MoverType::Torque: break;   // (a character doesn't tumble from a push)
        }
        (void)lift;
    }
    if (m_velocity.y > 0.0f) m_grounded = false;   // lifted off the ground
}

bool Player::isWater(const SceneNode* n) {
    return n->isPart() && !n->canCollide && (n->name == "Water" || nameHas(n, "Water") || flagged(n, "Water"));
}

bool Player::slickAt(Scene& scene, const glm::vec3& feet) {
    WaterSystem& water = scene.water();
    if (waterAt(scene, feet + glm::vec3(0.0f, 1.2f, 0.0f))) return true;
    if (water.liquid().count() && water.liquid().sample(feet + glm::vec3(0.0f, 0.5f, 0.0f), 2.5f) > 0) return true;
    // Standing on a slide: a "Slippery" part, or a piece the liquid ran over lately (not a
    // whole baseplate: see CharacterFooting::wetUnderfoot).
    bool slick = false;
    scene.forEach([&](SceneNode* n) {
        if (slick || !n->isPart() || !n->canCollide || scene.isCharacterPart(n)) return;
        const bool slippery = std::find(n->tags.begin(), n->tags.end(), "Slippery") != n->tags.end() || water.liquid().isWet(n->id);
        if (!slippery) return;
        const AABB b = Physics::worldBounds(n);
        if (std::max(b.max.x - b.min.x, b.max.z - b.min.z) > CharacterFooting::kWetWholePart * 2.0f) return;
        slick = feet.x >= b.min.x - 1.0f && feet.x <= b.max.x + 1.0f && feet.z >= b.min.z - 1.0f && feet.z <= b.max.z + 1.0f &&
                feet.y >= b.min.y - 1.0f && feet.y <= b.max.y + 2.0f;
    });
    return slick;
}

bool Player::waterAt(Scene& scene, const glm::vec3& p, float* top, glm::vec3* flow, glm::vec3* color, const Physics* physics) {
    WaterSystem& waves = scene.water();
    bool found = false;
    float best = -1e9f;
    // (Waves can lift the surface over the part's top, so anything under the point counts.)
    const AABB area{{p.x, -1e30f, p.z}, {p.x, p.y, p.z}};
    eachPartNear(scene, physics, area, [&](SceneNode* n) {
        if (!isWater(n) || scene.isCharacterPart(n)) return;
        // Water slides and sloping rivers: the real tipped-over box, with its sloping top.
        if (WaterSystem::tilted(n)) {
            if (!WaterSystem::insideTilted(n, p)) return;
            const float t = WaterSystem::tiltedSurface(n, p.x, p.z);
            if (t < best) return;
            found = true; best = t;
            if (flow) { const Attribute* a = n->findAttribute("Flow"); *flow = a && a->type == Attribute::Vector3 ? a->v : glm::vec3(0.0f); }
            if (color) *color = n->color;
            return;
        }
        const AABB b = Physics::worldBounds(n);
        // While playing, the surface moves with the waves.
        const float t = waves.active() ? waves.surfaceOf(n, p.x, p.z) : b.max.y;
        AABB wetBox = b;
        wetBox.max.y = t;
        if (!insideBox(wetBox, p) || t < best) return;
        found = true; best = t;
        if (flow) { const WaterSystem::Body* wb = waves.find(n->id); *flow = wb ? waves.flowAt(*wb, p.x, p.z) : glm::vec3(0.0f); }
        if (color) *color = n->color;
    });
    // Flowing water from a WaterSource (floods, rivers).
    if (!found && waves.active()) {
        float t;
        glm::vec3 f;
        if (waves.at(p, &t, &f)) { found = true; best = t; if (flow) *flow = f; if (color) *color = glm::vec3(0.2f, 0.45f, 0.7f); }
    }
    if (found && top) *top = best;
    return found;
}

void Player::update(float dt, const glm::vec3& moveIn, bool jumpIn, Physics& physics) {
    SceneNode* r = root();
    if (!r) return;
    // A script switched the body's Motor6Ds off (Roblox's ragdoll): floppy until they're back.
    m_joints.update(r);
    // Knocked over (tripped, flung) or PlatformStand: the controls do nothing.
    const bool knocked = tripped();
    m_moveInput = m_nativeControlsEnabled ? glm::vec3(moveIn.x, 0.0f, moveIn.z) : glm::vec3(0.0f);
    m_jumpInput = m_nativeControlsEnabled && jumpIn;
    // (No keys pushed: a script's humanoid:Move(direction) walks us instead.)
    glm::vec3 moveDir = (knocked || !m_nativeControlsEnabled)
        ? (knocked ? glm::vec3(0.0f) : m_scriptMove)
        : glm::length(moveIn) > 1e-4f ? moveIn : m_scriptMove;
    const bool jump = knocked || !m_humanoid.stateOn("Jumping") ? false : ((m_nativeControlsEnabled && jumpIn) || m_scriptJump);   // (SetStateEnabled(Jumping, false))
    m_scriptJump = false;
    if (knocked && sitting()) standUp(false);

    if (m_dead) { updateDeath(dt, physics); return; }
    m_aliveTime += dt;

    if (m_spawnFF && (m_spawnFFTime -= dt) <= 0.0f) {
        if (SceneNode* ff = m_scene->findById(m_spawnFF)) m_scene->removeNode(ff);
        m_spawnFF = 0;
    }

    // Bleeding out (an open artery, Artery.h): the health trickles away (no "hit" for
    // each drop of it: on a joined player's computer it arrives from the host bit by bit).
    if (bleedingOut() && m_humanoid.health < m_lastHealth && m_lastHealth - m_humanoid.health < m_humanoid.maxHealth * 0.06f)
        m_lastHealth = m_humanoid.health;
    // No head, or a cut neck: like Roblox's RequiresNeck, that's the end of you.
    if (m_humanoid.requiresNeck && m_humanoid.health > 0.0f && m_humanoid.stateOn("Dead") && lostHead()) m_humanoid.health = 0.0f;
    // Took damage since last frame (scripts, traps, explosions)?
    if (m_humanoid.health < m_lastHealth - 1e-4f) {
        bleed(m_lastHealth - m_humanoid.health);
        if (m_humanoid.health > 0.0f) {
            glm::vec3 at = r->transform.position + glm::vec3(0, 1.5f, 0);
            Audio::play("hit", 0.6f, 1.0f, false, &at);
        }
    } else if (!m_pendingImpacts.empty()) {
        m_pendingImpacts.clear();
    }
    m_lastHealth = m_humanoid.health;
    if (m_humanoid.health <= 0.0f) { startDeath(); return; }

    // Bleeding out: the body staggers about (lurching one way, the legs hurrying after it),
    // hunched over the wound, slower and slower, until the legs go and it drops.
    if (bleedingOut()) {
        const float sev = Artery::severity(m_humanoid.artery, m_humanoid.health, m_humanoid.maxHealth);
        if (m_stagger.seed == 0.0f) m_stagger.seed = 0.01f + rand01() * 0.98f;
        const float yaw = glm::radians(r->transform.rotation.y);
        m_stagger.step(dt, sev, glm::vec3(std::sin(yaw), 0.0f, std::cos(yaw)));
        m_staggerBlend = approach(m_staggerBlend, 1.0f, 3.0f, dt);
        if (!knocked && !m_seatId) moveDir = moveDir * (1.0f - 0.55f * sev) + m_stagger.drift * m_staggerBlend;
        const WorldSettings& w = m_scene->world();
        if (sev >= Artery::kCollapse && !m_ragdoll.active() && w.deathStyle == DeathStyle::Ragdoll && !m_gyro &&
            !m_swimming && !m_climbing && part("Torso") && part("Head")) {
            if (sitting()) standUp(false);
            m_tripTime = 1.0f;
            startKnockdown();
        }
        if (m_ragdoll.active())
            if (SceneNode* wp = part(m_humanoid.artery.part.c_str())) m_ragdoll.setBleeding(Artery::worldPoint(m_humanoid.artery, *wp));
    } else if (m_staggerBlend > 0.0f) {
        m_staggerBlend = approach(m_staggerBlend, 0.0f, 3.0f, dt);   // (the bleeding was stopped)
        if (m_staggerBlend <= 0.0f) m_stagger.reset();
    }

    // Knocked over as a ragdoll: the body's muscles try to catch the fall; once it
    // has come to rest (and the trip time is up) we get back up.
    // Held down by a script (PlatformStand, the Ragdoll state) the same way, floppy, until it lets go.
    if (heldDown() && !m_ragdoll.active() && canHoldDown()) {
        if (sitting()) standUp(false);
        startKnockdown();
    }
    if (m_ragdoll.active()) {
        const bool held = heldDown() && canHoldDown();
        if (m_ragdoll.held() && !held) { getUp(); return; }   // let go: straight back up, like Roblox
        m_ragdoll.setHeld(held);
        m_ragdoll.update(dt, *m_scene, physics);
        m_knockTime += dt;
        if (m_ragdoll.lying() && !bleedingOut()) m_tripTime = std::max(0.0f, m_tripTime - dt);   // (the clock runs once we're down)
        if (m_ragdoll.center().y < m_scene->world().fallenPartsHeight) m_humanoid.health = 0.0f;
        else if (!held && !bleedingOut() && ((m_tripTime <= 0.0f && m_ragdoll.settled()) || m_knockTime > 8.0f)) getUp();
        return;
    }

    if (!m_humanoid.evaluateStateMachine) { ownControllerStep(dt, physics); return; }

    // Sitting: stay on the seat until you jump.
    m_seatCooldown = std::max(0.0f, m_seatCooldown - dt);
    if (m_seatId) { sitStep(dt, jump, physics); if (m_seatId) return; }
    if (m_sitHere) { sitHereStep(dt, jump, physics); if (m_sitHere) return; }

    glm::vec3 pos = r->transform.position;
    // Where the physics really has us: take away the step smoothing we showed last
    // frame (unless something else moved us since: a teleport, a seat, respawning).
    if (m_stepShown != 0.0f || m_poseShift != glm::vec3(0.0f)) {
        if (glm::length(pos - m_shownAt) < 1e-4f) pos -= glm::vec3(0.0f, m_stepShown, 0.0f) + m_poseShift;
        else m_stepOffset = 0.0f;
        m_stepShown = 0.0f;
        m_poseShift = glm::vec3(0.0f);
    }

    // Ride moving platforms: whatever we stood on last frame carries us, sliding
    // and spinning (a turntable turns you with it), and we keep its speed.
    m_platformVel = glm::vec3(0.0f);
    if (m_groundId) {
        if (SceneNode* g = m_scene->findById(m_groundId)) {
            float turn = 0.0f;
            const glm::vec3 carried = CharacterFooting::carry(m_groundPrevM, g->worldMatrix(), pos, &turn);
            if (dt > 0.0f) m_platformVel = (carried - pos) / dt;
            pos = carried;
            r->transform.rotation.y += turn;
        }
    }

    // Horizontal movement.
    glm::vec3 horiz = {moveDir.x, 0.0f, moveDir.z};
    float len = glm::length(horiz);
    bool moving = len > 1e-4f;
    if (moving) {
        horiz /= len;
        float amount = std::min(1.0f, len);   // a half-pushed thumbstick walks slower
        if (m_humanoid.autoRotate && !m_faceLock) {
            // Turn smoothly towards the direction of travel (shortest way round).
            float target = glm::degrees(std::atan2(horiz.x, horiz.z));
            float cur    = r->transform.rotation.y;
            float diff   = std::fmod(target - cur + 540.0f, 360.0f) - 180.0f;
            r->transform.rotation.y = cur + diff * std::min(1.0f, dt * 14.0f);
        }
        horiz *= amount;
    }

    // First person: the body faces wherever the camera looks.
    if (m_faceLock) { r->transform.rotation.y = m_faceYaw; m_faceLock = false; }

    // Trusses / ladders in front of us, and water around us.
    const float yaw = glm::radians(r->transform.rotation.y);
    const glm::vec3 facing(std::sin(yaw), 0.0f, std::cos(yaw));
    const float tallness = tall();   // (a small or a giant body: its chest, its reach)
    const glm::vec3 ahead = moving ? glm::normalize(glm::vec3(horiz.x, 0.0f, horiz.z)) : facing;
    bool truss = false, water = false;
    float waterTop = -1e9f;
    glm::vec3 current(0.0f);   // water flowing along (a "Flow" attribute)
    WaterSystem& waves = m_scene->water();
    m_climbCooldown = std::max(0.0f, m_climbCooldown - dt);
    const CollisionGroups& groups = m_scene->world().collisionGroups;
    const std::string& myGroup = Physics::characterGroup(r);
    AABB reach{pos + ahead * 0.75f, pos + ahead * 0.75f};   // (the three points checked below)
    reach.max.y += 2.2f * tallness;
    if (m_climbCooldown <= 0.0f)
    eachPartNear(*m_scene, &physics, reach, [&](SceneNode* n) {
        if (truss || !n->isPart() || m_climbCooldown > 0.0f || !isClimbable(n)) return;
        if (m_scene->isCharacterPart(n)) return;   // (after the quick checks: it walks up the tree)
        if (!groups.collides(myGroup, n->collisionGroup)) return;   // (a ladder our collision group passes through)
        AABB b = Physics::worldBounds(n);
        for (float h : {0.4f, 1.3f, 2.2f})
            if (insideBox(b, pos + glm::vec3(0.0f, h * tallness, 0.0f) + ahead * 0.75f, 0.05f)) { truss = true; break; }
    });
    // Water parts, waves and floods: is our chest in it? (Already swimming: the belly, so
    // coming up fast to the surface doesn't pop us out of the water for a moment.)
    water = waterAt(*m_scene, pos + glm::vec3(0.0f, (m_swimming ? 0.8f : 1.2f) * tallness, 0.0f), &waterTop, &current, nullptr, &physics);
    // Real liquid (FluidSource): a stream carries you along; deep enough, you swim in it.
    bool stream = false;
    glm::vec3 streamVel(0.0f);
    int dropsHere = 0;   // (how much liquid is right around our feet)
    if (waves.liquid().count()) {
        float top;
        const int n = waves.liquid().sample(pos + glm::vec3(0.0f, 0.5f, 0.0f), 1.4f, &streamVel, &top);
        dropsHere = n;
        if (n >= 5) {
            stream = true;
            m_wet = 2.0f;
            // (Deep enough to swim: over the chest. Already swimming: deep enough to float in.)
            if (n >= 25 && top > pos.y + (m_swimming ? kFloatHeight - 0.3f : 1.2f) * tallness && !water) {
                water = true; waterTop = top; current = streamVel;
            }
        }
    }
    // Climb when walking into a truss (or when already on one and still touching it).
    const bool wasClimbing = m_climbing;
    m_climbing = truss && (moving || (m_climbing && !m_grounded));
    m_swimming = water && !m_climbing;
    if (!m_swimming) m_underwater = false;
    // Out of the water you drip for a while, leaving wet patches where you walk.
    if (m_swimming) m_drip = 1.0f;
    else if (m_drip > 0.0f) {
        m_drip = std::max(0.0f, m_drip - dt / 20.0f);
        if ((m_dripTimer -= dt) <= 0.0f) { m_dripTimer = 0.3f; waves.addWetSpot(pos, 0.7f + m_drip * 0.5f); }
    }
    float speed = m_humanoid.walkSpeed * (m_swimming ? 0.75f : 1.0f);
    // Hurt legs and tired legs are slower (Realism.h).
    if (m_scene->world().injuries) speed *= m_injuries.speedScale();
    if (m_scene->world().stamina) speed *= m_stamina.speedScale();
    // Bleeding out: weaker and slower.
    if (bleedingOut()) speed *= Artery::speedScale(Artery::severity(m_humanoid.artery, m_humanoid.health, m_humanoid.maxHealth));

    // Gravity + jumping.
    if (m_climbing) {
        if (jump && wasClimbing && !m_grounded) {   // leap off backwards
            m_climbing = false;
            m_climbCooldown = 0.35f;
            m_velocity = -ahead * 10.0f + glm::vec3(0.0f, m_humanoid.launchSpeed(m_scene->world().gravity) * 0.7f, 0.0f);
        } else {
            m_velocity.y = moving ? m_humanoid.walkSpeed * 0.9f : 0.0f;   // stop pushing = hang on
            m_climbPhase += dt * (moving ? 9.0f : 0.0f);
            horiz *= 0.3f;   // (the truss is in the way anyway)
        }
    } else if (m_swimming) {
        // Which way we want to go up or down: Space swims up, C / Ctrl dives, and
        // swimming forward goes where the camera looks (look down to dive, up to rise).
        float want = 0.0f;
        if (jump) want = 1.0f;
        else if (m_swimDown) want = -1.0f;
        else if (moving && std::abs(m_swimLook) > 0.2f) {
            want = std::clamp(m_swimLook * 1.8f, -1.0f, 1.0f);
            horiz *= std::max(0.35f, std::sqrt(1.0f - want * want));   // diving steeply: more down, less along
        }
        // How far under the surface the shoulders are (negative = above it).
        const float depth = waterTop - (pos.y + kFloatHeight * tallness);
        if (want != 0.0f) {
            // Swimming up or down on purpose.
            const float target = want * m_humanoid.walkSpeed * 0.7f;
            m_velocity.y += (target - m_velocity.y) * std::min(1.0f, 4.0f * dt);
            // At the surface, Space hops out (onto the side of a pool).
            if (jump && depth < 0.4f) m_velocity.y = std::max(m_velocity.y, m_humanoid.launchSpeed(m_scene->world().gravity) * 0.8f);
        } else {
            // Floating: people are a bit lighter than water, so we bob up to the surface
            // and float there with the head out, rising and falling with the waves.
            const float bob = 0.06f * std::sin(m_bobPhase);
            const float up = std::clamp((depth + bob) * 7.0f, -m_scene->world().gravity, 10.0f);
            m_velocity.y += (up - 2.8f * m_velocity.y) * dt;
            m_velocity.y = std::clamp(m_velocity.y, -12.0f, 3.5f + std::max(0.0f, depth) * 0.5f);
        }
        m_bobPhase += dt * 2.2f;
        m_underwater = depth > 0.5f;
        m_climbPhase += dt * (moving || want != 0.0f ? 6.0f : 2.5f);
    } else {
        // (Just walked off an edge? You can still jump for a moment, so a jump
        // pressed a hair late at the end of a platform isn't swallowed.)
        if ((m_grounded || (m_coyote > 0.0f && m_velocity.y <= 0.0f)) && jump) {
            m_coyote = 0.0f;
            // Jumping off something moving keeps its speed (off a train, you fly forward).
            m_velocity.x += m_platformVel.x;
            m_velocity.z += m_platformVel.z;
            m_velocity.y = m_humanoid.launchSpeed(m_scene->world().gravity) * (m_scene->world().stamina ? m_stamina.jumpScale() : 1.0f) +
                           std::max(0.0f, m_platformVel.y);
            m_grounded = false;
            m_jumpedNow = true;
            glm::vec3 at = pos + glm::vec3(0, 1, 0);
            Audio::play("jump", 0.35f, 1.0f, false, &at);
        }
        m_velocity.y -= m_scene->world().gravity * dt;
    }
    // A tornado or a downburst (Storms.h): strong wind shoves you along the ground,
    // and the worst of it picks you up.
    glm::vec3 stormPush(0.0f);
    if (Storms::active(*m_scene) && !m_swimming) {
        stormPush = Storms::characterPush(*m_scene, pos + glm::vec3(0.0f, 2.0f, 0.0f), m_velocity);
        if (m_grounded && !m_climbing && stormPush.y > m_scene->world().gravity * 1.1f) {
            m_grounded = false;
            m_coyote = 0.0f;
            m_velocity.y = std::max(m_velocity.y, 3.0f);
        }
        if (!m_grounded && !m_climbing) m_velocity += stormPush * dt;
        // A big earthquake takes your feet from under you now and then.
        const float quake = m_scene->storms().quake;
        if (quake > 0.55f && m_grounded && !tripped() && glm::length(stormPush) > 60.0f * quake &&
            std::fmod(m_scene->storms().quakeClock * 7.3f + std::abs(pos.x) * 0.37f, 1.0f) < dt * (quake - 0.45f) * 3.0f)
            trip(1.2f + quake, glm::vec3(stormPush.z, 0.0f, -stormPush.x) * 0.05f);
    }
    characterMovers(dt);

    // Wet = slippery: in a stream, or just out of one (the slide is still wet where it went).
    m_wet = std::max(0.0f, m_wet - dt);
    bool wet = stream || m_wet > 0.0f;
    if (!wet && m_grounded && m_groundId) {
        // Standing on something the liquid ran over lately, or something slippery (tag
        // "Slippery": a water slide, ice).
        // (A big flat floor the liquid splashed onto somewhere, like the baseplate, is only
        // slippery where the water actually is: see CharacterFooting::wetUnderfoot.)
        if (SceneNode* g = m_scene->findById(m_groundId)) {
            if (std::find(g->tags.begin(), g->tags.end(), "Slippery") != g->tags.end()) wet = true;
            else if (waves.liquid().isWet(m_groundId)) {
                const AABB gb = Physics::worldBounds(g);
                glm::vec3 up = glm::normalize(glm::vec3(g->worldMatrix()[1]));
                wet = CharacterFooting::wetUnderfoot(gb.max - gb.min, std::abs(up.y), dropsHere);
            }
        }
    }
    // (Before working out this frame's move, so the push counts straight away.)
    const bool sliding = wet && !m_swimming && !m_climbing;
    if (sliding) {
        // A wet slope is almost frictionless, so gravity slides you down it (a water
        // slide) ...
        if (m_grounded && m_groundId)
            if (SceneNode* ground = m_scene->findById(m_groundId)) {
                glm::vec3 n = glm::normalize(glm::vec3(ground->worldMatrix()[1]));
                if (n.y < 0.0f) n = -n;
                if (n.y > 0.5f && n.y < 0.9995f) {
                    const glm::vec3 g(0.0f, -m_scene->world().gravity, 0.0f);
                    const glm::vec3 downhill = g - glm::dot(g, n) * n;
                    m_velocity.x += downhill.x * dt;
                    m_velocity.z += downhill.z * dt;
                }
            }
        // ... and water going faster than you carries you along (a river, a slide's
        // gush). Slower water doesn't hold you back: it just makes things slippery.
        if (glm::length(glm::vec2(streamVel.x, streamVel.z)) > glm::length(glm::vec2(m_velocity.x, m_velocity.z))) {
            const float k = std::min(1.0f, 0.8f * dt);
            m_velocity.x += (streamVel.x - m_velocity.x) * k;
            m_velocity.z += (streamVel.z - m_velocity.z) * k;
        }
        const float sp = glm::length(glm::vec2(m_velocity.x, m_velocity.z));
        if (sp > 40.0f) { m_velocity.x *= 40.0f / sp; m_velocity.z *= 40.0f / sp; }
    }
    // Walking, like a Roblox character: snappy on the ground, nearly full steering
    // in the air, and speed over WalkSpeed (a fling, a train you jumped off) is
    // momentum that carries on (see CharacterFooting.h). Swimming, ladders,
    // slippery surfaces and script movers (a jetpack's BodyVelocity) keep their own controls.
    glm::vec3 delta;
    const bool footing = !m_climbing && !m_swimming && !sliding && !m_moverDriven;
    if (footing) {
        const glm::vec2 v = CharacterFooting::step({m_velocity.x, m_velocity.z}, {horiz.x, horiz.z},
                                                   speed, m_grounded, dt);   // (WalkSpeed, less for a limp)
        m_velocity.x = v.x;
        m_velocity.z = v.y;
        delta = {m_velocity.x * dt, 0.0f, m_velocity.z * dt};
    } else {
        // Walking plus any leftover push (from jump pads, etc.), which fades out.
        const float drag = std::max(0.0f, 1.0f - (m_grounded ? (wet ? 0.3f : 8.0f) : 0.8f) * dt);
        m_velocity.x *= drag;
        m_velocity.z *= drag;
        delta = horiz * speed * dt;
        delta.x += m_velocity.x * dt;
        delta.z += m_velocity.z * dt;
    }
    delta += current * (m_swimming ? dt : 0.0f);
    // (On your feet you lean into the wind: it only slides you along slowly.)
    if (m_grounded && !m_climbing) { delta.x += stormPush.x * 0.12f * dt; delta.z += stormPush.z * 0.12f * dt; }
    delta.y = m_velocity.y * dt;

    const Physics::Footing foot{m_humanoid.stepHeight() * tallness, m_humanoid.minGroundY(), Physics::bodyOf(r)};   // (HipHeight, MaxSlopeAngle)
    Physics::MoveResult res = physics.moveCharacter(pos, delta, m_grounded, r->transform.rotation.y, m_rootId, physics.groupOf(r), foot);
    if (footing && dt > 0.0f) {
        // Flung into a wall: the wall takes the extra speed away, instead of it
        // being kept and shooting you off the moment you clear the wall's edge.
        // (Up to WalkSpeed is left alone, so stairs and corners never stutter.)
        const glm::vec2 moved = glm::vec2(res.position.x - pos.x, res.position.z - pos.z) / dt;
        const glm::vec2 v(m_velocity.x, m_velocity.z);
        const float have = glm::length(v), got = glm::length(moved);
        const float keep = std::max(got, m_humanoid.walkSpeed);
        if (have > keep + 0.01f) { m_velocity.x *= keep / have; m_velocity.z *= keep / have; }
    }
    // Auto jump: walked into something low enough to hop onto.
    if ((m_humanoid.autoJump || m_scene->world().avatar.autoJump) && footing && moving && m_grounded && dt > 0.0f) {
        const glm::vec2 got(res.position.x - pos.x, res.position.z - pos.z), want(delta.x, delta.z);
        m_blockedTime = glm::length(got) < glm::length(want) * 0.3f ? m_blockedTime + dt : 0.0f;
        if (m_blockedTime > 0.08f) {
            const float g = std::max(0.1f, m_scene->world().gravity), v = m_humanoid.launchSpeed(g);
            const glm::vec3 over = res.position + ahead * (foot.body.z + 0.35f) + glm::vec3(0.0f, v * v / (2.0f * g) * 0.9f, 0.0f);
            if (!physics.solidAt(over) && !physics.solidAt(over + glm::vec3(0.0f, foot.body.y * 0.5f, 0.0f)) &&
                !physics.solidAt(over + glm::vec3(0.0f, foot.body.y * 0.95f, 0.0f))) m_scriptJump = true;
            m_blockedTime = 0.0f;
        }
    } else m_blockedTime = 0.0f;
    if (res.grounded) m_coyote = 0.12f;
    else m_coyote = std::max(0.0f, m_coyote - dt);
    if (sliding && dt > 0.0f) {
        // Sliding into a wall takes that speed away, so you follow the bends.
        const glm::vec3 moved = (res.position - pos) / dt - horiz * speed;
        m_velocity.x = moved.x;
        m_velocity.z = moved.z;
    }
    // Walking into loose parts pushes them (heavier = harder, handled by the solver).
    for (auto& [node, dir] : res.pushed) {
        glm::vec3 want = dir * m_humanoid.walkSpeed * 0.9f;
        if (glm::dot(node->velocity, dir) < glm::dot(want, dir)) node->velocity += dir * (m_humanoid.walkSpeed * 0.15f);
        Physics::wake(node);
    }

    // Fall damage: landing hard hurts, landing very hard is fatal (and messy).
    const WorldSettings& world = m_scene->world();
    float impact = -m_velocity.y;
    if (res.grounded && !m_grounded && world.fallDamage && impact > world.fallDamageSpeed &&
        !hasForceField() && !m_swimming) {
        float over = impact - world.fallDamageSpeed;
        float damage = over * 7.0f * world.fallDamageScale;
        m_humanoid.health = std::max(0.0f, m_humanoid.health - damage);
        // A hard landing hurts the legs: a limp for a while, and bruises.
        if (world.injuries) { m_injuries.add(Realism::LeftLeg, damage * 0.6f); m_injuries.add(Realism::RightLeg, damage * 0.6f); }
        if (m_scene->goreEnabled() && m_humanoid.health > 0.0f)
            for (const char* leg : {"Left Leg", "Right Leg"})
                if (SceneNode* l = part(leg)) m_scene->particles().bruise(l, glm::vec3(l->worldMatrix()[3]) - glm::vec3(0, 0.6f, 0), 0.35f);
        if (m_humanoid.health <= 0.0f)
            kill(std::clamp(over / 15.0f, 0.0f, 1.0f), glm::vec3(m_velocity.x, 2.0f, m_velocity.z));
    }
    // Landing really hard (and living): you trip and go down for a moment.
    if (res.grounded && !m_grounded && !m_swimming && m_humanoid.health > 0.0f &&
        impact > std::max(45.0f * world.launchScale(), world.fallDamageSpeed * 1.6f))
        trip(1.0f, glm::vec3((m_velocity.x + m_velocity.z >= 0.0f ? 1.0f : -1.0f) * impact * 3.0f, 0, 0));
    m_grounded = res.grounded;
    if (res.grounded && m_velocity.y < 0.0f) m_velocity.y = 0.0f;
    const bool sitNow = m_sitPending && m_grounded;
    if (res.hitCeiling && m_velocity.y > 0.0f) m_velocity.y = 0.0f;
    m_groundId = res.groundId;
    if (m_groundId)
        if (SceneNode* g = m_scene->findById(m_groundId))
            m_groundPrevM = g->worldMatrix();

    // Loose parts that crash into us knock us back (a rolling boulder, a swinging
    // wrecking ball), harder the heavier and faster they are.
    for (const Physics::Shove& s : physics.shoves(res.position, r->transform.rotation.y, kBodyMass, physics.groupOf(r), foot.body)) {
        glm::vec3 dir(s.dir.x, 0.0f, s.dir.z);
        float l = glm::length(dir);
        if (l < 1e-3f) continue;
        dir /= l;
        float have = glm::dot(glm::vec3(m_velocity.x, 0.0f, m_velocity.z), dir);
        if (s.speed > have) m_velocity += dir * (s.speed - have);
        if (s.speed > 6.0f && !m_climbing) {   // a big hit throws you off your feet
            m_velocity.y = std::max(m_velocity.y, s.speed * 0.35f * m_scene->world().launchScale());
            m_grounded = false;
            m_groundId = 0;
            m_coyote = 0.0f;
        }
        if (s.speed > 12.0f) {   // ...and a really big one knocks you flat and flings you spinning
            const float fwd = glm::dot(dir, glm::vec3(std::sin(glm::radians(r->transform.rotation.y)), 0.0f,
                                                      std::cos(glm::radians(r->transform.rotation.y))));
            trip(1.2f + s.speed * 0.04f, glm::vec3((fwd >= 0.0f ? 1.0f : -1.0f) * s.speed * 22.0f, 0, 0));
        }
    }

    // Smooth steps: going up (or down) a step, the body glides there in about a
    // tenth of a second instead of jumping, like Roblox. Only what you see: the
    // physics (and everyone's collisions) still use the real feet.
    m_stepOffset = std::clamp(m_stepOffset - res.stepped + res.dropped, -1.0f, 1.0f);
    m_stepOffset *= std::exp(-dt * 14.0f);
    if (std::abs(m_stepOffset) < 0.002f) m_stepOffset = 0.0f;
    m_stepShown = m_stepOffset;
    r->transform.position = res.position + glm::vec3(0.0f, m_stepShown, 0.0f);
    m_shownAt = r->transform.position;

    // Fell off the world.
    if (res.position.y < m_scene->world().fallenPartsHeight) m_humanoid.health = 0.0f;

    if (sitNow) sitDown();   // (Sit = true in the air: down we go on landing)

    // Bumped into a free seat (walked into it or landed on it): sit down, like Roblox.
    if (m_seatCooldown <= 0.0f && !m_swimming && !m_climbing && !jump) {
        const AABB body = Physics::characterBox(res.position, foot.body);
        SceneNode* found = nullptr;
        eachPartNear(*m_scene, &physics, body, [&](SceneNode* n) {
            if (found || !isSeat(n) || seatDisabled(n) || m_scene->isCharacterPart(n)) return;
            AABB b = Physics::worldBounds(n);
            const float pad = 0.08f;
            if (body.max.x > b.min.x - pad && body.min.x < b.max.x + pad && body.max.y > b.min.y - pad &&
                body.min.y < b.max.y + pad && body.max.z > b.min.z - pad && body.min.z < b.max.z + pad)
                found = n;
        });
        if (found) sit(found);
    }

    // How fast we really moved (not how hard the keys are pushed): walking into a
    // wall doesn't run on the spot, and a slower WalkSpeed takes slower steps.
    const float moved = dt > 0.0f ? glm::length(glm::vec2(res.position.x - pos.x, res.position.z - pos.z)) / dt : 0.0f;
    m_groundSpeed = approach(m_groundSpeed, moving ? std::min(moved, m_humanoid.walkSpeed * 2.0f + 2.0f) : 0.0f, 12.0f, dt);
    // Falling over and getting back up. The body turns about the feet (pitch):
    // flung, it spins freely; on the ground it settles flat; then stands back up.
    if (m_gyro) {   // a BodyGyro / AlignOrientation holds us at its lean (flying), even PlatformStanding
        m_tilt = std::remainder(m_tilt, 360.0f);
        m_tilt += (m_gyroTilt - m_tilt) * std::min(1.0f, dt * 8.0f);
        m_tiltVel = 0.0f;
        m_getUp = 0.0f;
    } else if (knocked) {
        if (m_grounded) m_tripTime = std::max(0.0f, m_tripTime - dt);   // (the clock runs once you've landed)
        if (std::abs(m_tilt) < 1.0f && std::abs(m_tiltVel) < 1.0f) m_tiltVel = 90.0f;   // PlatformStand: topple forward
        m_tilt = std::remainder(m_tilt, 360.0f);
        if (!m_grounded) {
            m_tilt += m_tiltVel * dt;
            m_tiltVel *= std::exp(-0.4f * dt);
        } else {
            const float target = m_tilt >= 0.0f ? 90.0f : -90.0f;
            m_tiltVel += (target - m_tilt) * 40.0f * dt;
            m_tiltVel *= std::exp(-7.0f * dt);
            m_tilt += m_tiltVel * dt;
        }
        m_getUp = 0.0f;
        stopEmote(0.2f);
    } else if (m_tilt != 0.0f) {
        m_tilt = std::remainder(m_tilt, 360.0f);
        m_getUp += dt;   // GettingUp
        const float step = 240.0f * dt;
        m_tilt = std::abs(m_tilt) <= step ? 0.0f : m_tilt - step * (m_tilt > 0.0f ? 1.0f : -1.0f);
        m_tiltVel = 0.0f;
        if (m_tilt == 0.0f) m_getUp = 0.0f;
    }
    // Swimming, like Roblox: the body lies along the way it's going (flat swimming along,
    // head first diving down, upright going straight up or treading water) and leans into
    // turns. It turns about its middle, so only what you see moves (not the physics).
    {
        const float turn = dt > 0.0f ? std::remainder(r->transform.rotation.y - m_lastYaw, 360.0f) / dt : 0.0f;
        m_lastYaw = r->transform.rotation.y;
        float pitch = 0.0f, roll = 0.0f;
        if (m_swimming && !knocked && !m_gyro && dt > 0.0f) {
            const glm::vec3 v = (res.position - pos) / dt - current;   // (not what the water carries)
            const float along = glm::length(glm::vec2(v.x, v.z));
            const float swim = std::clamp((glm::length(v) - 1.0f) / 3.0f, 0.0f, 1.0f);   // still: treading water
            pitch = swim * std::min(165.0f, glm::degrees(std::atan2(along, v.y)));      // 0 up, 90 flat, 180 head down
            roll = swim * std::clamp(-turn * 0.12f, -35.0f, 35.0f);
        }
        const float k = std::min(1.0f, dt * 6.0f);
        m_swimPitch += (pitch - m_swimPitch) * k;
        m_swimRoll += (roll - m_swimRoll) * k;
        if (std::abs(m_swimPitch) < 0.05f) m_swimPitch = 0.0f;
        if (std::abs(m_swimRoll) < 0.05f) m_swimRoll = 0.0f;
    }
    // Bleeding out: hunched over (turning about the feet, so it leans rather than floats).
    const float hunch = m_swimming || knocked ? 0.0f : m_stagger.pitch * m_staggerBlend;
    r->transform.rotation.x = m_tilt + hunch + m_swimPitch;
    r->transform.rotation.z = m_swimRoll;
    if (m_swimPitch != 0.0f || m_swimRoll != 0.0f) {
        // Keep the middle of the body where it was: move the feet (the root) round it.
        Transform upright;
        upright.rotation = glm::vec3(m_tilt + hunch, r->transform.rotation.y, 0.0f);
        upright.scale = r->transform.scale;
        Transform turned = upright;
        turned.rotation = r->transform.rotation;
        const glm::vec4 middle(0.0f, kSwimPivot, 0.0f, 0.0f);
        m_poseShift = glm::vec3(upright.matrix() * middle) - glm::vec3(turned.matrix() * middle);
        r->transform.position += m_poseShift;
        m_shownAt = r->transform.position;
    }
    m_wasTripped = knocked;

    realismStep(dt);
    animate(dt, m_groundSpeed, m_grounded);
    footsteps(m_groundSpeed > 0.5f && m_grounded && !m_swimming && !m_climbing, res.position);
    if (m_scene->goreEnabled()) m_scene->particles().walk(m_feet, m_scene->goreKind(), res.position, m_grounded && !m_swimming);
    updateGrip();
}

// One real footstep sound for each step (Realism.h), in time with the legs: what it
// sounds like depends on what's underfoot (wood, metal, sand, snow, mud...), and soft
// ground keeps the print.
void Player::footsteps(bool running, const glm::vec3& at) {
    if (m_stepSound) { Audio::stop(m_stepSound); m_stepSound = 0; }   // (the old looping sound)
    const int n = (int)std::floor(m_walkPhase / 3.14159265f);        // a foot lands every half stride
    if (!running) { m_stepCount = n; return; }
    if (n == m_stepCount) return;
    m_stepCount = n;
    stepSound(at);
}

void Player::stepSound(const glm::vec3& at) {
    SceneNode* r = root();
    float dist = 0.0f;
    SceneNode* under = Physics::raycast(*m_scene, at + glm::vec3(0.0f, 0.6f, 0.0f), glm::vec3(0, -1, 0), &dist, r);
    const char* sound = "step_stone";
    bool soft = false;
    glm::vec3 printCol(0.0f), normal(0, 1, 0);
    if (under && dist < 2.0f) {
        if (under->id == Scene::kTerrainId) {
            const TerrainMaterial tm = m_scene->terrain().materialAt(at.x, at.z);
            sound = Realism::stepSound(tm);
            soft = Realism::takesPrints(tm);
            printCol = Realism::printColor(tm);
            normal = m_scene->terrain().normalAt(at.x, at.z);
        } else {
            sound = Realism::stepSound(under->material);
            soft = Realism::takesPrints(under->material) && under->anchored;
            printCol = Realism::printColor(under->material, under->color);
        }
    }
    if (m_drip > 0.3f) sound = "step_wet";
    std::uniform_real_distribution<float> wobble(0.94f, 1.06f);
    const float pitch = std::clamp(m_humanoid.walkSpeed / 16.0f, 0.85f, 1.25f) * wobble(rng());
    const glm::vec3 feet = at + glm::vec3(0.0f, 0.2f, 0.0f);
    Audio::play(sound, 0.32f, pitch, false, &feet);
    // The print: left foot, right foot, under the hip on that side.
    if (!r || !under || dist >= 2.0f) return;
    glm::vec3 fwd = -glm::vec3(r->worldMatrix()[2]);
    fwd.y = 0.0f;
    if (glm::length(fwd) < 1e-3f) return;
    fwd = glm::normalize(fwd);
    const glm::vec3 side = glm::cross(fwd, glm::vec3(0, 1, 0)) * ((m_stepCount & 1) ? 0.24f : -0.24f);
    const glm::vec3 ground = at + side + glm::vec3(0.0f, 0.6f - dist, 0.0f);
    if (soft)
        m_scene->particles().mark(ground, normal, fwd, glm::vec3(0.36f, 0.02f, 0.78f), printCol, 2, 0.8f, 60.0f);
    else if (m_drip > 0.15f)   // wet feet: a damp print that dries away
        m_scene->particles().mark(ground, normal, fwd, glm::vec3(0.36f, 0.02f, 0.78f), glm::vec3(0.05f, 0.06f, 0.07f), 2,
                                  0.15f + 0.3f * m_drip, 12.0f, true);
}

// Each frame: injuries heal, stamina is used and comes back, rain soaks you and you drip,
// and the head looks at whoever is near.
void Player::realismStep(float dt) {
    const WorldSettings& w = m_scene->world();
    SceneNode* r = root();
    if (!r) return;
    if (w.injuries) m_injuries.heal(dt);
    else m_injuries.clear();
    if (w.stamina && !m_dead) {
        const float effort = m_grounded || m_swimming ? m_groundSpeed / 16.0f : 0.3f;
        m_stamina.step(dt, effort, m_jumpedNow, m_swimming && m_groundSpeed > 1.0f);
    } else {
        m_stamina.reset();
    }
    m_jumpedNow = false;

    SceneNode* headPart = part("Head");
    const glm::vec3 head = headPart ? glm::vec3(headPart->worldMatrix()[3]) : glm::vec3(r->worldMatrix()[3]) + glm::vec3(0, 4.5f, 0);
    // Worn out: panting (louder the more tired).
    const float puff = w.stamina && !m_dead ? m_stamina.breathless() : 0.0f;
    if (puff > 0.35f && !m_underwater) {
        if (!m_breathSound || !Audio::isPlaying(m_breathSound)) m_breathSound = Audio::play("breath_tired", 0.0f, 1.0f, true, &head);
        Audio::setVolume(m_breathSound, 0.12f + 0.4f * puff);
        Audio::setPosition(m_breathSound, head);
    } else if (m_breathSound && (puff < 0.2f || m_underwater)) {
        Audio::stop(m_breathSound);
        m_breathSound = 0;
    }

    // Rain soaks you when nothing is over your head; a soaked body drips.
    const Environment& env = m_scene->environment();
    if (isRaining(env.weather) && !m_swimming && !m_dead) {
        float up = 0.0f;
        if (!Physics::raycast(*m_scene, head + glm::vec3(0, 1.0f, 0), glm::vec3(0, 1, 0), &up, r) || up > 300.0f)
            m_drip = std::min(1.0f, m_drip + dt * (1.0f / 20.0f + std::clamp(env.weatherAmount, 0.0f, 1.0f) / 25.0f));
    }
    if (m_drip > 0.25f && !m_swimming && !m_dead) {
        m_dropTimer -= dt;
        if (m_dropTimer <= 0.0f) {
            m_dropTimer = 0.28f - 0.2f * m_drip;
            static const char* const from[] = {"Left Arm", "Right Arm", "Torso", "Left Leg", "Right Leg", "Head"};
            std::uniform_int_distribution<int> pick(0, 5);
            if (SceneNode* p = part(from[pick(rng())])) {
                const glm::mat4 M = p->worldMatrix();
                const glm::vec3 low = glm::vec3(M * glm::vec4(0.0f, -0.5f, 0.0f, 1.0f));   // the bottom of it
                m_scene->particles().waterSpray(low, 1, 0.2f, glm::vec3(0.62f, 0.72f, 0.82f), 0.2f);
            }
        }
    }

    // Blood on clothes soaks further into the cloth (bare skin doesn't).
    m_scene->particles().soak(dt, [&](uint64_t id) {
        const SceneNode* p = m_scene->findById(id);
        return p && !p->texture.empty() && p->name != "Head" && r->isAncestorOf(p);
    });

    // Glance at the nearest other character in front of you.
    m_gazeTimer -= dt;
    if (m_gazeTimer <= 0.0f) {
        m_gazeTimer = 0.4f;
        // The way the body faces: a character faces its +Z (facing = atan2(x, z)). This was
        // -Z, its back: the head picked people behind it and turned away from the ones
        // beside it.
        glm::vec3 fwd = glm::vec3(r->worldMatrix()[2]);
        fwd.y = 0.0f;
        fwd = glm::length(fwd) > 1e-4f ? glm::normalize(fwd) : glm::vec3(0, 0, 1);
        glm::vec3 best(0.0f);
        float bestD = Realism::Gaze::kRange;
        auto consider = [&](uint64_t id) {
            if (id == r->id) return;
            SceneNode* other = m_scene->findById(id);
            SceneNode* h = other ? other->findChild("Head") : nullptr;
            if (!h) return;
            const glm::vec3 p(h->worldMatrix()[3]);
            const glm::vec3 d = p - head;
            const float dist = glm::length(d);
            if (dist < bestD && glm::dot(glm::normalize(glm::vec3(d.x, 0.0f, d.z) + glm::vec3(1e-4f)), fwd) > -0.2f) { bestD = dist; best = p; }
        };
        for (const RemoteCharacter& rc : m_scene->remotes()) consider(rc.rootId);
        for (const auto& npc : m_scene->npcs().all()) if (npc) consider(npc->rootId);
        m_gaze.aim(head, fwd, best, bestD < Realism::Gaze::kRange && m_scene->world().headLook && !m_dead && !tripped());
    }
    m_gaze.step(dt);
}

float Player::tall() const { return Physics::bodyOf(root()).y / Physics::kCharHeight; }

bool Player::lostHead() const {
    const SceneNode* r = root();
    if (!r || !m_hadHead) return false;
    if (!r->findChild("Head")) return true;
    // Just the neck gone. (A script that lets go of every joint is making a ragdoll, not a corpse.)
    return m_hadNeck && !m_joints.limp && !m_ragdoll.active() && !r->findChild("Neck", true);
}

// EvaluateStateMachine = false: no walking, jumping, gravity or animations of our own. A script
// places the character (character:PivotTo) or gives it a speed (AssemblyLinearVelocity, a
// BodyVelocity...), which carries it along, stopping at walls and floors.
void Player::ownControllerStep(float dt, Physics& physics) {
    SceneNode* r = root();
    m_climbing = m_swimming = m_underwater = false;
    m_stepOffset = m_stepShown = 0.0f;
    m_poseShift = glm::vec3(0.0f);
    m_scriptJump = false;
    m_faceLock = false;   // (scripts turn it, not the first person camera)
    footsteps(false, glm::vec3(0.0f));
    if (m_seatId || m_sitHere) standUp(false);
    characterMovers(dt);
    const glm::vec3 pos = r->transform.position;
    // (Standing on something counts even when it isn't moving: Grounded is what a jump asks.)
    const Physics::Footing foot{0.0f, m_humanoid.minGroundY(), Physics::bodyOf(r)};
    const bool still = glm::length(m_velocity) < 1e-4f;
    const glm::vec3 delta = still ? glm::vec3(0.0f, -0.02f, 0.0f) : m_velocity * dt;
    const Physics::MoveResult res = physics.moveCharacter(pos, delta, false, r->transform.rotation.y, m_rootId, physics.groupOf(r), foot);
    m_grounded = res.grounded;
    m_groundId = res.grounded ? res.groundId : 0;
    if (!still) {
        r->transform.position = res.position;
        if (dt > 0.0f) {   // what a wall or the floor stopped is gone
            const glm::vec3 got = (res.position - pos) / dt;
            for (int i = 0; i < 3; ++i)
                if (std::abs(got[i]) < std::abs(m_velocity[i]) * 0.98f || got[i] * m_velocity[i] < 0.0f)
                    m_velocity[i] = got[i] * m_velocity[i] > 0.0f ? got[i] : 0.0f;
        }
    }
    m_shownAt = r->transform.position;
    m_groundSpeed = glm::length(glm::vec2(m_velocity.x, m_velocity.z));
    if (r->transform.position.y < m_scene->world().fallenPartsHeight) m_humanoid.health = 0.0f;
    rememberWornRest();
    updateGrip();
}

bool Player::isLimb(const SceneNode* p) {
    for (const char* n : kLimbs) if (p->name == n) return true;
    return false;
}

bool Player::drivesPart(const SceneNode* p) const {
    if (!m_humanoid.evaluateStateMachine) return false;   // (nothing swings them: animations put them all)
    for (const char* n : kLimbs) if (p->name == n) return true;
    for (const auto& chain : kB15Limbs)   // (a B15 body: the walk cycle swings every piece of each limb)
        for (const char* n : chain) if (p->name == n) return true;
    return false;
}

// ---------------------------------------------------------------------------
// Animation: the classic (2011) set, like Roblox's old Animate script
// ---------------------------------------------------------------------------

namespace {
// A limb's pose: pitch swings it forward (negative) / back, `out` lifts it out to the side.
struct LimbPose { float pitch = 0.0f, out = 0.0f; };
using BodyPose = std::array<LimbPose, 4>;   // Left Arm, Right Arm, Left Leg, Right Leg

BodyPose mix(const BodyPose& a, const BodyPose& b, float t) {
    BodyPose r;
    for (int i = 0; i < 4; ++i) r[i] = {a[i].pitch + (b[i].pitch - a[i].pitch) * t, a[i].out + (b[i].out - a[i].out) * t};
    return r;
}

const char* const kAnimNames[] = {"idle", "walk", "run", "jump", "fall", "climb", "sit", "toolnone",
                                  "dance", "dance2", "dance3", "laugh", "cheer", "wave", "point", "swim"};
} // namespace

bool Player::playEmote(const std::string& name) {
    const std::string e = Emotes::normalize(name);
    if (e == "sit") {   // sit down right here (like Humanoid.Sit = true)
        if (m_dead || sitting() || m_climbing || m_swimming || tripped() || !m_grounded) return false;
        sitDown();
        return true;
    }
    // The built-in emotes, then the ones you equipped from the catalog.
    std::shared_ptr<const Anim::Clip> clip;
    std::string title = e;
    if (const Emotes::Emote* b = Emotes::findBuiltIn(e)) { clip = b->clip; title = b->title; }
    else
        for (const Emotes::Slot& s : Emotes::mine().slots)
            if (s.clip && Emotes::normalize(s.name) == e) { clip = s.clip; title = s.name; break; }
    if (!clip || clip->keys.empty()) return false;
    if (m_dead || sitting() || m_climbing || m_swimming || tripped() || !m_grounded) return false;
    stopEmote(0.15f);
    if (equippedTool()) equip(0);   // (an emote needs both hands: the tool goes back in the backpack)
    m_emote = e;
    m_emoteTime = 0.0f;
    m_emoteLength = clip->loop ? 0.0f : clip->length();
    // It plays like a script's AnimationTrack (so everyone sees it, and scripts can find it in
    // Animator:GetPlayingAnimationTracks()), unless the game's Animate script has its own.
    if (!hasCustomAnimation(e.c_str())) {
        Anim::Animator& an = m_scene->animator();
        m_emoteTrack = an.loadClip(m_rootId, title, *clip);
        an.play(m_emoteTrack, 0.2f, 1.0f, 1.0f);
    }
    return true;
}

void Player::stopEmote(float fade) {
    m_emote.clear();
    if (!m_emoteTrack) return;
    Anim::Animator& an = m_scene->animator();
    if (an.valid(m_emoteTrack)) an.stop(m_emoteTrack, fade);
    m_fadingTracks.push_back(m_emoteTrack);   // forgotten once it has faded out
    m_emoteTrack = 0;
}

void Player::trip(float seconds, const glm::vec3& spin) {
    if (m_dead) return;
    m_tripTime = std::max(0.0f, seconds);
    if (seconds > 0.0f) {
        m_emote.clear();
        if (sitting()) standUp(false);
        m_tiltVel += spin.x;   // (pitch, degrees / second)
        if (std::abs(m_tiltVel) < 60.0f) m_tiltVel = m_tiltVel < 0.0f ? -120.0f : 120.0f;
        if (canKnockdown()) startKnockdown();
    }
}

bool Player::canKnockdown() const {
    const WorldSettings& w = m_scene->world();
    return w.deathStyle == DeathStyle::Ragdoll && w.knockdowns && !m_dead && !m_ragdoll.active() &&
           !m_gyro && !m_swimming && !m_climbing && root() && part("Torso") && part("Head");
}

// Held down by a script: a real (floppy) ragdoll, whatever the game's death style. Not
// while BodyGyros / BodyVelocities in the character fly it (PlatformStand is how Roblox
// flying and boards work), climbing or swimming: then the body just tips over stiffly.
bool Player::canHoldDown() const {
    if (m_dead || m_climbing || m_swimming || !root() || !part("Torso") || !part("Head")) return false;
    std::vector<const SceneNode*> stack{root()};
    while (!stack.empty()) {
        const SceneNode* n = stack.back();
        stack.pop_back();
        if (n->isMover() && n->enabled) return false;
        for (const auto& c : n->children) stack.push_back(c.get());
    }
    return true;
}

// Thrown off our feet: the body becomes an (active) ragdoll until it comes to rest.
void Player::startKnockdown() {
    SceneNode* r = root();
    if (!r) return;
    SceneNode* tool = equippedTool();
    m_knockTool = tool ? tool->id : 0;
    if (m_knockTool) equip(0);   // (it'd float where the hand was; we pick it back up after)
    footsteps(false, glm::vec3(0.0f));
    stopEmote(0.0f);
    m_knockTime = 0.0f;
    m_ragdoll.start(*m_scene, r, m_velocity * 0.7f, m_velocity * 0.3f, 0.0f, true);
}

// Back on our feet from lying in a heap: the character stands where the body lay,
// facing the way it fell, and does the usual getting-up (from flat on the floor).
void Player::getUp() {
    SceneNode* r = root();
    if (!r) { m_ragdoll.stop(); return; }
    const glm::vec3 c = m_ragdoll.center();
    const glm::mat3 f = m_ragdoll.bodyFrame();
    // Face down = fell forwards (the head is in front of the feet); face up = fell backwards.
    const float forwards = f[2].y < 0.0f ? 1.0f : -1.0f;
    glm::vec3 fwd = f[1] * forwards;
    fwd.y = 0.0f;
    if (glm::length(fwd) < 0.2f) { fwd = glm::vec3(f[2].x, 0.0f, f[2].z); }
    fwd = glm::length(fwd) > 1e-4f ? glm::normalize(fwd) : glm::vec3(0, 0, 1);
    float dist = 0.0f;
    const glm::vec3 from = c + glm::vec3(0.0f, 0.5f, 0.0f);
    glm::vec3 feet = c - fwd * (1.3f * tall());   // (lying flat, the feet are behind the middle of the body)
    if (Physics::raycast(*m_scene, from, glm::vec3(0, -1, 0), &dist, r) && dist < 6.0f) feet.y = from.y - dist;
    else feet.y = c.y - 0.6f;

    m_ragdoll.release(*m_scene);
    for (auto& ch : r->children) {
        auto it = m_rest.find(ch->id);
        if (it != m_rest.end()) ch->transform = it->second;
    }
    r->transform = m_rootRest;
    r->transform.position = feet;
    r->transform.rotation.y = glm::degrees(std::atan2(fwd.x, fwd.z));
    m_tilt = 90.0f * forwards;   // lying flat: the usual getting-up takes it from here
    m_tiltVel = 0.0f;
    m_tripTime = 0.0f;
    m_getUp = 0.0f;
    m_velocity = glm::vec3(0.0f);
    m_grounded = false;
    m_stepOffset = m_stepShown = 0.0f;
    m_knockTime = 0.0f;
    if (m_knockTool) equip(m_knockTool);
    m_knockTool = 0;
}

const char* Player::stateName() const {
    if (m_dead) return "Dead";
    if (!m_heldState.empty()) return m_heldState.c_str();
    if (m_humanoid.platformStand) return "PlatformStanding";
    if (m_joints.limp || m_humanoid.heldByHost) return "Physics";   // (its Motor6Ds are off)
    if (m_tripTime > 0.0f) return "FallingDown";
    if (m_getUp > 0.0f) return "GettingUp";
    if (sitting()) return "Seated";
    if (m_climbing) return "Climbing";
    if (m_swimming) return "Swimming";
    if (!m_grounded) return m_velocity.y > 0.0f ? "Jumping" : "Freefall";
    return "Running";
}

void Player::addAnimateScript(Scene& scene, SceneNode* rig) {
    if (!rig || rig->findChild("Animate")) return;
    auto script = std::make_unique<SceneNode>("Animate", NodeKind::Script);
    script->source =
        "-- Animate: your character's animations, the classic (2011) way.\n"
        "-- The engine plays them for you: idle, walk, run, jump, fall, climb, sit,\n"
        "-- toolnone (holding a tool), swim, and the emotes dance, dance2, dance3,\n"
        "-- laugh, cheer, wave and point (say \"/e dance\" in chat, or call\n"
        "-- humanoid:PlayEmote(\"dance\") from a script).\n"
        "--\n"
        "-- Make your own: open one of the values in here (walk, idle...), give the\n"
        "-- Animation inside it some keyframes in the Animation Editor, and your\n"
        "-- character plays that instead of the classic one.\n"
        "-- Turn this script off (Enabled) to stop the automatic animations.\n";
    SceneNode* s = rig->addChild(std::move(script));
    for (const char* name : kAnimNames) {
        auto v = std::make_unique<SceneNode>(name, NodeKind::Value);
        v->value.type = Attribute::String;
        v->value.s = "classic";
        SceneNode* vn = s->addChild(std::move(v));
        auto a = std::make_unique<SceneNode>(std::string(name) + "Anim", NodeKind::Animation);
        a->source = Anim::emptyClipText();
        vn->addChild(std::move(a));
    }
    scene.markDirty();
}

SceneNode* Player::customAnimation(const char* state) const {
    SceneNode* r = root();
    SceneNode* animate = r ? r->findChild("Animate") : nullptr;
    if (!animate || !animate->enabled) return nullptr;
    SceneNode* v = animate->findChild(state);
    if (!v) return nullptr;
    for (auto& c : v->children) if (c->isAnimation()) return c.get();
    return nullptr;
}

bool Player::hasCustomAnimation(const char* state) const {
    SceneNode* anim = customAnimation(state);
    return anim && Anim::parse(anim->source).length() > 0.0f;
}

bool Player::applyCustomAnimation(const char* state, float dt) {
    SceneNode* r = root();
    SceneNode* anim = customAnimation(state);
    if (!anim) return false;
    CustomClip& cc = m_customClips[anim->id];
    const size_t h = std::hash<std::string>{}(anim->source);
    static std::unordered_map<uint64_t, Anim::Clip> clips;   // parsed, by Animation id
    if (cc.hash != h) {
        cc.hash = h;
        clips[anim->id] = Anim::parse(anim->source);
        cc.has = !clips[anim->id].keys.empty() && clips[anim->id].length() > 0.0f;
        cc.time = 0.0f;
    }
    if (!cc.has) return false;
    const Anim::Clip& clip = clips[anim->id];
    cc.time += dt;
    const float len = clip.length();
    float t = cc.time;
    if (clip.loop || std::string(state) != "jump") t = std::fmod(t, len);   // loop (jump plays once)
    else t = std::min(t, len);
    std::map<std::string, Anim::Sample> poses;
    Anim::sample(clip, t, poses);
    Anim::restore(r, m_rest);
    Anim::applyPoses(r, m_rest, poses, 1.0f);
    return true;
}

void Player::animate(float dt, float groundSpeed, bool grounded) {
    rememberWornRest();   // (a script may have put a hat on)
    m_swing    = approach(m_swing, grounded ? strideSwing(groundSpeed) : 0.0f, 10.0f, dt);
    m_airBlend = approach(m_airBlend, grounded ? 0.0f : 1.0f, 10.0f, dt);
    m_walkPhase += dt * strideRate(groundSpeed);
    m_airTime = grounded ? 0.0f : m_airTime + dt;
    m_idleTime = groundSpeed > 0.3f || !grounded ? 0.0f : m_idleTime + dt;

    // Emotes stop when you move, jump, sit or climb; the short ones end by themselves.
    if (!m_emote.empty()) {
        m_emoteTime += dt;
        if (groundSpeed > 0.5f || !grounded || sitting() || m_climbing || m_swimming || tripped())
            stopEmote(0.2f);
        else if (m_emoteTrack) {   // played to the end (or a script stopped it)
            const Anim::Animator::Track* t = m_scene->animator().track(m_emoteTrack);
            if (!t || !t->playing || t->target <= 0.0f) stopEmote(0.1f);
        } else if (m_emoteLength > 0.0f && m_emoteTime > m_emoteLength) stopEmote(0.1f);   // (the game's own one)
    }
    for (auto it = m_fadingTracks.begin(); it != m_fadingTracks.end();) {
        const Anim::Animator::Track* t = m_scene->animator().track(*it);
        if (t && t->playing) { ++it; continue; }
        if (t) m_scene->animator().forget(*it);
        it = m_fadingTracks.erase(it);
    }

    // Which animation this is (the names in the Animate script).
    const char* state = "idle";
    if (sitting()) state = "sit";
    else if (m_climbing) state = "climb";
    else if (m_swimming) state = "swim";
    else if (!grounded) state = m_velocity.y > 0.0f && m_airTime < 0.6f ? "jump" : "fall";
    else if (!m_emote.empty()) state = m_emote.c_str();
    else if (groundSpeed > 0.3f) state = groundSpeed > m_humanoid.walkSpeed * 1.2f ? "run" : "walk";
    if (!tripped() && applyCustomAnimation(state, dt)) { applyVrBody(); return; }   // your own animation from the Animate script

    m_holdBlend = approach(m_holdBlend, equippedTool() ? 1.0f : 0.0f, 12.0f, dt);
    float s = std::sin(m_walkPhase) * m_swing;
    // Using a tool: raise the arm, then slash down through the front, then back.
    float hold = -90.0f;   // "toolnone": arm straight out, holding it
    if (m_toolSwing > 0.0f) {
        float t = 1.0f - m_toolSwing / kToolSwingTime;
        hold = t < 0.35f ? -90.0f + (-170.0f + 90.0f) * (t / 0.35f)
             : t < 0.7f  ? -170.0f + (-40.0f + 170.0f) * ((t - 0.35f) / 0.35f)
             :             -40.0f + (-90.0f + 40.0f) * ((t - 0.7f) / 0.3f);
        m_toolSwing = std::max(0.0f, m_toolSwing - dt);
    }

    // Standing still: the idle - a slow breath in the arms, like the old character.
    const float breath = std::sin(m_idleTime * 1.6f);
    BodyPose ground = {{{s + 2.5f * breath * (1.0f - m_swing / 60.0f), 2.0f + 1.5f * breath}, {-s - 2.5f * breath * (1.0f - m_swing / 60.0f), 2.0f + 1.5f * breath},
                        {-s, 0.0f}, {s, 0.0f}}};
    // In the air: arms up (jumping), then out wide as you fall, legs apart.
    const float falling = std::clamp((m_airTime - 0.35f) * 3.0f, 0.0f, 1.0f) * (m_velocity.y < 0.0f ? 1.0f : 0.0f);
    BodyPose air = {{{-165.0f, 5.0f + 20.0f * falling}, {-165.0f, 5.0f + 20.0f * falling},
                     {12.0f, 6.0f * falling}, {-12.0f, 6.0f * falling}}};
    BodyPose pose = mix(ground, air, m_airBlend);
    // Holding a tool ("toolnone"): the right arm straight out.
    pose[1].pitch = pose[1].pitch * (1.0f - m_holdBlend) + hold * m_holdBlend;
    pose[1].out *= 1.0f - m_holdBlend;

    // Climbing: hand over hand, knees up. Swimming: big arm strokes, kicking legs.
    m_climbBlend = approach(m_climbBlend, m_climbing ? 1.0f : 0.0f, 12.0f, dt);
    m_swimBlend = approach(m_swimBlend, m_swimming ? 1.0f : 0.0f, 8.0f, dt);
    const float c = std::sin(m_climbPhase);
    const BodyPose climb = {{{-150.0f + 30.0f * c, 0.0f}, {-150.0f - 30.0f * c, 0.0f}, {-35.0f - 25.0f * c, 0.0f}, {-35.0f + 25.0f * c, 0.0f}}};
    const BodyPose swim = {{{-90.0f + 85.0f * c, 0.0f}, {-90.0f - 85.0f * c, 0.0f}, {20.0f * std::sin(m_climbPhase * 2.0f), 0.0f},
                            {-20.0f * std::sin(m_climbPhase * 2.0f), 0.0f}}};
    for (int i = 0; i < 4; ++i) {
        const float k = 1.0f - m_climbBlend - m_swimBlend;
        pose[i].pitch = pose[i].pitch * k + climb[i].pitch * m_climbBlend + swim[i].pitch * m_swimBlend;
        pose[i].out *= k;
    }
    // Sitting: legs straight out in front, arms resting forward (the classic sit).
    m_sitBlend = approach(m_sitBlend, sitting() ? 1.0f : 0.0f, 14.0f, dt);
    const BodyPose sitPose = {{{-45.0f, 0.0f}, m_holdBlend > 0.5f ? pose[1] : LimbPose{-45.0f, 0.0f}, {-90.0f, 0.0f}, {-90.0f, 0.0f}}};
    pose = mix(pose, sitPose, m_sitBlend);
    // Knocked over: stiff as a board, arms a little out.
    const float down = std::clamp(std::abs(m_tilt) / 90.0f, 0.0f, 1.0f);
    if (down > 0.01f) {
        const BodyPose stiff = {{{-10.0f, 25.0f}, {-10.0f, 25.0f}, {0.0f, 6.0f}, {0.0f, 6.0f}}};
        pose = mix(pose, stiff, down);
    }
    // Realism: a hurt leg drags (a short, stiff step); a hand holds a hurt arm or side;
    // worn out, the arms swing heavily with the panting.
    if (m_injuries.any() && down < 0.5f && m_climbBlend + m_swimBlend < 0.5f) {
        for (int leg = 2; leg < 4; ++leg) {
            const float l = m_injuries.limp((Realism::Limb)leg);
            pose[leg].pitch *= 1.0f - 0.65f * l;
            pose[leg].out += 4.0f * l;
        }
        float hold = 0.0f;
        const Realism::Limb arm = m_injuries.holdingArm(&hold);
        if (arm != Realism::None && !(arm == Realism::RightArm && m_holdBlend > 0.5f)) {
            const float k = hold * (1.0f - 0.5f * m_sitBlend);
            pose[arm].pitch = pose[arm].pitch * (1.0f - k) - 35.0f * k;
            pose[arm].out = pose[arm].out * (1.0f - k) - 28.0f * k;   // across the body
        }
    }
    // Bleeding out: a hand pressed on the wound (the other hand, if it's in an arm), the
    // free arm out for balance, knees wobbling.
    if (m_staggerBlend > 0.01f && down < 0.5f && m_climbBlend + m_swimBlend < 0.5f) {
        const std::string& wn = m_humanoid.artery.name;
        int arm = 1;
        LimbPose hold{-38.0f, -30.0f};                                   // across to the side / chest
        if (wn == "Neck")            hold = {-150.0f, -38.0f};           // up to the neck
        else if (wn == "Left Arm")   arm = 1;
        else if (wn == "Right Arm")  arm = 0;
        else if (wn == "Left Thigh")  { arm = 0; hold = {-14.0f, -10.0f}; }   // down on the thigh
        else if (wn == "Right Thigh") { arm = 1; hold = {-14.0f, -10.0f}; }
        if (arm == 1 && m_holdBlend > 0.5f) arm = 0;   // (the right hand has the tool)
        const float k = m_staggerBlend * (1.0f - 0.5f * m_sitBlend);
        pose[arm].pitch += (hold.pitch - pose[arm].pitch) * k;
        pose[arm].out += (hold.out - pose[arm].out) * k;
        const int other = 1 - arm;
        if (!(other == 1 && m_holdBlend > 0.5f)) pose[other].out += 22.0f * k * std::abs(m_stagger.drift.x + m_stagger.drift.z);
        const float wobble = std::sin(m_aliveTime * 6.1f) * 6.0f * k;
        pose[2].out += 5.0f * k + wobble;
        pose[3].out += 5.0f * k - wobble;
    }
    if (m_scene->world().stamina) {
        const float puff = m_stamina.breathless();
        if (puff > 0.05f) {
            const float heave = std::sin(m_aliveTime * 7.0f) * 3.0f * puff;
            for (int i = 0; i < 2; ++i) { pose[i].pitch += heave; pose[i].out += 2.0f * puff; }
        }
    }

    for (int i = 0; i < 4; ++i) {
        SceneNode* limb = part(kLimbs[i]);
        // Turn around the shoulder / hip (the top of the limb): swing (pitch) and lift out
        // to the side (roll, away from the body: left arm to the left, right to the right).
        const float side = (i == 0 || i == 2) ? -1.0f : 1.0f;
        if (!limb) {   // a B15 body: the upper part, the lower part and the hand / foot turn together
            SceneNode* upper = part(kB15Limbs[i][0]);
            auto ur = upper ? m_rest.find(upper->id) : m_rest.end();
            if (ur == m_rest.end()) continue;
            const glm::vec3 pivot = ur->second.position + glm::vec3(0.0f, ur->second.scale.y * 0.5f, 0.0f);
            const glm::mat4 turn = glm::rotate(glm::mat4(1.0f), glm::radians(pose[i].out * side), glm::vec3(0, 0, 1)) *
                                   glm::rotate(glm::mat4(1.0f), glm::radians(pose[i].pitch), glm::vec3(1, 0, 0));
            // B15 limbs bend in the middle as they swing: knees fold back (most as the leg
            // comes through from behind), elbows a little forward. (Not while knocked stiff.)
            const float p = pose[i].pitch, calm = 1.0f - down;
            const float bend = i >= 2 ? std::min(60.0f, 0.3f * std::abs(p) + 0.5f * std::max(0.0f, p)) * calm
                                      : -std::min(40.0f, 6.0f + 0.15f * std::abs(p) + 0.35f * std::max(0.0f, -p)) * calm;
            SceneNode* lowerPiece = part(kB15Limbs[i][1]);
            auto lr = lowerPiece ? m_rest.find(lowerPiece->id) : m_rest.end();
            glm::mat4 fold(1.0f);   // the bend, about the elbow / knee (the top of the lower piece)
            if (lr != m_rest.end()) {
                const glm::vec3 joint = lr->second.position + glm::vec3(0.0f, lr->second.scale.y * 0.5f, 0.0f);
                fold = glm::translate(glm::mat4(1.0f), joint) * glm::rotate(glm::mat4(1.0f), glm::radians(bend), glm::vec3(1, 0, 0)) *
                       glm::translate(glm::mat4(1.0f), -joint);
            }
            for (int k = 0; k < 3; ++k) {
                SceneNode* piece = part(kB15Limbs[i][k]);
                auto pr = piece ? m_rest.find(piece->id) : m_rest.end();
                if (pr == m_rest.end()) continue;
                const bool below = k > 0 && lr != m_rest.end();
                const glm::vec3 at = below ? glm::vec3(fold * glm::vec4(pr->second.position, 1.0f)) : pr->second.position;
                piece->transform.position = pivot + glm::vec3(turn * glm::vec4(at - pivot, 0.0f));
                piece->transform.rotation = pr->second.rotation + glm::vec3(p + (below ? bend : 0.0f), 0.0f, pose[i].out * side);
            }
            continue;
        }
        auto it = m_rest.find(limb->id);
        if (it == m_rest.end()) continue;
        const Transform& rest = it->second;
        const float pitch = glm::radians(pose[i].pitch), roll = glm::radians(pose[i].out * side);
        const float h = rest.scale.y * 0.5f;
        const glm::vec3 pivot = rest.position + glm::vec3(0.0f, h, 0.0f);
        const glm::vec3 drop(h * std::cos(pitch) * std::sin(roll), -h * std::cos(pitch) * std::cos(roll), -h * std::sin(pitch));
        limb->transform.position = pivot + drop;
        limb->transform.rotation = rest.rotation + glm::vec3(pose[i].pitch, 0.0f, pose[i].out * side);
    }
    SceneNode* r = root();
    // The head and everything worn on it start where they rest; the glance at whoever is
    // near (Realism::Gaze) turns them all together once the rest of the pose is on.
    if (SceneNode* head = part("Head")) {
        auto it = m_rest.find(head->id);
        auto back = [](SceneNode* n, const Transform& rest) { n->transform.position = rest.position; n->transform.rotation = rest.rotation; };
        if (it != m_rest.end()) back(head, it->second);
        for (SceneNode* p : Anim::wornParts(r))
            if (!(p->parent && p->parent->isPart()) && Anim::wornOn(p, r) == "head")
                if (auto w = m_rest.find(p->id); w != m_rest.end()) back(p, w->second);
    }
    animationPack(m_emote.empty() ? state : "idle", dt, groundSpeed);
    if (std::abs(m_gaze.yaw) + std::abs(m_gaze.pitch) > 0.01f)
        Anim::turnHead(r, m_gaze.turn());
    applyVrBody();
}

// An animation pack from the catalog: its idle / walk / run / jump / fall play instead of
// the classic ones (a game's own Animate script animations still win). Changing from one
// to the next blends over a moment; walking and running keep time with your real speed.
void Player::animationPack(const std::string& state, float dt, float groundSpeed) {
    SceneNode* r = root();
    // What the pack moved last frame that the walk cycle doesn't put back (the Torso) goes back first.
    for (uint64_t id : m_packMoved)
        if (SceneNode* n = m_scene->findById(id))
            if (auto it = m_rest.find(id); it != m_rest.end()) {
                n->transform.position = it->second.position;
                n->transform.rotation = it->second.rotation;
            }
    m_packMoved.clear();
    // (A description's own animations win over the pack you wear; a game can turn packs off.)
    static const Emotes::Pack none;
    const Emotes::Pack& worn = m_scene->world().avatar.animations == AvatarRules::Moves::Players ? Emotes::mine().pack : none;
    Emotes::Pack both;
    if (!m_lookPack.empty()) { both = m_lookPack; both.insert(worn.begin(), worn.end()); }
    const Emotes::Pack& pack = m_lookPack.empty() ? worn : both;
    if (!r || pack.empty()) { m_packBlend = 0.0f; m_packState.clear(); return; }
    std::string want = state;
    if (want == "run" && !pack.count("run")) want = "walk";
    if (want == "fall" && !pack.count("fall")) want = "jump";
    const bool use = !tripped() && pack.count(want);
    m_packBlend = approach(m_packBlend, use ? 1.0f : 0.0f, 10.0f, dt);
    if (use && want != m_packState) {
        m_packPrev = m_packState;
        m_packPrevTime = m_packTime;
        m_packState = want;
        m_packTime = 0.0f;
        m_packFade = m_packPrev.empty() ? 1.0f : 0.0f;
    }
    if (m_packState.empty() || m_packBlend < 0.001f) return;
    float rate = 1.0f;
    if (m_packState == "walk" || m_packState == "run")
        rate = std::clamp(groundSpeed / std::max(1.0f, m_humanoid.walkSpeed * (m_packState == "run" ? 1.6f : 1.0f)), 0.3f, 2.5f);
    m_packTime += dt * rate;
    m_packPrevTime += dt;
    m_packFade = std::min(1.0f, m_packFade + dt / 0.2f);
    auto sampleAt = [&](const std::string& st, float t, std::map<std::string, Anim::Sample>& out) {
        out.clear();
        auto it = pack.find(st);
        if (it == pack.end()) return;
        const Anim::Clip& c = *it->second;
        const float len = c.length();
        Anim::sample(c, len <= 0.0f ? 0.0f : c.loop ? std::fmod(t, len) : std::min(t, len), out);
    };
    std::map<std::string, Anim::Sample> poses, before;
    sampleAt(m_packState, m_packTime, poses);
    if (m_packFade < 1.0f && !m_packPrev.empty()) {   // blend over from the last one
        sampleAt(m_packPrev, m_packPrevTime, before);
        for (const auto& [n, b] : before) if (!poses.count(n)) poses[n] = Anim::Sample{};
        for (auto& [n, s] : poses) {
            auto b = before.find(n);
            const Anim::Sample from = b == before.end() ? Anim::Sample{} : b->second;
            s.pos = glm::mix(from.pos, s.pos, m_packFade);
            s.rot = glm::slerp(from.rot, s.rot, m_packFade);
        }
    }
    if (m_holdBlend > 0.5f) poses.erase("Right Arm");   // keep holding the tool
    Anim::applyPoses(r, m_rest, poses, m_packBlend);
    for (const auto& [n, s] : poses)
        if (SceneNode* p = Anim::findPart(r, n); p && !isLimb(p) && p->name != "Head") m_packMoved.push_back(p->id);
    for (SceneNode* p : Anim::wornParts(r)) m_packMoved.push_back(p->id);   // (they turned with the head)
    // The Head always goes back too: it rides on the Torso, so it moves even when the pack
    // doesn't pose it, and the walk cycle only puts back its turn. Left where it was, each
    // frame's bounce piled onto the last and the head wandered off round the body.
    if (SceneNode* head = part("Head")) m_packMoved.push_back(head->id);
}

void Player::startDeath() {
    m_seatId = 0;   // (off any seat)
    m_sitHere = m_sitPending = false;
    SceneNode* r = root();
    if (!r) return;
    equip(0);   // the tool goes back in the backpack (it'd get in the ragdoll's way)
    footsteps(false, glm::vec3(0.0f));
    if (SceneNode* ff = m_scene->findById(m_spawnFF)) m_scene->removeNode(ff);
    m_spawnFF = 0;
    m_dead = true;
    m_diedFlag = true;
    {
        glm::vec3 at = r->transform.position + glm::vec3(0, 2, 0);
        Audio::play("oof", 0.8f, 1.0f, false, &at);
    }
    m_deadTime = 0.0f;
    m_debris.clear();

    // (BreakJointsOnDeath = false: the body falls over in one piece, whatever the death style.)
    const bool whole = !m_humanoid.breakJointsOnDeath;
    if (whole) m_pendingForce = std::min(m_pendingForce, 0.2f);
    if (m_scene->world().deathStyle == DeathStyle::Ragdoll || whole) {
        glm::vec3 vel(m_velocity.x, std::max(m_velocity.y, -30.0f), m_velocity.z);
        m_ragdoll.start(*m_scene, r, vel, m_pendingImpulse, m_pendingForce);
        if (m_humanoid.artery.on)   // bled to death: the hand stays on the wound
            if (SceneNode* wp = part(m_humanoid.artery.part.c_str())) m_ragdoll.setBleeding(Artery::worldPoint(m_humanoid.artery, *wp));
        m_pendingForce = 0.0f;
        m_pendingImpulse = glm::vec3(0.0f);
        if (m_ragdoll.active() || whole) return;
    }

    // Move every body part into world space so they can tumble independently.
    glm::mat4 rootM = r->transform.matrix();
    float yaw = r->transform.rotation.y;
    glm::vec3 center = r->transform.position + glm::vec3(0, 1.3f, 0);
    for (auto& c : r->children) {
        if (!c->isPart()) continue;
        c->transform.position = glm::vec3(rootM * glm::vec4(c->transform.position, 1.0f));
        c->transform.rotation.y += yaw;
        c->transform.scale *= r->transform.scale;
        glm::vec3 out = c->transform.position - center;
        out.y = 0.0f;
        if (glm::length(out) > 1e-3f) out = glm::normalize(out);
        glm::vec3 vel = out * (1.5f + rand01() * 2.0f) +
                        glm::vec3(rand01() - 0.5f, 3.0f + rand01() * 2.5f, rand01() - 0.5f);
        glm::vec3 spin = (glm::vec3(rand01(), rand01(), rand01()) - 0.5f) * 500.0f;
        m_debris.push_back({c->id, vel, spin});
    }
    r->transform.position = glm::vec3(0.0f);
    r->transform.rotation = glm::vec3(0.0f);
    r->transform.scale    = glm::vec3(1.0f);

    // Classic death with gore on: every piece sprays as it flies.
    if (m_scene->goreEnabled()) {
        GoreKind k = m_scene->goreKind();
        for (auto& d : m_debris)
            if (SceneNode* n = m_scene->findById(d.id))
                m_scene->particles().spray(k, n->transform.position, glm::normalize(d.vel), 8, 3.0f);
        if (m_pendingForce > 0.5f) m_scene->particles().gibs(k, center, glm::vec3(0, 2, 0), 8);
    }
    for (auto& d : m_debris) d.vel += m_pendingImpulse;
    m_pendingForce = 0.0f;
    m_pendingImpulse = glm::vec3(0.0f);
}

void Player::updateDeath(float dt, Physics& physics) {
    m_deadTime += dt;
    if (m_ragdoll.active()) {
        m_ragdoll.update(dt, *m_scene, physics);
        if (m_autoRespawn && m_deadTime >= m_respawnDelay) respawn();
        return;
    }
    const float g = m_scene->world().gravity;
    for (auto& d : m_debris) {
        SceneNode* n = m_scene->findById(d.id);
        if (!n) continue;
        d.vel.y -= g * dt;
        n->transform.position += d.vel * dt;
        n->transform.rotation += d.spin * dt;

        float push = physics.pushUp(Physics::worldBounds(n));
        if (push > 0.0f) {
            n->transform.position.y += push;
            if (d.vel.y < 0.0f) d.vel.y = -d.vel.y * 0.25f;   // small bounce
            d.vel.x *= 0.8f;  d.vel.z *= 0.8f;
            d.spin *= 0.8f;
        }
    }
    if (m_autoRespawn && m_deadTime >= m_respawnDelay) respawn();
}
