#include "AvatarRules.h"
#include "Animation.h"
#include "Physics.h"
#include "Player.h"
#include "Scene.h"
#include "SceneNode.h"
#include "StarterCharacter.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <vector>

using json = nlohmann::json;

namespace {

struct Field { const char* key; const char* attribute; float BodyScale::* value; };
constexpr Field kFields[] = {
    {"height", "BodyHeightScale", &BodyScale::height},     {"width", "BodyWidthScale", &BodyScale::width},
    {"depth", "BodyDepthScale", &BodyScale::depth},        {"head", "HeadScale", &BodyScale::head},
    {"bodyType", "BodyTypeScale", &BodyScale::bodyType},   {"proportion", "BodyProportionScale", &BodyScale::proportion},
};
bool shapeField(const Field& f) { return f.value == &BodyScale::bodyType || f.value == &BodyScale::proportion; }

void setNumber(SceneNode* n, const char* name, bool keep, double v) {
    auto it = std::find_if(n->attributes.begin(), n->attributes.end(), [&](const Attribute& a) { return a.name == name; });
    if (!keep) { if (it != n->attributes.end()) n->attributes.erase(it); return; }
    Attribute a;
    a.name = name;
    a.type = Attribute::Number;
    a.n = v;
    if (it != n->attributes.end()) *it = a; else n->attributes.push_back(a);
}

std::string safeId(const json& j) {
    if (!j.is_string()) return {};
    std::string s = j.get<std::string>();
    return s.rfind("gb:", 0) == 0 && s.size() > 3 && s.size() < 64 ? s : std::string();
}
std::map<std::string, std::string> safeIds(const json& j) {
    std::map<std::string, std::string> out;
    if (j.is_object())
        for (auto& [k, v] : j.items())
            if (const std::string id = safeId(v); !id.empty() && k.size() <= 32) out[k] = id;
    return out;
}

template <class E> std::string nameOf(E e, const char* const (&names)[3]) { return names[(int)e]; }
template <class E> E pickFrom(const json& j, const char* key, const char* const (&names)[3], E fallback) {
    if (j.contains(key) && j[key].is_string())
        for (int i = 0; i < 3; ++i) if (j[key] == names[i]) return (E)i;
    return fallback;
}
const char* const kPicks[3] = {"players", "remove", "game"};
const char* const kMoves[3] = {"players", "classic", "game"};

}  // namespace

// ---------------------------------------------------------------------------
// BodyScale
// ---------------------------------------------------------------------------

BodyScale BodyScale::clamped() const {
    BodyScale s = *this;
    for (const Field& f : kFields) {
        float& v = s.*f.value;
        if (!std::isfinite(v)) v = BodyScale{}.*f.value;
        v = shapeField(f) ? std::clamp(v, 0.0f, 1.0f) : std::clamp(v, kSmallest, kBiggest);
    }
    return s;
}

BodyScale BodyScale::within(const BodyScale& lo, const BodyScale& hi) const {
    BodyScale s = clamped();
    for (const Field& f : kFields) s.*f.value = std::clamp(s.*f.value, std::min(lo.*f.value, hi.*f.value), std::max(lo.*f.value, hi.*f.value));
    return s;
}

BodyScale BodyScale::playerMin() { return {0.9f, 0.7f, 0.7f, 0.95f, 0.0f, 0.0f}; }
BodyScale BodyScale::playerMax() { return {1.05f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f}; }

json BodyScale::toJson() const {
    json j = json::object();
    const BodyScale normal;
    for (const Field& f : kFields) if (this->*f.value != normal.*f.value) j[f.key] = this->*f.value;
    return j;
}

BodyScale BodyScale::fromJson(const json& j) {
    BodyScale s;
    if (j.is_object())
        for (const Field& f : kFields)
            if (auto it = j.find(f.key); it != j.end() && it->is_number()) s.*f.value = it->get<float>();
    return s.clamped();
}

BodyScale BodyScale::of(const SceneNode* rig) {
    BodyScale s;
    if (rig)   // (asked every frame: compared as they are, without making strings)
        for (const Attribute& a : rig->attributes)
            if (a.type == Attribute::Number)
                for (const Field& f : kFields) if (a.name == f.attribute) s.*f.value = (float)a.n;
    return s.clamped();
}

void BodyScale::apply(SceneNode* rig, const BodyScale& wanted, std::unordered_map<uint64_t, Transform>* rest,
                      Transform* rootRest, bool limp) {
    if (!rig) return;
    const BodyScale was = of(rig), now = wanted.clamped();
    if (was == now) return;
    const glm::vec3 grow = now.body() / was.body();
    if (!limp) rig->transform.scale *= grow;
    if (rootRest) rootRest->scale *= grow;
    // The head keeps its own size: inside the stretched model it's squeezed the other way.
    if (SceneNode* head = rig->findChild("Head"); head && head->isPart()) {
        const glm::vec3 headGrow = glm::vec3(now.headSize() / was.headSize()) / grow;
        auto resize = [&](Transform& t) {
            const float neck = t.position.y - t.scale.y * 0.5f;
            t.scale *= headGrow;
            t.position.y = neck + t.scale.y * 0.5f;
        };
        Transform before = head->transform;
        if (rest) if (auto it = rest->find(head->id); it != rest->end()) { before = it->second; resize(it->second); }
        Transform after = before;
        resize(after);
        if (!limp) {
            head->transform.scale = after.scale;
            head->transform.position += after.position - before.position;
        }
        // Hats and hair go with it. (Moved by hand rather than Player::fitWorn: that keeps
        // hats evenly sized, and here they have to be squeezed just like the head.)
        for (SceneNode* p : Anim::wornParts(rig)) {
            if (Anim::wornOn(p, rig) != "head") continue;
            glm::mat4 chain(1.0f);
            for (const SceneNode* c = p->parent; c && c != rig; c = c->parent) chain = c->transform.matrix() * chain;
            const glm::mat4 back = glm::inverse(chain);
            auto fit = [&](Transform& t) {
                const glm::vec3 at(chain * glm::vec4(t.position, 1.0f));
                t.position = glm::vec3(back * glm::vec4(after.position + (at - before.position) * headGrow, 1.0f));
                // (each of its own axes by however much the head changed that way)
                const glm::mat3 turn(glm::mat3(chain) * glm::mat3(t.matrix()));
                for (int i = 0; i < 3; ++i) {
                    const float len = glm::length(turn[i]);
                    if (len > 1e-6f) t.scale[i] *= glm::length(turn[i] * headGrow) / len;
                }
            };
            if (!limp) fit(p->transform);
            if (rest) if (auto it = rest->find(p->id); it != rest->end()) fit(it->second);
        }
    }
    const BodyScale normal;
    for (const Field& f : kFields) setNumber(rig, f.attribute, now.*f.value != normal.*f.value, now.*f.value);
}

// ---------------------------------------------------------------------------
// AvatarRules
// ---------------------------------------------------------------------------

json AvatarRules::toJson() const {
    const AvatarRules d;
    json j = json::object();
    if (ownController) j["ownController"] = true;
    if (playersChoice) j["playersChoice"] = true;
    if (!loadAppearance) j["loadAppearance"] = false;
    if (clothing != d.clothing) j["clothing"] = nameOf(clothing, kPicks);
    if (!shirt.empty()) j["shirt"] = shirt;
    if (!pants.empty()) j["pants"] = pants;
    if (!tshirt.empty()) j["tshirt"] = tshirt;
    if (accessories != d.accessories) j["accessories"] = nameOf(accessories, kPicks);
    if (!gameAccessories.empty()) j["gameAccessories"] = gameAccessories;
    if (biggestAccessory > 0.0f) j["biggestAccessory"] = biggestAccessory;
    if (bodyParts != d.bodyParts) j["bodyParts"] = nameOf(bodyParts, kPicks);
    if (!gameBodyParts.empty()) j["gameBodyParts"] = gameBodyParts;
    if (!(smallest == d.smallest) || !(biggest == d.biggest)) { j["smallest"] = smallest.toJson(); j["biggest"] = biggest.toJson(); }
    if (collision == Shape::FitBody) j["collision"] = "body";
    if (animations != d.animations) j["animations"] = nameOf(animations, kMoves);
    if (!gameAnimations.empty()) j["gameAnimations"] = gameAnimations;
    if (autoJump) j["autoJump"] = true;
    return j;
}

AvatarRules AvatarRules::fromJson(const json& j) {
    AvatarRules r;
    if (!j.is_object()) return r;
    auto flag = [&](const char* k, bool& v) { if (j.contains(k) && j[k].is_boolean()) v = j[k].get<bool>(); };
    flag("ownController", r.ownController);
    flag("playersChoice", r.playersChoice);
    flag("loadAppearance", r.loadAppearance);
    flag("autoJump", r.autoJump);
    r.clothing = pickFrom(j, "clothing", kPicks, r.clothing);
    r.accessories = pickFrom(j, "accessories", kPicks, r.accessories);
    r.bodyParts = pickFrom(j, "bodyParts", kPicks, r.bodyParts);
    r.animations = pickFrom(j, "animations", kMoves, r.animations);
    r.shirt = safeId(j.value("shirt", json()));
    r.pants = safeId(j.value("pants", json()));
    r.tshirt = safeId(j.value("tshirt", json()));
    r.gameAccessories = safeIds(j.value("gameAccessories", json()));
    r.gameBodyParts = safeIds(j.value("gameBodyParts", json()));
    if (j.contains("biggestAccessory") && j["biggestAccessory"].is_number()) r.biggestAccessory = std::max(0.0f, j["biggestAccessory"].get<float>());
    if (j.contains("smallest") && j.contains("biggest")) {
        r.smallest = BodyScale::fromJson(j["smallest"]);
        r.biggest = BodyScale::fromJson(j["biggest"]);
    }
    if (j.value("collision", json()) == json("body")) r.collision = Shape::FitBody;
    if (const json a = j.value("gameAnimations", json()); a.is_object())
        for (auto& [k, v] : a.items()) if (v.is_number_unsigned() && k.size() <= 32) r.gameAnimations[k] = v.get<uint64_t>();
    return r;
}

bool AvatarRules::changesLooks() const {
    return !loadAppearance || clothing != Pick::Players || accessories != Pick::Players || bodyParts != Pick::Players;
}

json AvatarRules::filter(const json& in) const {
    json look = in.is_object() ? in : json::object();
    if (!loadAppearance) {   // everyone the same plain character
        const BodyColors c = Player::colorPresets()[0].second;
        auto col = [](const glm::vec3& v) { return json::array({v.x, v.y, v.z}); };
        look = {{"head", col(c.head)}, {"torso", col(c.torso)}, {"leftArm", col(c.leftArm)}, {"rightArm", col(c.rightArm)},
                {"leftLeg", col(c.leftLeg)}, {"rightLeg", col(c.rightLeg)}, {"hat", 0}};
    }
    if (clothing != Pick::Players) {
        const bool ours = clothing == Pick::Game;
        look["shirtImage"] = ours ? shirt : "";
        look["pantsImage"] = ours ? pants : "";
        look["tshirtImage"] = ours ? tshirt : "";
    }
    if (accessories != Pick::Players) {
        look["hat"] = 0;
        look["accessories"] = accessories == Pick::Game ? json(gameAccessories) : json::object();
    }
    if (bodyParts != Pick::Players) {
        look["body"] = "";
        look["headless"] = false;
        look["bodyParts"] = bodyParts == Pick::Game ? json(gameBodyParts) : json::object();
    }
    look["scale"] = BodyScale::fromJson(look.value("scale", json())).within(smallest, biggest).toJson();
    return look;
}

void AvatarRules::enter(Scene& scene, Player& player) {
    const AvatarRules& rules = scene.world().avatar;
    player.humanoid().evaluateStateMachine = !rules.ownController;
    SceneNode* r = player.root();
    if (!r) return;
    if (!StarterCharacter::find(scene)) {   // (a game's own StarterCharacter is worn as it is)
        const json mine = Player::lookOf(scene, r);
        const json allowed = rules.filter(mine);
        if (rules.changesLooks() || BodyScale::fromJson(mine.value("scale", json())) != BodyScale::fromJson(allowed["scale"])) {
            player.keepOwnLook();
            player.wear(allowed);
        }
    }
    settle(scene, r);
}

void AvatarRules::settle(Scene& scene, SceneNode* r) {
    const AvatarRules& rules = scene.world().avatar;
    if (!r) return;
    if (!StarterCharacter::find(scene)) dropBigAccessories(scene, r, rules.biggestAccessory);
    if (rules.collision == Shape::FitBody) fitCollision(r);
    // The game's own animations go in the character's Animate script, where a game could
    // already put them by hand (one already made there stays).
    if (rules.animations == Moves::Game) {
        Player::addAnimateScript(scene, r);
        SceneNode* animate = r->findChild("Animate");
        for (const auto& [state, id] : rules.gameAnimations) {
            const SceneNode* from = scene.findById(id);
            SceneNode* value = animate ? animate->findChild(state) : nullptr;
            if (!from || !from->isAnimation() || !value) continue;
            for (auto& c : value->children) if (c->isAnimation()) { c->source = from->source; break; }
        }
    }
}

void AvatarRules::dropBigAccessories(Scene& scene, SceneNode* rig, float biggest) {
    if (!rig || biggest <= 0.0f) return;
    std::vector<SceneNode*> tooBig;
    for (auto& c : rig->children) {
        if (c->kind != NodeKind::Model || c->name.rfind("Accessory (", 0) != 0) continue;
        // Measured in the character's own space, so turning round doesn't change the answer.
        const glm::mat4 toRig = glm::inverse(rig->worldMatrix());
        glm::vec3 lo(std::numeric_limits<float>::max()), hi(-std::numeric_limits<float>::max());
        std::function<void(const SceneNode*)> add = [&](const SceneNode* n) {
            if (n->isPart()) {
                const glm::mat4 m = toRig * n->worldMatrix();
                const glm::vec3 half = 0.5f * (glm::abs(glm::vec3(m[0])) + glm::abs(glm::vec3(m[1])) + glm::abs(glm::vec3(m[2])));
                lo = glm::min(lo, glm::vec3(m[3]) - half);
                hi = glm::max(hi, glm::vec3(m[3]) + half);
            }
            for (auto& k : n->children) add(k.get());
        };
        add(c.get());
        const glm::vec3 size = hi - lo;
        if (std::max({size.x, size.y, size.z}) > biggest) tooBig.push_back(c.get());
    }
    for (SceneNode* n : tooBig) scene.removeNode(n);
}

void AvatarRules::fitCollision(SceneNode* rig) {
    if (!rig) return;
    // From the feet (the model's origin) up, and as wide and deep as the parts reach. (In the
    // model's own size: a bigger body's box grows with it.)
    float x = 0.0f, y = 0.0f, z = 0.0f;
    for (auto& c : rig->children) {
        if (!c->isPart() || !c->visible || c->transparency >= 0.999f || c->name == "HumanoidRootPart") continue;
        const glm::mat4 m = c->transform.matrix();
        const glm::vec3 half = 0.5f * (glm::abs(glm::vec3(m[0])) + glm::abs(glm::vec3(m[1])) + glm::abs(glm::vec3(m[2])));
        const glm::vec3 at(m[3]);
        x = std::max(x, std::abs(at.x) + half.x);
        y = std::max(y, at.y + half.y);
        z = std::max(z, std::abs(at.z) + half.z);
    }
    if (y <= 0.0f) return;
    Attribute a;
    a.name = Physics::kBodyBox;
    a.type = Attribute::Vector3;
    a.v = glm::max(glm::vec3(x * 2.0f, y, z * 2.0f), glm::vec3(0.1f));
    auto it = std::find_if(rig->attributes.begin(), rig->attributes.end(), [&](const Attribute& b) { return b.name == a.name; });
    if (it != rig->attributes.end()) *it = a; else rig->attributes.push_back(a);
}
