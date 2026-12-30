// Scene objects for scripts: Instance (parts, models, scripts), Humanoid,
// Lighting, and the Signal / Connection event objects.
#include "LuaApi.h"
#include "StandIns.h"
#include "../core/Log.h"
#include "../online/Protocol.h"
#include "ScriptEngine.h"
#include "ScriptHistory.h"
#include "../scene/IkControls.h"
#include "../scene/Gore.h"
#include "../scene/Shatter.h"
#include "../scene/Slice.h"
#include "../scene/SoftBody.h"
#include "../scene/Animation.h"
#include "../scene/Physics.h"
#include "../scene/Player.h"
#include "../scene/Npc.h"
#include "../scene/Scene.h"
#include "../scene/StarterCharacter.h"
#include "../scene/SceneNode.h"
#include "../scene/Serializer.h"
#include "../scene/RobloxMesh.h"
#include "../scene/EditMesh.h"
#include "../scene/Skin.h"
#include "../scene/Guis.h"
#include "../game/Videos.h"
#include "../game/GameGui.h"
#include "../game/RichText.h"
#include "../game/CoreTheme.h"
#include "../renderer/MeshLibrary.h"
#include "../core/Audio.h"
#include "../scene/SoundMix.h"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtx/euler_angles.hpp>
#include <algorithm>
#include <cctype>
#include <optional>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace {

constexpr const char* kInst  = "Instance";
constexpr const char* kSig   = "RBXScriptSignal";
constexpr const char* kConn  = "RBXScriptConnection";
constexpr const char* kHum   = "Humanoid";
constexpr const char* kLight = "Lighting";
constexpr const char* kCam   = "Camera";
constexpr const char* kTrack = "AnimationTrack";
constexpr const char* kAnimr = "Animator";

struct InstRef   { uint64_t id; };
struct SignalRef { SignalKind kind; uint64_t id; };
struct ConnRef   { int index; };

bool is(const char* a, const char* b) { return std::strcmp(a, b) == 0; }

// Roblox members written in Lua (RobloxMembers.cpp): GB.ExtraGet[k](self) gives back
// (true, value) when it knows k for this object; GB.ExtraSet[k](self, value) gives back true.
// They're asked last, just before "not a valid member", so our own members always win.
bool extraGet(lua_State* L, const char* k) {
    const int top = lua_gettop(L);
    if (lua_getfield(L, LUA_REGISTRYINDEX, "GB.ExtraGet") != LUA_TTABLE || lua_getfield(L, -1, k) != LUA_TFUNCTION) {
        lua_settop(L, top);
        return false;
    }
    lua_pushvalue(L, 1);
    lua_call(L, 1, 2);
    if (!lua_toboolean(L, -2)) { lua_settop(L, top); return false; }
    lua_replace(L, top + 1);   // (the value, where the table was)
    lua_settop(L, top + 1);
    return true;
}
bool extraSet(lua_State* L, const char* k) {
    const int top = lua_gettop(L);
    if (lua_getfield(L, LUA_REGISTRYINDEX, "GB.ExtraSet") != LUA_TTABLE || lua_getfield(L, -1, k) != LUA_TFUNCTION) {
        lua_settop(L, top);
        return false;
    }
    lua_pushvalue(L, 1);
    lua_pushvalue(L, 3);
    lua_call(L, 2, 1);
    const bool done = lua_toboolean(L, -1);
    lua_settop(L, top);
    return done;
}

bool parseMaterial(const std::string& s, Material& out) { return materialFromName(s, out); }

// A CylinderMesh (or a SpecialMesh set to Cylinder / Sphere) put in a part reshapes that part.
void meshReshape(SceneNode* mesh, SceneNode* part) {
    if (!mesh || !part || part->kind != NodeKind::Part || mesh->kind != NodeKind::Model) return;
    std::string rc, mt;
    for (const Attribute& a : mesh->attributes) {
        if (a.name == "RobloxClass") rc = a.s;
        if (a.name == "MeshType") mt = a.s;
    }
    if (rc == "CylinderMesh" || (rc == "SpecialMesh" && mt == "Cylinder")) part->primitiveType = PrimitiveType::Cylinder;
    else if (rc == "SpecialMesh" && mt == "Sphere") part->primitiveType = PrimitiveType::Sphere;
}

const char* shapeName(PrimitiveType t) {
    switch (t) {
        case PrimitiveType::Sphere:   return "Ball";
        case PrimitiveType::Cylinder: return "Cylinder";
        case PrimitiveType::Plane:    return "Plane";
        default:                      return "Block";
    }
}
bool parseShape(const std::string& s, PrimitiveType& out) {
    if (s == "Block" || s == "Cube" || s == "Part") { out = PrimitiveType::Cube;     return true; }
    if (s == "Ball"  || s == "Sphere")              { out = PrimitiveType::Sphere;   return true; }
    if (s == "Cylinder")                            { out = PrimitiveType::Cylinder; return true; }
    if (s == "Plane")                               { out = PrimitiveType::Plane;    return true; }
    return false;
}

ScriptEngine* E(lua_State* L) { return LuaApi::engine(L); }

// Apply MeshId / TextureId writes to imported Roblox mesh instances. SpecialMesh
// properties are represented by a child Model; MeshPart properties live on the Part.
void refreshRobloxMeshProperty(lua_State* L, SceneNode* instance, const std::string& property) {
    if (!instance || (property != "MeshId" && property != "TextureId" && property != "TextureID")) return;
    const Attribute* classAttr = instance->findAttribute("RobloxClass");
    if (!classAttr || classAttr->type != Attribute::String) return;
    const bool meshPart = classAttr->s == "MeshPart";
    if (!meshPart && classAttr->s != "SpecialMesh" && classAttr->s != "FileMesh") return;
    SceneNode* part = meshPart ? instance : instance->parent;
    if (!part || !part->isPart()) return;

    auto stringAttr = [](const SceneNode* n, const char* name) -> std::string {
        const Attribute* a = n ? n->findAttribute(name) : nullptr;
        return a && a->type == Attribute::String ? a->s : std::string{};
    };
    auto vectorAttr = [](const SceneNode* n, const char* name, glm::vec3 fallback) -> glm::vec3 {
        const Attribute* a = n ? n->findAttribute(name) : nullptr;
        return a && (a->type == Attribute::Vector3 || a->type == Attribute::Color3) ? a->v : fallback;
    };
    auto setVectorAttr = [](SceneNode* n, const char* name, glm::vec3 value) {
        for (Attribute& a : n->attributes) if (a.name == name) { a.type = Attribute::Vector3; a.v = value; return; }
        Attribute a; a.name = name; a.type = Attribute::Vector3; a.v = value; n->attributes.push_back(a);
    };

    if (property == "TextureId" || property == "TextureID") {
        const std::string url = stringAttr(instance, property.c_str());
        const std::string id = RobloxMesh::assetId(url);
        if (!url.empty() && id.empty()) return; // don't clear a working texture for an unsupported built-in URI
        const std::string file = id.empty() ? std::string{} : RobloxMesh::fetchPicture(id);
        part->texture = file;
        if (!meshPart) {
            part->color = !file.empty() ? vectorAttr(instance, "VertexColor", glm::vec3(1.0f))
                                        : vectorAttr(part, "RobloxBaseColor", part->color);
        }
        E(L)->scene()->markDirty();
        return;
    }

    if (!meshPart && classAttr->s == "SpecialMesh") {
        const Attribute* type = instance->findAttribute("MeshType");
        if (type && type->type == Attribute::Number && (int)type->n != 5) return;
    }
    const std::string url = stringAttr(instance, "MeshId");
    const std::string id = RobloxMesh::assetId(url);
    if (id.empty()) return;
    std::string error;
    RobloxMesh::Shape shape = RobloxMesh::loadAsset(url, &error);
    if (!shape.mesh) return;  // Keep the working mesh if a replacement asset cannot be resolved.

    if (!meshPart) {
        const glm::vec3 scale = glm::abs(vectorAttr(instance, "Scale", glm::vec3(1.0f)));
        const glm::vec3 oldCenter = vectorAttr(instance, "MeshCenter", glm::vec3(0.0f));
        glm::mat4 rotation(1.0f);
        rotation = glm::rotate(rotation, glm::radians(part->transform.rotation.z), {0, 0, 1});
        rotation = glm::rotate(rotation, glm::radians(part->transform.rotation.y), {0, 1, 0});
        rotation = glm::rotate(rotation, glm::radians(part->transform.rotation.x), {1, 0, 0});
        const glm::vec3 offsetDelta = (shape.center - oldCenter) * scale * 0.5f;
        part->transform.position += glm::vec3(rotation * glm::vec4(offsetDelta, 0.0f));
        part->transform.scale = glm::max(shape.size * scale * 0.5f, glm::vec3(1e-3f));
        setVectorAttr(instance, "MeshCenter", shape.center);
    } else {
        setVectorAttr(instance, "MeshCenter", shape.center);
    }

    MeshEdit::attach(*part, shape.mesh);
    part->primitiveType = PrimitiveType::Mesh;

    auto embeddedBone = [](SceneNode* n) {
        return n && n->robloxEmbeddedMeshBone;
    };
    auto containsAuthoredBone = [&](auto&& self, SceneNode* n) -> bool {
        if (!n) return false;
        if (n->isBone() && !embeddedBone(n)) return true;
        for (auto& child : n->children) if (self(self, child.get())) return true;
        return false;
    };
    bool hasAuthoredBones = false;
    for (auto& child : part->children)
        if (containsAuthoredBone(containsAuthoredBone, child.get())) { hasAuthoredBones = true; break; }

    // Remove only joints generated from the previous mesh. Preserve Bone instances
    // in the imported model because scripts and animations may refer to those nodes.
    for (auto it = part->children.begin(); it != part->children.end();) {
        if ((*it)->isBone() && embeddedBone(it->get())) { it = part->children.erase(it); SceneNode::noteTreeEdit(); }
        else ++it;
    }
    if (!shape.bones.empty() && part->editMesh && !hasAuthoredBones) {
        std::vector<SceneNode*> imported(shape.bones.size(), nullptr);
        std::vector<glm::mat4> sourceFrames(shape.bones.size(), glm::mat4(1.0f));
        for (size_t i = 0; i < shape.bones.size(); ++i) {
            const auto& source = shape.bones[i];
            glm::vec3 normalized = (source.position - shape.center) /
                                   glm::max(shape.size, glm::vec3(1e-5f));
            glm::mat4 worldFrame = glm::translate(glm::mat4(1.0f), normalized * part->transform.scale) *
                                   glm::mat4(source.rotation);
            SceneNode* parent = source.parent >= 0 && (size_t)source.parent < i ? imported[(size_t)source.parent] : nullptr;
            glm::mat4 localFrame = parent ? glm::inverse(sourceFrames[(size_t)source.parent]) * worldFrame : worldFrame;
            auto bone = std::make_unique<SceneNode>(source.name, NodeKind::Attachment);
            bone->bone = true;
            bone->robloxEmbeddedMeshBone = true;
            bone->transform.position = glm::vec3(localFrame[3]);
            float rz, ry, rx;
            glm::extractEulerAngleZYX(localFrame, rz, ry, rx);
            bone->transform.rotation = glm::degrees(glm::vec3(rx, ry, rz));
            sourceFrames[i] = worldFrame;
            imported[i] = parent ? parent->addChild(std::move(bone)) : part->addChild(std::move(bone));
        }
    }
    if (!shape.bones.empty() && part->editMesh) {
        const std::vector<SceneNode*> bones = Skin::bones(part);
        part->editMesh->bind.resize(part->editMesh->bones.size(), glm::mat4(1.0f));
        for (size_t i = 0; i < part->editMesh->bones.size(); ++i)
            for (SceneNode* bone : bones)
                if (bone && bone->name == part->editMesh->bones[i]) {
                    part->editMesh->bind[i] = glm::inverse(Skin::frame(bone, part));
                    break;
                }
        MeshEdit::refresh(*part);
    }
    E(L)->scene()->markDirty();
}

bool isCharacterRoot(lua_State* L, const SceneNode* n) {
    return E(L)->scene()->isCharacterRoot(n->id);
}

// A player's character or an NPC: something with a Humanoid.
// (Also a model built like one that isn't playing: a Rig while editing, a template in storage.)
bool hasHumanoid(lua_State* L, const SceneNode* n) {
    return isCharacterRoot(L, n) || (n->kind == NodeKind::Model && E(L)->scene()->npcs().find(*E(L)->scene(), n->id)) ||
           NpcSystem::builtLikeRig(n);
}

// FluidVolume (Instance.new("FluidVolume")): a water part with the FluidVolume tag.
bool isFluidVolume(const SceneNode* n) {
    return n->isPart() && std::find(n->tags.begin(), n->tags.end(), "FluidVolume") != n->tags.end();
}
float numAttr(const SceneNode* n, const char* name, float fallback) {
    const Attribute* a = n->findAttribute(name);
    return a && a->type == Attribute::Number ? (float)a->n : fallback;
}
void setAttr(SceneNode* n, const char* name, Attribute::Type t, double num, glm::vec3 v = glm::vec3(0.0f)) {
    for (Attribute& a : n->attributes)
        if (a.name == name) { a.type = t; a.n = num; a.v = v; return; }
    Attribute a;
    a.name = name; a.type = t; a.n = num; a.v = v;
    n->attributes.push_back(a);
}

// A stand-in for a Roblox class we have no object of our own for (StandIns.h), or null.
const StandIns::Class* standIn(const SceneNode* n) {
    if (!n || n->attributes.empty()) return nullptr;
    for (const Attribute& a : n->attributes)
        if (a.name == "RobloxClass" && a.type == Attribute::String) return StandIns::find(a.s);
    return nullptr;
}

const char* className(lua_State* L, const SceneNode* n) {
    if (n == E(L)->scene()->root()) return "Workspace";
    if (n == E(L)->scene()->cameraNode()) return "Camera";
    if (E(L)->scene()->isServiceFolder(n)) return n->name.c_str();   // StarterPack, ServerScriptService...
    if (n->kind != NodeKind::Model)
        if (const StandIns::Class* c = standIn(n)) return c->name;   // a MeshPart, a SurfaceLight, a CanvasGroup...
    switch (n->kind) {
        case NodeKind::Model:
            // A stand-in for a Roblox object we don't have (an imported SpecialMesh): it
            // says what it was, and keeps its properties as attributes.
            for (const Attribute& a : n->attributes)
                if (a.name == "RobloxClass" && a.type == Attribute::String) {
                    static std::string cls;
                    cls = a.s;
                    return cls.c_str();
                }
            return "Model";
        case NodeKind::Script: return n->isModule ? "ModuleScript" : n->isLocal ? "LocalScript" : "Script";
        case NodeKind::Remote: return n->remoteFunction ? "RemoteFunction" : "RemoteEvent";
        case NodeKind::Prompt: return "ProximityPrompt";
        case NodeKind::Highlight: return "Highlight";
        case NodeKind::IKControl: return "IKControl";
        case NodeKind::SurfaceAppearance: return "SurfaceAppearance";
        case NodeKind::ClickDetector: return n->click.drag ? "DragDetector" : "ClickDetector";
        case NodeKind::Trail:     return "Trail";
        case NodeKind::Beam:      return "Beam";
        case NodeKind::PostEffect: return kPostEffectClassNames[(int)n->post.type];
        case NodeKind::Sky:        return "Sky";
        case NodeKind::MaterialVariant: return "MaterialVariant";
        case NodeKind::Particles: return n->particleClass();
        case NodeKind::Light:  return lightClassName(n->lightType);
        case NodeKind::ForceField: return "ForceField";
        case NodeKind::Tool:       return "Tool";
        case NodeKind::Value:      return n->valueClass();
        case NodeKind::Decal:      return "Decal";
        case NodeKind::Animation:  return "Animation";
        case NodeKind::Gui:        return kGuiClassNames[(int)n->gui.type];
        case NodeKind::Camera:     return "Camera";
        case NodeKind::Sound:      return "Sound";
        case NodeKind::SoundGroup: return "SoundGroup";
        case NodeKind::SoundEffect: return SoundFx::kClassNames[(int)n->soundFx.type];
        case NodeKind::Attachment: return n->bone ? "Bone" : "Attachment";
        case NodeKind::FluidSystem:  return "FluidSystem";
        case NodeKind::FluidEmitter: return "FluidEmitter";
        case NodeKind::Mover:        return kMoverClassNames[(int)n->mover.type];
        case NodeKind::Constraint:
            if (n->legacyJoint) return n->legacyJoint == 2 ? "Motor6D" : n->legacyJoint == 3 ? "Motor" : "Weld";
            return kConstraintClassNames[std::clamp((int)n->constraintType, 0, kConstraintTypeCount - 1)];
        default:
            if (isFluidVolume(n)) return "FluidVolume";
            if (n->isSpawnLocation()) return "SpawnLocation";
            if (Vehicles::isVehicleSeat(n)) return "VehicleSeat";
            if (Player::isSeat(n)) return "Seat";
            return n->primitiveType == PrimitiveType::Mesh ? "MeshPart" : "Part";
    }
}

bool isA(lua_State* L, const SceneNode* n, const std::string& cls) {
    if (cls == "Instance") return true;
    std::string mine = className(L, n);
    if (cls == mine) return true;
    if (const StandIns::Class* c = standIn(n)) {
        for (const char* parent : c->isA)
            if (cls == parent) return true;
        if (c->base == StandIns::Base::Model) return false;   // (a Configuration isn't a Model)
        if (c->base == StandIns::Base::Part && cls == "Part") return false;   // (a MeshPart isn't a Part)
    }
    if (n->kind == NodeKind::Remote && !n->remoteFunction && cls == "BaseRemoteEvent") return true;
    if (n->kind == NodeKind::Part && (cls == "BasePart" || cls == "Part" || cls == "PVInstance")) return true;
    if (n->kind == NodeKind::Model && (cls == "Model" || cls == "Folder" || cls == "PVInstance")) return true;
    if (n->isClickDetector() && cls == "ClickDetector") return true;   // (a DragDetector is one too)
    if (n->kind == NodeKind::Model && cls == "WorldRoot" && mine == "WorldModel") return true;
    // Folders standing in for Roblox's player containers (from an older import, without a class).
    if (n->kind == NodeKind::Model && n->name == cls &&
        (cls == "StarterPlayerScripts" || cls == "StarterCharacterScripts" || cls == "PlayerScripts")) return true;
    if (n->kind == NodeKind::Script && (cls == "LuaSourceContainer" || (cls == "BaseScript" && !n->isModule) ||
                                        (cls == "Script" && n->isLocal))) return true;   // LocalScript is a Script
    if (n->kind == NodeKind::Light && cls == "Light") return true;
    if (n->isBone() && cls == "Attachment") return true;   // a Bone is an Attachment
    if (n->isPostEffect() && cls == "PostEffect") return true;
    if (n->kind == NodeKind::Constraint && n->legacyJoint)   // Weld / Motor / Motor6D are JointInstances
        return cls == "JointInstance" || (n->legacyJoint == 2 && cls == "Motor") ||
               (n->legacyJoint == 1 && (cls == "ManualWeld" || cls == "Snap"));
    if (n->kind == NodeKind::Constraint && cls == "Constraint") return !joinsParts(n->constraintType);   // (not Weld/NoCollision, like Roblox)
    if (n->isMover() && cls == (isBodyMover(n->mover.type) ? "BodyMover" : "Constraint")) return true;
    if (n->kind == NodeKind::Tool && cls == "BackpackItem") return true;
    if (n->kind == NodeKind::Value && cls == "ValueBase") return true;
    if (n->kind == NodeKind::Decal && cls == "FaceInstance") return true;
    if (n->isSoundEffect() && cls == "SoundEffect") return true;
    if (n->isGui()) {
        if (cls == "GuiBase" || (!isGuiModifier(n->gui.type) && cls == "GuiBase2d")) return true;
        if (n->gui.type == GuiType::ScreenGui && (cls == "LayerCollector" || cls == "BasePlayerGui")) return true;
        if (isGuiLayer(n->gui.type) && cls == "LayerCollector") return true;
        if (n->gui.type == GuiType::SurfaceGui && cls == "SurfaceGuiBase") return true;
        if (n->isGuiObject() && cls == "GuiObject") return true;
        if (n->isGuiButton() && cls == "GuiButton") return true;
        if (isGuiModifier(n->gui.type) && cls == "UIComponent") return true;
        if (isGuiLayout(n->gui.type) && (cls == "UIGridStyleLayout" || cls == "UILayout")) return true;
        if (n->gui.type == GuiType::UIAspectRatioConstraint && cls == "UIConstraint") return true;
    }
    return false;
}

// Rotation-only matrix from Euler degrees (same order as Transform::matrix).
glm::mat4 rotationMatrix(const glm::vec3& deg) {
    glm::mat4 m(1.0f);
    m = glm::rotate(m, glm::radians(deg.z), {0, 0, 1});
    m = glm::rotate(m, glm::radians(deg.y), {0, 1, 0});
    m = glm::rotate(m, glm::radians(deg.x), {1, 0, 0});
    return m;
}

glm::vec3 worldPosition(const SceneNode* n) { return glm::vec3(n->worldMatrix()[3]); }

void setWorldPosition(lua_State* L, SceneNode* n, const glm::vec3& p) {
    // Moving the character's HumanoidRootPart teleports the whole character.
    if (n->parent && hasHumanoid(L, n->parent) && n->name == "HumanoidRootPart") {
        n->parent->transform.position += p - worldPosition(n);
        return;
    }
    glm::vec3 local = p;
    if (n->parent) local = glm::vec3(glm::inverse(n->parentFrame()) * glm::vec4(p, 1.0f));
    n->transform.position = local;
}

glm::mat4 getCFrame(const SceneNode* n) {
    glm::mat4 m = rotationMatrix(n->transform.rotation);
    m[3] = glm::vec4(worldPosition(n), 1.0f);
    return m;
}

void setCFrame(lua_State* L, SceneNode* n, const glm::mat4& cf) {
    glm::mat3 r(cf);
    for (int i = 0; i < 3; ++i) r[i] = glm::normalize(r[i]);
    float z, y, x;
    glm::extractEulerAngleZYX(glm::mat4(r), z, y, x);
    n->transform.rotation = glm::degrees(glm::vec3(x, y, z));
    setWorldPosition(L, n, glm::vec3(cf[3]));
}

// ===========================================================================
// Instance methods
// ===========================================================================

// A PlayerGui shows the StarterGui's things too (they're on that player's screen), so
// looking something up in it that isn't there looks in StarterGui next.
SceneNode* starterFallback(lua_State* L, SceneNode* n, const std::string& name, bool recursive) {
    if (!ScriptEngine::isPlayerGui(n)) return nullptr;
    SceneNode* s = E(L)->starterGui();
    return s ? s->findChild(name, recursive) : nullptr;
}

int m_FindFirstChild(lua_State* L) {
    SceneNode* n = LuaApi::checkNode(L, 1);
    std::string name = luaL_checkstring(L, 2);
    bool recursive = lua_toboolean(L, 3);
    if (name == "Humanoid" && hasHumanoid(L, n)) { LuaApi::pushHumanoid(L, n->id); return 1; }
    SceneNode* c = n->findChild(name, recursive);
    if (!c) c = starterFallback(L, n, name, recursive);
    LuaApi::pushInstance(L, c ? c->id : 0);
    return 1;
}

int m_FindFirstChildOfClass(lua_State* L) {
    SceneNode* n = LuaApi::checkNode(L, 1);
    std::string cls = luaL_checkstring(L, 2);
    if (cls == "Humanoid" && hasHumanoid(L, n)) { LuaApi::pushHumanoid(L, n->id); return 1; }
    for (auto& c : n->children)
        if (!c->internal && isA(L, c.get(), cls)) { LuaApi::pushInstance(L, c->id); return 1; }
    lua_pushnil(L);
    return 1;
}

int m_FindFirstChildWhichIsA(lua_State* L) {
    SceneNode* n = LuaApi::checkNode(L, 1);
    const std::string cls = luaL_checkstring(L, 2);
    const bool recursive = lua_toboolean(L, 3);
    auto search = [&](auto&& self, SceneNode* parent) -> SceneNode* {
        for (auto& child : parent->children) {
            if (child->internal) continue;
            if (isA(L, child.get(), cls)) return child.get();
            if (recursive) if (SceneNode* found = self(self, child.get())) return found;
        }
        return nullptr;
    };
    if (cls == "Humanoid" && hasHumanoid(L, n)) { LuaApi::pushHumanoid(L, n->id); return 1; }
    SceneNode* found = search(search, n);
    LuaApi::pushInstance(L, found ? found->id : 0);
    return 1;
}

int m_FindFirstAncestor(lua_State* L) {
    SceneNode* n = LuaApi::checkNode(L, 1);
    const std::string name = luaL_checkstring(L, 2);
    for (SceneNode* p = n->parent; p; p = p->parent) {
        if (p->name == name) { LuaApi::pushInstance(L, p->id); return 1; }
    }
    lua_pushnil(L);
    return 1;
}

int m_FindFirstAncestorOfClass(lua_State* L) {
    SceneNode* n = LuaApi::checkNode(L, 1);
    const std::string cls = luaL_checkstring(L, 2);
    for (SceneNode* p = n->parent; p; p = p->parent) {
        if (isA(L, p, cls)) { LuaApi::pushInstance(L, p->id); return 1; }
    }
    lua_pushnil(L);
    return 1;
}

int m_FindFirstAncestorWhichIsA(lua_State* L) {
    return m_FindFirstAncestorOfClass(L);
}

int m_WaitForChild(lua_State* L) {
    SceneNode* n = LuaApi::checkNode(L, 1);
    std::string name = luaL_checkstring(L, 2);
    if (name == "Humanoid" && hasHumanoid(L, n)) { LuaApi::pushHumanoid(L, n->id); return 1; }
    SceneNode* c = n->findChild(name);
    if (!c) c = starterFallback(L, n, name, false);
    if (!c) return luaL_error(L, "'%s' has no child called '%s'", n->name.c_str(), name.c_str());
    LuaApi::pushInstance(L, c->id);
    return 1;
}

int m_GetChildren(lua_State* L) {
    SceneNode* n = LuaApi::checkNode(L, 1);
    lua_newtable(L);
    int i = 1;
    for (auto& c : n->children) {
        if (c->internal) continue;
        LuaApi::pushInstance(L, c->id);
        lua_rawseti(L, -2, i++);
    }
    // A character's Humanoid is one of its children, like Roblox's (it isn't a scene object here).
    if (n->kind == NodeKind::Model && hasHumanoid(L, n)) { LuaApi::pushHumanoid(L, n->id); lua_rawseti(L, -2, i++); }
    if (ScriptEngine::isPlayerGui(n))   // (and the StarterGui's, also on that screen)
        if (SceneNode* s = E(L)->starterGui())
            for (auto& c : s->children) {
                if (c->internal || n->findChild(c->name)) continue;
                LuaApi::pushInstance(L, c->id);
                lua_rawseti(L, -2, i++);
            }
    return 1;
}

void collectDescendants(lua_State* L, SceneNode* n, int& i) {
    if (n->kind == NodeKind::Model && hasHumanoid(L, n)) { LuaApi::pushHumanoid(L, n->id); lua_rawseti(L, -2, i++); }
    for (auto& c : n->children) {
        if (c->internal) continue;
        LuaApi::pushInstance(L, c->id);
        lua_rawseti(L, -2, i++);
        collectDescendants(L, c.get(), i);
    }
}
int m_GetDescendants(lua_State* L) {
    SceneNode* n = LuaApi::checkNode(L, 1);
    lua_newtable(L);
    int i = 1;
    collectDescendants(L, n, i);
    return 1;
}

int m_Destroy(lua_State* L) {
    SceneNode* n = LuaApi::checkNode(L, 1);
    std::string err;
    if (!E(L)->destroy(n, err)) return luaL_error(L, "%s", err.c_str());
    return 0;
}

// part:GetTouchingParts(): what touches it right now (characters' body parts, held tools,
// loose parts bumping into it).
int m_GetTouchingParts(lua_State* L) {
    SceneNode* n = LuaApi::checkNode(L, 1);
    lua_newtable(L);
    const Physics* ph = E(L)->physics();
    if (!ph) return 1;
    int i = 1;
    for (uint64_t id : ph->touching(n->id))
        if (E(L)->scene()->findById(id)) { LuaApi::pushInstance(L, id); lua_rawseti(L, -2, i++); }
    return 1;
}

int m_ClearAllChildren(lua_State* L) {
    SceneNode* n = LuaApi::checkNode(L, 1);
    std::vector<SceneNode*> kids;
    for (auto& c : n->children) if (!c->internal) kids.push_back(c.get());
    std::string err;
    for (auto* k : kids) E(L)->destroy(k, err);
    return 0;
}

int m_Clone(lua_State* L) {
    SceneNode* n = LuaApi::checkNode(L, 1);
    if (isCharacterRoot(L, n) || n == E(L)->scene()->root())
        return luaL_error(L, "You can't Clone %s", n->name.c_str());
    SceneNode* copy = E(L)->adopt(Serializer::clone(*n));
    LuaApi::pushInstance(L, copy->id);
    return 1;
}

// part:ApplyImpulse(Vector3) / part:ApplyAngularImpulse(Vector3)
float partMass(const SceneNode* n) {
    glm::vec3 s(glm::length(glm::vec3(n->worldMatrix()[0])), glm::length(glm::vec3(n->worldMatrix()[1])),
                glm::length(glm::vec3(n->worldMatrix()[2])));
    float d = Physics::densityOf(n);
    return std::max(0.001f, d * s.x * s.y * s.z);
}
int m_ApplyImpulse(lua_State* L) {
    SceneNode* n = LuaApi::checkNode(L, 1);
    if (!n->isPart()) return 0;
    n->velocity += LuaApi::checkVector3(L, 2) / partMass(n);
    n->sleepTime = 0;
    return 0;
}
// part:Shatter([point], [force]): break it into loose pieces (smaller ones round
// `point`, thrown away from it). Returns the pieces. Only the host / a server script
// breaks things (the pieces are ordinary parts, so everyone gets them).
int m_Shatter(lua_State* L) {
    SceneNode* n = LuaApi::checkNode(L, 1);
    Scene& scene = *E(L)->scene();
    glm::vec3 at = n->isPart() ? glm::vec3(n->worldMatrix()[3]) : glm::vec3(0.0f);
    if (glm::vec3* v = LuaApi::toVector3(L, 2)) at = *v;
    const float force = lua_isnumber(L, 3) ? (float)lua_tonumber(L, 3) : 0.6f;
    const std::vector<SceneNode*> made = Shatter::breakPart(scene, n, at, force);
    lua_createtable(L, (int)made.size(), 0);
    for (size_t i = 0; i < made.size(); ++i) {
        LuaApi::pushInstance(L, made[i]->id);
        lua_rawseti(L, -2, (lua_Integer)i + 1);
    }
    return 1;
}
// part:Slice(point, normal, [push]): cut it in two along the flat surface through
// `point` facing `normal` (a sword's swing, a saw). Returns the two halves, the one on
// the normal's side first (it comes loose and is pushed away at `push` studs / second),
// or an empty table if it can't be cut there. The halves keep the part's real shape.
// Only the host / a server script cuts things (the halves are ordinary parts).
int m_Slice(lua_State* L) {
    SceneNode* n = LuaApi::checkNode(L, 1);
    Scene& scene = *E(L)->scene();
    const glm::vec3 at = LuaApi::checkVector3(L, 2);
    const glm::vec3 normal = LuaApi::checkVector3(L, 3);
    const float push = lua_isnumber(L, 4) ? std::clamp((float)lua_tonumber(L, 4), 0.0f, 200.0f) : 2.0f;
    const std::vector<SceneNode*> made = Slice::part(scene, n, at, normal, push);
    lua_createtable(L, (int)made.size(), 0);
    for (size_t i = 0; i < made.size(); ++i) {
        LuaApi::pushInstance(L, made[i]->id);
        lua_rawseti(L, -2, (lua_Integer)i + 1);
    }
    return 1;
}
// part:Poke(point, velocity, [radius]): hit or tug a Soft part there (SoftBody.h): the
// surface within `radius` studs of the point is shoved at `velocity` studs a second, and
// the part wobbles. Returns false if the part isn't soft.
int m_Poke(lua_State* L) {
    SceneNode* n = LuaApi::checkNode(L, 1);
    Scene& scene = *E(L)->scene();
    const glm::vec3 at = LuaApi::checkVector3(L, 2);
    glm::vec3 velocity = LuaApi::checkVector3(L, 3);
    const float speed = glm::length(velocity);
    if (speed > 400.0f) velocity *= 400.0f / speed;
    const float radius = lua_isnumber(L, 4) ? std::clamp((float)lua_tonumber(L, 4), 0.05f, 100.0f)
                                            : std::max(0.5f, glm::length(n->transform.scale) * 0.3f);
    lua_pushboolean(L, SoftBody::poke(scene, *n, at, velocity, radius));
    return 1;
}
int m_ApplyAngularImpulse(lua_State* L) {
    SceneNode* n = LuaApi::checkNode(L, 1);
    if (!n->isPart()) return 0;
    n->angularVelocity += LuaApi::checkVector3(L, 2) / partMass(n);
    n->sleepTime = 0;
    return 0;
}

// sound:Play() / sound:Stop()
void startSound(lua_State* L, SceneNode* n) {
    Audio::stop(n->audioHandle);
    bool in3d = n->parent && n->parent->isPart();
    glm::vec3 at = in3d ? glm::vec3(n->parent->worldMatrix()[3]) : glm::vec3(0.0f);
    Scene& scene = *E(L)->scene();
    const float volume = SoundMix::volume(scene, n);   // (times its SoundGroup's Volume)
    if (n->name != "Sound" && volume > 0.05f) Audio::caption(n->name, in3d ? &at : nullptr);   // (captions: "Thunder", "Door creaks")
    n->audioHandle = Audio::play(n->soundId, volume, n->pitch, n->looped, in3d ? &at : nullptr);
    SoundMix::apply(scene, n, n->audioHandle);          // its effects, and its group's
    if (!n->looped) scene.pushFx(FxEvent::Sound, at, volume, n->soundId, n->id, in3d);   // multiplayer
}
int m_Play(lua_State* L) {
    SceneNode* n = LuaApi::checkNode(L, 1);
    if (n->kind == NodeKind::Gui && n->gui.type == GuiType::VideoFrame) { n->gui.playing = true; return 0; }   // (a video)
    if (!n->isSound()) return luaL_error(L, "Play only works on Sound and VideoFrame objects");
    startSound(L, n);
    return 0;
}
int m_Stop(lua_State* L) {
    SceneNode* n = LuaApi::checkNode(L, 1);
    if (n->isSound()) { Audio::stop(n->audioHandle); n->audioHandle = 0; }
    return 0;
}

// character:BreakJoints() — kill the character violently.
int m_BreakJoints(lua_State* L) {
    SceneNode* n = LuaApi::checkNode(L, 1);
    if (hasHumanoid(L, n)) E(L)->scene()->killCharacter(n->id, 1.0f, glm::vec3(0, 4, 0));
    return 0;
}

int m_IsA(lua_State* L) {
    SceneNode* n = LuaApi::checkNode(L, 1);
    lua_pushboolean(L, isA(L, n, luaL_checkstring(L, 2)));
    return 1;
}

int m_IsDescendantOf(lua_State* L) {
    SceneNode* n = LuaApi::checkNode(L, 1);
    SceneNode* other = LuaApi::checkNode(L, 2);
    bool inside = other->isAncestorOf(n);
    // Like Roblox: what's in ReplicatedStorage, ServerScriptService, StarterGui... isn't in the
    // Workspace (here those folders sit at the top of the game, which is also `workspace`).
    Scene* scene = E(L)->scene();
    if (inside && other == scene->root())
        for (const SceneNode* p = n; p && p->parent; p = p->parent)
            if (scene->isServiceFolder(p)) { inside = false; break; }
    lua_pushboolean(L, inside);
    return 1;
}

int m_GetFullName(lua_State* L) {
    lua_pushstring(L, LuaApi::checkNode(L, 1)->fullName().c_str());
    return 1;
}

// Model.PrimaryPart: the part set as it (if it's still inside the model). A character
// without one goes by its HumanoidRootPart, like Roblox's.
SceneNode* primaryOf(lua_State* L, const SceneNode* n) {
    if (n->kind != NodeKind::Model) return nullptr;
    if (n->primaryPart)
        if (SceneNode* p = E(L)->resolve(n->primaryPart); p && p->isPart() && n->isAncestorOf(p)) return p;
    if (hasHumanoid(L, n))
        if (SceneNode* hrp = n->findChild("HumanoidRootPart"); hrp && hrp->isPart()) return hrp;
    return nullptr;
}
// Where something really is and which way it faces (no size), in world space.
glm::mat4 worldCFrame(const SceneNode* n) {
    glm::mat4 m = n->worldMatrix();
    for (int i = 0; i < 3; ++i) {
        const float len = glm::length(glm::vec3(m[i]));
        m[i] = len > 1e-8f ? m[i] / len : glm::vec4(i == 0, i == 1, i == 2, 0);
    }
    return m;
}
// A model's pivot is its PrimaryPart's CFrame when it has one (Roblox's rule), else its own.
glm::mat4 pivotOf(lua_State* L, const SceneNode* n) {
    if (SceneNode* pp = primaryOf(L, n)) return worldCFrame(pp);
    return getCFrame(n);
}
void pivotTo(lua_State* L, SceneNode* n, const glm::mat4& cf) {
    if (SceneNode* pp = primaryOf(L, n)) {   // move the model so its PrimaryPart lands on cf
        const glm::mat4 offset = glm::inverse(worldCFrame(n)) * worldCFrame(pp);
        setCFrame(L, n, cf * glm::inverse(offset));
        return;
    }
    setCFrame(L, n, cf);
}
int m_GetPivot(lua_State* L) {
    LuaApi::pushCFrame(L, pivotOf(L, LuaApi::checkNode(L, 1)));
    return 1;
}
int m_PivotTo(lua_State* L) {
    pivotTo(L, LuaApi::checkNode(L, 1), LuaApi::checkCFrame(L, 2));
    return 0;
}
// model:SetPrimaryPartCFrame(cf) / model:GetPrimaryPartCFrame() (the older names).
int m_SetPrimaryPartCFrame(lua_State* L) {
    SceneNode* n = LuaApi::checkNode(L, 1);
    if (!primaryOf(L, n)) return luaL_error(L, "%s has no PrimaryPart (set model.PrimaryPart first)", n->name.c_str());
    pivotTo(L, n, LuaApi::checkCFrame(L, 2));
    return 0;
}
int m_GetPrimaryPartCFrame(lua_State* L) {
    SceneNode* pp = primaryOf(L, LuaApi::checkNode(L, 1));
    if (!pp) { lua_pushnil(L); return 1; }
    LuaApi::pushCFrame(L, worldCFrame(pp));
    return 1;
}

// --- Attributes: obj:SetAttribute("Coins", 5), obj:GetAttribute("Coins") ---

void pushAttribute(lua_State* L, const Attribute& a) {
    switch (a.type) {
        case Attribute::Bool:    lua_pushboolean(L, a.b); break;
        case Attribute::Number:   // whole numbers come back as integers (5, not 5.0)
            if (a.n == std::floor(a.n) && std::fabs(a.n) < 9e15) lua_pushinteger(L, (lua_Integer)a.n);
            else lua_pushnumber(L, a.n);
            break;
        case Attribute::String:  lua_pushstring(L, a.s.c_str()); break;
        case Attribute::Vector3: LuaApi::pushVector3(L, a.v); break;
        case Attribute::Color3:  LuaApi::pushColor3(L, a.v); break;
    }
}

int m_GetAttribute(lua_State* L) {
    SceneNode* n = LuaApi::checkNode(L, 1);
    const Attribute* a = n->findAttribute(luaL_checkstring(L, 2));
    if (a) pushAttribute(L, *a); else lua_pushnil(L);
    return 1;
}

int m_GetAttributes(lua_State* L) {
    SceneNode* n = LuaApi::checkNode(L, 1);
    lua_newtable(L);
    const StandIns::Class* sc = standIn(n);   // (a stand-in's properties aren't attributes to scripts)
    for (const auto& a : n->attributes) {
        if (sc && (a.name == "RobloxClass" || StandIns::prop(sc, a.name.c_str()))) continue;
        if (a.name.rfind("__gb", 0) == 0) continue;   // (the engine's own notes: a Path2D's points...)
        pushAttribute(L, a);
        lua_setfield(L, -2, a.name.c_str());
    }
    return 1;
}

int m_SetAttribute(lua_State* L) {
    SceneNode* n = LuaApi::checkNode(L, 1);
    std::string name = luaL_checkstring(L, 2);
    if (name.empty() || name.size() > 100 || name.rfind("RBX", 0) == 0)
        return luaL_error(L, "'%s' can't be used as an attribute name", name.c_str());
    for (char c : name)
        if (!std::isalnum((unsigned char)c) && c != '_')
            return luaL_error(L, "Attribute names can only use letters, numbers and _ ('%s')", name.c_str());

    auto it = std::find_if(n->attributes.begin(), n->attributes.end(), [&](const Attribute& a) { return a.name == name; });
    if (lua_isnoneornil(L, 3)) {                 // SetAttribute(name, nil) removes it
        if (it == n->attributes.end()) return 0;
        n->attributes.erase(it);
        E(L)->fireAttributeChanged(n->id, name);
        refreshRobloxMeshProperty(L, n, name);
        return 0;
    }
    Attribute v;
    v.name = name;
    if (lua_type(L, 3) == LUA_TBOOLEAN)      { v.type = Attribute::Bool;   v.b = lua_toboolean(L, 3); }
    else if (lua_type(L, 3) == LUA_TNUMBER)  { v.type = Attribute::Number; v.n = lua_tonumber(L, 3); }
    else if (lua_type(L, 3) == LUA_TSTRING)  { v.type = Attribute::String; v.s = lua_tostring(L, 3); }
    else if (glm::vec3* p = LuaApi::toVector3(L, 3)) { v.type = Attribute::Vector3; v.v = *p; }
    else if (glm::vec3* c = LuaApi::toColor3(L, 3))  { v.type = Attribute::Color3;  v.v = *c; }
    else return luaL_error(L, "Attributes can hold true/false, numbers, text, Vector3 or Color3 (got %s)",
                           luaL_typename(L, 3));
    if (it != n->attributes.end()) {
        const Attribute& o = *it;
        bool same = o.type == v.type && o.b == v.b && o.n == v.n && o.s == v.s && o.v == v.v;
        *it = v;
        if (same) return 0;
    } else {
        n->attributes.push_back(v);
    }
    E(L)->fireAttributeChanged(n->id, name);
    refreshRobloxMeshProperty(L, n, name);
    return 0;
}

int m_GetAttributeChangedSignal(lua_State* L) {
    SceneNode* n = LuaApi::checkNode(L, 1);
    const char* name = luaL_checkstring(L, 2);
    lua_getfield(L, LUA_REGISTRYINDEX, "GB.attrSignal");
    LuaApi::pushSignal(L, SignalKind::AttributeChanged, n->id);
    lua_pushstring(L, name);
    lua_call(L, 2, 1);
    return 1;
}

// obj:GetPropertyChangedSignal("TextureId"): a property kept as an attribute has its own
// signal; anything else gets the object's Changed.
int m_GetPropertyChangedSignal(lua_State* L) {
    SceneNode* n = LuaApi::checkNode(L, 1);
    const std::string name = luaL_checkstring(L, 2);
    for (const Attribute& a : n->attributes)
        if (a.name == name) return m_GetAttributeChangedSignal(L);
    LuaApi::pushSignal(L, SignalKind::Changed, n->id);
    return 1;
}

// --- Tags: obj:AddTag("Enemy"), obj:HasTag("Enemy") ---

int m_HasTag(lua_State* L) {
    SceneNode* n = LuaApi::checkNode(L, 1);
    std::string tag = luaL_checkstring(L, 2);
    lua_pushboolean(L, std::find(n->tags.begin(), n->tags.end(), tag) != n->tags.end());
    return 1;
}
int m_AddTag(lua_State* L) {
    SceneNode* n = LuaApi::checkNode(L, 1);
    std::string tag = luaL_checkstring(L, 2);
    if (std::find(n->tags.begin(), n->tags.end(), tag) != n->tags.end()) return 0;
    n->tags.push_back(tag);
    E(L)->fireTag(true, n->id, tag);
    return 0;
}
int m_RemoveTag(lua_State* L) {
    SceneNode* n = LuaApi::checkNode(L, 1);
    std::string tag = luaL_checkstring(L, 2);
    auto it = std::find(n->tags.begin(), n->tags.end(), tag);
    if (it == n->tags.end()) return 0;
    n->tags.erase(it);
    E(L)->fireTag(false, n->id, tag);
    return 0;
}
int m_GetTags(lua_State* L) {
    SceneNode* n = LuaApi::checkNode(L, 1);
    lua_newtable(L);
    for (size_t i = 0; i < n->tags.size(); ++i) { lua_pushstring(L, n->tags[i].c_str()); lua_rawseti(L, -2, (int)i + 1); }
    return 1;
}

int m_LoadAnimation(lua_State* L);   // (with the animation code below)
int m_SetCoreGuiEnabled(lua_State* L);   // (with the Humanoid code below)
int m_SetCore(lua_State* L);
int m_GetCore(lua_State* L);
int m_GetCoreGuiEnabled(lua_State* L);
bool parsePriority(const char* s, Anim::Priority& out);

// river:ParentTo(workspace): the same as river.Parent = workspace.
int m_ParentTo(lua_State* L) {
    SceneNode* n = LuaApi::checkNode(L, 1);
    std::string err;
    if (!E(L)->setParent(n, LuaApi::checkNode(L, 2), err)) return luaL_error(L, "%s", err.c_str());
    return 0;
}

float massOf(const SceneNode* n);   // (below)
int m_GetMass(lua_State* L) {
    SceneNode* n = LuaApi::checkNode(L, 1);
    lua_pushnumber(L, n->isPart() ? massOf(n) : 0.0);
    return 1;
}

// --- workspace.Terrain ---------------------------------------------------------
// Hills you sculpt in Studio, or build from a script. Materials are names
// ("Grass", Enum.Material.Rock...); "Air" digs instead of filling.
Terrain& terrainOf(lua_State* L) {
    LuaApi::checkNode(L, 1);   // (called as workspace.Terrain:Something)
    return E(L)->scene()->terrain();
}
// The material argument at `idx`: false means "Air" (dig out).
bool terrainMaterialArg(lua_State* L, int idx, TerrainMaterial& m) {
    m = TerrainMaterial::Grass;
    if (lua_isnoneornil(L, idx)) return true;
    const std::string name = luaL_checkstring(L, idx);
    if (name == "Air") return false;
    if (name == "Water") luaL_error(L, "Terrain can't be water here: use a part called Water (it gets waves and swimming)");
    if (!Terrain::parseMaterial(name, m))
        luaL_error(L, "Unknown terrain material '%s' (try Grass, Dirt, Sand, Rock, Snow, Mud or Air)", name.c_str());
    return true;
}
// No terrain yet? Start a flat one under the first thing a script fills.
void terrainReady(Terrain& t, float bottom, TerrainMaterial m) {
    if (t.empty()) t.create(128, Terrain::kDefaultCell, bottom, m);
}
int t_FillBlock(lua_State* L) {
    Terrain& t = terrainOf(L);
    const glm::mat4 cf = LuaApi::checkCFrame(L, 2);
    const glm::vec3 size = glm::abs(LuaApi::checkVector3(L, 3));
    TerrainMaterial m;
    const bool fill = terrainMaterialArg(L, 4, m);
    // (a turned block fills the box around it)
    glm::vec3 mn(1e30f), mx(-1e30f);
    for (int i = 0; i < 8; ++i) {
        glm::vec3 c((i & 1) ? 0.5f : -0.5f, (i & 2) ? 0.5f : -0.5f, (i & 4) ? 0.5f : -0.5f);
        glm::vec3 w = glm::vec3(cf * glm::vec4(c * size, 1.0f));
        mn = glm::min(mn, w);
        mx = glm::max(mx, w);
    }
    if (fill) { terrainReady(t, mn.y, m); t.fillBox(mn, mx, m); }
    else t.digBox(mn, mx);
    return 0;
}
int t_FillBall(lua_State* L) {
    Terrain& t = terrainOf(L);
    const glm::vec3 c = LuaApi::checkVector3(L, 2);
    const float r = (float)luaL_checknumber(L, 3);
    TerrainMaterial m;
    if (terrainMaterialArg(L, 4, m)) { terrainReady(t, c.y - r, m); t.fillBall(c, r, m); }
    else t.digBall(c, r);
    return 0;
}
int t_Clear(lua_State* L) { terrainOf(L).clear(); return 0; }
// Terrain:Generate(seed, hills, size, style): new land. hills 0..1, size in studs across,
// style "Hills" (the default), "Mountains", "Islands", "Canyons", "Dunes" or "Plains".
int t_Generate(lua_State* L) {
    Terrain& t = terrainOf(L);
    const uint32_t seed = (uint32_t)luaL_optinteger(L, 2, 1);
    const float hills = (float)luaL_optnumber(L, 3, 0.5);
    const float size = (float)luaL_optnumber(L, 4, 512.0);
    TerrainStyle style = TerrainStyle::Hills;
    if (!lua_isnoneornil(L, 5)) {
        std::string name = luaL_checkstring(L, 5);
        if (const size_t dot = name.rfind('.'); dot != std::string::npos) name = name.substr(dot + 1);
        bool found = false;
        for (int i = 0; i < kTerrainStyleCount; ++i) {
            const std::string want = kTerrainStyleNames[i];
            if (name.size() == want.size() &&
                std::equal(name.begin(), name.end(), want.begin(), [](char a, char b) { return std::tolower((unsigned char)a) == std::tolower((unsigned char)b); })) {
                style = (TerrainStyle)i;
                found = true;
            }
        }
        if (!found) return luaL_error(L, "'%s' isn't a kind of land (Hills, Mountains, Islands, Canyons, Dunes or Plains)", name.c_str());
    }
    t.generateStyle(style, (int)(size / Terrain::kDefaultCell), Terrain::kDefaultCell, seed, hills);
    return 0;
}
// Terrain:Erode(amount, position, radius): years of rain carving gullies (amount 0..1).
// With a position and radius, only there.
int t_Erode(lua_State* L) {
    Terrain& t = terrainOf(L);
    const float amount = std::clamp((float)luaL_optnumber(L, 2, 0.35), 0.0f, 1.0f);
    glm::vec2 at(0.0f);
    float r = 0.0f;
    if (!lua_isnoneornil(L, 3)) {
        const glm::vec3 p = LuaApi::checkVector3(L, 3);
        at = glm::vec2(p.x, p.z);
        r = std::max(0.5f, (float)luaL_optnumber(L, 4, 16.0));
    }
    static uint32_t seed = 1;
    t.erode(amount, ++seed, at, r);
    return 0;
}
// Terrain:AutoPaint(): paint the ground by its shape (rock cliffs, snowy peaks, beaches...).
int t_AutoPaint(lua_State* L) { terrainOf(L).autoPaint(); return 0; }
// Terrain:GetHeight(x, z) or (position): the ground height there, or nil off the edge.
int t_GetHeight(lua_State* L) {
    Terrain& t = terrainOf(L);
    float x, z;
    if (lua_isnumber(L, 2)) { x = (float)lua_tonumber(L, 2); z = (float)luaL_checknumber(L, 3); }
    else { glm::vec3 p = LuaApi::checkVector3(L, 2); x = p.x; z = p.z; }
    float h;
    if (!t.heightAt(x, z, h)) return 0;
    lua_pushnumber(L, h);
    return 1;
}
int t_GetMaterial(lua_State* L) {
    Terrain& t = terrainOf(L);
    const glm::vec3 p = LuaApi::checkVector3(L, 2);
    float h;
    if (!t.heightAt(p.x, p.z, h)) { lua_pushstring(L, "Air"); return 1; }
    lua_pushstring(L, kTerrainMaterialNames[(int)t.materialAt(p.x, p.z)]);
    return 1;
}
// Terrain:Sculpt(brush, position, radius, strength, material): one dab of a Studio
// brush. brush = "Raise", "Lower", "Smooth", "Flatten", "Paint" or "Erode".
int t_Sculpt(lua_State* L) {
    Terrain& t = terrainOf(L);
    const std::string b = luaL_checkstring(L, 2);
    const glm::vec3 p = LuaApi::checkVector3(L, 3);
    const float r = (float)luaL_checknumber(L, 4);
    const float strength = (float)luaL_optnumber(L, 5, 1.0);
    TerrainMaterial m;
    terrainMaterialArg(L, 6, m);
    Terrain::Brush brush;
    if (b == "Raise") brush = Terrain::Brush::Raise;
    else if (b == "Lower") brush = Terrain::Brush::Lower;
    else if (b == "Smooth") brush = Terrain::Brush::Smooth;
    else if (b == "Flatten") brush = Terrain::Brush::Flatten;
    else if (b == "Paint") brush = Terrain::Brush::Paint;
    else if (b == "Erode") brush = Terrain::Brush::Erode;
    else return luaL_error(L, "Unknown brush '%s' (try Raise, Lower, Smooth, Flatten, Paint or Erode)", b.c_str());
    t.brush(brush, p, r, strength, m);
    return 0;
}
const luaL_Reg kTerrainMethods[] = {
    {"FillBlock", t_FillBlock}, {"FillBall", t_FillBall}, {"Clear", t_Clear}, {"Generate", t_Generate},
    {"Erode", t_Erode}, {"AutoPaint", t_AutoPaint},
    {"GetHeight", t_GetHeight}, {"GetMaterial", t_GetMaterial}, {"Sculpt", t_Sculpt},
    {nullptr, nullptr}};

const luaL_Reg kMethods[] = {
    {"FindFirstChild", m_FindFirstChild}, {"FindFirstChildOfClass", m_FindFirstChildOfClass},
    {"FindFirstChildWhichIsA", m_FindFirstChildWhichIsA},
    {"FindFirstAncestor", m_FindFirstAncestor}, {"FindFirstAncestorOfClass", m_FindFirstAncestorOfClass},
    {"FindFirstAncestorWhichIsA", m_FindFirstAncestorWhichIsA},
    {"WaitForChild", m_WaitForChild}, {"GetChildren", m_GetChildren},
    {"GetDescendants", m_GetDescendants}, {"Destroy", m_Destroy}, {"Remove", m_Destroy}, {"ParentTo", m_ParentTo},
    {"ClearAllChildren", m_ClearAllChildren}, {"Clone", m_Clone}, {"IsA", m_IsA},
    {"IsDescendantOf", m_IsDescendantOf}, {"GetFullName", m_GetFullName},
    {"GetPivot", m_GetPivot}, {"PivotTo", m_PivotTo}, {"BreakJoints", m_BreakJoints},
    {"SetPrimaryPartCFrame", m_SetPrimaryPartCFrame}, {"GetPrimaryPartCFrame", m_GetPrimaryPartCFrame},
    {"Play", m_Play}, {"Stop", m_Stop},
    {"ApplyImpulse", m_ApplyImpulse}, {"ApplyAngularImpulse", m_ApplyAngularImpulse}, {"Shatter", m_Shatter}, {"Slice", m_Slice}, {"Poke", m_Poke},
    {"GetAttribute", m_GetAttribute}, {"SetAttribute", m_SetAttribute}, {"GetAttributes", m_GetAttributes},
    {"GetAttributeChangedSignal", m_GetAttributeChangedSignal},
    {"HasTag", m_HasTag}, {"AddTag", m_AddTag}, {"RemoveTag", m_RemoveTag}, {"GetTags", m_GetTags},
    {"LoadAnimation", m_LoadAnimation}, {"GetMass", m_GetMass},
    {"SetCoreGuiEnabled", m_SetCoreGuiEnabled}, {"GetCoreGuiEnabled", m_GetCoreGuiEnabled},
    {"SetCore", m_SetCore}, {"GetCore", m_GetCore},
    {nullptr, nullptr}};

// ===========================================================================
// Instance properties
// ===========================================================================

// --- Game UI properties (ScreenGui, Frame, TextLabel, TextButton, ImageLabel...) ---

const char* alignName(int a, bool x) { return a == 0 ? (x ? "Left" : "Top") : a == 2 ? (x ? "Right" : "Bottom") : "Center"; }
int parseAlign(const char* s) {
    if (is(s, "Left") || is(s, "Top")) return 0;
    if (is(s, "Right") || is(s, "Bottom")) return 2;
    return 1;
}
// UICorner's own corners: TopLeft, TopRight, BottomRight, BottomLeft (-1 if `k` isn't one).
int cornerIndex(const char* k) {
    if (is(k, "TopLeft")) return 0;
    if (is(k, "TopRight")) return 1;
    if (is(k, "BottomRight")) return 2;
    if (is(k, "BottomLeft")) return 3;
    return -1;
}
bool hasText(const SceneNode* n) { return guiHasText(n->gui.type); }

// TextBox methods.
int box_CaptureFocus(lua_State* L) { GameGui::focus(LuaApi::checkNode(L, 1)->id); return 0; }
int box_ReleaseFocus(lua_State* L) {
    if (GameGui::focused() == LuaApi::checkNode(L, 1)->id) GameGui::focus(0, lua_toboolean(L, 2));
    return 0;
}
int video_Pause(lua_State* L) { LuaApi::checkNode(L, 1)->gui.playing = false; return 0; }
int box_IsFocused(lua_State* L) { lua_pushboolean(L, GameGui::focused() == LuaApi::checkNode(L, 1)->id); return 1; }
int gui_ApplyLayout(lua_State* L) { (void)L; GameGui::refresh(*E(L)->scene()); return 0; }

// Layout enums: FillDirection, HorizontalAlignment, VerticalAlignment, ScrollingDirection, AutomaticSize.
const char* hAlignName(int a) { return a == 1 ? "Center" : a == 2 ? "Right" : "Left"; }
const char* vAlignName(int a) { return a == 1 ? "Center" : a == 2 ? "Bottom" : "Top"; }
const char* axesName(int a) { return a == 1 ? "X" : a == 2 ? "Y" : a == 3 ? "XY" : "None"; }
int parseAxes(const char* s) { return is(s, "X") ? 1 : is(s, "Y") ? 2 : is(s, "XY") ? 3 : 0; }
void pushUDimOf(lua_State* L, const UDim2& u, bool y) { LuaApi::pushUDim(L, y ? u.ys : u.xs, y ? u.yo : u.xo); }
bool hasImage(const SceneNode* n) { return n->gui.type == GuiType::ImageLabel || n->gui.type == GuiType::ImageButton; }

// ScaleType names (GuiProps::scaleType).
const char* const kScaleTypes[] = {"Stretch", "Slice", "Tile", "Fit", "Crop"};
std::string enumName(lua_State* L, int idx);   // (with the Camera code below)
int parseScaleType(lua_State* L, int idx) {
    const std::string v = enumName(L, idx);
    for (int i = 0; i < 5; ++i) if (v == kScaleTypes[i]) return i;
    return 0;
}
// SliceCenter is a Rect (a Lua value from LuauLibs: Min, Max).
void pushRect(lua_State* L, const glm::vec4& r) {
    lua_getglobal(L, "Rect");
    if (lua_istable(L, -1)) lua_getfield(L, -1, "new");
    else lua_pushnil(L);
    lua_remove(L, -2);
    if (!lua_isfunction(L, -1)) return;   // (nil)
    for (int i = 0; i < 4; ++i) lua_pushnumber(L, r[i]);
    lua_call(L, 4, 1);
}
glm::vec4 checkRect(lua_State* L, int idx) {
    luaL_checktype(L, idx, LUA_TTABLE);
    lua_getfield(L, idx, "Min");
    lua_getfield(L, idx, "Max");
    const glm::vec2 lo = LuaApi::checkVector2(L, -2), hi = LuaApi::checkVector2(L, -1);
    lua_pop(L, 2);
    return {lo.x, lo.y, hi.x, hi.y};
}

// ---- Movers: BodyVelocity, BodyGyro... and LinearVelocity, AlignPosition... -------
// (Old scripts often wrote these in lower case: bv.velocity, bg.cframe, bf.force.)
bool ieq(const char* a, const char* b) {
    for (; *a && *b; ++a, ++b)
        if (std::tolower((unsigned char)*a) != std::tolower((unsigned char)*b)) return false;
    return *a == *b;
}
float finite(float v) { return std::clamp(v, -1e30f, 1e30f); }   // (math.huge -> very big; saves can't hold infinity)
glm::vec3 finite(glm::vec3 v) { for (int i = 0; i < 3; ++i) v[i] = finite(v[i]); return v; }

bool moverIndex(lua_State* L, SceneNode* n, const char* k) {
    const MoverProps& m = n->mover;
    const MoverType t = m.type;
    const bool classic = isBodyMover(t);
    if (ieq(k, "Enabled")) { lua_pushboolean(L, n->enabled); return true; }
    if (!classic && ieq(k, "Attachment0")) { LuaApi::pushInstance(L, n->ref0); return true; }
    if (!classic && ieq(k, "Attachment1")) { LuaApi::pushInstance(L, n->ref1); return true; }
    if (!classic && ieq(k, "Active")) { lua_pushboolean(L, n->enabled); return true; }
    auto v3 = [&](const glm::vec3& v) { LuaApi::pushVector3(L, v); return true; };
    auto num = [&](float v) { lua_pushnumber(L, v); return true; };
    switch (t) {
        case MoverType::BodyVelocity:
            if (ieq(k, "Velocity")) return v3(m.value);
            if (ieq(k, "MaxForce")) return v3(m.maxAxes);
            if (ieq(k, "P")) return num(m.p);
            break;
        case MoverType::BodyPosition:
            if (ieq(k, "Position")) return v3(m.value);
            if (ieq(k, "MaxForce")) return v3(m.maxAxes);
            if (ieq(k, "P")) return num(m.p);
            if (ieq(k, "D")) return num(m.d);
            break;
        case MoverType::BodyGyro:
            if (ieq(k, "CFrame")) { LuaApi::pushCFrame(L, rotationMatrix(m.rotation)); return true; }
            if (ieq(k, "MaxTorque")) return v3(m.maxAxes);
            if (ieq(k, "P")) return num(m.p);
            if (ieq(k, "D")) return num(m.d);
            break;
        case MoverType::BodyAngularVelocity:
            if (ieq(k, "AngularVelocity")) return v3(m.value);
            if (ieq(k, "MaxTorque")) return v3(m.maxAxes);
            if (ieq(k, "P")) return num(m.p);
            break;
        case MoverType::BodyThrust:
            if (ieq(k, "Force")) return v3(m.value);
            if (ieq(k, "Location")) return v3(m.location);
            break;
        case MoverType::BodyForce:
            if (ieq(k, "Force")) return v3(m.value);
            break;
        case MoverType::LinearVelocity:
            if (ieq(k, "VectorVelocity")) return v3(m.value);
            if (ieq(k, "MaxForce")) return num(m.maxForce);
            if (ieq(k, "VelocityConstraintMode")) { lua_pushstring(L, "Vector"); return true; }
            break;
        case MoverType::AlignPosition:
            if (ieq(k, "Position")) return v3(m.value);
            if (ieq(k, "MaxForce")) return num(m.maxForce);
            if (ieq(k, "MaxVelocity")) return num(m.maxVelocity > 0 ? m.maxVelocity : 1e30f);
            if (ieq(k, "Responsiveness")) return num(m.responsiveness);
            if (ieq(k, "RigidityEnabled")) { lua_pushboolean(L, m.rigid); return true; }
            if (ieq(k, "Mode")) { lua_pushstring(L, n->ref1 ? "TwoAttachment" : "OneAttachment"); return true; }
            break;
        case MoverType::AlignOrientation:
            if (ieq(k, "CFrame")) { LuaApi::pushCFrame(L, rotationMatrix(m.rotation)); return true; }
            if (ieq(k, "MaxTorque")) return num(m.maxForce);
            if (ieq(k, "MaxAngularVelocity")) return num(m.maxVelocity > 0 ? m.maxVelocity : 1e30f);
            if (ieq(k, "Responsiveness")) return num(m.responsiveness);
            if (ieq(k, "RigidityEnabled")) { lua_pushboolean(L, m.rigid); return true; }
            if (ieq(k, "Mode")) { lua_pushstring(L, n->ref1 ? "TwoAttachment" : "OneAttachment"); return true; }
            break;
        case MoverType::AngularVelocity:
            if (ieq(k, "AngularVelocity")) return v3(m.value);
            if (ieq(k, "MaxTorque")) return num(m.maxForce);
            break;
        case MoverType::VectorForce:
            if (ieq(k, "Force")) return v3(m.value);
            if (ieq(k, "ApplyAtCenterOfMass")) { lua_pushboolean(L, m.atCenterOfMass); return true; }
            break;
        case MoverType::Torque:
            if (ieq(k, "Torque")) return v3(m.value);
            break;
    }
    if (!classic && ieq(k, "RelativeTo")) { lua_pushstring(L, m.relativeToAttachment ? "Attachment0" : "World"); return true; }
    return false;
}

bool moverNewIndex(lua_State* L, SceneNode* n, const char* k) {
    MoverProps& m = n->mover;
    const MoverType t = m.type;
    const bool classic = isBodyMover(t);
    auto v3 = [&]() { return finite(LuaApi::checkVector3(L, 3)); };
    auto num = [&]() { return finite((float)luaL_checknumber(L, 3)); };
    auto rot = [&]() {   // the turn part of a CFrame
        glm::mat3 r(LuaApi::checkCFrame(L, 3));
        for (int i = 0; i < 3; ++i) r[i] = glm::normalize(r[i]);
        float z, y, x;
        glm::extractEulerAngleZYX(glm::mat4(r), z, y, x);
        return glm::degrees(glm::vec3(x, y, z));
    };
    if (ieq(k, "Enabled") || (!classic && ieq(k, "Active"))) { n->enabled = lua_toboolean(L, 3); return true; }
    if (!classic && (ieq(k, "Attachment0") || ieq(k, "Attachment1"))) {
        SceneNode* a = lua_isnil(L, 3) ? nullptr : LuaApi::checkNode(L, 3);
        (ieq(k, "Attachment0") ? n->ref0 : n->ref1) = a ? a->id : 0;
        return true;
    }
    if (!classic && ieq(k, "RelativeTo")) { m.relativeToAttachment = std::string(luaL_checkstring(L, 3)) != "World"; return true; }
    switch (t) {
        case MoverType::BodyVelocity:
            if (ieq(k, "Velocity")) { m.value = v3(); return true; }
            if (ieq(k, "MaxForce")) { m.maxAxes = glm::max(v3(), glm::vec3(0.0f)); return true; }
            if (ieq(k, "P")) { m.p = std::max(0.0f, num()); return true; }
            break;
        case MoverType::BodyPosition:
            if (ieq(k, "Position")) { m.value = v3(); return true; }
            if (ieq(k, "MaxForce")) { m.maxAxes = glm::max(v3(), glm::vec3(0.0f)); return true; }
            if (ieq(k, "P")) { m.p = std::max(0.0f, num()); return true; }
            if (ieq(k, "D")) { m.d = std::max(0.0f, num()); return true; }
            break;
        case MoverType::BodyGyro:
            if (ieq(k, "CFrame")) { m.rotation = rot(); return true; }
            if (ieq(k, "MaxTorque")) { m.maxAxes = glm::max(v3(), glm::vec3(0.0f)); return true; }
            if (ieq(k, "P")) { m.p = std::max(0.0f, num()); return true; }
            if (ieq(k, "D")) { m.d = std::max(0.0f, num()); return true; }
            break;
        case MoverType::BodyAngularVelocity:
            if (ieq(k, "AngularVelocity")) { m.value = v3(); return true; }
            if (ieq(k, "MaxTorque")) { m.maxAxes = glm::max(v3(), glm::vec3(0.0f)); return true; }
            if (ieq(k, "P")) { m.p = std::max(0.0f, num()); return true; }
            break;
        case MoverType::BodyThrust:
            if (ieq(k, "Force")) { m.value = v3(); return true; }
            if (ieq(k, "Location")) { m.location = v3(); return true; }
            break;
        case MoverType::BodyForce:
            if (ieq(k, "Force")) { m.value = v3(); return true; }
            break;
        case MoverType::LinearVelocity:
            if (ieq(k, "VectorVelocity")) { m.value = v3(); return true; }
            if (ieq(k, "MaxForce")) { m.maxForce = std::max(0.0f, num()); return true; }
            if (ieq(k, "VelocityConstraintMode") || ieq(k, "ForceLimitsEnabled") || ieq(k, "ForceLimitMode")) return true;   // (accepted)
            break;
        case MoverType::AlignPosition:
        case MoverType::AlignOrientation: {
            const bool pos = t == MoverType::AlignPosition;
            if (pos && ieq(k, "Position")) { m.value = v3(); return true; }
            if (!pos && ieq(k, "CFrame")) { m.rotation = rot(); return true; }
            if (ieq(k, pos ? "MaxForce" : "MaxTorque")) { m.maxForce = std::max(0.0f, num()); return true; }
            if (ieq(k, pos ? "MaxVelocity" : "MaxAngularVelocity")) { const float v = num(); m.maxVelocity = v >= 1e29f ? 0.0f : std::max(0.0f, v); return true; }
            if (ieq(k, "Responsiveness")) { m.responsiveness = std::clamp(num(), 0.0f, 200.0f); return true; }
            if (ieq(k, "RigidityEnabled")) { m.rigid = lua_toboolean(L, 3); return true; }
            if (ieq(k, "Mode")) {
                if (std::string(luaL_checkstring(L, 3)) == "OneAttachment") n->ref1 = 0;   // (then Position / CFrame is the target)
                return true;
            }
            if (ieq(k, "ReactionForceEnabled") || ieq(k, "ReactionTorqueEnabled") || ieq(k, "ApplyAtCenterOfMass") ||
                ieq(k, "PrimaryAxisOnly") || ieq(k, "AlignType")) return true;   // (accepted)
            break;
        }
        case MoverType::AngularVelocity:
            if (ieq(k, "AngularVelocity")) { m.value = v3(); return true; }
            if (ieq(k, "MaxTorque")) { m.maxForce = std::max(0.0f, num()); return true; }
            if (ieq(k, "ReactionTorqueEnabled")) return true;
            break;
        case MoverType::VectorForce:
            if (ieq(k, "Force")) { m.value = v3(); return true; }
            if (ieq(k, "ApplyAtCenterOfMass")) { m.atCenterOfMass = lua_toboolean(L, 3); return true; }
            break;
        case MoverType::Torque:
            if (ieq(k, "Torque")) { m.value = v3(); return true; }
            break;
    }
    return false;
}

// ---- BallSocketConstraint, PrismaticConstraint, CylindricalConstraint --------------
// (Attachment0 / Attachment1, Enabled, Visible and Color are shared with the other
// constraints, further down.)
bool jointIndex(lua_State* L, SceneNode* n, const char* k) {
    const JointProps& p = n->joint;
    const ConstraintType t = n->constraintType;
    auto num = [&](float v) { lua_pushnumber(L, v); return true; };
    auto flag = [&](bool v) { lua_pushboolean(L, v); return true; };
    auto act = [&](Actuator a) { lua_pushstring(L, kActuatorNames[(int)a]); return true; };
    if ((int)t >= (int)ConstraintType::Rigid) {   // the newer ones (see RigidBodies.cpp)
        if (t == ConstraintType::Universal || t == ConstraintType::TorsionSpring) {
            if (is(k, "LimitsEnabled")) return flag(p.limitsEnabled);
            if (is(k, "Restitution"))   return num(p.restitution);
            if (is(k, "MaxAngle"))      return num(p.maxAngle);
            if (is(k, "CurrentAngle"))  return num(p.currentAngle);
            if (t == ConstraintType::Universal && is(k, "Radius")) return num(0.2f);
            if (t == ConstraintType::TorsionSpring && is(k, "MaxTorque")) return num(p.maxTorque >= 1e30f ? (float)HUGE_VAL : p.maxTorque);
            if (t == ConstraintType::TorsionSpring && is(k, "Radius")) return num(0.4f);
            if (t == ConstraintType::TorsionSpring && is(k, "Coils"))  return num(8.0f);
        }
        if (t == ConstraintType::Rigid) {
            if (is(k, "DestructionEnabled")) return flag(p.destructionEnabled);
            if (is(k, "DestructionForce"))   return num(p.destructionForce);
            if (is(k, "DestructionTorque"))  return num(p.destructionTorque);
        }
        if (t == ConstraintType::LineForce) {
            if (is(k, "Magnitude"))            return num(p.lineMagnitude);
            if (is(k, "ApplyAtCenterOfMass"))  return flag(p.applyAtCenterOfMass);
            if (is(k, "InverseSquareLaw"))     return flag(p.inverseSquareLaw);
            if (is(k, "ReactionForceEnabled")) return flag(p.reactionForceEnabled);
            if (is(k, "MaxForce"))             return num(p.lineMaxForce >= 1e30f ? (float)HUGE_VAL : p.lineMaxForce);
        }
        return false;
    }
    if (is(k, "LimitsEnabled")) return flag(p.limitsEnabled);
    if (is(k, "Restitution"))   return num(p.restitution);
    if (t == ConstraintType::BallSocket) {
        if (is(k, "UpperAngle"))         return num(p.upperAngle);
        if (is(k, "TwistLimitsEnabled")) return flag(p.twistLimitsEnabled);
        if (is(k, "TwistLowerAngle"))    return num(p.twistLowerAngle);
        if (is(k, "TwistUpperAngle"))    return num(p.twistUpperAngle);
        return false;
    }
    if (is(k, "LowerLimit"))      return num(p.lowerLimit);
    if (is(k, "UpperLimit"))      return num(p.upperLimit);
    if (is(k, "ActuatorType"))    return act(p.actuator);
    if (is(k, "MotorMaxForce"))   return num(p.motorMaxForce);
    if (is(k, "Velocity"))        return num(p.velocity);
    if (is(k, "Speed"))           return num(p.speed);
    if (is(k, "ServoMaxForce"))   return num(p.servoMaxForce);
    if (is(k, "TargetPosition"))  return num(p.targetPosition);
    if (is(k, "CurrentPosition")) return num(p.currentPosition);
    if (is(k, "MotorMaxAcceleration")) return num((float)HUGE_VAL);   // (no limit here)
    if (t != ConstraintType::Cylindrical) return false;
    if (is(k, "AngularActuatorType"))  return act(p.angularActuator);
    if (is(k, "AngularVelocity"))      return num(p.angularVelocity);
    if (is(k, "MotorMaxTorque"))       return num(p.motorMaxTorque);
    if (is(k, "AngularSpeed"))         return num(p.angularSpeed);
    if (is(k, "TargetAngle"))          return num(p.targetAngle);
    if (is(k, "ServoMaxTorque"))       return num(p.servoMaxTorque);
    if (is(k, "InclinationAngle"))     return num(p.inclinationAngle);
    if (is(k, "AngularLimitsEnabled")) return flag(p.angularLimitsEnabled);
    if (is(k, "LowerAngle"))           return num(p.lowerAngle);
    if (is(k, "UpperAngle"))           return num(p.upperAngle);
    if (is(k, "AngularRestitution"))   return num(p.restitution);
    if (is(k, "CurrentAngle"))         return num(p.currentAngle);
    if (is(k, "MotorMaxAngularAcceleration")) return num((float)HUGE_VAL);
    return false;
}

// Enum.ActuatorType.Servo, "Servo" or 2.
Actuator checkActuator(lua_State* L, int idx) {
    if (lua_type(L, idx) == LUA_TNUMBER) {
        const int v = (int)lua_tointeger(L, idx);
        if (v >= 0 && v <= 2) return (Actuator)v;
    } else {
        std::string s = luaL_checkstring(L, idx);
        if (const size_t dot = s.rfind('.'); dot != std::string::npos) s = s.substr(dot + 1);
        for (int i = 0; i < 3; ++i) if (s == kActuatorNames[i]) return (Actuator)i;
    }
    luaL_error(L, "ActuatorType must be None, Motor or Servo");
    return Actuator::None;
}

bool jointNewIndex(lua_State* L, SceneNode* n, const char* k) {
    JointProps& p = n->joint;
    const ConstraintType t = n->constraintType;
    auto num = [&](float& out, float lo = -1e30f, float hi = 1e30f) {
        out = std::clamp((float)luaL_checknumber(L, 3), lo, hi);
        return true;
    };
    auto flag = [&](bool& out) { out = lua_toboolean(L, 3); return true; };
    if ((int)t >= (int)ConstraintType::Rigid) {
        if (t == ConstraintType::Universal || t == ConstraintType::TorsionSpring) {
            if (is(k, "LimitsEnabled")) return flag(p.limitsEnabled);
            if (is(k, "Restitution"))   return num(p.restitution, 0.0f, 1.0f);
            if (is(k, "MaxAngle"))      return num(p.maxAngle, 0.0f, 180.0f);
            if (is(k, "Radius") || is(k, "Coils")) return true;   // (only how it's drawn in Roblox)
            if (t == ConstraintType::TorsionSpring && is(k, "MaxTorque")) return num(p.maxTorque, 0.0f);
        }
        if (t == ConstraintType::Rigid) {
            if (is(k, "DestructionEnabled")) return flag(p.destructionEnabled);
            if (is(k, "DestructionForce"))   return num(p.destructionForce, 0.0f);
            if (is(k, "DestructionTorque"))  return num(p.destructionTorque, 0.0f);
        }
        if (t == ConstraintType::LineForce) {
            if (is(k, "Magnitude"))            return num(p.lineMagnitude);
            if (is(k, "ApplyAtCenterOfMass"))  return flag(p.applyAtCenterOfMass);
            if (is(k, "InverseSquareLaw"))     return flag(p.inverseSquareLaw);
            if (is(k, "ReactionForceEnabled")) return flag(p.reactionForceEnabled);
            if (is(k, "MaxForce"))             return num(p.lineMaxForce, 0.0f);
        }
        return false;
    }
    if (is(k, "LimitsEnabled")) return flag(p.limitsEnabled);
    if (is(k, "Restitution"))   return num(p.restitution, 0.0f, 1.0f);
    if (t == ConstraintType::BallSocket) {
        if (is(k, "UpperAngle"))         return num(p.upperAngle, 0.0f, 180.0f);
        if (is(k, "TwistLimitsEnabled")) return flag(p.twistLimitsEnabled);
        if (is(k, "TwistLowerAngle"))    return num(p.twistLowerAngle, -180.0f, 180.0f);
        if (is(k, "TwistUpperAngle"))    return num(p.twistUpperAngle, -180.0f, 180.0f);
        return false;
    }
    if (is(k, "LowerLimit"))      return num(p.lowerLimit);
    if (is(k, "UpperLimit"))      return num(p.upperLimit);
    if (is(k, "ActuatorType"))    { p.actuator = checkActuator(L, 3); return true; }
    if (is(k, "MotorMaxForce"))   return num(p.motorMaxForce, 0.0f);
    if (is(k, "Velocity"))        return num(p.velocity);
    if (is(k, "Speed"))           return num(p.speed, 0.0f);
    if (is(k, "ServoMaxForce"))   return num(p.servoMaxForce, 0.0f);
    if (is(k, "TargetPosition"))  return num(p.targetPosition);
    if (is(k, "MotorMaxAcceleration")) return true;   // (accepted, no limit here)
    if (t != ConstraintType::Cylindrical) return false;
    if (is(k, "AngularActuatorType"))  { p.angularActuator = checkActuator(L, 3); return true; }
    if (is(k, "AngularVelocity"))      return num(p.angularVelocity);
    if (is(k, "MotorMaxTorque"))       return num(p.motorMaxTorque, 0.0f);
    if (is(k, "AngularSpeed"))         return num(p.angularSpeed, 0.0f);
    if (is(k, "TargetAngle"))          return num(p.targetAngle, -180.0f, 180.0f);
    if (is(k, "ServoMaxTorque"))       return num(p.servoMaxTorque, 0.0f);
    if (is(k, "InclinationAngle"))     return num(p.inclinationAngle, -180.0f, 180.0f);
    if (is(k, "AngularLimitsEnabled")) return flag(p.angularLimitsEnabled);
    if (is(k, "LowerAngle"))           return num(p.lowerAngle, -180.0f, 180.0f);
    if (is(k, "UpperAngle"))           return num(p.upperAngle, -180.0f, 180.0f);
    if (is(k, "AngularRestitution"))   return num(p.restitution, 0.0f, 1.0f);
    if (is(k, "MotorMaxAngularAcceleration")) return true;
    return false;
}

// part:GetMass(): how heavy it is (its Density times its size).
float massOf(const SceneNode* n) {
    return Physics::densityOf(n) * n->transform.scale.x * n->transform.scale.y * n->transform.scale.z;
}

void pushColorSequence(lua_State* L, const std::vector<ColorKey>& keys);
void pushNumberSequence(lua_State* L, const std::vector<NumberKey>& keys);
std::vector<ColorKey> checkColorSequence(lua_State* L, int idx);
std::vector<NumberKey> checkNumberSequence(lua_State* L, int idx, float lo, float hi);

// Push a UI property; false if `k` isn't one.
// --- Screen effects (ColorCorrectionEffect, SunRaysEffect...) and the Sky ---

bool postIndex(lua_State* L, SceneNode* n, const char* k) {
    const PostEffectProps& p = n->post;
    if (is(k, "Enabled")) { lua_pushboolean(L, n->enabled); return true; }
    switch (p.type) {
        case PostEffectType::ColorCorrection:
            if (is(k, "Brightness")) { lua_pushnumber(L, p.brightness); return true; }
            if (is(k, "Contrast"))   { lua_pushnumber(L, p.contrast); return true; }
            if (is(k, "Saturation")) { lua_pushnumber(L, p.saturation); return true; }
            if (is(k, "TintColor"))  { LuaApi::pushColor3(L, p.tint); return true; }
            break;
        case PostEffectType::SunRays:
            if (is(k, "Intensity")) { lua_pushnumber(L, p.intensity); return true; }
            if (is(k, "Spread"))    { lua_pushnumber(L, p.spread); return true; }
            break;
        case PostEffectType::DepthOfField:
            if (is(k, "FarIntensity"))  { lua_pushnumber(L, p.farIntensity); return true; }
            if (is(k, "FocusDistance")) { lua_pushnumber(L, p.focusDistance); return true; }
            if (is(k, "InFocusRadius")) { lua_pushnumber(L, p.inFocusRadius); return true; }
            if (is(k, "NearIntensity")) { lua_pushnumber(L, p.nearIntensity); return true; }
            break;
        case PostEffectType::Bloom:
            if (is(k, "Intensity")) { lua_pushnumber(L, p.intensity); return true; }
            if (is(k, "Size"))      { lua_pushnumber(L, p.size); return true; }
            if (is(k, "Threshold")) { lua_pushnumber(L, p.threshold); return true; }
            break;
        case PostEffectType::Blur:
            if (is(k, "Size")) { lua_pushnumber(L, p.size); return true; }
            break;
    }
    return false;
}

bool postNewIndex(lua_State* L, SceneNode* n, const char* k) {
    PostEffectProps& p = n->post;
    auto num = [&](float& f) { f = (float)luaL_checknumber(L, 3); clampPostEffect(p); return true; };
    if (is(k, "Enabled")) { n->enabled = lua_toboolean(L, 3); return true; }
    switch (p.type) {
        case PostEffectType::ColorCorrection:
            if (is(k, "Brightness")) return num(p.brightness);
            if (is(k, "Contrast"))   return num(p.contrast);
            if (is(k, "Saturation")) return num(p.saturation);
            if (is(k, "TintColor"))  { p.tint = LuaApi::checkColor3(L, 3); clampPostEffect(p); return true; }
            break;
        case PostEffectType::SunRays:
            if (is(k, "Intensity")) return num(p.intensity);
            if (is(k, "Spread"))    return num(p.spread);
            break;
        case PostEffectType::DepthOfField:
            if (is(k, "FarIntensity"))  return num(p.farIntensity);
            if (is(k, "FocusDistance")) return num(p.focusDistance);
            if (is(k, "InFocusRadius")) return num(p.inFocusRadius);
            if (is(k, "NearIntensity")) return num(p.nearIntensity);
            break;
        case PostEffectType::Bloom:
            if (is(k, "Intensity")) return num(p.intensity);
            if (is(k, "Size"))      return num(p.size);
            if (is(k, "Threshold")) return num(p.threshold);
            break;
        case PostEffectType::Blur:
            if (is(k, "Size")) return num(p.size);
            break;
    }
    return false;
}

std::string* skyPicture(SkyProps& s, const char* k) {
    if (is(k, "SkyboxBk")) return &s.bk;
    if (is(k, "SkyboxDn")) return &s.dn;
    if (is(k, "SkyboxFt")) return &s.ft;
    if (is(k, "SkyboxLf")) return &s.lf;
    if (is(k, "SkyboxRt")) return &s.rt;
    if (is(k, "SkyboxUp")) return &s.up;
    if (is(k, "SunTextureId")) return &s.sun;
    if (is(k, "MoonTextureId")) return &s.moon;
    return nullptr;
}

bool skyIndex(lua_State* L, SceneNode* n, const char* k) {
    SkyProps& s = n->sky;
    if (std::string* pic = skyPicture(s, k)) { lua_pushstring(L, pic->c_str()); return true; }
    if (is(k, "StarCount"))            { lua_pushinteger(L, s.starCount); return true; }
    if (is(k, "CelestialBodiesShown")) { lua_pushboolean(L, s.celestial); return true; }
    if (is(k, "SunAngularSize"))       { lua_pushnumber(L, s.sunSize); return true; }
    if (is(k, "MoonAngularSize"))      { lua_pushnumber(L, s.moonSize); return true; }
    if (is(k, "SkyboxOrientation"))    { LuaApi::pushVector3(L, glm::vec3(0.0f)); return true; }
    return false;
}

bool skyNewIndex(lua_State* L, SceneNode* n, const char* k) {
    SkyProps& s = n->sky;
    if (std::string* pic = skyPicture(s, k)) { *pic = luaL_checkstring(L, 3); clampSky(s); return true; }
    if (is(k, "StarCount"))            { s.starCount = (int)luaL_checknumber(L, 3); clampSky(s); return true; }
    if (is(k, "CelestialBodiesShown")) { s.celestial = lua_toboolean(L, 3); return true; }
    if (is(k, "SunAngularSize"))       { s.sunSize = (float)luaL_checknumber(L, 3); clampSky(s); return true; }
    if (is(k, "MoonAngularSize"))      { s.moonSize = (float)luaL_checknumber(L, 3); clampSky(s); return true; }
    if (is(k, "SkyboxOrientation"))    return true;   // (accepted so scripts run; the skybox doesn't turn)
    return false;
}

std::string* variantPicture(MaterialVariantProps& v, const char* k) {
    if (is(k, "ColorMap"))     return &v.colorMap;
    if (is(k, "NormalMap"))    return &v.normalMap;
    if (is(k, "RoughnessMap")) return &v.roughnessMap;
    if (is(k, "MetalnessMap")) return &v.metalnessMap;
    if (is(k, "OrmMap"))       return &v.ormMap;
    return nullptr;
}

// A MaterialVariant: Roblox's properties, plus Roughness / Metalness / Glow (ours).
bool variantIndex(lua_State* L, SceneNode* n, const char* k) {
    MaterialVariantProps& v = n->variant;
    if (std::string* pic = variantPicture(v, k)) { lua_pushstring(L, pic->c_str()); return true; }
    if (is(k, "BaseMaterial")) { lua_pushstring(L, kMaterialNames[(int)v.base]); return true; }
    if (is(k, "StudsPerTile")) { lua_pushnumber(L, v.studsPerTile); return true; }
    if (is(k, "Roughness"))    { lua_pushnumber(L, v.roughness); return true; }
    if (is(k, "Metalness"))    { lua_pushnumber(L, v.metalness); return true; }
    if (is(k, "Glow"))         { lua_pushnumber(L, v.glow); return true; }
    return false;
}

bool variantNewIndex(lua_State* L, SceneNode* n, const char* k) {
    MaterialVariantProps& v = n->variant;
    if (std::string* pic = variantPicture(v, k)) { *pic = luaL_checkstring(L, 3); clampVariant(v); return true; }
    if (is(k, "BaseMaterial")) {
        if (!parseMaterial(luaL_checkstring(L, 3), v.base))
            luaL_error(L, "Unknown material '%s' (the materials are %s)", lua_tostring(L, 3), materialNameList());
        return true;
    }
    if (is(k, "StudsPerTile")) { v.studsPerTile = (float)luaL_checknumber(L, 3); clampVariant(v); return true; }
    if (is(k, "Roughness"))    { v.roughness = (float)luaL_checknumber(L, 3); clampVariant(v); return true; }
    if (is(k, "Metalness"))    { v.metalness = (float)luaL_checknumber(L, 3); clampVariant(v); return true; }
    if (is(k, "Glow"))         { v.glow = (float)luaL_checknumber(L, 3); clampVariant(v); return true; }
    if (is(k, "MaterialPattern") || is(k, "TexturePack") || is(k, "CustomPhysicalProperties")) return true;   // (accepted)
    return false;
}

// A SurfaceAppearance: its pictures (ColorMap, NormalMap, RoughnessMap, MetalnessMap; ours: OrmMap).
// A number is a Library picture's ID. Roblox's AlphaMode, Color and TexturePack are accepted.
bool surfaceIndex(lua_State* L, SceneNode* n, const char* k) {
    if (std::string* pic = variantPicture(n->variant, k)) { lua_pushstring(L, pic->c_str()); return true; }
    if (is(k, "AlphaMode")) { lua_pushstring(L, "Overlay"); return true; }
    return false;
}
bool surfaceNewIndex(lua_State* L, SceneNode* n, const char* k) {
    if (std::string* pic = variantPicture(n->variant, k)) {
        *pic = lua_type(L, 3) == LUA_TNUMBER ? "gb:" + std::to_string((long long)lua_tointeger(L, 3))
             : lua_isnil(L, 3) ? std::string() : std::string(luaL_checkstring(L, 3));
        // A Roblox picture link is a Roblox asset, not a Guts&Bolts Library ID: fetch the picture
        // (like TextureId does), else keep the link (it shows nothing, but no wrong picture either).
        if (pic->rfind("rbxassetid://", 0) == 0)
            if (const std::string file = RobloxMesh::fetchPicture(RobloxMesh::assetId(*pic)); !file.empty()) *pic = file;
        clampVariant(n->variant);
        return true;
    }
    if (is(k, "AlphaMode") || is(k, "Color") || is(k, "TexturePack")) return true;   // (accepted)
    return false;
}

bool guiIndex(lua_State* L, SceneNode* n, const char* k) {
    const GuiProps& g = n->gui;
    if (is(k, "AbsoluteSize") || is(k, "AbsolutePosition")) GameGui::refresh(*E(L)->scene());
    if (g.type == GuiType::BillboardGui || g.type == GuiType::SurfaceGui) {
        const bool bb = g.type == GuiType::BillboardGui;
        if (is(k, "Enabled"))      { lua_pushboolean(L, n->enabled); return true; }
        if (is(k, "Adornee"))      { if (g.adornee) LuaApi::pushInstance(L, g.adornee); else lua_pushnil(L); return true; }
        if (is(k, "AlwaysOnTop"))  { lua_pushboolean(L, g.alwaysOnTop); return true; }
        if (is(k, "MaxDistance"))  { lua_pushnumber(L, g.maxDistance > 0 ? g.maxDistance : HUGE_VAL); return true; }
        if (is(k, "AbsoluteSize")) { GameGui::refresh(*E(L)->scene()); LuaApi::pushVector2(L, g.absSize); return true; }
        if (is(k, "AbsolutePosition")) { GameGui::refresh(*E(L)->scene()); LuaApi::pushVector2(L, g.absPos); return true; }
        if (is(k, "LightInfluence") || is(k, "Brightness")) { lua_pushnumber(L, is(k, "Brightness") ? 1.0 : 0.0); return true; }
        if (is(k, "ResetOnSpawn") || is(k, "ClipsDescendants")) { lua_pushboolean(L, is(k, "ClipsDescendants")); return true; }
        if (bb) {
            if (is(k, "Size"))                  { LuaApi::pushUDim2(L, g.size); return true; }
            if (is(k, "StudsOffset"))           { LuaApi::pushVector3(L, g.studsOffset); return true; }
            if (is(k, "StudsOffsetWorldSpace")) { LuaApi::pushVector3(L, g.worldOffset); return true; }
        } else {
            if (is(k, "Face"))          { lua_pushstring(L, kFaceNames[std::clamp(g.face, 0, 5)]); return true; }
            if (is(k, "CanvasSize"))    { LuaApi::pushVector2(L, g.surfaceCanvas); return true; }
            if (is(k, "SizingMode"))    { lua_pushstring(L, g.perStud ? "PixelsPerStud" : "FixedSize"); return true; }
            if (is(k, "PixelsPerStud")) { lua_pushnumber(L, g.pixelsPerStud); return true; }
        }
        return false;
    }
    if (g.type == GuiType::ScreenGui) {
        if (is(k, "Enabled"))      { lua_pushboolean(L, n->enabled); return true; }
        if (is(k, "DisplayOrder")) { lua_pushinteger(L, g.displayOrder); return true; }
        if (is(k, "ResetOnSpawn") || is(k, "IgnoreGuiInset")) { lua_pushboolean(L, false); return true; }
        if (is(k, "AbsoluteSize")) { LuaApi::pushVector2(L, g.absSize); return true; }
        if (is(k, "AbsolutePosition")) { LuaApi::pushVector2(L, g.absPos); return true; }
        return false;
    }
    if (g.type == GuiType::UICorner) {
        if (is(k, "CornerRadius")) { LuaApi::pushUDim(L, g.corner.xs, g.corner.xo); return true; }
        if (int c = cornerIndex(k); c >= 0) {   // one corner on its own (CornerRadius when it isn't set)
            if (g.corners[c] < 0) LuaApi::pushUDim(L, g.corner.xs, g.corner.xo);
            else LuaApi::pushUDim(L, g.cornerScales[c], g.corners[c]);
            return true;
        }
        return false;
    }
    if (g.type == GuiType::UIShadow) {
        if (is(k, "Color"))        { LuaApi::pushColor3(L, g.bg); return true; }
        if (is(k, "Transparency")) { lua_pushnumber(L, g.bgTransparency); return true; }
        if (is(k, "Offset"))       { LuaApi::pushVector2(L, g.shadowOffset); return true; }
        if (is(k, "Blur") || is(k, "Size")) { lua_pushnumber(L, g.shadowBlur); return true; }
        if (is(k, "Spread"))       { lua_pushnumber(L, g.shadowSpread); return true; }
        if (is(k, "Enabled"))      { lua_pushboolean(L, n->enabled); return true; }
        return false;
    }
    if (g.type == GuiType::UIBlur) {
        if (is(k, "Size"))         { lua_pushnumber(L, g.blurSize); return true; }
        if (is(k, "Enabled"))      { lua_pushboolean(L, n->enabled); return true; }
        return false;
    }
    if (g.type == GuiType::UIStroke) {
        if (is(k, "Color"))        { LuaApi::pushColor3(L, g.borderColor); return true; }
        if (is(k, "Thickness"))    { lua_pushnumber(L, g.thickness); return true; }
        if (is(k, "Transparency")) { lua_pushnumber(L, g.bgTransparency); return true; }
        if (is(k, "Enabled"))      { lua_pushboolean(L, n->enabled); return true; }
        return false;
    }
    if (g.type == GuiType::UIGradient) {
        if (is(k, "Color"))        { pushColorSequence(L, g.gradColor); return true; }
        if (is(k, "Transparency")) { pushNumberSequence(L, g.gradTransparency); return true; }
        if (is(k, "Rotation"))     { lua_pushnumber(L, g.gradRotation); return true; }
        if (is(k, "Offset"))       { LuaApi::pushVector2(L, g.gradOffset); return true; }
        if (is(k, "Enabled"))      { lua_pushboolean(L, n->enabled); return true; }
        return false;
    }
    if (g.type == GuiType::UIScale) {
        if (is(k, "Scale")) { lua_pushnumber(L, g.scale); return true; }
        return false;
    }
    if (g.type == GuiType::UIAspectRatioConstraint) {
        if (is(k, "AspectRatio"))  { lua_pushnumber(L, g.aspectRatio); return true; }
        if (is(k, "AspectType"))   { lua_pushstring(L, g.aspectType ? "ScaleWithParentSize" : "FitWithinMaxSize"); return true; }
        if (is(k, "DominantAxis")) { lua_pushstring(L, g.dominantAxis ? "Height" : "Width"); return true; }
        return false;
    }
    if (g.type == GuiType::ViewportFrame) {
        if (is(k, "CurrentCamera"))  { if (g.camera) LuaApi::pushInstance(L, g.camera); else lua_pushnil(L); return true; }
        if (is(k, "Ambient"))        { LuaApi::pushColor3(L, g.ambient); return true; }
        if (is(k, "LightColor"))     { LuaApi::pushColor3(L, g.lightColor); return true; }
        if (is(k, "LightDirection")) { LuaApi::pushVector3(L, g.lightDir); return true; }
        if (is(k, "ImageColor3"))    { LuaApi::pushColor3(L, g.imageColor); return true; }
        if (is(k, "ImageTransparency")) { lua_pushnumber(L, g.imageTransparency); return true; }
    }
    if (g.type == GuiType::VideoFrame) {   // (game/Videos.h plays it)
        if (is(k, "Video"))          { lua_pushstring(L, g.video.c_str()); return true; }
        if (is(k, "Playing"))        { lua_pushboolean(L, g.playing); return true; }
        if (is(k, "Looped"))         { lua_pushboolean(L, g.looped); return true; }
        if (is(k, "Volume"))         { lua_pushnumber(L, g.volume); return true; }
        if (is(k, "TimePosition"))   { lua_pushnumber(L, Videos::position(*n)); return true; }
        if (is(k, "TimeLength"))     { lua_pushnumber(L, Videos::length(*n)); return true; }
        if (is(k, "IsLoaded"))       { lua_pushboolean(L, Videos::loaded(*n)); return true; }
        if (is(k, "Resolution"))     { const glm::ivec2 r = Videos::resolution(*n); LuaApi::pushVector2(L, glm::vec2(r)); return true; }
        if (is(k, "ImageColor3"))    { LuaApi::pushColor3(L, g.imageColor); return true; }
        if (is(k, "ImageTransparency")) { lua_pushnumber(L, g.imageTransparency); return true; }
        if (is(k, "Pause"))          { lua_pushcfunction(L, video_Pause); return true; }
        if (is(k, "Loaded"))         { LuaApi::pushSignal(L, SignalKind::VideoLoaded, n->id); return true; }
        if (is(k, "Played"))         { LuaApi::pushSignal(L, SignalKind::VideoPlayed, n->id); return true; }
        if (is(k, "Paused"))         { LuaApi::pushSignal(L, SignalKind::VideoPaused, n->id); return true; }
        if (is(k, "Ended"))          { LuaApi::pushSignal(L, SignalKind::VideoEnded, n->id); return true; }
        if (is(k, "DidLoop"))        { LuaApi::pushSignal(L, SignalKind::VideoDidLoop, n->id); return true; }
    }
    if (isGuiLayout(g.type)) {
        if (is(k, "AbsoluteContentSize")) { GameGui::refresh(*E(L)->scene()); LuaApi::pushVector2(L, g.contentSize); return true; }
        if (is(k, "FillDirection"))       { lua_pushstring(L, g.fill ? "Horizontal" : "Vertical"); return true; }
        if (is(k, "HorizontalAlignment")) { lua_pushstring(L, hAlignName(g.hAlign)); return true; }
        if (is(k, "VerticalAlignment"))   { lua_pushstring(L, vAlignName(g.vAlign)); return true; }
        if (is(k, "SortOrder"))           { lua_pushstring(L, g.sortByName ? "Name" : "LayoutOrder"); return true; }
        if (is(k, "ApplyLayout"))         { lua_pushcfunction(L, gui_ApplyLayout); return true; }
        if (g.type == GuiType::UIListLayout && is(k, "Padding")) { pushUDimOf(L, g.padding, false); return true; }
        if (g.type == GuiType::UIGridLayout) {
            if (is(k, "CellSize"))    { LuaApi::pushUDim2(L, g.cellSize); return true; }
            if (is(k, "CellPadding")) { LuaApi::pushUDim2(L, g.padding); return true; }
            if (is(k, "FillDirectionMaxCells")) { lua_pushinteger(L, g.maxCells); return true; }
            if (is(k, "StartCorner")) { lua_pushstring(L, "TopLeft"); return true; }
        }
        return false;
    }
    if (g.type == GuiType::UIPadding) {
        static const char* const kSides[4] = {"PaddingLeft", "PaddingTop", "PaddingRight", "PaddingBottom"};
        for (int i = 0; i < 4; ++i)
            if (is(k, kSides[i])) { LuaApi::pushUDim(L, g.padScale[i], g.padPx[i]); return true; }
        return false;
    }
    if (g.type == GuiType::TextBox) {
        if (is(k, "PlaceholderText"))   { lua_pushstring(L, g.placeholder.c_str()); return true; }
        if (is(k, "PlaceholderColor3")) { LuaApi::pushColor3(L, g.placeholderColor); return true; }
        if (is(k, "ClearTextOnFocus"))  { lua_pushboolean(L, g.clearOnFocus); return true; }
        if (is(k, "TextEditable"))      { lua_pushboolean(L, g.editable); return true; }
        if (is(k, "MultiLine"))         { lua_pushboolean(L, g.multiLine); return true; }
        if (is(k, "Focused"))           { LuaApi::pushSignal(L, SignalKind::GuiFocused, n->id); return true; }
        if (is(k, "FocusLost"))         { LuaApi::pushSignal(L, SignalKind::GuiFocusLost, n->id); return true; }
        if (is(k, "CaptureFocus"))      { lua_pushcfunction(L, box_CaptureFocus); return true; }
        if (is(k, "ReleaseFocus"))      { lua_pushcfunction(L, box_ReleaseFocus); return true; }
        if (is(k, "IsFocused"))         { lua_pushcfunction(L, box_IsFocused); return true; }
    }
    if (g.type == GuiType::ScrollingFrame) {
        if (is(k, "CanvasSize"))        { LuaApi::pushUDim2(L, g.canvasSize); return true; }
        if (is(k, "CanvasPosition"))    { LuaApi::pushVector2(L, g.canvasPos); return true; }
        if (is(k, "AbsoluteCanvasSize")) { GameGui::refresh(*E(L)->scene()); LuaApi::pushVector2(L, g.contentSize); return true; }
        if (is(k, "AbsoluteWindowSize")) { GameGui::refresh(*E(L)->scene()); LuaApi::pushVector2(L, g.absSize); return true; }
        if (is(k, "ScrollBarThickness")) { lua_pushinteger(L, g.scrollBar); return true; }
        if (is(k, "ScrollBarImageColor3")) { LuaApi::pushColor3(L, g.scrollColor); return true; }
        if (is(k, "ScrollBarImageTransparency")) { lua_pushnumber(L, g.scrollTransparency); return true; }
        if (is(k, "ScrollingDirection")) { lua_pushstring(L, axesName(g.scrollDir)); return true; }
        if (is(k, "AutomaticCanvasSize")) { lua_pushstring(L, axesName(g.autoCanvas)); return true; }
        if (is(k, "ScrollingEnabled"))  { lua_pushboolean(L, g.scrolling); return true; }
    }
    if (n->isGuiObject()) {
        if (is(k, "AutomaticSize"))    { lua_pushstring(L, axesName(g.autoSize)); return true; }
        if (is(k, "Interactable"))     { lua_pushboolean(L, g.interactable); return true; }
    }
    if (hasText(n)) {
        if (is(k, "TextTruncate"))     { lua_pushstring(L, g.truncate ? "AtEnd" : "None"); return true; }
        if (is(k, "MaxVisibleGraphemes")) { lua_pushinteger(L, g.maxGraphemes); return true; }
    }
    if (hasImage(n)) {
        if (is(k, "ImageRectOffset"))  { LuaApi::pushVector2(L, g.rectOffset); return true; }
        if (is(k, "ImageRectSize"))    { LuaApi::pushVector2(L, g.rectSize); return true; }
        if (is(k, "ScaleType"))        { lua_pushstring(L, kScaleTypes[std::clamp(g.scaleType, 0, 4)]); return true; }
        if (is(k, "SliceCenter"))      { pushRect(L, g.sliceCenter); return true; }
        if (is(k, "SliceScale"))       { lua_pushnumber(L, g.sliceScale); return true; }
        if (is(k, "TileSize"))         { LuaApi::pushUDim2(L, g.tileSize); return true; }
        if (g.type == GuiType::ImageButton) {
            if (is(k, "HoverImage"))   { lua_pushstring(L, g.hoverImage.c_str()); return true; }
            if (is(k, "PressedImage")) { lua_pushstring(L, g.pressedImage.c_str()); return true; }
        }
    }
    if (is(k, "LayoutOrder"))      { lua_pushinteger(L, g.layoutOrder); return true; }
    if (is(k, "Position"))         { LuaApi::pushUDim2(L, g.pos); return true; }
    if (is(k, "Size"))             { LuaApi::pushUDim2(L, g.size); return true; }
    if (is(k, "AnchorPoint"))      { LuaApi::pushVector2(L, g.anchor); return true; }
    if (is(k, "AbsolutePosition")) { LuaApi::pushVector2(L, g.absPos); return true; }
    if (is(k, "AbsoluteSize"))     { LuaApi::pushVector2(L, g.absSize); return true; }
    if (is(k, "Visible"))          { lua_pushboolean(L, n->visible); return true; }
    if (is(k, "BackgroundColor3")) { LuaApi::pushColor3(L, g.bg); return true; }
    if (is(k, "BackgroundTransparency") || is(k, "Transparency")) { lua_pushnumber(L, g.bgTransparency); return true; }
    if (is(k, "BorderColor3"))     { LuaApi::pushColor3(L, g.borderColor); return true; }
    if (is(k, "BorderSizePixel"))  { lua_pushinteger(L, g.border); return true; }
    if (is(k, "ZIndex"))           { lua_pushinteger(L, g.zIndex); return true; }
    if (is(k, "ClipsDescendants")) { lua_pushboolean(L, g.clips); return true; }
    if (is(k, "Active"))           { lua_pushboolean(L, n->isGuiButton()); return true; }
    if (is(k, "MouseEnter"))       { LuaApi::pushSignal(L, SignalKind::GuiEnter, n->id); return true; }
    if (is(k, "MouseLeave"))       { LuaApi::pushSignal(L, SignalKind::GuiLeave, n->id); return true; }
    if (hasText(n)) {
        if (is(k, "Text"))             { lua_pushstring(L, g.text.c_str()); return true; }
        if (is(k, "TextColor3"))       { LuaApi::pushColor3(L, g.textColor); return true; }
        if (is(k, "TextSize") || is(k, "FontSize")) { lua_pushnumber(L, g.textSize); return true; }
        if (is(k, "TextScaled"))       { lua_pushboolean(L, g.textScaled); return true; }
        if (is(k, "TextWrapped"))      { lua_pushboolean(L, g.textWrapped); return true; }
        if (is(k, "TextXAlignment"))   { lua_pushstring(L, alignName(g.xAlign, true)); return true; }
        if (is(k, "TextYAlignment"))   { lua_pushstring(L, alignName(g.yAlign, false)); return true; }
        if (is(k, "TextTransparency")) { lua_pushnumber(L, g.textTransparency); return true; }
        if (is(k, "TextStrokeColor3")) { LuaApi::pushColor3(L, g.strokeColor); return true; }
        if (is(k, "TextStrokeTransparency")) { lua_pushnumber(L, g.strokeTransparency); return true; }
        if (is(k, "Font"))             { lua_pushstring(L, g.bold ? "SourceSansBold" : "SourceSans"); return true; }
        if (is(k, "Bold"))             { lua_pushboolean(L, g.bold); return true; }   // (Font gives the same: ...Bold)
        if (is(k, "RichText"))         { lua_pushboolean(L, g.richText); return true; }
        if (is(k, "ContentText"))      { lua_pushstring(L, (g.richText ? RichText::strip(g.text) : g.text).c_str()); return true; }
    }
    if (hasImage(n)) {
        if (is(k, "Image"))             { lua_pushstring(L, g.image.c_str()); return true; }
        if (is(k, "ImageColor3"))       { LuaApi::pushColor3(L, g.imageColor); return true; }
        if (is(k, "ImageTransparency")) { lua_pushnumber(L, g.imageTransparency); return true; }
    }
    if (n->isGuiButton()) {
        if (is(k, "MouseButton1Click") || is(k, "Activated")) { LuaApi::pushSignal(L, SignalKind::GuiClick, n->id); return true; }
        if (is(k, "MouseButton1Down")) { LuaApi::pushSignal(L, SignalKind::GuiDown, n->id); return true; }
        if (is(k, "MouseButton1Up"))   { LuaApi::pushSignal(L, SignalKind::GuiUp, n->id); return true; }
        if (is(k, "AutoButtonColor")) { lua_pushboolean(L, g.autoButtonColor); return true; }
    }
    return false;
}

// Set a UI property; false if `k` isn't one.
bool guiNewIndex(lua_State* L, SceneNode* n, const char* k) {
    GuiProps& g = n->gui;
    auto num = [&]() { return (float)luaL_checknumber(L, 3); };
    auto t01 = [&]() { return std::clamp(num(), 0.0f, 1.0f); };
    if (g.type == GuiType::BillboardGui || g.type == GuiType::SurfaceGui) {
        const bool bb = g.type == GuiType::BillboardGui;
        if (is(k, "Enabled"))      { n->enabled = lua_toboolean(L, 3); return true; }
        if (is(k, "Adornee"))      { SceneNode* a = lua_isnoneornil(L, 3) ? nullptr : LuaApi::checkNode(L, 3); g.adornee = a ? a->id : 0; return true; }
        if (is(k, "AlwaysOnTop"))  { g.alwaysOnTop = lua_toboolean(L, 3); return true; }
        if (is(k, "MaxDistance"))  { const float d = num(); g.maxDistance = d >= 1e29f ? 0.0f : std::max(0.0f, d); return true; }
        if (is(k, "LightInfluence") || is(k, "Brightness") || is(k, "ResetOnSpawn") || is(k, "ClipsDescendants") ||
            is(k, "ZIndexBehavior") || is(k, "Active") || is(k, "ExtentsOffset") || is(k, "ExtentsOffsetWorldSpace") ||
            is(k, "SizeOffset") || is(k, "ToolPunchThroughDistance") || is(k, "PlayerToHideFrom")) return true;   // (accepted)
        if (bb) {
            if (is(k, "Size"))                  { g.size = LuaApi::checkUDim2(L, 3); return true; }
            if (is(k, "StudsOffset"))           { g.studsOffset = LuaApi::checkVector3(L, 3); return true; }
            if (is(k, "StudsOffsetWorldSpace")) { g.worldOffset = LuaApi::checkVector3(L, 3); return true; }
        } else {
            if (is(k, "Face")) {
                const char* f = luaL_checkstring(L, 3);
                for (int i = 0; i < 6; ++i) if (is(f, kFaceNames[i])) g.face = i;
                return true;
            }
            if (is(k, "CanvasSize"))    { g.surfaceCanvas = glm::max(glm::vec2(1.0f), LuaApi::checkVector2(L, 3)); return true; }
            if (is(k, "SizingMode"))    { g.perStud = is(luaL_checkstring(L, 3), "PixelsPerStud"); return true; }
            if (is(k, "PixelsPerStud")) { g.pixelsPerStud = std::clamp(num(), 1.0f, 1000.0f); return true; }
        }
        return false;
    }
    if (g.type == GuiType::ScreenGui) {
        if (is(k, "Enabled"))      { n->enabled = lua_toboolean(L, 3); return true; }
        if (is(k, "DisplayOrder")) { g.displayOrder = (int)luaL_checkinteger(L, 3); return true; }
        if (is(k, "ResetOnSpawn") || is(k, "IgnoreGuiInset") || is(k, "ZIndexBehavior")) return true;   // (accepted, no effect)
        return false;
    }
    if (g.type == GuiType::UICorner) {
        if (is(k, "CornerRadius")) { glm::vec2 u = LuaApi::checkUDim(L, 3); g.corner = {u.x, u.y, 0, 0}; return true; }
        if (int c = cornerIndex(k); c >= 0) {   // a UDim, a number of pixels, or nil (back to CornerRadius)
            if (lua_isnoneornil(L, 3)) { g.corners[c] = -1; g.cornerScales[c] = 0; }
            else if (lua_isnumber(L, 3)) { g.corners[c] = std::max(0.0f, num()); g.cornerScales[c] = 0; }
            else { glm::vec2 u = LuaApi::checkUDim(L, 3); g.cornerScales[c] = std::max(0.0f, u.x); g.corners[c] = std::max(0.0f, u.y); }
            return true;
        }
        return false;
    }
    if (g.type == GuiType::UIShadow) {
        if (is(k, "Color"))        { g.bg = LuaApi::checkColor3(L, 3); return true; }
        if (is(k, "Transparency")) { g.bgTransparency = t01(); return true; }
        if (is(k, "Offset"))       { g.shadowOffset = LuaApi::checkVector2(L, 3); return true; }
        if (is(k, "Blur") || is(k, "Size")) { g.shadowBlur = std::clamp(num(), 0.0f, 100.0f); return true; }
        if (is(k, "Spread"))       { g.shadowSpread = std::clamp(num(), -100.0f, 100.0f); return true; }
        if (is(k, "Enabled"))      { n->enabled = lua_toboolean(L, 3); return true; }
        return false;
    }
    if (g.type == GuiType::UIBlur) {
        if (is(k, "Size"))         { g.blurSize = std::clamp(num(), 0.0f, 100.0f); return true; }
        if (is(k, "Enabled"))      { n->enabled = lua_toboolean(L, 3); return true; }
        return false;
    }
    if (g.type == GuiType::UIStroke) {
        if (is(k, "Color"))        { g.borderColor = LuaApi::checkColor3(L, 3); return true; }
        if (is(k, "Thickness"))    { g.thickness = std::max(0.0f, num()); return true; }
        if (is(k, "Transparency")) { g.bgTransparency = t01(); return true; }
        if (is(k, "Enabled"))      { n->enabled = lua_toboolean(L, 3); return true; }
        if (is(k, "ApplyStrokeMode") || is(k, "LineJoinMode")) return true;
        return false;
    }
    if (g.type == GuiType::UIGradient) {   // Color: a ColorSequence (or a Color3); Transparency: a NumberSequence (or a number)
        if (is(k, "Color"))        { g.gradColor = checkColorSequence(L, 3); return true; }
        if (is(k, "Transparency")) { g.gradTransparency = checkNumberSequence(L, 3, 0.0f, 1.0f); return true; }
        if (is(k, "Rotation"))     { const float r = num(); g.gradRotation = std::isfinite(r) ? std::fmod(r, 360.0f) : 0.0f; return true; }
        if (is(k, "Offset"))       { g.gradOffset = LuaApi::checkVector2(L, 3); return true; }
        if (is(k, "Enabled"))      { n->enabled = lua_toboolean(L, 3); return true; }
        return false;
    }
    if (g.type == GuiType::UIScale) {
        if (is(k, "Scale")) {
            const float v = num();
            if (!std::isfinite(v) || v < 0.0f) luaL_error(L, "UIScale.Scale must be 0 or more (got %f)", (double)v);
            g.scale = std::min(v, 100.0f);
            return true;
        }
        return false;
    }
    if (g.type == GuiType::UIAspectRatioConstraint) {
        if (is(k, "AspectRatio")) {
            const float v = num();
            if (!std::isfinite(v) || v <= 0.0f) luaL_error(L, "AspectRatio must be more than 0 (width / height, got %f)", (double)v);
            g.aspectRatio = std::clamp(v, 0.001f, 1000.0f);
            return true;
        }
        if (is(k, "AspectType")) {   // Enum.AspectType.FitWithinMaxSize / ScaleWithParentSize
            const char* v = luaL_checkstring(L, 3);
            if (is(v, "FitWithinMaxSize")) g.aspectType = 0;
            else if (is(v, "ScaleWithParentSize")) g.aspectType = 1;
            else luaL_error(L, "'%s' isn't an AspectType (FitWithinMaxSize or ScaleWithParentSize)", v);
            return true;
        }
        if (is(k, "DominantAxis")) {   // Enum.DominantAxis.Width / Height
            const char* v = luaL_checkstring(L, 3);
            if (is(v, "Width")) g.dominantAxis = 0;
            else if (is(v, "Height")) g.dominantAxis = 1;
            else luaL_error(L, "'%s' isn't a DominantAxis (Width or Height)", v);
            return true;
        }
        return false;
    }
    if (g.type == GuiType::ViewportFrame) {
        if (is(k, "CurrentCamera")) {   // a Camera (made with Instance.new("Camera")), or nil
            if (lua_isnoneornil(L, 3)) { g.camera = 0; return true; }
            if (luaL_testudata(L, 3, kCam))
                luaL_error(L, "CurrentCamera: use a Camera made with Instance.new(\"Camera\") (workspace.CurrentCamera is the player's own)");
            SceneNode* c = LuaApi::checkNode(L, 3);
            if (!c->isCamera()) luaL_error(L, "CurrentCamera must be a Camera, not %s \"%s\"", className(L, c), c->name.c_str());
            g.camera = c->id;
            if (!c->parent) {   // (a Camera with no Parent goes in the frame, so it's saved and copied with it)
                std::string err;
                E(L)->setParent(c, n, err);
            }
            return true;
        }
        if (is(k, "Ambient"))        { g.ambient = glm::clamp(LuaApi::checkColor3(L, 3), 0.0f, 1.0f); return true; }
        if (is(k, "LightColor"))     { g.lightColor = glm::clamp(LuaApi::checkColor3(L, 3), 0.0f, 1.0f); return true; }
        if (is(k, "LightDirection")) { g.lightDir = LuaApi::checkVector3(L, 3); return true; }
        if (is(k, "ImageColor3"))    { g.imageColor = LuaApi::checkColor3(L, 3); return true; }
        if (is(k, "ImageTransparency")) { g.imageTransparency = t01(); return true; }
    }
    if (g.type == GuiType::VideoFrame) {
        if (is(k, "Video"))          { g.video = std::string(luaL_checkstring(L, 3)).substr(0, 1000); return true; }
        if (is(k, "Playing"))        { g.playing = lua_toboolean(L, 3); return true; }
        if (is(k, "Looped"))         { g.looped = lua_toboolean(L, 3); return true; }
        if (is(k, "Volume"))         { g.volume = std::clamp((float)luaL_checknumber(L, 3), 0.0f, 10.0f); return true; }
        if (is(k, "TimePosition"))   { Videos::seek(*n, luaL_checknumber(L, 3)); return true; }
        if (is(k, "ImageColor3"))    { g.imageColor = LuaApi::checkColor3(L, 3); return true; }
        if (is(k, "ImageTransparency")) { g.imageTransparency = t01(); return true; }
        if (is(k, "TimeLength") || is(k, "IsLoaded") || is(k, "Resolution"))
            luaL_error(L, "%s can't be set: it comes from the video file", k);
    }
    if (isGuiLayout(g.type)) {
        if (is(k, "FillDirection"))       { g.fill = is(luaL_checkstring(L, 3), "Horizontal") ? 1 : 0; return true; }
        if (is(k, "HorizontalAlignment")) { g.hAlign = parseAlign(luaL_checkstring(L, 3)); return true; }
        if (is(k, "VerticalAlignment"))   { g.vAlign = parseAlign(luaL_checkstring(L, 3)); return true; }
        if (is(k, "SortOrder"))           { g.sortByName = is(luaL_checkstring(L, 3), "Name"); return true; }
        if (g.type == GuiType::UIListLayout && is(k, "Padding")) {
            glm::vec2 u = LuaApi::checkUDim(L, 3);
            g.padding = {u.x, u.y, u.x, u.y};
            return true;
        }
        if (g.type == GuiType::UIGridLayout) {
            if (is(k, "CellSize"))    { g.cellSize = LuaApi::checkUDim2(L, 3); return true; }
            if (is(k, "CellPadding")) { g.padding = LuaApi::checkUDim2(L, 3); return true; }
            if (is(k, "FillDirectionMaxCells")) { g.maxCells = std::max(0, (int)luaL_checkinteger(L, 3)); return true; }
            if (is(k, "StartCorner")) return true;   // (accepted: always the top left)
        }
        if (is(k, "Wraps") || is(k, "HorizontalFlex") || is(k, "VerticalFlex") || is(k, "ItemLineAlignment")) return true;
        return false;
    }
    if (g.type == GuiType::UIPadding) {
        static const char* const kSides[4] = {"PaddingLeft", "PaddingTop", "PaddingRight", "PaddingBottom"};
        for (int i = 0; i < 4; ++i)
            if (is(k, kSides[i])) {
                glm::vec2 u = LuaApi::checkUDim(L, 3);
                g.padScale[i] = u.x;
                g.padPx[i] = u.y;
                return true;
            }
        return false;
    }
    if (g.type == GuiType::TextBox) {
        if (is(k, "PlaceholderText"))   { g.placeholder = luaL_tolstring(L, 3, nullptr); lua_pop(L, 1); return true; }
        if (is(k, "PlaceholderColor3")) { g.placeholderColor = LuaApi::checkColor3(L, 3); return true; }
        if (is(k, "ClearTextOnFocus"))  { g.clearOnFocus = lua_toboolean(L, 3); return true; }
        if (is(k, "TextEditable"))      { g.editable = lua_toboolean(L, 3); return true; }
        if (is(k, "MultiLine"))         { g.multiLine = lua_toboolean(L, 3); return true; }
        if (is(k, "Text")) {   // (Changed fires, like when someone types)
            std::string v = luaL_tolstring(L, 3, nullptr);
            lua_pop(L, 1);
            if (v != g.text) { g.text = v; E(L)->firePropertyChanged(n->id, "Text"); }
            return true;
        }
    }
    if (g.type == GuiType::ScrollingFrame) {
        if (is(k, "CanvasSize"))        { g.canvasSize = LuaApi::checkUDim2(L, 3); return true; }
        if (is(k, "CanvasPosition"))    { g.canvasPos = glm::max(glm::vec2(0.0f), LuaApi::checkVector2(L, 3)); return true; }
        if (is(k, "ScrollBarThickness")) { g.scrollBar = std::clamp((int)luaL_checkinteger(L, 3), 0, 100); return true; }
        if (is(k, "ScrollBarImageColor3")) { g.scrollColor = LuaApi::checkColor3(L, 3); return true; }
        if (is(k, "ScrollBarImageTransparency")) { g.scrollTransparency = t01(); return true; }
        if (is(k, "ScrollingDirection")) { g.scrollDir = std::max(1, parseAxes(luaL_checkstring(L, 3))); return true; }
        if (is(k, "AutomaticCanvasSize")) { g.autoCanvas = parseAxes(luaL_checkstring(L, 3)); return true; }
        if (is(k, "ScrollingEnabled"))  { g.scrolling = lua_toboolean(L, 3); return true; }
        if (is(k, "ElasticBehavior") || is(k, "VerticalScrollBarInset") || is(k, "HorizontalScrollBarInset") ||
            is(k, "TopImage") || is(k, "MidImage") || is(k, "BottomImage") || is(k, "VerticalScrollBarPosition")) return true;
    }
    if (n->isGuiObject()) {
        if (is(k, "AutomaticSize"))    { g.autoSize = parseAxes(enumName(L, 3).c_str()); return true; }
        if (is(k, "Interactable"))     { g.interactable = lua_toboolean(L, 3); return true; }
    }
    if (hasText(n)) {
        if (is(k, "TextTruncate"))     { g.truncate = enumName(L, 3) != "None"; return true; }
        if (is(k, "MaxVisibleGraphemes")) { g.maxGraphemes = std::max(-1, (int)luaL_checknumber(L, 3)); return true; }
    }
    if (hasImage(n)) {
        if (is(k, "ImageRectOffset"))  { g.rectOffset = glm::max(glm::vec2(0.0f), LuaApi::checkVector2(L, 3)); return true; }
        if (is(k, "ImageRectSize"))    { g.rectSize = glm::max(glm::vec2(0.0f), LuaApi::checkVector2(L, 3)); return true; }
        if (is(k, "ScaleType"))        { g.scaleType = parseScaleType(L, 3); return true; }
        if (is(k, "SliceCenter"))      { g.sliceCenter = checkRect(L, 3); return true; }
        if (is(k, "SliceScale"))       { g.sliceScale = std::clamp(num(), 0.01f, 100.0f); return true; }
        if (is(k, "TileSize"))         { g.tileSize = LuaApi::checkUDim2(L, 3); return true; }
        if (g.type == GuiType::ImageButton) {
            if (is(k, "HoverImage"))   { g.hoverImage = Online::assetRef(luaL_checkstring(L, 3)); return true; }
            if (is(k, "PressedImage")) { g.pressedImage = Online::assetRef(luaL_checkstring(L, 3)); return true; }
        }
    }
    if (is(k, "LayoutOrder"))      { g.layoutOrder = (int)luaL_checkinteger(L, 3); return true; }
    if (is(k, "Position"))         { g.pos = LuaApi::checkUDim2(L, 3); return true; }
    if (is(k, "Size"))             { g.size = LuaApi::checkUDim2(L, 3); return true; }
    if (is(k, "AnchorPoint"))      { g.anchor = LuaApi::checkVector2(L, 3); return true; }
    if (is(k, "Visible"))          { n->visible = lua_toboolean(L, 3); return true; }
    if (is(k, "BackgroundColor3")) { g.bg = LuaApi::checkColor3(L, 3); return true; }
    if (is(k, "BackgroundTransparency") || is(k, "Transparency")) { g.bgTransparency = t01(); return true; }
    if (is(k, "BorderColor3"))     { g.borderColor = LuaApi::checkColor3(L, 3); return true; }
    if (is(k, "BorderSizePixel"))  { g.border = std::max(0, (int)luaL_checkinteger(L, 3)); return true; }
    if (is(k, "ZIndex"))           { g.zIndex = (int)luaL_checkinteger(L, 3); return true; }
    if (is(k, "ClipsDescendants")) { g.clips = lua_toboolean(L, 3); return true; }
    if (is(k, "Active") || is(k, "Selectable")) return true;
    if (hasText(n)) {
        if (is(k, "Text"))             { g.text = luaL_tolstring(L, 3, nullptr); lua_pop(L, 1); return true; }
        if (is(k, "TextColor3"))       { g.textColor = LuaApi::checkColor3(L, 3); return true; }
        if (is(k, "TextSize"))         { g.textSize = std::clamp(num(), 1.0f, 200.0f); return true; }
        if (is(k, "FontSize")) {   // Roblox's old name: Enum.FontSize.Size14 (or a number)
            std::string v = lua_type(L, 3) == LUA_TNUMBER ? std::to_string((int)lua_tonumber(L, 3)) : luaL_tolstring(L, 3, nullptr);
            if (lua_type(L, 3) != LUA_TNUMBER) lua_pop(L, 1);
            const size_t at = v.find_last_not_of("0123456789");
            const std::string digits = at == std::string::npos ? v : v.substr(at + 1);
            if (!digits.empty()) g.textSize = std::clamp((float)std::atof(digits.c_str()), 1.0f, 200.0f);
            return true;
        }
        if (is(k, "TextScaled"))       { g.textScaled = lua_toboolean(L, 3); return true; }
        if (is(k, "TextWrapped"))      { g.textWrapped = lua_toboolean(L, 3); return true; }
        if (is(k, "TextXAlignment"))   { g.xAlign = parseAlign(luaL_checkstring(L, 3)); return true; }
        if (is(k, "TextYAlignment"))   { g.yAlign = parseAlign(luaL_checkstring(L, 3)); return true; }
        if (is(k, "TextTransparency")) { g.textTransparency = t01(); return true; }
        if (is(k, "TextStrokeColor3")) { g.strokeColor = LuaApi::checkColor3(L, 3); return true; }
        if (is(k, "TextStrokeTransparency")) { g.strokeTransparency = t01(); return true; }
        if (is(k, "Bold"))             { g.bold = lua_toboolean(L, 3); return true; }   // (Font then reads SourceSansBold)
        if (is(k, "RichText"))         { g.richText = lua_toboolean(L, 3); return true; }
        if (is(k, "Font")) {   // Enum.Font.SourceSansBold -> bold; every font looks the same otherwise
            std::string f = luaL_tolstring(L, 3, nullptr);
            lua_pop(L, 1);
            g.bold = f.find("Bold") != std::string::npos || f.find("Black") != std::string::npos || f == "Arcade" ||
                     f == "FredokaOne" || f == "LuckiestGuy";
            return true;
        }
    }
    if (hasImage(n)) {
        if (is(k, "Image"))             { g.image = Online::assetRef(luaL_checkstring(L, 3)); return true; }
        if (is(k, "ImageColor3"))       { g.imageColor = LuaApi::checkColor3(L, 3); return true; }
        if (is(k, "ImageTransparency")) { g.imageTransparency = t01(); return true; }
    }
    if (n->isGuiButton() && is(k, "AutoButtonColor")) { g.autoButtonColor = lua_toboolean(L, 3); return true; }
    return false;
}

// seat:Sit(humanoid): put that character on the seat (our own character only;
// other players sit by touching it themselves).
// ColorSequence / NumberSequence <-> keypoints (the Lua side is in the prelude).
void pushColorSequence(lua_State* L, const std::vector<ColorKey>& keys) {
    lua_getglobal(L, "ColorSequence");
    lua_getfield(L, -1, "new");
    lua_remove(L, -2);
    lua_createtable(L, (int)keys.size(), 0);
    for (size_t i = 0; i < keys.size(); ++i) {
        lua_getglobal(L, "ColorSequenceKeypoint");
        lua_getfield(L, -1, "new");
        lua_remove(L, -2);
        lua_pushnumber(L, keys[i].t);
        LuaApi::pushColor3(L, keys[i].c);
        lua_call(L, 2, 1);
        lua_rawseti(L, -2, (int)i + 1);
    }
    lua_call(L, 1, 1);
}
void pushNumberSequence(lua_State* L, const std::vector<NumberKey>& keys) {
    lua_getglobal(L, "NumberSequence");
    lua_getfield(L, -1, "new");
    lua_remove(L, -2);
    lua_createtable(L, (int)keys.size(), 0);
    for (size_t i = 0; i < keys.size(); ++i) {
        lua_getglobal(L, "NumberSequenceKeypoint");
        lua_getfield(L, -1, "new");
        lua_remove(L, -2);
        lua_pushnumber(L, keys[i].t);
        lua_pushnumber(L, keys[i].v);
        lua_call(L, 2, 1);
        lua_rawseti(L, -2, (int)i + 1);
    }
    lua_call(L, 1, 1);
}
// Reads a sequence's keypoints at idx (or a plain Color3 / number: the same all along).
template <typename Key, typename Read>
std::vector<Key> readSequence(lua_State* L, int idx, const char* what, Read read) {
    std::vector<Key> keys;
    if (lua_istable(L, idx)) {
        lua_getfield(L, idx, "Keypoints");
        if (lua_istable(L, -1)) {
            const int n = std::min((int)lua_rawlen(L, -1), 20);
            for (int i = 1; i <= n; ++i) {
                lua_rawgeti(L, -1, i);
                if (lua_istable(L, -1)) {
                    lua_getfield(L, -1, "Time");
                    lua_getfield(L, -2, "Value");
                    keys.push_back({std::clamp((float)lua_tonumber(L, -2), 0.0f, 1.0f), read(L, lua_gettop(L))});
                    lua_pop(L, 2);
                }
                lua_pop(L, 1);
            }
        }
        lua_pop(L, 1);
    } else {
        keys.push_back({0.0f, read(L, idx)});
        keys.push_back({1.0f, read(L, idx)});
    }
    if (keys.empty()) luaL_error(L, "expected a %s", what);
    std::stable_sort(keys.begin(), keys.end(), [](const Key& a, const Key& b) { return a.t < b.t; });
    return keys;
}
std::vector<ColorKey> checkColorSequence(lua_State* L, int idx) {
    return readSequence<ColorKey>(L, idx, "ColorSequence", [](lua_State* L, int i) { return glm::clamp(LuaApi::checkColor3(L, i), 0.0f, 1.0f); });
}
std::vector<NumberKey> checkNumberSequence(lua_State* L, int idx, float lo, float hi) {
    return readSequence<NumberKey>(L, idx, "NumberSequence", [lo, hi](lua_State* L, int i) { return std::clamp((float)luaL_checknumber(L, i), lo, hi); });
}
SceneNode* attachmentArg(lua_State* L, int idx) {
    if (lua_isnoneornil(L, idx)) return nullptr;
    SceneNode* a = LuaApi::checkNode(L, idx);
    if (!a->isAttachment()) luaL_error(L, "%s is not an Attachment", a->name.c_str());
    return a;
}
int trail_Clear(lua_State* L) {
    SceneNode* n = LuaApi::checkNode(L, 1);
    if (n->kind == NodeKind::Trail) ++n->effect.clears;
    return 0;
}
int noop(lua_State*) { return 0; }

// --- ParticleEmitter / Fire / Smoke / Sparkles ---------------------------------------
void pushNumberRange(lua_State* L, glm::vec2 r) {
    lua_getglobal(L, "NumberRange");
    lua_getfield(L, -1, "new");
    lua_remove(L, -2);
    lua_pushnumber(L, r.x);
    lua_pushnumber(L, r.y);
    lua_call(L, 2, 1);
}
// A NumberRange (or a plain number: the same both ends).
glm::vec2 checkNumberRange(lua_State* L, int idx, float lo, float hi) {
    glm::vec2 r;
    if (lua_istable(L, idx)) {
        lua_getfield(L, idx, "Min");
        lua_getfield(L, idx, "Max");
        if (!lua_isnumber(L, -2) || !lua_isnumber(L, -1)) luaL_error(L, "expected a NumberRange");
        r = {(float)lua_tonumber(L, -2), (float)lua_tonumber(L, -1)};
        lua_pop(L, 2);
    } else {
        if (!lua_isnumber(L, idx)) luaL_error(L, "expected a NumberRange (NumberRange.new(min, max)), got %s", luaL_typename(L, idx));
        r = glm::vec2((float)lua_tonumber(L, idx));
    }
    r = glm::clamp(r, lo, hi);
    if (r.y < r.x) std::swap(r.x, r.y);
    return r;
}
// Enum.NormalId.Top / "Top" / 1 -> Face::Top
bool parseFace(lua_State* L, int idx, Face& out) {
    if (lua_type(L, idx) == LUA_TNUMBER) {
        const int i = (int)lua_tointeger(L, idx);
        if (i < 0 || i > 5) return false;
        out = (Face)i;
        return true;
    }
    std::string s = luaL_tolstring(L, idx, nullptr);
    lua_pop(L, 1);
    if (const size_t dot = s.rfind('.'); dot != std::string::npos) s = s.substr(dot + 1);
    for (int i = 0; i < 6; ++i) if (s == kFaceNames[i]) { out = (Face)i; return true; }
    return false;
}
// emitter:Emit(count = 16): that many particles at once (on every player's screen).
int particle_Emit(lua_State* L) {
    SceneNode* n = LuaApi::checkNode(L, 1);
    if (!n->isParticles() || n->particle.type != ParticleType::ParticleEmitter)
        return luaL_error(L, "Emit is a ParticleEmitter method (%s is a %s)", n->name.c_str(), className(L, n));
    const double want = luaL_optnumber(L, 2, 16.0);
    if (want != want) return luaL_error(L, "Emit needs a number of particles");
    const int count = (int)std::clamp(want, 0.0, (double)kMaxSpritesPerEmitter);
    n->particle.emits += count;
    n->particle.pendingEmit = std::min(n->particle.pendingEmit + count, kMaxSpritesPerEmitter);
    return 0;
}
// emitter:Clear(): its particles vanish.
int particle_Clear(lua_State* L) {
    SceneNode* n = LuaApi::checkNode(L, 1);
    if (!n->isParticles()) return luaL_error(L, "Clear: %s isn't a ParticleEmitter", n->name.c_str());
    ++n->particle.clears;
    n->particle.pendingClear = true;
    return 0;
}
bool particleIndex(lua_State* L, SceneNode* n, const char* k) {
    const ParticleProps& p = n->particle;
    if (is(k, "Enabled"))   { lua_pushboolean(L, n->enabled); return true; }
    if (is(k, "TimeScale")) { lua_pushnumber(L, 1); return true; }
    switch (p.type) {
        case ParticleType::Fire:
            if (is(k, "Color"))          { LuaApi::pushColor3(L, p.color1); return true; }
            if (is(k, "SecondaryColor")) { LuaApi::pushColor3(L, p.color2); return true; }
            if (is(k, "Size"))           { lua_pushnumber(L, p.fxSize); return true; }
            if (is(k, "Heat"))           { lua_pushnumber(L, p.rise); return true; }
            return false;
        case ParticleType::Smoke:
            if (is(k, "Color"))        { LuaApi::pushColor3(L, p.color1); return true; }
            if (is(k, "Opacity"))      { lua_pushnumber(L, p.opacity); return true; }
            if (is(k, "RiseVelocity")) { lua_pushnumber(L, p.rise); return true; }
            if (is(k, "Size"))         { lua_pushnumber(L, p.fxSize); return true; }
            return false;
        case ParticleType::Sparkles:
            if (is(k, "SparkleColor") || is(k, "Color")) { LuaApi::pushColor3(L, p.color1); return true; }
            return false;
        default: break;
    }
    if (is(k, "Rate"))              { lua_pushnumber(L, p.rate); return true; }
    if (is(k, "Lifetime"))          { pushNumberRange(L, p.lifetime); return true; }
    if (is(k, "Speed"))             { pushNumberRange(L, p.speed); return true; }
    if (is(k, "SpreadAngle"))       { LuaApi::pushVector2(L, p.spread); return true; }
    if (is(k, "Rotation"))          { pushNumberRange(L, p.rotation); return true; }
    if (is(k, "RotSpeed"))          { pushNumberRange(L, p.rotSpeed); return true; }
    if (is(k, "Color"))             { pushColorSequence(L, p.color); return true; }
    if (is(k, "Size"))              { pushNumberSequence(L, p.size); return true; }
    if (is(k, "Transparency"))      { pushNumberSequence(L, p.transparency); return true; }
    if (is(k, "Texture"))           { lua_pushstring(L, p.texture.c_str()); return true; }
    if (is(k, "LightEmission"))     { lua_pushnumber(L, p.lightEmission); return true; }
    if (is(k, "LightInfluence"))    { lua_pushnumber(L, 1.0 - p.lightEmission); return true; }
    if (is(k, "Acceleration"))      { LuaApi::pushVector3(L, p.acceleration); return true; }
    if (is(k, "Drag"))              { lua_pushnumber(L, p.drag); return true; }
    if (is(k, "EmissionDirection")) { lua_pushstring(L, kFaceNames[(int)p.direction]); return true; }
    if (is(k, "LockedToPart"))      { lua_pushboolean(L, p.locked); return true; }
    if (is(k, "Emit"))              { lua_pushcfunction(L, particle_Emit); return true; }
    if (is(k, "Clear"))             { lua_pushcfunction(L, particle_Clear); return true; }
    if (is(k, "ZOffset") || is(k, "VelocityInheritance") || is(k, "Squash")) { lua_pushnumber(L, 0); return true; }
    if (is(k, "Brightness"))        { lua_pushnumber(L, 1); return true; }
    return false;
}
bool particleNewIndex(lua_State* L, SceneNode* n, const char* k) {
    ParticleProps& p = n->particle;
    auto num = [&](float lo, float hi) { return std::clamp((float)luaL_checknumber(L, 3), lo, hi); };
    auto color = [&] { return glm::clamp(LuaApi::checkColor3(L, 3), 0.0f, 1.0f); };
    if (is(k, "Enabled"))   { n->enabled = lua_toboolean(L, 3); return true; }
    if (is(k, "TimeScale")) return true;   // (always normal speed)
    switch (p.type) {
        case ParticleType::Fire:
            if (is(k, "Color"))          { p.color1 = color(); return true; }
            if (is(k, "SecondaryColor")) { p.color2 = color(); return true; }
            if (is(k, "Size"))           { p.fxSize = num(2.0f, 30.0f); return true; }
            if (is(k, "Heat"))           { p.rise = num(-25.0f, 25.0f); return true; }
            return false;
        case ParticleType::Smoke:
            if (is(k, "Color"))        { p.color1 = color(); return true; }
            if (is(k, "Opacity"))      { p.opacity = num(0.0f, 1.0f); return true; }
            if (is(k, "RiseVelocity")) { p.rise = num(-25.0f, 25.0f); return true; }
            if (is(k, "Size"))         { p.fxSize = num(0.1f, 100.0f); return true; }
            return false;
        case ParticleType::Sparkles:
            if (is(k, "SparkleColor") || is(k, "Color")) { p.color1 = color(); return true; }
            return false;
        default: break;
    }
    if (is(k, "Rate"))          { p.rate = num(0.0f, 1e6f); return true; }   // (how many can be out at once is capped)
    if (is(k, "Lifetime"))      { p.lifetime = checkNumberRange(L, 3, 0.0f, 1000.0f); return true; }
    if (is(k, "Speed"))         { p.speed = checkNumberRange(L, 3, -1e4f, 1e4f); return true; }
    if (is(k, "SpreadAngle"))   { p.spread = glm::clamp(LuaApi::checkVector2(L, 3), -360.0f, 360.0f); return true; }
    if (is(k, "Rotation"))      { p.rotation = checkNumberRange(L, 3, -36000.0f, 36000.0f); return true; }
    if (is(k, "RotSpeed"))      { p.rotSpeed = checkNumberRange(L, 3, -36000.0f, 36000.0f); return true; }
    if (is(k, "Color"))         { p.color = checkColorSequence(L, 3); return true; }
    if (is(k, "Size"))          { p.size = checkNumberSequence(L, 3, 0.0f, 1000.0f); return true; }
    if (is(k, "Transparency"))  { p.transparency = checkNumberSequence(L, 3, 0.0f, 1.0f); return true; }
    if (is(k, "Texture"))       { p.texture = particleTexture(Online::assetRef(luaL_checkstring(L, 3))); return true; }
    if (is(k, "LightEmission")) { p.lightEmission = num(0.0f, 1.0f); return true; }
    if (is(k, "Acceleration"))  { p.acceleration = glm::clamp(LuaApi::checkVector3(L, 3), -1e4f, 1e4f); return true; }
    if (is(k, "Drag"))          { p.drag = num(-100.0f, 100.0f); return true; }
    if (is(k, "EmissionDirection")) {
        if (!parseFace(L, 3, p.direction)) luaL_error(L, "EmissionDirection must be an Enum.NormalId (Top, Bottom, Left, Right, Front or Back)");
        return true;
    }
    if (is(k, "LockedToPart"))  { p.locked = lua_toboolean(L, 3); return true; }
    // Accepted so Roblox scripts run, but they don't change how it looks here.
    if (is(k, "LightInfluence") || is(k, "ZOffset") || is(k, "VelocityInheritance") || is(k, "Squash") ||
        is(k, "Brightness") || is(k, "Orientation") || is(k, "Shape") || is(k, "ShapeStyle") || is(k, "ShapeInOut") ||
        is(k, "ShapePartial") || is(k, "FlipbookLayout") || is(k, "FlipbookMode") || is(k, "FlipbookFramerate") ||
        is(k, "FlipbookStartRandom") || is(k, "WindAffectsDrag")) return true;
    return false;
}

int seat_sit(lua_State* L) {
    SceneNode* seat = LuaApi::checkNode(L, 1);
    uint64_t who = 0;
    if (auto* h = static_cast<uint64_t*>(luaL_testudata(L, 2, kHum))) who = *h;
    Player* p = E(L)->scene()->player();
    if (p && who && p->rootId() == who) p->sit(seat);
    return 0;
}

// --- Stand-ins (StandIns.h): Roblox classes kept as one of our objects plus attributes ---

Attribute* findAttr(SceneNode* n, const char* name) {
    for (Attribute& a : n->attributes) if (a.name == name) return &a;
    return nullptr;
}

std::string cframeText(const glm::mat4& m) {
    std::string s;
    char buf[32];
    for (int c = 0; c < 4; ++c)
        for (int r = 0; r < 4; ++r) { std::snprintf(buf, sizeof buf, "%.9g ", m[c][r]); s += buf; }
    return s;
}
glm::mat4 cframeFromText(const std::string& s) {
    glm::mat4 m(1.0f);
    const char* p = s.c_str();
    for (int i = 0; i < 16 && *p; ++i) {
        char* end = nullptr;
        float v = std::strtof(p, &end);
        if (end == p) return glm::mat4(1.0f);
        m[i / 4][i % 4] = v;
        p = end;
    }
    return m;
}

// The new object for Instance.new(name), with its properties at their starting values.
std::unique_ptr<SceneNode> makeStandIn(const StandIns::Class& c) {
    std::unique_ptr<SceneNode> n;
    switch (c.base) {
        case StandIns::Base::Model: n = std::make_unique<SceneNode>(c.name, NodeKind::Model); break;
        case StandIns::Base::Part:
            n = std::make_unique<SceneNode>(c.name);
            n->primitiveType = PrimitiveType::Cube;
            n->mesh     = MeshLibrary::get(PrimitiveType::Cube);
            n->anchored = false;
            n->color    = {0.64f, 0.64f, 0.66f};
            n->transform.position = {0.0f, 0.5f, 0.0f};
            if (std::strcmp(c.name, "NegateOperation") == 0) n->transparency = 0.5f;
            break;
        case StandIns::Base::Remote: n = std::make_unique<SceneNode>(c.name, NodeKind::Remote); break;
        case StandIns::Base::SpotLight:
            n = std::make_unique<SceneNode>(c.name, NodeKind::Light);
            n->lightType = LightType::Spot;
            n->color = {1.0f, 1.0f, 1.0f};
            break;
        case StandIns::Base::Decal:
            n = std::make_unique<SceneNode>(c.name, NodeKind::Decal);
            n->color = {1.0f, 1.0f, 1.0f};
            break;
        case StandIns::Base::Frame:
            n = std::make_unique<SceneNode>(c.name, NodeKind::Gui);
            n->gui.type = GuiType::Frame;
            Guis::setDefaults(*n);
            break;
    }
    Attribute rc; rc.name = "RobloxClass"; rc.type = Attribute::String; rc.s = c.name;
    n->attributes.push_back(rc);
    for (const StandIns::Prop& p : c.props) {
        Attribute a;
        a.name = p.name;
        switch (p.type) {
            case StandIns::Type::Bool:     a.type = Attribute::Bool;   a.b = p.n != 0; break;
            case StandIns::Type::Number:   a.type = Attribute::Number; a.n = p.n; break;
            case StandIns::Type::String:   a.type = Attribute::String; a.s = p.s; break;
            case StandIns::Type::Vector3:
            case StandIns::Type::Vector2:  a.type = Attribute::Vector3; a.v = {p.x, p.y, p.z}; break;
            case StandIns::Type::Color3:   a.type = Attribute::Color3;  a.v = {p.x, p.y, p.z}; break;
            case StandIns::Type::Instance: a.type = Attribute::Number;  a.n = 0; break;   // (the object's id; 0 = nil)
            case StandIns::Type::CFrame:   a.type = Attribute::String;  a.s = ""; break;  // ("" = CFrame.new())
        }
        n->attributes.push_back(a);
    }
    if (!c.works) {
        static std::vector<std::string> warned;
        if (std::find(warned.begin(), warned.end(), c.name) == warned.end()) {
            warned.push_back(c.name);
            Log::warn(std::string(c.name) + " can be made and keeps its properties, but it doesn't do anything in Guts&Bolts yet");
        }
    }
    return n;
}

void pushStandInProp(lua_State* L, SceneNode* n, const StandIns::Prop& p) {
    const Attribute* a = findAttr(n, p.name);
    if (!a) { lua_pushnil(L); return; }
    switch (p.type) {
        case StandIns::Type::Instance: {
            SceneNode* o = a->n > 0 ? E(L)->resolve((uint64_t)a->n) : nullptr;
            if (o && o == E(L)->scene()->lightingFolder(false)) LuaApi::pushLighting(L);
            else if (o) LuaApi::pushInstance(L, o->id);
            else lua_pushnil(L);
            return;
        }
        case StandIns::Type::CFrame:  LuaApi::pushCFrame(L, cframeFromText(a->s)); return;
        case StandIns::Type::Vector2: LuaApi::pushVector2(L, glm::vec2(a->v.x, a->v.y)); return;
        default: pushAttribute(L, *a); return;
    }
}

// Lighting's fog and clouds from an Atmosphere / Clouds, and a BodyColors' colours on its character.
void applyStandIn(lua_State* L, SceneNode* n, const StandIns::Class* c) {
    if (!c || !n->parent) return;
    Scene* scene = E(L)->scene();
    auto num = [&](const char* k, float d) { const Attribute* a = findAttr(n, k); return a && a->type == Attribute::Number ? (float)a->n : d; };
    auto col = [&](const char* k, glm::vec3 d) { const Attribute* a = findAttr(n, k); return a && a->type == Attribute::Color3 ? a->v : d; };
    auto flag = [&](const char* k, bool d) { const Attribute* a = findAttr(n, k); return a && a->type == Attribute::Bool ? a->b : d; };
    const bool inLighting = n->parent == scene->lightingFolder(false);
    if (std::strcmp(c->name, "Atmosphere") == 0 && inLighting) {
        Environment& e = scene->environment();
        const float density = glm::clamp(num("Density", 0.395f), 0.0f, 1.0f);
        e.fogEnabled = density > 0.0f;
        e.fogDensity = density * 0.03f;   // (0.395, Roblox's starting Density, is about our usual fog)
        e.fogColor   = col("Color", glm::vec3(0.78f));
        e.fogSunGlow = glm::clamp(0.3f + num("Glare", 0.0f) * 0.07f, 0.0f, 1.0f);
        e.fogWisps   = glm::clamp(num("Haze", 0.0f) / 10.0f, 0.0f, 1.0f);
    } else if (std::strcmp(c->name, "Clouds") == 0 && (inLighting || n->parent->id == Scene::kTerrainId ||
                                                       n->parent->name == "Terrain")) {
        Environment& e = scene->environment();
        e.clouds     = flag("Enabled", true);
        e.cloudCover = glm::clamp(num("Cover", 0.5f), 0.0f, 1.0f);
        e.cloudColor = col("Color", glm::vec3(1.0f));
    } else if (std::strcmp(c->name, "BodyColors") == 0 && n->parent->kind == NodeKind::Model) {
        struct Limb { const char* prop; const char* parts[4]; };
        static const Limb limbs[] = {
            {"HeadColor3", {"Head"}},
            {"TorsoColor3", {"Torso", "UpperTorso", "LowerTorso"}},
            {"LeftArmColor3", {"Left Arm", "LeftUpperArm", "LeftLowerArm", "LeftHand"}},
            {"RightArmColor3", {"Right Arm", "RightUpperArm", "RightLowerArm", "RightHand"}},
            {"LeftLegColor3", {"Left Leg", "LeftUpperLeg", "LeftLowerLeg", "LeftFoot"}},
            {"RightLegColor3", {"Right Leg", "RightUpperLeg", "RightLowerLeg", "RightFoot"}},
        };
        for (const Limb& l : limbs) {
            const Attribute* a = findAttr(n, l.prop);
            if (!a || a->type != Attribute::Color3) continue;
            for (const char* name : l.parts)
                if (name)
                    if (SceneNode* part = n->parent->findChild(name))
                        if (part->isPart()) part->color = a->v;
        }
    }
}

// obj.Property for a stand-in's own properties that aren't plain attributes, and its methods.
// Returns 0 when it isn't one of them.
int standInIndex(lua_State* L, SceneNode* n, const StandIns::Class* c, const char* k) {
    if (const StandIns::Prop* p = StandIns::prop(c, k)) {
        pushStandInProp(L, n, *p);
        return 1;
    }
    // DataStoreSetOptions:SetMetadata(t) / GetMetadata(): kept on the object (our data stores don't keep metadata yet).
    if (std::strcmp(c->name, "DataStoreSetOptions") == 0 && (is(k, "SetMetadata") || is(k, "GetMetadata"))) {
        lua_pushcfunction(L, is(k, "SetMetadata") ? [](lua_State* L) -> int {
            LuaApi::checkNode(L, 1);
            luaL_checktype(L, 2, LUA_TTABLE);
            lua_getfield(L, LUA_REGISTRYINDEX, "GB.StandInMeta");
            if (lua_isnil(L, -1)) { lua_pop(L, 1); lua_newtable(L); lua_pushvalue(L, -1); lua_setfield(L, LUA_REGISTRYINDEX, "GB.StandInMeta"); }
            lua_pushinteger(L, (lua_Integer)LuaApi::checkNode(L, 1)->id);
            lua_pushvalue(L, 2);
            lua_settable(L, -3);
            return 0;
        } : [](lua_State* L) -> int {
            const uint64_t id = LuaApi::checkNode(L, 1)->id;
            lua_getfield(L, LUA_REGISTRYINDEX, "GB.StandInMeta");
            if (lua_isnil(L, -1)) { lua_newtable(L); return 1; }
            lua_pushinteger(L, (lua_Integer)id);
            lua_gettable(L, -2);
            if (lua_isnil(L, -1)) lua_newtable(L);
            return 1;
        });
        return 1;
    }
    return 0;
}

// obj.Property = value for a stand-in's property: checks the type, keeps it, fires Changed.
void standInSet(lua_State* L, SceneNode* n, const StandIns::Class* c, const StandIns::Prop& p) {
    Attribute v;
    v.name = p.name;
    switch (p.type) {
        case StandIns::Type::Bool:   v.type = Attribute::Bool;   v.b = lua_toboolean(L, 3); break;
        case StandIns::Type::Number: v.type = Attribute::Number; v.n = luaL_checknumber(L, 3); break;
        case StandIns::Type::String:
            v.type = Attribute::String;
            if (lua_type(L, 3) == LUA_TSTRING) v.s = lua_tostring(L, 3);
            else { v.s = luaL_tolstring(L, 3, nullptr); lua_pop(L, 1); }   // (an Enum item or a BrickColor: its name)
            break;
        case StandIns::Type::Vector3: v.type = Attribute::Vector3; v.v = LuaApi::checkVector3(L, 3); break;
        case StandIns::Type::Vector2: { glm::vec2 x = LuaApi::checkVector2(L, 3); v.type = Attribute::Vector3; v.v = {x.x, x.y, 0.0f}; break; }
        case StandIns::Type::Color3:  v.type = Attribute::Color3;  v.v = LuaApi::checkColor3(L, 3); break;
        case StandIns::Type::Instance:
            v.type = Attribute::Number;
            v.n = lua_isnil(L, 3) ? 0.0 : (double)LuaApi::checkNode(L, 3)->id;
            break;
        case StandIns::Type::CFrame: v.type = Attribute::String; v.s = cframeText(LuaApi::checkCFrame(L, 3)); break;
    }
    Attribute* a = findAttr(n, p.name);
    if (a) {
        const bool same = a->type == v.type && a->b == v.b && a->n == v.n && a->s == v.s && a->v == v.v;
        *a = v;
        if (same) return;
    } else {
        n->attributes.push_back(v);
    }
    const uint64_t id = n->id;
    E(L)->fireAttributeChanged(id, p.name);   // (GetPropertyChangedSignal)
    if (c->valueLike) {
        ScriptEngine* eng = E(L);
        const StandIns::Prop* prop = &p;
        eng->fireChanged(id, [eng, id, prop](lua_State* co) {
            if (SceneNode* x = eng->resolve(id)) pushStandInProp(co, x, *prop); else lua_pushnil(co);
            return 1;
        });
    } else {
        E(L)->firePropertyChanged(id, p.name);
    }
    refreshRobloxMeshProperty(L, n, p.name);   // (a MeshPart's MeshId loads the mesh)
    applyStandIn(L, n, c);
}

int inst_index(lua_State* L) {
    auto* ref = static_cast<InstRef*>(luaL_checkudata(L, 1, kInst));
    const char* k = luaL_checkstring(L, 2);

    // Methods first (they work the same for every object).
    lua_getfield(L, LUA_REGISTRYINDEX, "GB.InstanceMethods");
    if (lua_getfield(L, -1, k) != LUA_TNIL) return 1;
    lua_pop(L, 2);
    // A stand-in's own properties (StandIns.h) come before the ones every object has
    // (a Pose's CFrame, a BoxHandleAdornment's Size are its own, not the object's).
    if (ref->id != Scene::kTerrainId)
        if (SceneNode* sn = E(L)->resolve(ref->id))
            if (const StandIns::Class* sc = standIn(sn))
                if (int r = standInIndex(L, sn, sc, k)) return r;
    if (ref->id == Scene::kTerrainId) {   // workspace.Terrain: its own methods, and it lives in the Workspace
        lua_getfield(L, LUA_REGISTRYINDEX, "GB.TerrainMethods");
        if (lua_getfield(L, -1, k) != LUA_TNIL) return 1;
        lua_pop(L, 2);
        if (is(k, "Parent")) { LuaApi::pushInstance(L, E(L)->scene()->root()->id); return 1; }
        if (is(k, "ClassName")) { lua_pushstring(L, "Terrain"); return 1; }
    }

    SceneNode* n = E(L)->resolve(ref->id);
    if (!n) {
        if (is(k, "Parent")) { lua_pushnil(L); return 1; }
        return luaL_error(L, "Tried to read '%s' of an object that has been destroyed", k);
    }
    bool part = n->kind == NodeKind::Part;

    if (is(k, "Name"))      { lua_pushstring(L, n->name.c_str()); return 1; }
    if (is(k, "ClassName")) { lua_pushstring(L, className(L, n)); return 1; }
    if (is(k, "AttributeChanged")) { LuaApi::pushSignal(L, SignalKind::AttributeChanged, n->id); return 1; }
    // Changes to the object tree (scripts moving and destroying things), like Roblox.
    if (k[0] == 'C' || k[0] == 'D' || k[0] == 'A') {
        static const std::pair<const char*, SignalKind> treeSignals[] = {
            {"ChildAdded", SignalKind::ChildAdded}, {"ChildRemoved", SignalKind::ChildRemoved},
            {"DescendantAdded", SignalKind::DescendantAdded}, {"DescendantRemoving", SignalKind::DescendantRemoving},
            {"AncestryChanged", SignalKind::AncestryChanged}, {"Destroying", SignalKind::Destroying}};
        for (const auto& [name, kind] : treeSignals)
            if (is(k, name)) { LuaApi::pushSignal(L, kind, n->id); return 1; }
    }
    if (n->isAttachment()) {
        if (is(k, "Position"))      { LuaApi::pushVector3(L, n->transform.position); return 1; }
        if (is(k, "CFrame")) {   // in its part, like Roblox (WorldCFrame is in the world)
            glm::mat4 m(1.0f);
            const glm::mat3 r = glm::mat3(n->transform.matrix());
            for (int i = 0; i < 3; ++i) m[i] = glm::vec4(glm::normalize(r[i] + glm::vec3(1e-12f)), 0.0f);
            m[3] = glm::vec4(n->transform.position, 1.0f);
            LuaApi::pushCFrame(L, m);
            return 1;
        }
        if (is(k, "WorldPosition")) { LuaApi::pushVector3(L, worldPosition(n)); return 1; }
        // Axis (its X) and SecondaryAxis (its Y), in its part.
        if (is(k, "Axis") || is(k, "SecondaryAxis")) {
            const glm::mat3 r = glm::mat3(n->transform.matrix());
            LuaApi::pushVector3(L, glm::normalize(r[is(k, "Axis") ? 0 : 1]));
            return 1;
        }
    }
    if (n->isBone()) {   // what the bone does by itself (Guts&Bolts' own; see Skin.h)
        const BoneRig& r = n->rig;
        if (is(k, "BoneType"))    { lua_pushstring(L, Skin::typeName((int)r.type)); return 1; }
        if (is(k, "Stiffness"))   { lua_pushnumber(L, r.stiffness); return 1; }
        if (is(k, "Damping"))     { lua_pushnumber(L, r.damping); return 1; }
        if (is(k, "Gravity"))     { lua_pushnumber(L, r.gravity); return 1; }
        if (is(k, "ChainLength")) { lua_pushinteger(L, r.chain); return 1; }
        if (is(k, "Influence"))   { lua_pushnumber(L, r.influence); return 1; }
        if (is(k, "Length"))      { lua_pushnumber(L, glm::length(Skin::localTip(n))); return 1; }
        if (is(k, "Target"))      { if (r.target && E(L)->scene()->findById(r.target)) LuaApi::pushInstance(L, r.target); else lua_pushnil(L); return 1; }
    }
    if (n->isGui() && guiIndex(L, n, k)) return 1;
    if (n->isCamera()) {   // a Camera object (a ViewportFrame's CurrentCamera)
        if (is(k, "FieldOfView")) { lua_pushnumber(L, n->fieldOfView); return 1; }
        if (is(k, "Focus"))       { LuaApi::pushCFrame(L, getCFrame(n)); return 1; }
        if (is(k, "CameraType"))  { lua_pushstring(L, "Fixed"); return 1; }
        if (is(k, "ViewportSize")) {   // the ViewportFrame it's in, as last drawn
            const SceneNode* f = n->parent && n->parent->isViewportFrame() ? n->parent : nullptr;
            LuaApi::pushVector2(L, f ? f->gui.absSize : glm::vec2(0.0f));
            return 1;
        }
    }
    if (n->isMover() && moverIndex(L, n, k)) return 1;
    if (n->isPostEffect() && postIndex(L, n, k)) return 1;
    if (n->isSky() && skyIndex(L, n, k)) return 1;
    if (n->isMaterialVariant() && variantIndex(L, n, k)) return 1;
    if (n->isSurfaceAppearance() && surfaceIndex(L, n, k)) return 1;
    if (n->isConstraint() && usesJointProps(n->constraintType) && jointIndex(L, n, k)) return 1;
    if (n->isParticles() && particleIndex(L, n, k)) return 1;
    if (n->isConstraint() && n->legacyJoint) {   // Weld / Motor6D
        if (is(k, "C0"))           { LuaApi::pushCFrame(L, n->jointC0); return 1; }
        if (is(k, "C1"))           { LuaApi::pushCFrame(L, n->jointC1); return 1; }
        if (is(k, "Transform"))    { LuaApi::pushCFrame(L, n->jointXform); return 1; }
        if (is(k, "DesiredAngle")) { lua_pushnumber(L, n->desiredAngle); return 1; }
        if (is(k, "MaxVelocity"))  { lua_pushnumber(L, n->maxVelocity); return 1; }
        if (is(k, "CurrentAngle")) { lua_pushnumber(L, n->currentAngle); return 1; }
        if (is(k, "Active"))       { lua_pushboolean(L, n->enabled && n->ref0 && n->ref1); return 1; }
    }
    if (n->isConstraint() && n->constraintType == ConstraintType::Hinge) {   // hinge limits
        if (is(k, "LimitsEnabled")) { lua_pushboolean(L, n->joint.angularLimitsEnabled); return 1; }
        if (is(k, "UpperAngle"))    { lua_pushnumber(L, n->joint.upperAngle); return 1; }
        if (is(k, "LowerAngle"))    { lua_pushnumber(L, n->joint.lowerAngle); return 1; }
        if (is(k, "Restitution"))   { lua_pushnumber(L, n->joint.restitution); return 1; }
    }
    if (n->isConstraint()) {
        bool weld = joinsParts(n->constraintType);
        const bool hingeProps = !usesJointProps(n->constraintType);
        const ConstraintType ct = n->constraintType;
        if (ct == ConstraintType::Rope) {   // the winch (RigidBodies.cpp reels it in)
            const JointProps& p = n->joint;
            if (is(k, "WinchEnabled"))        { lua_pushboolean(L, p.winchEnabled); return 1; }
            if (is(k, "WinchTarget"))         { lua_pushnumber(L, p.winchTarget); return 1; }
            if (is(k, "WinchSpeed"))          { lua_pushnumber(L, p.winchSpeed); return 1; }
            if (is(k, "WinchForce"))          { lua_pushnumber(L, p.winchForce); return 1; }
            if (is(k, "WinchResponsiveness")) { lua_pushnumber(L, p.winchResponsiveness); return 1; }
            if (is(k, "Restitution"))         { lua_pushnumber(L, p.restitution); return 1; }
        }
        if ((ct == ConstraintType::Rope || ct == ConstraintType::Rod || ct == ConstraintType::Spring ||
             ct == ConstraintType::LineForce) && (is(k, "CurrentDistance") || is(k, "CurrentLength"))) {
            lua_pushnumber(L, n->joint.currentDistance);
            return 1;
        }
        if (ct == ConstraintType::Spring) {
            if (is(k, "MaxForce"))      { lua_pushnumber(L, HUGE_VAL); return 1; }
            if (is(k, "LimitsEnabled")) { lua_pushboolean(L, false); return 1; }
        }
        if (is(k, "Active")) { lua_pushboolean(L, n->enabled && n->ref0 && n->ref1 && !n->broken); return 1; }
        if ((!weld && is(k, "Attachment0")) || (weld && is(k, "Part0"))) { LuaApi::pushInstance(L, n->ref0); return 1; }
        if ((!weld && is(k, "Attachment1")) || (weld && is(k, "Part1"))) { LuaApi::pushInstance(L, n->ref1); return 1; }
        if (is(k, "Length") || is(k, "FreeLength")) { lua_pushnumber(L, n->length); return 1; }
        if (is(k, "Stiffness"))      { lua_pushnumber(L, n->stiffness); return 1; }
        if (is(k, "Damping"))        { lua_pushnumber(L, n->damping); return 1; }
        if (hingeProps && is(k, "AngularVelocity")){ lua_pushnumber(L, n->motorSpeed); return 1; }
        if (hingeProps && is(k, "MotorMaxTorque")) { lua_pushnumber(L, n->motorTorque); return 1; }
        if (hingeProps && is(k, "ActuatorType"))   { lua_pushstring(L, n->motorTorque > 0 ? "Motor" : "None"); return 1; }
        if (is(k, "Thickness"))      { lua_pushnumber(L, n->thickness); return 1; }
        if (is(k, "BreakForce"))     { lua_pushnumber(L, n->breakForce); return 1; }
        if (is(k, "Broken"))         { lua_pushboolean(L, n->broken && !n->enabled); return 1; }
        if (is(k, "Color"))          { LuaApi::pushColor3(L, n->color); return 1; }
        if (is(k, "Enabled"))        { lua_pushboolean(L, n->enabled); return 1; }
    }
    // SoundGroups and sound effects (Sound.SoundGroup is with the other Sound properties).
    if (n->isSoundGroup() && is(k, "Volume")) { lua_pushnumber(L, n->volume); return 1; }
    if (n->isSoundEffect()) {
        if (is(k, "Enabled"))  { lua_pushboolean(L, n->enabled); return 1; }
        if (is(k, "Priority")) { lua_pushinteger(L, n->soundFx.priority); return 1; }
        const int i = SoundFx::paramIndex(n->soundFx.type, k);
        if (i >= 0) { lua_pushnumber(L, n->soundFx.v[i]); return 1; }
    }
    if (is(k, "Parent")) {
        // Things in Lighting or the Camera: their Parent is that service / the camera itself.
        if (n->parent && n->parent == E(L)->scene()->cameraNode()) { LuaApi::pushCamera(L); return 1; }
        if (n->parent && n->parent->name == "Lighting" && E(L)->scene()->isServiceFolder(n->parent)) { LuaApi::pushLighting(L); return 1; }
        LuaApi::pushInstance(L, n->parent ? n->parent->id : 0);
        return 1;
    }
    if (is(k, "Position"))  { LuaApi::pushVector3(L, worldPosition(n)); return 1; }
    if (is(k, "Orientation") || is(k, "Rotation")) { LuaApi::pushVector3(L, n->transform.rotation); return 1; }
    if (is(k, "Size"))      { LuaApi::pushVector3(L, n->transform.scale); return 1; }
    if (is(k, "CFrame"))    { LuaApi::pushCFrame(L, getCFrame(n)); return 1; }
    if (is(k, "Visible"))   { lua_pushboolean(L, n->visible); return 1; }

    bool hrp = n->parent && hasHumanoid(L, n->parent) && n->name == "HumanoidRootPart";
    if (hrp && (is(k, "Velocity") || is(k, "AssemblyLinearVelocity"))) {
        Player* me = E(L)->scene()->player();
        Npc* npc = E(L)->scene()->npcs().find(n->parent->id);
        LuaApi::pushVector3(L, me && n->parent->id == me->rootId() ? me->velocity()
                               : npc ? npc->velocity : glm::vec3(0.0f));
        return 1;
    }

    if (part && Player::isSeat(n)) {   // Seat / VehicleSeat
        if (is(k, "Occupant")) {   // the Humanoid sitting on it, or nil
            Player* p = E(L)->scene()->player();
            const uint64_t driver = E(L)->scene()->vehicles().driver(n->id);   // (someone else driving it, in multiplayer)
            if (p && p->seatId() == n->id) LuaApi::pushHumanoid(L, p->rootId());
            else if (driver) LuaApi::pushHumanoid(L, driver);
            else lua_pushnil(L);
            return 1;
        }
        if (is(k, "Disabled")) { lua_pushboolean(L, Player::seatDisabled(n)); return 1; }
        if (is(k, "Sit")) { lua_pushcfunction(L, seat_sit); return 1; }
        if (Vehicles::isVehicleSeat(n)) {   // what the driver is pressing, and how it drives (Vehicles.h)
            const Vehicles& v = E(L)->scene()->vehicles();
            const float th = v.throttle(n->id), st = v.steer(n->id);
            if (is(k, "Throttle"))      { lua_pushinteger(L, th > 0.5f ? 1 : th < -0.5f ? -1 : 0); return 1; }
            if (is(k, "Steer"))         { lua_pushinteger(L, st > 0.5f ? 1 : st < -0.5f ? -1 : 0); return 1; }
            if (is(k, "ThrottleFloat")) { lua_pushnumber(L, th); return 1; }
            if (is(k, "SteerFloat"))    { lua_pushnumber(L, st); return 1; }
            if (is(k, "MaxSpeed"))      { lua_pushnumber(L, Vehicles::maxSpeed(n)); return 1; }
            if (is(k, "Torque"))        { lua_pushnumber(L, Vehicles::torque(n)); return 1; }
            if (is(k, "TurnSpeed"))     { lua_pushnumber(L, Vehicles::turnSpeed(n)); return 1; }
            if (is(k, "HeadsUpDisplay")) { lua_pushboolean(L, false); return 1; }
            // Wheels on springs (SprungWheels.h): the springs and tyres, and what the car is doing.
            static const struct { const char* name; double fallback; } kSprung[] = {
                {"Grip", 1.0}, {"Suspension", 0.5}, {"Stiffness", 1.0}, {"SpringTravel", 1.0}};
            for (const auto& a : kSprung)
                if (is(k, a.name)) {
                    const Attribute* at = n->findAttribute(a.name);
                    lua_pushnumber(L, at && at->type == Attribute::Number ? at->n : a.fallback);
                    return 1;
                }
            if (is(k, "Speed") || is(k, "WheelsOnGround")) {
                const SprungWheels::Car* car = v.sprung().carOf(n->id);
                if (is(k, "Speed")) lua_pushnumber(L, car ? car->speed : 0.0);
                else lua_pushinteger(L, car ? car->onGround : 0);
                return 1;
            }
        }
    }
    if (part) {
        if (is(k, "Color"))        { LuaApi::pushColor3(L, n->color); return 1; }
        if (is(k, "Transparency")) { lua_pushnumber(L, n->transparency); return 1; }
        if (is(k, "Anchored"))     { lua_pushboolean(L, n->anchored); return 1; }
        if (is(k, "CanCollide"))   { lua_pushboolean(L, n->canCollide); return 1; }
        if (is(k, "CanTouch"))     { lua_pushboolean(L, n->canTouch); return 1; }
        if (is(k, "CanQuery"))     { lua_pushboolean(L, n->canQuery); return 1; }
        if (is(k, "CollisionGroup")) { lua_pushstring(L, n->collisionGroup.c_str()); return 1; }
        if (is(k, "CollisionGroupId")) {   // (the old way: the group's number)
            lua_pushinteger(L, E(L)->scene()->world().collisionGroups.slotOf(n->collisionGroup));
            return 1;
        }
        if (is(k, "CastShadow"))   { lua_pushboolean(L, n->castShadow); return 1; }
        if (is(k, "Material"))     { lua_pushstring(L, kMaterialNames[(int)n->material]); return 1; }
        if (is(k, "MaterialVariant")) { lua_pushstring(L, n->materialVariant.c_str()); return 1; }
        if (is(k, "Shape"))        { lua_pushstring(L, shapeName(n->primitiveType)); return 1; }
        if (is(k, "Velocity") || is(k, "AssemblyLinearVelocity")) { LuaApi::pushVector3(L, n->velocity); return 1; }
        if (is(k, "RotVelocity") || is(k, "AssemblyAngularVelocity")) { LuaApi::pushVector3(L, n->angularVelocity); return 1; }
        if (is(k, "Density"))    { lua_pushnumber(L, Physics::densityOf(n)); return 1; }   // (water is 1.3)
        if (is(k, "Mass")) { lua_pushnumber(L, massOf(n)); return 1; }   // (AssemblyMass: RobloxMembers.cpp)
        if (Player::isWater(n)) {   // water parts and FluidVolumes (stored as attributes)
            if (is(k, "FlowVelocity")) { const Attribute* a = n->findAttribute("Flow"); LuaApi::pushVector3(L, a && a->type == Attribute::Vector3 ? a->v : glm::vec3(0.0f)); return 1; }
            if (is(k, "Clarity"))      { lua_pushnumber(L, numAttr(n, "Clarity", std::clamp(0.2f + n->transparency, 0.0f, 1.0f))); return 1; }
            if (is(k, "WaveScale"))    { lua_pushnumber(L, numAttr(n, "WaveScale", numAttr(n, "Waves", 0.0f) * 2.0f)); return 1; }
            if (is(k, "Drag"))         { lua_pushnumber(L, numAttr(n, "Drag", 1.0f)); return 1; }   // how hard it pushes things (1 = water)
        }
        if (is(k, "Friction"))   { lua_pushnumber(L, Physics::frictionOf(n)); return 1; }
        if (is(k, "Elasticity")) { lua_pushnumber(L, Physics::elasticityOf(n)); return 1; }
        // PhysicalProperties: Custom (nil = the material's own) and Current (what's used).
        if (is(k, "CustomPhysicalProperties") || is(k, "CurrentPhysicalProperties")) {
            if (is(k, "CustomPhysicalProperties") && !n->hasCustomPhysics()) { lua_pushnil(L); return 1; }
            lua_getfield(L, LUA_REGISTRYINDEX, "GB.physNew");
            lua_pushnumber(L, Physics::densityOf(n));
            lua_pushnumber(L, Physics::frictionOf(n));
            lua_pushnumber(L, Physics::elasticityOf(n));
            lua_pushnumber(L, n->frictionWeight);
            lua_pushnumber(L, n->elasticityWeight);
            lua_call(L, 5, 1);
            return 1;
        }
        if (n->isSpawnLocation()) {
            if (is(k, "Neutral"))                { lua_pushboolean(L, n->spawnNeutral); return 1; }
            if (is(k, "TeamColor"))              { LuaApi::pushColor3(L, n->teamColor); return 1; }
            if (is(k, "AllowTeamChangeOnTouch")) { lua_pushboolean(L, n->allowTeamChange); return 1; }
        }
        if (is(k, "Touched"))      { LuaApi::pushSignal(L, SignalKind::Touched, n->id); return 1; }
        if (is(k, "TouchEnded"))   { LuaApi::pushSignal(L, SignalKind::TouchEnded, n->id); return 1; }
        if (is(k, "BrickColor")) {   // the nearest named colour (see BrickColor in the prelude)
            lua_getfield(L, LUA_REGISTRYINDEX, "GB.brickColor");
            if (!lua_isfunction(L, -1)) return 1;
            LuaApi::pushColor3(L, n->color);
            lua_call(L, 1, 1);
            return 1;
        }
        if (is(k, "GetTouchingParts")) { lua_pushcfunction(L, m_GetTouchingParts); return 1; }
        if (is(k, "Clicked"))      { LuaApi::pushSignal(L, SignalKind::Clicked, n->id); return 1; }
    }
    if (n->kind == NodeKind::Model && is(k, "PrimaryPart")) {
        SceneNode* pp = primaryOf(L, n);
        LuaApi::pushInstance(L, pp ? pp->id : 0);
        return 1;
    }
    if (n->isValue()) {
        if (is(k, "Value"))   { LuaApi::pushValue(L, *n); return 1; }
        if (is(k, "Changed")) { LuaApi::pushSignal(L, SignalKind::Changed, n->id); return 1; }
    }
    if (n->isAnimation()) {
        Anim::Clip c = Anim::parse(n->source);
        if (is(k, "Looped"))      { lua_pushboolean(L, c.loop); return 1; }
        if (is(k, "Priority"))    { lua_pushstring(L, Anim::kPriorityNames[(int)c.priority]); return 1; }
        if (is(k, "Length"))      { lua_pushnumber(L, c.length()); return 1; }
        if (is(k, "AnimationId")) {   // a published animation ("gb:1234"); "" = its own keyframes
            const Attribute* id = n->findAttribute("AnimationId");
            if (!id || id->type != Attribute::String || id->s.empty())
                id = n->findAttribute("__gbAnimationId");   // (StandInsLive.cpp keeps a KeyframeSequenceProvider id a script set)
            lua_pushstring(L, id && id->type == Attribute::String ? id->s.c_str() : "");
            return 1;
        }
    }
    if (n->isDecal()) {
        if (is(k, "Texture"))      { lua_pushstring(L, n->texture.c_str()); return 1; }
        if (is(k, "Face"))         { lua_pushstring(L, kFaceNames[(int)n->face]); return 1; }
        if (is(k, "Color3"))       { LuaApi::pushColor3(L, n->color); return 1; }
        if (is(k, "Transparency")) { lua_pushnumber(L, n->transparency); return 1; }
    }
    if (n->isTool()) {
        if (is(k, "Enabled"))        { lua_pushboolean(L, n->enabled); return 1; }
        if (is(k, "ToolTip"))        { lua_pushstring(L, n->toolTip.c_str()); return 1; }
        if (is(k, "CanBeDropped"))   { lua_pushboolean(L, n->canBeDropped); return 1; }
        if (is(k, "RequiresHandle")) { lua_pushboolean(L, true); return 1; }
        if (is(k, "GripPos"))        { LuaApi::pushVector3(L, n->gripPos); return 1; }
        // Tool.Grip (a CFrame) and its axes, exactly like Roblox's.
        if (is(k, "Grip")) {
            glm::mat4 m(n->gripRot);
            m[3] = glm::vec4(n->gripPos, 1.0f);
            LuaApi::pushCFrame(L, m);
            return 1;
        }
        if (is(k, "GripRight"))      { LuaApi::pushVector3(L, n->gripRot[0]); return 1; }
        if (is(k, "GripUp"))         { LuaApi::pushVector3(L, n->gripRot[1]); return 1; }
        if (is(k, "GripForward"))    { LuaApi::pushVector3(L, n->gripRot[2]); return 1; }
        if (is(k, "Activated"))      { LuaApi::pushSignal(L, SignalKind::Activated, n->id); return 1; }
        if (is(k, "Deactivated"))    { LuaApi::pushSignal(L, SignalKind::Deactivated, n->id); return 1; }
        if (is(k, "Equipped"))       { LuaApi::pushSignal(L, SignalKind::Equipped, n->id); return 1; }
        if (is(k, "Unequipped"))     { LuaApi::pushSignal(L, SignalKind::Unequipped, n->id); return 1; }
    }
    if (n->isPrompt()) {
        const PromptProps& p = n->prompt;
        if (is(k, "ActionText"))            { lua_pushstring(L, p.action.c_str()); return 1; }
        if (is(k, "ObjectText"))            { lua_pushstring(L, p.object.c_str()); return 1; }
        if (is(k, "KeyboardKeyCode"))       { lua_pushstring(L, p.key.c_str()); return 1; }
        if (is(k, "GamepadKeyCode"))        { lua_pushstring(L, "ButtonX"); return 1; }
        if (is(k, "HoldDuration"))          { lua_pushnumber(L, p.hold); return 1; }
        if (is(k, "MaxActivationDistance")) { lua_pushnumber(L, p.range); return 1; }
        if (is(k, "RequiresLineOfSight"))   { lua_pushboolean(L, p.lineOfSight); return 1; }
        if (is(k, "ClickablePrompt"))       { lua_pushboolean(L, p.clickable); return 1; }
        if (is(k, "Enabled"))               { lua_pushboolean(L, n->enabled); return 1; }
        if (is(k, "Style"))                 { lua_pushstring(L, "Default"); return 1; }
        if (is(k, "Exclusivity"))           { lua_pushstring(L, "OnePerButton"); return 1; }
        if (is(k, "AutoLocalize"))          { lua_pushboolean(L, 1); return 1; }
        if (is(k, "UIOffset"))              { LuaApi::pushVector2(L, glm::vec2(0.0f)); return 1; }
        if (is(k, "Triggered"))             { LuaApi::pushSignal(L, SignalKind::PromptTriggered, n->id); return 1; }
        if (is(k, "TriggerEnded"))          { LuaApi::pushSignal(L, SignalKind::PromptTriggerEnded, n->id); return 1; }
        if (is(k, "PromptButtonHoldBegan")) { LuaApi::pushSignal(L, SignalKind::PromptHoldBegan, n->id); return 1; }
        if (is(k, "PromptButtonHoldEnded")) { LuaApi::pushSignal(L, SignalKind::PromptHoldEnded, n->id); return 1; }
        if (is(k, "PromptShown"))           { LuaApi::pushSignal(L, SignalKind::PromptShown, n->id); return 1; }
        if (is(k, "PromptHidden"))          { LuaApi::pushSignal(L, SignalKind::PromptHidden, n->id); return 1; }
    }
    if (n->isClickDetector()) {
        if (is(k, "MaxActivationDistance")) { lua_pushnumber(L, n->click.range); return 1; }
        if (is(k, "CursorIcon"))            { lua_pushstring(L, n->click.cursor.c_str()); return 1; }
        if (is(k, "MouseClick"))            { LuaApi::pushSignal(L, SignalKind::ClickMouseClick, n->id); return 1; }
        if (is(k, "RightMouseClick"))       { LuaApi::pushSignal(L, SignalKind::ClickRightClick, n->id); return 1; }
        if (is(k, "MouseHoverEnter"))       { LuaApi::pushSignal(L, SignalKind::ClickHoverEnter, n->id); return 1; }
        if (is(k, "MouseHoverLeave"))       { LuaApi::pushSignal(L, SignalKind::ClickHoverLeave, n->id); return 1; }
        if (n->click.drag) {   // a DragDetector (game/DragDetectors.h)
            static const char* const kStyles[] = {"TranslatePlane", "TranslateLine", "TranslateViewPlane", "RotateAxis"};
            const ClickProps& c = n->click;
            if (is(k, "DragStyle"))          { lua_pushstring(L, kStyles[std::clamp(c.dragStyle, 0, 3)]); return 1; }
            if (is(k, "Axis"))               { LuaApi::pushVector3(L, c.axis); return 1; }
            if (is(k, "MinDragTranslation")) { lua_pushnumber(L, c.minMove); return 1; }
            if (is(k, "MaxDragTranslation")) { lua_pushnumber(L, c.maxMove); return 1; }
            if (is(k, "MinDragAngle"))       { lua_pushnumber(L, c.minAngle); return 1; }
            if (is(k, "MaxDragAngle"))       { lua_pushnumber(L, c.maxAngle); return 1; }
            if (is(k, "Enabled"))            { lua_pushboolean(L, n->enabled); return 1; }
            if (is(k, "DragStart"))          { LuaApi::pushSignal(L, SignalKind::DragStart, n->id); return 1; }
            if (is(k, "DragContinue"))       { LuaApi::pushSignal(L, SignalKind::DragContinue, n->id); return 1; }
            if (is(k, "DragEnd"))            { LuaApi::pushSignal(L, SignalKind::DragEnd, n->id); return 1; }
        }
    }
    if (n->isIkControl()) {
        const IkProps& p = n->ik;
        auto ref = [&](uint64_t id) { if (id && E(L)->scene()->findById(id)) LuaApi::pushInstance(L, id); else lua_pushnil(L); return 1; };
        static const char* const kTypes[] = {"Transform", "Position", "Rotation", "LookAt"};
        if (is(k, "Type"))        { lua_pushstring(L, kTypes[(int)p.type]); return 1; }
        if (is(k, "ChainRoot"))   return ref(p.chainRoot);
        if (is(k, "EndEffector")) return ref(p.endEffector);
        if (is(k, "Target"))      return ref(p.target);
        if (is(k, "Pole"))        return ref(p.pole);
        if (is(k, "Weight"))      { lua_pushnumber(L, p.weight); return 1; }
        if (is(k, "SmoothTime"))  { lua_pushnumber(L, p.smoothTime); return 1; }
        if (is(k, "Priority"))    { lua_pushinteger(L, p.priority); return 1; }
        if (is(k, "Enabled"))     { lua_pushboolean(L, n->enabled); return 1; }
    }
    if (n->isHighlight()) {
        const HighlightProps& h = n->highlight;
        if (is(k, "FillColor"))           { LuaApi::pushColor3(L, h.fill); return 1; }
        if (is(k, "OutlineColor"))        { LuaApi::pushColor3(L, h.outline); return 1; }
        if (is(k, "FillTransparency"))    { lua_pushnumber(L, h.fillTransparency); return 1; }
        if (is(k, "OutlineTransparency")) { lua_pushnumber(L, h.outlineTransparency); return 1; }
        if (is(k, "DepthMode"))           { lua_pushstring(L, h.onTop ? "AlwaysOnTop" : "Occluded"); return 1; }
        if (is(k, "Enabled"))             { lua_pushboolean(L, n->enabled); return 1; }
        if (is(k, "Adornee"))             { if (h.adornee && E(L)->scene()->findById(h.adornee)) LuaApi::pushInstance(L, h.adornee); else lua_pushnil(L); return 1; }
    }
    if (n->isEffect()) {
        const EffectProps& e = n->effect;
        const bool beam = n->kind == NodeKind::Beam;
        auto att = [&](uint64_t id) { if (id && E(L)->scene()->findById(id)) LuaApi::pushInstance(L, id); else lua_pushnil(L); return 1; };
        if (is(k, "Attachment0"))   return att(e.a0);
        if (is(k, "Attachment1"))   return att(e.a1);
        if (is(k, "Color"))         { pushColorSequence(L, e.color); return 1; }
        if (is(k, "Transparency"))  { pushNumberSequence(L, e.transparency); return 1; }
        if (is(k, "Texture"))       { lua_pushstring(L, e.texture.c_str()); return 1; }
        if (is(k, "LightEmission")) { lua_pushnumber(L, e.lightEmission); return 1; }
        if (is(k, "LightInfluence")) { lua_pushnumber(L, 1.0 - e.lightEmission); return 1; }
        if (is(k, "Brightness"))    { lua_pushnumber(L, 1); return 1; }
        if (is(k, "FaceCamera"))    { lua_pushboolean(L, e.faceCamera); return 1; }
        if (is(k, "Enabled"))       { lua_pushboolean(L, n->enabled); return 1; }
        if (is(k, "TextureMode"))   { lua_pushstring(L, e.textureWrap ? "Wrap" : "Stretch"); return 1; }
        if (is(k, "TextureLength")) { lua_pushnumber(L, e.textureLength); return 1; }
        if (is(k, "ZOffset"))       { lua_pushnumber(L, 0); return 1; }
        if (!beam) {
            if (is(k, "Lifetime"))   { lua_pushnumber(L, e.lifetime); return 1; }
            if (is(k, "MinLength"))  { lua_pushnumber(L, e.minLength); return 1; }
            if (is(k, "MaxLength"))  { lua_pushnumber(L, e.maxLength); return 1; }
            if (is(k, "WidthScale")) { pushNumberSequence(L, e.widthScale); return 1; }
            if (is(k, "Clear"))      { lua_pushcfunction(L, trail_Clear); return 1; }
        } else {
            if (is(k, "Width0"))       { lua_pushnumber(L, e.width0); return 1; }
            if (is(k, "Width1"))       { lua_pushnumber(L, e.width1); return 1; }
            if (is(k, "CurveSize0"))   { lua_pushnumber(L, e.curve0); return 1; }
            if (is(k, "CurveSize1"))   { lua_pushnumber(L, e.curve1); return 1; }
            if (is(k, "Segments"))     { lua_pushinteger(L, e.segments); return 1; }
            if (is(k, "TextureSpeed")) { lua_pushnumber(L, e.textureSpeed); return 1; }
            if (is(k, "SetTextureOffset")) { lua_pushcfunction(L, noop); return 1; }
        }
    }
    if (n->kind == NodeKind::Remote) {
        if (is(k, "OnServerEvent"))  { LuaApi::pushSignal(L, SignalKind::RemoteServer, n->id); return 1; }
        if (is(k, "OnClientEvent"))  { LuaApi::pushSignal(L, SignalKind::RemoteClient, n->id); return 1; }
        if (is(k, "OnServerInvoke")) {
            lua_getfield(L, LUA_REGISTRYINDEX, "GB.invokers");
            lua_pushvalue(L, 1);
            lua_rawget(L, -2);
            return 1;
        }
    }
    if (n->kind == NodeKind::Script) {
        if (is(k, "Enabled"))  { lua_pushboolean(L, n->enabled); return 1; }
        if (is(k, "Disabled")) { lua_pushboolean(L, !n->enabled); return 1; }
        if (is(k, "Source"))   { lua_pushstring(L, n->source.c_str()); return 1; }
    }
    if (n->isSound()) {
        if (is(k, "SoundId"))       { lua_pushstring(L, n->soundId.c_str()); return 1; }
        if (is(k, "Volume"))        { lua_pushnumber(L, n->volume); return 1; }
        if (is(k, "PlaybackSpeed") || is(k, "Pitch")) { lua_pushnumber(L, n->pitch); return 1; }
        if (is(k, "Looped"))        { lua_pushboolean(L, n->looped); return 1; }
        if (is(k, "Playing") || is(k, "IsPlaying")) { lua_pushboolean(L, Audio::isPlaying(n->audioHandle)); return 1; }
        if (is(k, "PlaybackLoudness")) { lua_pushnumber(L, std::min(1000.0f, Audio::loudness(n->audioHandle) * 1000.0f)); return 1; }
        if (is(k, "SoundGroup")) {
            SceneNode* g = n->soundGroup ? E(L)->resolve(n->soundGroup) : nullptr;
            if (g && g->isSoundGroup()) LuaApi::pushInstance(L, g->id); else lua_pushnil(L);
            return 1;
        }
    }
    if (n->kind == NodeKind::FluidSystem) {
        if (is(k, "Color"))          { LuaApi::pushColor3(L, n->color); return 1; }
        if (is(k, "Viscosity"))      { lua_pushnumber(L, n->viscosity); return 1; }
        if (is(k, "SurfaceTension")) { lua_pushnumber(L, n->surfaceTension); return 1; }
    }
    if (n->kind == NodeKind::FluidEmitter) {
        if (is(k, "Rate"))        { lua_pushnumber(L, n->fluidRate); return 1; }
        if (is(k, "Velocity"))    { LuaApi::pushVector3(L, n->fluidVelocity); return 1; }
        if (is(k, "Size"))        { LuaApi::pushVector3(L, n->transform.scale); return 1; }
        if (is(k, "Position"))    { LuaApi::pushVector3(L, worldPosition(n)); return 1; }
        if (is(k, "Enabled"))     { lua_pushboolean(L, n->enabled); return 1; }
        if (is(k, "FluidSystem")) { LuaApi::pushInstance(L, n->fluidSystem); return 1; }
    }
    if (n->isLight()) {
        if (is(k, "Enabled"))    { lua_pushboolean(L, n->enabled); return 1; }
        if (is(k, "Brightness")) { lua_pushnumber(L, n->brightness); return 1; }
        if (is(k, "Range"))      { lua_pushnumber(L, n->range); return 1; }
        if (is(k, "Angle"))      { lua_pushnumber(L, n->spotAngle); return 1; }
        if (is(k, "Shadows"))    { lua_pushboolean(L, n->lightShadows); return 1; }
        if (is(k, "Face") && n->lightType != LightType::Point) {
            lua_pushstring(L, n->lightType == LightType::Surface ? kFaceNames[(int)n->face] : "Front");
            return 1;
        }
        if (is(k, "Color"))      { LuaApi::pushColor3(L, n->color); return 1; }
    }
    if (n == E(L)->scene()->root()) {
        const WorldSettings& w = E(L)->scene()->world();
        if (is(k, "Gravity"))    { lua_pushnumber(L, w.gravity); return 1; }
        // Below this, parts are deleted and players die (studs, like Roblox: 2 studs = 1 unit).
        if (is(k, "FallenPartsDestroyHeight")) { lua_pushnumber(L, w.fallenPartsHeight * 2.0f); return 1; }
        if (is(k, "FilteringEnabled")) { lua_pushboolean(L, 1); return 1; }   // (always on, like Roblox: clients can't change the server)
        if (is(k, "DeathStyle")) { lua_pushstring(L, w.deathStyle == DeathStyle::Ragdoll ? "Ragdoll" : "Classic"); return 1; }
        if (is(k, "Knockdowns")) { lua_pushboolean(L, w.knockdowns); return 1; }
        if (is(k, "Gore"))       { lua_pushstring(L, w.gore == GoreLevel::Blood ? "Blood" : w.gore == GoreLevel::OilAndBolts ? "Oil" : "Off"); return 1; }
        if (is(k, "FallDamage")) { lua_pushboolean(L, w.fallDamage); return 1; }
        if (is(k, "SafeFallSpeed"))   { lua_pushnumber(L, w.fallDamageSpeed); return 1; }
        if (is(k, "FallDamageScale")) { lua_pushnumber(L, w.fallDamageScale); return 1; }
        if (is(k, "PlayerCollisions")) { lua_pushboolean(L, w.playerCollisions); return 1; }
        if (is(k, "VoiceChatEnabled")) { lua_pushboolean(L, w.voiceChat); return 1; }
        if (is(k, "Orthographic"))     { lua_pushboolean(L, w.orthographic); return 1; }
        if (is(k, "CurrentCamera"))    { LuaApi::pushCamera(L); return 1; }
        if (is(k, "OrthographicSize")) { lua_pushnumber(L, w.orthographicSize); return 1; }
        if (is(k, "StreamingEnabled"))      { lua_pushboolean(L, w.streaming); return 1; }
        if (is(k, "StreamingTargetRadius")) { lua_pushnumber(L, w.streamRadius); return 1; }
        if (is(k, "BloodColor"))  { LuaApi::pushColor3(L, w.bloodColor); return 1; }
        if (is(k, "BloodStay"))   { lua_pushnumber(L, w.bloodStay); return 1; }
        if (is(k, "Dismemberment")) { lua_pushboolean(L, w.dismemberment); return 1; }
        if (is(k, "LiquidBlood")) { lua_pushboolean(L, w.liquidBlood); return 1; }
        if (is(k, "SoftTissue"))  { lua_pushboolean(L, w.softTissue); return 1; }
        if (is(k, "ArterialBleeding")) { lua_pushboolean(L, w.arteries); return 1; }
        if (is(k, "GlobalWind"))  { LuaApi::pushVector3(L, w.globalWind); return 1; }
        if (is(k, "EarthquakeIntensity")) { lua_pushnumber(L, E(L)->scene()->environment().quake); return 1; }
        // workspace:StartEarthquake(magnitude 1-9.5, seconds = 20), workspace:StopEarthquake()
        if (is(k, "StartEarthquake")) {
            lua_pushcfunction(L, [](lua_State* L) -> int {
                Storms::startEarthquake(*E(L)->scene(), (float)luaL_checknumber(L, 2), (float)luaL_optnumber(L, 3, 20.0));
                return 0;
            });
            return 1;
        }
        if (is(k, "StopEarthquake")) {
            lua_pushcfunction(L, [](lua_State* L) -> int { Storms::stopEarthquake(*E(L)->scene()); return 0; });
            return 1;
        }
        if (is(k, "AirDensity"))  { lua_pushnumber(L, w.airDensity); return 1; }
        if (is(k, "Injuries"))    { lua_pushboolean(L, w.injuries); return 1; }
        if (is(k, "Stamina"))     { lua_pushboolean(L, w.stamina); return 1; }
        if (is(k, "FireSpread"))  { lua_pushboolean(L, w.fireSpread); return 1; }
        if (is(k, "HeadLook"))    { lua_pushboolean(L, w.headLook); return 1; }
        if (is(k, "AutoBlink"))   { lua_pushboolean(L, w.autoBlink); return 1; }
        if (is(k, "Acoustics"))   { lua_pushboolean(L, w.acoustics); return 1; }
        if (is(k, "ImpactSounds")) { lua_pushboolean(L, w.impactSounds); return 1; }
        if (is(k, "BloodAmount")) { lua_pushnumber(L, w.bloodAmount); return 1; }
        if (is(k, "MaxFluidParticles")) { lua_pushinteger(L, w.maxFluidParticles); return 1; }
    }
    if (is(k, "Humanoid") && hasHumanoid(L, n)) { LuaApi::pushHumanoid(L, n->id); return 1; }
    // Properties we keep as attributes (an imported Roblox SpecialMesh's MeshId, TextureId,
    // Scale...): read them like real properties.
    for (const Attribute& a : n->attributes)
        if (a.name == k) { pushAttribute(L, a); return 1; }
    // Every object has Changed / GetPropertyChangedSignal, like Roblox (values fire Changed;
    // properties kept as attributes fire their own signal).
    if (is(k, "Changed")) { LuaApi::pushSignal(L, SignalKind::Changed, n->id); return 1; }
    if (is(k, "GetPropertyChangedSignal")) { lua_pushcfunction(L, m_GetPropertyChangedSignal); return 1; }

    // Like Roblox, `workspace.Door` finds a child called "Door".
    if (SceneNode* c = n->findChild(k)) { LuaApi::pushInstance(L, c->id); return 1; }
    // TextChatService.ChatVersion: chat here works like Roblox's older chat (scripts written for both
    // then use StarterGui:SetCore("ChatMakeSystemMessage"), which works).
    if (is(k, "ChatVersion") && n->name == "TextChatService" && E(L)->scene()->isServiceFolder(n)) {
        lua_pushstring(L, "LegacyChatService");
        return 1;
    }
    if (SceneNode* c = starterFallback(L, n, k, false)) { LuaApi::pushInstance(L, c->id); return 1; }
    if (n == E(L)->scene()->root() && is(k, "Terrain")) { LuaApi::pushInstance(L, Scene::kTerrainId); return 1; }
    if (extraGet(L, k)) return 1;
    return luaL_error(L, "'%s' is not a valid member of %s \"%s\"", k, className(L, n), n->name.c_str());
}

int inst_set(lua_State* L) {
    auto* ref = static_cast<InstRef*>(luaL_checkudata(L, 1, kInst));
    const char* k = luaL_checkstring(L, 2);
    SceneNode* n = E(L)->resolve(ref->id);
    if (!n) return luaL_error(L, "Tried to set '%s' of an object that has been destroyed", k);
    if (ref->id == Scene::kTerrainId) return luaL_error(L, "Terrain's %s can't be changed (use its methods, like FillBlock)", k);
    if (const StandIns::Class* sc = standIn(n))
        if (const StandIns::Prop* p = StandIns::prop(sc, k)) { standInSet(L, n, sc, *p); return 0; }
    bool part = n->kind == NodeKind::Part;
    Scene* scene = E(L)->scene();

    if (n->isAnimation() && is(k, "AnimationId") &&
        !(lua_type(L, 3) == LUA_TSTRING && std::strstr(lua_tostring(L, 3), "gbkfs"))) {   // (KeyframeSequenceProvider ids: StandInsLive.cpp)
        // "gb:1234" or 1234 (what Studio's Publish gives): LoadAnimation then plays that
        // published animation instead of this object's own keyframes. "" = its own again.
        std::string id = lua_type(L, 3) == LUA_TNUMBER ? std::to_string((long long)lua_tonumber(L, 3))
                                                         : std::string(luaL_checkstring(L, 3));
        id = Online::assetRef(id);
        auto& attrs = n->attributes;
        attrs.erase(std::remove_if(attrs.begin(), attrs.end(), [](const Attribute& a) { return a.name == "AnimationId" || a.name == "__gbAnimationId"; }), attrs.end());
        if (!id.empty()) {
            Attribute a; a.name = "AnimationId"; a.type = Attribute::String; a.s = id;
            attrs.push_back(a);
        }
        return 0;
    }
    if (n->isAnimation() && (is(k, "Looped") || is(k, "Priority"))) {
        Anim::Clip c = Anim::parse(n->source);
        if (is(k, "Looped")) c.loop = lua_toboolean(L, 3);
        else {
            Anim::Priority pr;
            if (!parsePriority(luaL_checkstring(L, 3), pr)) return luaL_error(L, "Priority must be Core, Idle, Movement or Action");
            c.priority = pr;
        }
        n->source = Anim::dump(c);
        return 0;
    }
    if (n->isAttachment()) {
        if (is(k, "Position"))      { n->transform.position = LuaApi::checkVector3(L, 3); return 0; }
        if (is(k, "CFrame")) {   // in its part, like Roblox
            const glm::mat4 cf = LuaApi::checkCFrame(L, 3);
            glm::mat3 r(cf);
            for (int i = 0; i < 3; ++i) r[i] = glm::normalize(r[i] + glm::vec3(1e-12f));
            float z, y, x;
            glm::extractEulerAngleZYX(glm::mat4(r), z, y, x);
            n->transform.rotation = glm::degrees(glm::vec3(x, y, z));
            n->transform.position = glm::vec3(cf[3]);
            return 0;
        }
        if (is(k, "WorldPosition")) { setWorldPosition(L, n, LuaApi::checkVector3(L, 3)); return 0; }
        // Axis (the attachment's X) and SecondaryAxis (its Y): another way to turn it.
        if (is(k, "Axis") || is(k, "SecondaryAxis")) {
            glm::mat3 r = glm::mat3(n->transform.matrix());
            for (int i = 0; i < 3; ++i) r[i] = glm::normalize(r[i]);
            glm::vec3 ax = r[0], sec = r[1];
            glm::vec3 v = LuaApi::checkVector3(L, 3);
            if (glm::length(v) < 1e-6f) return 0;
            v = glm::normalize(v);
            if (is(k, "Axis")) ax = v; else sec = v;
            if (std::abs(glm::dot(ax, sec)) > 0.999f) sec = std::abs(ax.y) < 0.9f ? glm::vec3(0, 1, 0) : glm::vec3(1, 0, 0);
            sec = glm::normalize(sec - ax * glm::dot(ax, sec));
            glm::mat3 m(ax, sec, glm::cross(ax, sec));
            float z, y, x;
            glm::extractEulerAngleZYX(glm::mat4(m), z, y, x);
            n->transform.rotation = glm::degrees(glm::vec3(x, y, z));
            return 0;
        }
    }
    if (n->isBone()) {
        BoneRig& r = n->rig;
        auto unit = [&] { return std::clamp((float)luaL_checknumber(L, 3), 0.0f, 1.0f); };
        if (is(k, "BoneType")) {
            int t = Skin::typeFrom(luaL_checkstring(L, 3));
            if (t < 0) return luaL_error(L, "BoneType must be Normal, Jiggle, LookAt or IK");
            r.type = (BoneType)t;
            return 0;
        }
        if (is(k, "Stiffness"))   { r.stiffness = unit(); return 0; }
        if (is(k, "Damping"))     { r.damping = unit(); return 0; }
        if (is(k, "Influence"))   { r.influence = unit(); return 0; }
        if (is(k, "Gravity"))     { r.gravity = std::clamp((float)luaL_checknumber(L, 3), -1000.0f, 1000.0f); return 0; }
        if (is(k, "ChainLength")) { r.chain = std::clamp((int)luaL_checkinteger(L, 3), 1, 16); return 0; }
        if (is(k, "Length"))      { r.length = std::clamp((float)luaL_checknumber(L, 3), 0.0f, 10000.0f); return 0; }
        if (is(k, "Target"))      { SceneNode* t = lua_isnoneornil(L, 3) ? nullptr : LuaApi::checkNode(L, 3); r.target = t ? t->id : 0; return 0; }
    }
    if (n->isGui() && guiNewIndex(L, n, k)) return 0;
    if (n->isCamera()) {
        if (is(k, "FieldOfView")) { n->fieldOfView = std::clamp((float)luaL_checknumber(L, 3), 1.0f, 120.0f); return 0; }
        if (is(k, "Focus") || is(k, "CameraType") || is(k, "CameraSubject") || is(k, "FieldOfViewMode") ||
            is(k, "DiagonalFieldOfView") || is(k, "MaxAxisFieldOfView") || is(k, "HeadLocked")) return 0;   // (accepted)
    }
    if (n->isMover() && moverNewIndex(L, n, k)) return 0;
    if (n->isPostEffect() && postNewIndex(L, n, k)) return 0;
    if (n->isSky() && skyNewIndex(L, n, k)) return 0;
    if (n->isMaterialVariant() && variantNewIndex(L, n, k)) return 0;
    if (n->isSurfaceAppearance() && surfaceNewIndex(L, n, k)) return 0;
    if (n->isConstraint() && usesJointProps(n->constraintType) && jointNewIndex(L, n, k)) return 0;
    if (n->isParticles() && particleNewIndex(L, n, k)) return 0;
    if (n->isConstraint() && n->legacyJoint) {   // Weld / Motor6D
        auto frame = [&](glm::mat4& m) {
            glm::mat4 cf = LuaApi::checkCFrame(L, 3);
            for (int i = 0; i < 3; ++i) cf[i] = glm::vec4(glm::normalize(glm::vec3(cf[i]) + glm::vec3(1e-12f)), 0.0f);
            m = cf;
            n->jointReady = false;
        };
        if (is(k, "C0"))           { frame(n->jointC0); return 0; }
        if (is(k, "C1"))           { frame(n->jointC1); return 0; }
        if (is(k, "Transform"))    { frame(n->jointXform); return 0; }
        if (is(k, "DesiredAngle")) { n->desiredAngle = (float)luaL_checknumber(L, 3); return 0; }
        if (is(k, "MaxVelocity"))  { n->maxVelocity = (float)luaL_checknumber(L, 3); return 0; }
        if (is(k, "CurrentAngle")) { n->currentAngle = n->desiredAngle = (float)luaL_checknumber(L, 3); return 0; }
    }
    if (n->isConstraint() && n->constraintType == ConstraintType::Hinge) {   // hinge limits (degrees)
        if (is(k, "LimitsEnabled")) { n->joint.angularLimitsEnabled = lua_toboolean(L, 3); return 0; }
        if (is(k, "UpperAngle"))    { n->joint.upperAngle = std::clamp((float)luaL_checknumber(L, 3), -180.0f, 180.0f); return 0; }
        if (is(k, "LowerAngle"))    { n->joint.lowerAngle = std::clamp((float)luaL_checknumber(L, 3), -180.0f, 180.0f); return 0; }
        if (is(k, "Restitution"))   { n->joint.restitution = std::clamp((float)luaL_checknumber(L, 3), 0.0f, 1.0f); return 0; }
    }
    if (n->isConstraint()) {
        bool weld = joinsParts(n->constraintType);
        const bool hingeProps = !usesJointProps(n->constraintType);
        if (n->constraintType == ConstraintType::Rope) {
            JointProps& p = n->joint;
            auto num = [&](float& out, float lo, float hi) { out = std::clamp((float)luaL_checknumber(L, 3), lo, hi); };
            if (is(k, "WinchEnabled"))        { p.winchEnabled = lua_toboolean(L, 3); return 0; }
            if (is(k, "WinchTarget"))         { num(p.winchTarget, 0.0f, 1e9f); return 0; }
            if (is(k, "WinchSpeed"))          { num(p.winchSpeed, 0.0f, 1e9f); return 0; }
            if (is(k, "WinchForce"))          { num(p.winchForce, 0.0f, 1e30f); return 0; }
            if (is(k, "WinchResponsiveness")) { num(p.winchResponsiveness, 0.0f, 200.0f); return 0; }
            if (is(k, "Restitution"))         { num(p.restitution, 0.0f, 1.0f); return 0; }
        }
        auto ref = [&](uint64_t& r) {
            SceneNode* t = lua_isnil(L, 3) ? nullptr : LuaApi::checkNode(L, 3);
            r = t ? t->id : 0;
            n->jointReady = false;
        };
        if ((!weld && is(k, "Attachment0")) || (weld && is(k, "Part0"))) { ref(n->ref0); return 0; }
        if ((!weld && is(k, "Attachment1")) || (weld && is(k, "Part1"))) { ref(n->ref1); return 0; }
        if (is(k, "Length") || is(k, "FreeLength")) { n->length = (float)luaL_checknumber(L, 3); return 0; }
        if (is(k, "Stiffness"))      { n->stiffness = (float)luaL_checknumber(L, 3); return 0; }
        if (is(k, "Damping"))        { n->damping = (float)luaL_checknumber(L, 3); return 0; }
        if (hingeProps && is(k, "AngularVelocity")){ n->motorSpeed = (float)luaL_checknumber(L, 3); return 0; }
        if (hingeProps && is(k, "MotorMaxTorque")) { n->motorTorque = std::max(0.0f, (float)luaL_checknumber(L, 3)); return 0; }
        if (hingeProps && is(k, "ActuatorType")) {
            bool motor = std::string(luaL_checkstring(L, 3)) == "Motor";
            n->motorTorque = motor ? (n->motorTorque > 0 ? n->motorTorque : 2000.0f) : 0.0f;
            return 0;
        }
        if (is(k, "Thickness"))      { n->thickness = (float)luaL_checknumber(L, 3); return 0; }
        if (is(k, "BreakForce"))     { n->breakForce = std::max(0.0f, (float)luaL_checknumber(L, 3)); return 0; }
        if (is(k, "Color"))          { n->color = LuaApi::checkColor3(L, 3); return 0; }
        if (is(k, "Enabled"))        { n->enabled = lua_toboolean(L, 3); return 0; }
    }
    // SoundGroups and sound effects (the mixer picks changes up every frame, see SoundMix).
    if (n->isSoundGroup() && is(k, "Volume")) { n->volume = std::clamp((float)luaL_checknumber(L, 3), 0.0f, 10.0f); return 0; }
    if (n->isSoundEffect()) {
        if (is(k, "Enabled"))  { n->enabled = lua_toboolean(L, 3); return 0; }
        if (is(k, "Priority")) { n->soundFx.priority = (int)luaL_checknumber(L, 3); return 0; }
        const int i = SoundFx::paramIndex(n->soundFx.type, k);
        if (i >= 0) {
            const SoundFx::Param& p = SoundFx::params(n->soundFx.type)[i];
            n->soundFx.v[i] = std::clamp((float)luaL_checknumber(L, 3), p.lo, p.hi);   // (Roblox keeps them in range too)
            return 0;
        }
    }
    if (is(k, "Name")) {
        if (scene->isProtected(n)) return luaL_error(L, "You can't rename %s", n->name.c_str());
        n->name = luaL_checkstring(L, 3);
        return 0;
    }
    if (is(k, "Parent")) {
        SceneNode* p = lua_isnil(L, 3) ? nullptr : LuaApi::checkNode(L, 3);
        // Roblox keeps Clouds in workspace.Terrain; ours live in Lighting with the other sky things.
        if (p && p->id == Scene::kTerrainId && standIn(n)) p = scene->lightingFolder(true);
        std::string err;
        if (!E(L)->setParent(n, p, err)) return luaL_error(L, "%s", err.c_str());
        meshReshape(n, p);
        applyStandIn(L, n, standIn(n));
        return 0;
    }
    if (is(k, "Position"))  { setWorldPosition(L, n, LuaApi::checkVector3(L, 3)); return 0; }
    if (is(k, "Orientation") || is(k, "Rotation")) { n->transform.rotation = LuaApi::checkVector3(L, 3); return 0; }
    if (is(k, "Size"))      { n->transform.scale = glm::max(LuaApi::checkVector3(L, 3), glm::vec3(0.001f)); return 0; }
    if (is(k, "CFrame"))    { setCFrame(L, n, LuaApi::checkCFrame(L, 3)); return 0; }
    if (is(k, "Visible"))   { n->visible = lua_toboolean(L, 3); return 0; }

    // Setting the HumanoidRootPart's velocity launches the character.
    bool hrp = n->parent && hasHumanoid(L, n->parent) && n->name == "HumanoidRootPart";
    if (hrp && (is(k, "Velocity") || is(k, "AssemblyLinearVelocity"))) {
        Player* me = scene->player();
        if (me && n->parent->id == me->rootId()) me->launch(LuaApi::checkVector3(L, 3));
        else if (Npc* npc = scene->npcs().find(n->parent->id)) { npc->velocity = LuaApi::checkVector3(L, 3); npc->grounded = false; }
        else if (RemoteCharacter* rc = scene->findRemote(n->parent->id))
            rc->kills.push_back({-1.0f, LuaApi::checkVector3(L, 3)});   // force < 0 = just a push
        return 0;
    }

    if (part) {
        if (is(k, "Color") || is(k, "BrickColor")) { n->color = LuaApi::checkColor3(L, 3); return 0; }
        if (is(k, "Transparency")) { n->transparency = glm::clamp((float)luaL_checknumber(L, 3), 0.0f, 1.0f); return 0; }
        if (Player::isWater(n)) {
            if (is(k, "FlowVelocity")) { setAttr(n, "Flow", Attribute::Vector3, 0.0, LuaApi::checkVector3(L, 3)); return 0; }
            if (is(k, "Clarity"))      { setAttr(n, "Clarity", Attribute::Number, std::clamp(luaL_checknumber(L, 3), 0.0, 1.0)); return 0; }
            if (is(k, "Drag"))         { setAttr(n, "Drag", Attribute::Number, std::clamp(luaL_checknumber(L, 3), 0.0, 20.0)); return 0; }
            if (is(k, "WaveScale")) {
                setAttr(n, "WaveScale", Attribute::Number, std::max(0.0, luaL_checknumber(L, 3)));
                n->attributes.erase(std::remove_if(n->attributes.begin(), n->attributes.end(),
                                                   [](const Attribute& a) { return a.name == "Waves"; }), n->attributes.end());
                return 0;
            }
        }
        if (Vehicles::isVehicleSeat(n)) {
            if (is(k, "Throttle") || is(k, "ThrottleFloat")) { E(L)->scene()->vehicles().scriptSet(n->id, true, (float)luaL_checknumber(L, 3)); return 0; }
            if (is(k, "Steer") || is(k, "SteerFloat"))       { E(L)->scene()->vehicles().scriptSet(n->id, false, (float)luaL_checknumber(L, 3)); return 0; }
            if (is(k, "MaxSpeed"))  { setAttr(n, "MaxSpeed", Attribute::Number, std::max(0.0, luaL_checknumber(L, 3))); return 0; }
            if (is(k, "Torque"))    { setAttr(n, "Torque", Attribute::Number, std::max(0.0, luaL_checknumber(L, 3))); return 0; }
            if (is(k, "TurnSpeed")) { setAttr(n, "TurnSpeed", Attribute::Number, std::max(0.0, luaL_checknumber(L, 3))); return 0; }
            for (const char* name : {"Grip", "Suspension", "Stiffness", "SpringTravel"})   // (SprungWheels.h)
                if (is(k, name)) { setAttr(n, name, Attribute::Number, std::max(0.0, luaL_checknumber(L, 3))); return 0; }
            if (is(k, "HeadsUpDisplay")) return 0;
        }
        if (is(k, "Disabled") && Player::isSeat(n)) {   // switch a seat off (whoever's on it gets up)
            Attribute* a = nullptr;
            for (auto& x : n->attributes) if (x.name == "Disabled") a = &x;
            if (!a) { n->attributes.push_back(Attribute{}); a = &n->attributes.back(); a->name = "Disabled"; }
            a->type = Attribute::Bool;
            a->b = lua_toboolean(L, 3);
            return 0;
        }
        if (is(k, "Anchored"))     { n->anchored = lua_toboolean(L, 3); if (n->anchored) n->velocity = glm::vec3(0.0f); return 0; }
        if (is(k, "CanCollide"))   { n->canCollide = lua_toboolean(L, 3); return 0; }
        if (is(k, "CanTouch"))     { n->canTouch = lua_toboolean(L, 3); return 0; }
        if (is(k, "CanQuery"))     { n->canQuery = lua_toboolean(L, 3); return 0; }
        if (is(k, "CollisionGroup")) {
            if (lua_type(L, 3) != LUA_TSTRING) return luaL_error(L, "CollisionGroup must be a string (a group's name)");
            const std::string g = lua_tostring(L, 3);
            if (g.size() > CollisionGroups::kMaxNameLength) return luaL_error(L, "collision group names can be at most 100 characters");
            n->collisionGroup = g.empty() ? std::string(CollisionGroups::kDefault) : g;
            return 0;
        }
        if (is(k, "CollisionGroupId")) {
            const CollisionGroups& groups = E(L)->scene()->world().collisionGroups;
            const lua_Integer id = luaL_checkinteger(L, 3);
            if (id < 0 || id >= CollisionGroups::kMax || groups.names[id].empty())
                return luaL_error(L, "there's no collision group with id %d", (int)id);
            n->collisionGroup = groups.names[id];
            return 0;
        }
        if (is(k, "CastShadow"))   { n->castShadow = lua_toboolean(L, 3); return 0; }
        if (is(k, "Material")) {
            if (!parseMaterial(luaL_checkstring(L, 3), n->material))
                return luaL_error(L, "Unknown material '%s' (the materials are %s)", lua_tostring(L, 3), materialNameList());
            return 0;
        }
        if (is(k, "MaterialVariant")) { n->materialVariant = std::string(luaL_checkstring(L, 3)).substr(0, 100); return 0; }
        if (is(k, "Shape")) {
            PrimitiveType t;
            if (!parseShape(luaL_checkstring(L, 3), t))
                return luaL_error(L, "Unknown shape '%s' (try Block, Ball, Cylinder or Plane)", lua_tostring(L, 3));
            n->primitiveType = t;
            n->mesh = MeshLibrary::get(t);
            return 0;
        }
        if (is(k, "Velocity") || is(k, "AssemblyLinearVelocity")) { n->velocity = LuaApi::checkVector3(L, 3); n->sleepTime = 0; return 0; }
        if (is(k, "RotVelocity") || is(k, "AssemblyAngularVelocity")) { n->angularVelocity = LuaApi::checkVector3(L, 3); n->sleepTime = 0; return 0; }
        if (is(k, "Density"))    { n->density = std::max(0.01f, (float)luaL_checknumber(L, 3)); return 0; }
        if (is(k, "Friction"))   { n->friction = std::max(0.0f, (float)luaL_checknumber(L, 3)); return 0; }
        if (is(k, "Elasticity")) { n->elasticity = glm::clamp((float)luaL_checknumber(L, 3), 0.0f, 1.0f); return 0; }
        if (is(k, "CustomPhysicalProperties")) {   // PhysicalProperties.new(...), or nil = the material's own
            if (lua_isnil(L, 3)) {
                n->density = n->friction = n->elasticity = -1.0f;
                n->frictionWeight = n->elasticityWeight = 1.0f;
                return 0;
            }
            auto field = [&](const char* name, float lo, float hi) {
                lua_getfield(L, 3, name);
                if (!lua_isnumber(L, -1)) luaL_error(L, "CustomPhysicalProperties takes PhysicalProperties.new(density, friction, elasticity)");
                const float v = std::clamp((float)lua_tonumber(L, -1), lo, hi);
                lua_pop(L, 1);
                return v;
            };
            if (!lua_istable(L, 3)) return luaL_error(L, "CustomPhysicalProperties takes PhysicalProperties.new(density, friction, elasticity)");
            n->density          = field("Density", 0.01f, 100.0f);
            n->friction         = field("Friction", 0.0f, 2.0f);
            n->elasticity       = field("Elasticity", 0.0f, 1.0f);
            n->frictionWeight   = field("FrictionWeight", 0.0f, 100.0f);
            n->elasticityWeight = field("ElasticityWeight", 0.0f, 100.0f);
            n->sleepTime = 0;
            return 0;
        }
        if (n->isSpawnLocation()) {
            if (is(k, "Neutral"))                { n->spawnNeutral = lua_toboolean(L, 3); return 0; }
            if (is(k, "TeamColor"))              { n->teamColor = glm::clamp(LuaApi::checkColor3(L, 3), 0.0f, 1.0f); return 0; }
            if (is(k, "AllowTeamChangeOnTouch")) { n->allowTeamChange = lua_toboolean(L, 3); return 0; }
        }
    }
    if (n->kind == NodeKind::Model && is(k, "PrimaryPart")) {
        if (lua_isnil(L, 3)) { n->primaryPart = 0; return 0; }
        SceneNode* pp = LuaApi::checkNode(L, 3);
        if (!pp->isPart() || !n->isAncestorOf(pp))
            return luaL_error(L, "PrimaryPart must be a part inside %s", n->name.c_str());
        n->primaryPart = pp->id;
        return 0;
    }
    if (n->isPrompt()) {
        PromptProps& p = n->prompt;
        auto text = [&](size_t max) {
            std::string s = luaL_tolstring(L, 3, nullptr);
            lua_pop(L, 1);
            if (s.size() > max) s.resize(max);
            return s;
        };
        if (is(k, "ActionText"))            { p.action = text(100); return 0; }
        if (is(k, "ObjectText"))            { p.object = text(100); return 0; }
        if (is(k, "KeyboardKeyCode"))       { p.key = text(30); return 0; }
        if (is(k, "HoldDuration"))          { p.hold = std::clamp((float)luaL_checknumber(L, 3), 0.0f, 60.0f); return 0; }
        if (is(k, "MaxActivationDistance")) { p.range = std::clamp((float)luaL_checknumber(L, 3), 0.0f, 500.0f); return 0; }
        if (is(k, "RequiresLineOfSight"))   { p.lineOfSight = lua_toboolean(L, 3); return 0; }
        if (is(k, "ClickablePrompt"))       { p.clickable = lua_toboolean(L, 3); return 0; }
        if (is(k, "Enabled"))               { n->enabled = lua_toboolean(L, 3); return 0; }
        // Looks and gamepads: accepted so Roblox scripts run (the card always looks the same).
        if (is(k, "Style") || is(k, "Exclusivity") || is(k, "GamepadKeyCode") || is(k, "UIOffset") ||
            is(k, "AutoLocalize") || is(k, "RootLocalizationTable")) return 0;
    }
    if (n->isClickDetector()) {
        if (is(k, "MaxActivationDistance")) { n->click.range = std::clamp((float)luaL_checknumber(L, 3), 0.0f, 500.0f); return 0; }
        if (is(k, "CursorIcon")) {
            std::string c = luaL_tolstring(L, 3, nullptr);
            lua_pop(L, 1);
            if (c.size() > 300) c.resize(300);
            n->click.cursor = c;
            return 0;
        }
        if (n->click.drag) {
            ClickProps& c = n->click;
            // A number, or a Vector3 (its biggest part, for Roblox scripts that pass one).
            auto amount = [&]() -> float {
                if (lua_isnumber(L, 3)) return (float)lua_tonumber(L, 3);
                const glm::vec3 v = LuaApi::checkVector3(L, 3);
                return std::fabs(v.x) >= std::fabs(v.y) && std::fabs(v.x) >= std::fabs(v.z) ? v.x : std::fabs(v.y) >= std::fabs(v.z) ? v.y : v.z;
            };
            if (is(k, "DragStyle")) {   // Enum.DragDetectorDragStyle.TranslateLine / "RotateAxis"...
                std::string s = luaL_tolstring(L, 3, nullptr);
                lua_pop(L, 1);
                if (s.find("ViewPlane") != std::string::npos)       c.dragStyle = 2;
                else if (s.find("TranslateLine") != std::string::npos) c.dragStyle = 1;
                else if (s.find("Rotate") != std::string::npos)      c.dragStyle = 3;
                else if (s.find("Translate") != std::string::npos || s.find("BestForDevice") != std::string::npos) c.dragStyle = 0;
                else return luaL_error(L, "DragStyle must be TranslatePlane, TranslateLine, TranslateViewPlane or RotateAxis");
                return 0;
            }
            if (is(k, "Axis")) {
                const glm::vec3 a = LuaApi::checkVector3(L, 3);
                if (!(glm::length(a) > 1e-4f)) return luaL_error(L, "Axis can't be (0, 0, 0)");
                c.axis = glm::normalize(a);
                return 0;
            }
            if (is(k, "MinDragTranslation")) { c.minMove = std::clamp(amount(), -1e6f, 1e6f); return 0; }
            if (is(k, "MaxDragTranslation")) { c.maxMove = std::clamp(amount(), -1e6f, 1e6f); return 0; }
            if (is(k, "MinDragAngle"))       { c.minAngle = std::clamp((float)luaL_checknumber(L, 3), -1e6f, 1e6f); return 0; }
            if (is(k, "MaxDragAngle"))       { c.maxAngle = std::clamp((float)luaL_checknumber(L, 3), -1e6f, 1e6f); return 0; }
            if (is(k, "Enabled"))            { n->enabled = lua_toboolean(L, 3); return 0; }
        }
    }
    if (n->isIkControl()) {
        IkProps& p = n->ik;
        auto ref = [&]() -> uint64_t { SceneNode* a = lua_isnoneornil(L, 3) ? nullptr : LuaApi::checkNode(L, 3); return a ? a->id : 0; };
        if (is(k, "Type")) {   // Enum.IKControlType.Position / "LookAt"...
            std::string t = luaL_tolstring(L, 3, nullptr);
            lua_pop(L, 1);
            if (t.find("LookAt") != std::string::npos || t == "3")        p.type = IkType::LookAt;
            else if (t.find("Rotation") != std::string::npos || t == "2") p.type = IkType::Rotation;
            else if (t.find("Position") != std::string::npos || t == "1") p.type = IkType::Position;
            else if (t.find("Transform") != std::string::npos || t == "0") p.type = IkType::Transform;
            else return luaL_error(L, "Type must be Transform, Position, Rotation or LookAt");
            return 0;
        }
        if (is(k, "ChainRoot"))   { p.chainRoot = ref(); return 0; }
        if (is(k, "EndEffector")) { p.endEffector = ref(); return 0; }
        if (is(k, "Target"))      { p.target = ref(); return 0; }
        if (is(k, "Pole"))        { p.pole = ref(); return 0; }
        if (is(k, "Weight"))      { p.weight = std::clamp((float)luaL_checknumber(L, 3), 0.0f, 1.0f); return 0; }
        if (is(k, "SmoothTime"))  { p.smoothTime = std::clamp((float)luaL_checknumber(L, 3), 0.0f, 10.0f); return 0; }
        if (is(k, "Priority"))    { p.priority = (int)luaL_checkinteger(L, 3); return 0; }
        if (is(k, "Enabled"))     { n->enabled = lua_toboolean(L, 3); return 0; }
    }
    if (n->isHighlight()) {
        HighlightProps& h = n->highlight;
        if (is(k, "FillColor"))           { h.fill = glm::clamp(LuaApi::checkColor3(L, 3), 0.0f, 1.0f); return 0; }
        if (is(k, "OutlineColor"))        { h.outline = glm::clamp(LuaApi::checkColor3(L, 3), 0.0f, 1.0f); return 0; }
        if (is(k, "FillTransparency"))    { h.fillTransparency = std::clamp((float)luaL_checknumber(L, 3), 0.0f, 1.0f); return 0; }
        if (is(k, "OutlineTransparency")) { h.outlineTransparency = std::clamp((float)luaL_checknumber(L, 3), 0.0f, 1.0f); return 0; }
        if (is(k, "DepthMode")) {   // Enum.HighlightDepthMode.AlwaysOnTop / Occluded
            std::string m = luaL_tolstring(L, 3, nullptr);
            lua_pop(L, 1);
            h.onTop = m.find("Occluded") == std::string::npos && m != "1";
            return 0;
        }
        if (is(k, "Enabled"))             { n->enabled = lua_toboolean(L, 3); return 0; }
        if (is(k, "Adornee"))             { SceneNode* a = lua_isnoneornil(L, 3) ? nullptr : LuaApi::checkNode(L, 3); h.adornee = a ? a->id : 0; return 0; }
    }
    if (n->isEffect()) {
        EffectProps& e = n->effect;
        const bool beam = n->kind == NodeKind::Beam;
        auto num = [&](float lo, float hi) { return std::clamp((float)luaL_checknumber(L, 3), lo, hi); };
        if (is(k, "Attachment0"))   { SceneNode* a = attachmentArg(L, 3); e.a0 = a ? a->id : 0; return 0; }
        if (is(k, "Attachment1"))   { SceneNode* a = attachmentArg(L, 3); e.a1 = a ? a->id : 0; return 0; }
        if (is(k, "Color"))         { e.color = checkColorSequence(L, 3); return 0; }
        if (is(k, "Transparency"))  { e.transparency = checkNumberSequence(L, 3, 0.0f, 1.0f); return 0; }
        if (is(k, "Texture"))       { e.texture = Online::assetRef(luaL_checkstring(L, 3)); return 0; }
        if (is(k, "LightEmission")) { e.lightEmission = num(0.0f, 1.0f); return 0; }
        if (is(k, "FaceCamera"))    { e.faceCamera = lua_toboolean(L, 3); return 0; }
        if (is(k, "Enabled"))       { n->enabled = lua_toboolean(L, 3); return 0; }
        if (is(k, "TextureMode")) {   // Enum.TextureMode.Wrap / Stretch / Static
            std::string m = luaL_tolstring(L, 3, nullptr);
            lua_pop(L, 1);
            e.textureWrap = m.find("Stretch") == std::string::npos;
            return 0;
        }
        if (is(k, "TextureLength")) { e.textureLength = num(0.001f, 10000.0f); return 0; }
        if (is(k, "LightInfluence") || is(k, "Brightness") || is(k, "ZOffset")) return 0;   // (looks the same)
        if (!beam) {
            if (is(k, "Lifetime"))   { e.lifetime = num(0.0f, 20.0f); return 0; }
            if (is(k, "MinLength"))  { e.minLength = num(0.0f, 1000.0f); return 0; }
            if (is(k, "MaxLength"))  { e.maxLength = num(0.0f, 10000.0f); return 0; }
            if (is(k, "WidthScale")) { e.widthScale = checkNumberSequence(L, 3, 0.0f, 100.0f); return 0; }
        } else {
            if (is(k, "Width0"))       { e.width0 = num(0.0f, 1000.0f); return 0; }
            if (is(k, "Width1"))       { e.width1 = num(0.0f, 1000.0f); return 0; }
            if (is(k, "CurveSize0"))   { e.curve0 = num(-1000.0f, 1000.0f); return 0; }
            if (is(k, "CurveSize1"))   { e.curve1 = num(-1000.0f, 1000.0f); return 0; }
            if (is(k, "Segments"))     { e.segments = (int)num(1.0f, 1000.0f); return 0; }
            if (is(k, "TextureSpeed")) { e.textureSpeed = num(-1000.0f, 1000.0f); return 0; }
        }
    }
    if (n->kind == NodeKind::Remote) {
        if (is(k, "OnServerInvoke")) {
            if (!lua_isnil(L, 3)) luaL_checktype(L, 3, LUA_TFUNCTION);
            lua_getfield(L, LUA_REGISTRYINDEX, "GB.invokers");
            lua_pushvalue(L, 1);
            lua_pushvalue(L, 3);
            lua_rawset(L, -3);
            return 0;
        }
        if (is(k, "OnClientInvoke")) return 0;   // InvokeClient isn't supported, so nothing calls it
    }
    if (n->kind == NodeKind::Script) {
        const bool legacyControlScript = n->name == "ControlScript" && n->parent && n->parent->name == "PlayerScripts";
        if (is(k, "Enabled")) {
            const bool enabled = lua_toboolean(L, 3);
            LuaApi::engine(L)->setScriptEnabled(n, enabled);
            if (legacyControlScript) if (Player* p = E(L)->scene()->player()) p->setNativeControlsEnabled(enabled);
            return 0;
        }
        if (is(k, "Disabled")) {
            const bool enabled = !lua_toboolean(L, 3);
            LuaApi::engine(L)->setScriptEnabled(n, enabled);
            if (legacyControlScript) if (Player* p = E(L)->scene()->player()) p->setNativeControlsEnabled(enabled);
            return 0;
        }
        if (is(k, "Source")) {   // like Roblox: Studio's command bar and plugins may, game scripts may not
            if (E(L)->currentScript()) return luaL_error(L, "Source can only be set from the command bar or a plugin");
            n->source = luaL_checkstring(L, 3);
            return 0;
        }
    }
    if (n->kind == NodeKind::FluidSystem) {
        if (is(k, "Color"))          { n->color = LuaApi::checkColor3(L, 3); return 0; }
        if (is(k, "Viscosity"))      { n->viscosity = glm::clamp((float)luaL_checknumber(L, 3), 0.0f, 1.0f); return 0; }
        if (is(k, "SurfaceTension")) { n->surfaceTension = glm::clamp((float)luaL_checknumber(L, 3), 0.0f, 1.0f); return 0; }
    }
    if (n->kind == NodeKind::FluidEmitter) {
        if (is(k, "Rate"))     { n->fluidRate = glm::clamp((float)luaL_checknumber(L, 3), 0.0f, 100000.0f); return 0; }
        if (is(k, "Velocity")) { n->fluidVelocity = LuaApi::checkVector3(L, 3); return 0; }
        if (is(k, "Size"))     { n->transform.scale = glm::max(LuaApi::checkVector3(L, 3), glm::vec3(0.1f)); return 0; }
        if (is(k, "Position")) { setWorldPosition(L, n, LuaApi::checkVector3(L, 3)); return 0; }
        if (is(k, "Enabled"))  { n->enabled = lua_toboolean(L, 3); return 0; }
        if (is(k, "FluidSystem")) {
            if (lua_isnil(L, 3)) { n->fluidSystem = 0; return 0; }
            SceneNode* sys = LuaApi::checkNode(L, 3);
            if (sys->kind != NodeKind::FluidSystem) return luaL_error(L, "FluidEmitter.FluidSystem must be a FluidSystem");
            n->fluidSystem = sys->id;
            return 0;
        }
    }
    if (n->isSound()) {
        if (is(k, "SoundId"))  { n->soundId = Online::assetRef(luaL_checkstring(L, 3)); return 0; }
        if (is(k, "Volume"))   { n->volume = std::clamp((float)luaL_checknumber(L, 3), 0.0f, 10.0f); Audio::setVolume(n->audioHandle, SoundMix::volume(*E(L)->scene(), n)); return 0; }
        if (is(k, "PlaybackSpeed") || is(k, "Pitch")) { n->pitch = std::max(0.05f, (float)luaL_checknumber(L, 3)); Audio::setPitch(n->audioHandle, n->pitch); return 0; }
        if (is(k, "Looped"))   { n->looped = lua_toboolean(L, 3); return 0; }
        if (is(k, "SoundGroup")) {
            SceneNode* g = lua_isnoneornil(L, 3) ? nullptr : LuaApi::checkNode(L, 3);
            if (g && !g->isSoundGroup()) return luaL_error(L, "Sound.SoundGroup must be a SoundGroup (or nil)");
            n->soundGroup = g ? g->id : 0;
            if (n->audioHandle) SoundMix::apply(*scene, n, n->audioHandle);
            return 0;
        }
        if (is(k, "Playing"))  {
            if (lua_toboolean(L, 3)) startSound(L, n);
            else { Audio::stop(n->audioHandle); n->audioHandle = 0; }
            return 0;
        }
    }
    if (n->isValue() && is(k, "Value")) {
        Attribute& v = n->value;
        switch (v.type) {
            case Attribute::Bool:   v.b = lua_toboolean(L, 3); break;
            case Attribute::String: v.s = luaL_tolstring(L, 3, nullptr); lua_pop(L, 1); break;
            case Attribute::Vector3: v.v = LuaApi::checkVector3(L, 3); break;
            case Attribute::Color3: v.v = LuaApi::checkColor3(L, 3); break;
            default: {
                double d = luaL_checknumber(L, 3);
                v.n = n->intValue ? (double)(long long)std::llround(d) : d;
            }
        }
        LuaApi::engine(L)->fireValueChanged(n->id);
        return 0;
    }
    if (n->isDecal()) {
        if (is(k, "Texture"))      { n->texture = Online::assetRef(luaL_checkstring(L, 3)); return 0; }
        if (is(k, "Color3"))       { n->color = LuaApi::checkColor3(L, 3); return 0; }
        if (is(k, "Transparency")) { n->transparency = glm::clamp((float)luaL_checknumber(L, 3), 0.0f, 1.0f); return 0; }
        if (is(k, "Face")) {
            std::string f = luaL_checkstring(L, 3);   // Enum.NormalId.Top -> "Top"
            for (int i = 0; i < 6; ++i) if (f == kFaceNames[i]) n->face = (Face)i;
            return 0;
        }
    }
    if (n->isTool()) {
        if (is(k, "Enabled"))      { n->enabled = lua_toboolean(L, 3); return 0; }
        if (is(k, "ToolTip"))      { n->toolTip = luaL_checkstring(L, 3); return 0; }
        if (is(k, "CanBeDropped")) { n->canBeDropped = lua_toboolean(L, 3); return 0; }
        if (is(k, "GripPos"))      { n->gripPos = LuaApi::checkVector3(L, 3); return 0; }
        if (is(k, "Grip")) {
            glm::mat4 m = LuaApi::checkCFrame(L, 3);
            n->gripRot = glm::mat3(m);
            n->gripPos = glm::vec3(m[3]);
            return 0;
        }
        if (is(k, "GripRight") || is(k, "GripUp") || is(k, "GripForward")) {
            const int c = is(k, "GripRight") ? 0 : is(k, "GripUp") ? 1 : 2;
            glm::vec3 v = LuaApi::checkVector3(L, 3);
            if (glm::length(v) > 1e-6f) n->gripRot[c] = glm::normalize(v);
            return 0;
        }
    }
    if (n->isLight()) {
        if (is(k, "Enabled"))    { n->enabled = lua_toboolean(L, 3); return 0; }
        if (is(k, "Brightness")) { n->brightness = std::max(0.0f, (float)luaL_checknumber(L, 3)); return 0; }
        if (is(k, "Range"))      { n->range = std::max(0.1f, (float)luaL_checknumber(L, 3)); return 0; }
        if (is(k, "Angle")) {
            n->spotAngle = n->lightType == LightType::Surface ? glm::clamp((float)luaL_checknumber(L, 3), 0.0f, 180.0f)
                                                               : glm::clamp((float)luaL_checknumber(L, 3), 1.0f, 179.0f);
            return 0;
        }
        if (is(k, "Face") && n->lightType == LightType::Surface) {
            std::string f = lua_isnumber(L, 3) ? "" : luaL_checkstring(L, 3);   // Enum.NormalId.Top -> "Top"
            if (lua_isnumber(L, 3)) n->face = (Face)std::clamp((int)lua_tointeger(L, 3), 0, 5);
            for (int i = 0; i < 6; ++i) if (f == kFaceNames[i]) n->face = (Face)i;
            return 0;
        }
        if (is(k, "Shadows"))    { n->lightShadows = lua_toboolean(L, 3); return 0; }
        if (is(k, "Color"))      { n->color = LuaApi::checkColor3(L, 3); return 0; }
    }
    if (n == scene->root()) {
        WorldSettings& w = scene->world();
        if (is(k, "Gravity"))    { w.gravity = (float)luaL_checknumber(L, 3); return 0; }
        if (is(k, "FallenPartsDestroyHeight")) { w.fallenPartsHeight = std::clamp((float)luaL_checknumber(L, 3) * 0.5f, -50000.0f, 50000.0f); return 0; }
        if (is(k, "DeathStyle")) { w.deathStyle = std::string(luaL_checkstring(L, 3)) == "Classic" ? DeathStyle::Classic : DeathStyle::Ragdoll; return 0; }
        if (is(k, "Knockdowns")) { w.knockdowns = lua_toboolean(L, 3); return 0; }
        if (is(k, "Gore")) {
            std::string g = luaL_checkstring(L, 3);
            w.gore = g == "Blood" ? GoreLevel::Blood : g == "Off" ? GoreLevel::Off : GoreLevel::OilAndBolts;
            return 0;
        }
        if (is(k, "FallDamage")) { w.fallDamage = lua_toboolean(L, 3); return 0; }
        if (is(k, "SafeFallSpeed"))   { w.fallDamageSpeed = std::max(0.0f, (float)luaL_checknumber(L, 3)); return 0; }
        if (is(k, "FallDamageScale")) { w.fallDamageScale = std::max(0.0f, (float)luaL_checknumber(L, 3)); return 0; }
        if (is(k, "PlayerCollisions")) { w.playerCollisions = lua_toboolean(L, 3); return 0; }
        if (is(k, "VoiceChatEnabled")) { w.voiceChat = lua_toboolean(L, 3); return 0; }
        if (is(k, "Orthographic"))     { w.orthographic = lua_toboolean(L, 3); return 0; }
        if (is(k, "CurrentCamera"))    return 0;   // (there's only ever the one camera)
        if (is(k, "OrthographicSize")) { w.orthographicSize = std::clamp((float)luaL_checknumber(L, 3), 0.0f, 2000.0f); return 0; }
        if (is(k, "StreamingEnabled"))      { w.streaming = lua_toboolean(L, 3); return 0; }
        if (is(k, "StreamingTargetRadius")) { w.streamRadius = std::clamp((float)luaL_checknumber(L, 3), 32.0f, 5000.0f); return 0; }
        if (is(k, "BloodColor"))  { w.bloodColor = LuaApi::checkColor3(L, 3); return 0; }
        if (is(k, "BloodAmount")) { w.bloodAmount = glm::clamp((float)luaL_checknumber(L, 3), 0.0f, 5.0f); return 0; }
        if (is(k, "BloodStay"))   { w.bloodStay = glm::clamp((float)luaL_checknumber(L, 3), 1.0f, 600.0f); return 0; }
        if (is(k, "Dismemberment")) { w.dismemberment = lua_toboolean(L, 3); return 0; }
        if (is(k, "LiquidBlood")) { w.liquidBlood = lua_toboolean(L, 3); return 0; }
        if (is(k, "SoftTissue"))  { w.softTissue = lua_toboolean(L, 3); return 0; }
        if (is(k, "ArterialBleeding")) { w.arteries = lua_toboolean(L, 3); return 0; }
        if (is(k, "GlobalWind"))  { w.globalWind = glm::clamp(LuaApi::checkVector3(L, 3), glm::vec3(-500.0f), glm::vec3(500.0f)); return 0; }
        if (is(k, "AirDensity"))  { w.airDensity = glm::clamp((float)luaL_checknumber(L, 3), 0.0f, 10.0f); return 0; }
        if (is(k, "Injuries"))    { w.injuries = lua_toboolean(L, 3); return 0; }
        if (is(k, "Stamina"))     { w.stamina = lua_toboolean(L, 3); return 0; }
        if (is(k, "FireSpread"))  { w.fireSpread = lua_toboolean(L, 3); return 0; }
        if (is(k, "HeadLook"))    { w.headLook = lua_toboolean(L, 3); return 0; }
        if (is(k, "AutoBlink"))   { w.autoBlink = lua_toboolean(L, 3); return 0; }
        if (is(k, "Acoustics"))   { w.acoustics = lua_toboolean(L, 3); return 0; }
        if (is(k, "ImpactSounds")) { w.impactSounds = lua_toboolean(L, 3); return 0; }
        if (is(k, "MaxFluidParticles")) { w.maxFluidParticles = std::clamp((int)luaL_checkinteger(L, 3), 0, 1 << 20); return 0; }
    }
    // A property kept as an attribute (see inst_index): set it the same way.
    for (const Attribute& a : n->attributes)
        if (a.name == k) {
            lua_pushcfunction(L, m_SetAttribute);
            lua_pushvalue(L, 1);
            lua_pushvalue(L, 2);
            lua_pushvalue(L, 3);
            lua_call(L, 3, 0);
            return 0;
        }
    // Roblox properties that change nothing here (studs on part faces, the old physics solver,
    // GUI SizeConstraint, a Sound's roll-off...). Old scripts set them, so take them and keep
    // them as attributes (reading them back works) instead of stopping the script.
    static const char* const kKeptOnly[] = {
        "TopSurface", "BottomSurface", "LeftSurface", "RightSurface", "FrontSurface", "BackSurface",
        "TopSurfaceInput", "BottomSurfaceInput", "FormFactor", "formFactor", "Elasticity", "Friction",
        "SizeConstraint", "MaxDistance", "MinDistance", "EmitterSize", "RollOffMode", "TimePosition",
        "PGSPhysicsSolverEnabled", "StreamingEnabled", "Archivable", "Locked", "VelocitySpread"};
    for (const char* kept : kKeptOnly)
        if (is(k, kept)) {
            if (is(k, "VelocitySpread") && n->kind == NodeKind::Particles) {   // the old SpreadAngle
                const float a = std::clamp((float)luaL_checknumber(L, 3), -360.0f, 360.0f);
                n->particle.spread = glm::vec2(a, a);
                return 0;
            }
            lua_pushcfunction(L, m_SetAttribute);
            lua_pushvalue(L, 1);
            lua_pushvalue(L, 2);
            const int t = lua_type(L, 3);
            if (t == LUA_TNUMBER || t == LUA_TBOOLEAN || t == LUA_TSTRING) lua_pushvalue(L, 3);
            else luaL_tolstring(L, 3, nullptr);   // (an Enum item: keep its name)
            lua_call(L, 3, 0);
            return 0;
        }
    if (extraSet(L, k)) return 0;
    return luaL_error(L, "'%s' can't be set on %s \"%s\"", k, className(L, n), n->name.c_str());
}

int inst_eq(lua_State* L) {
    auto* a = static_cast<InstRef*>(luaL_testudata(L, 1, kInst));
    auto* b = static_cast<InstRef*>(luaL_testudata(L, 2, kInst));
    lua_pushboolean(L, a && b && a->id == b->id);
    return 1;
}

int inst_tostring(lua_State* L) {
    auto* ref = static_cast<InstRef*>(luaL_checkudata(L, 1, kInst));
    SceneNode* n = E(L)->resolve(ref->id);
    lua_pushstring(L, n ? n->name.c_str() : "(destroyed)");
    return 1;
}

// Instance.new("Part", parent)
int inst_new(lua_State* L) {
    std::string cls = luaL_checkstring(L, 1);
    std::unique_ptr<SceneNode> n;
    PrimitiveType shape;
    if (cls == "Model" || cls == "Folder") {
        n = std::make_unique<SceneNode>(cls, NodeKind::Model);
    } else if (cls == "Team") {   // (goes in the Teams folder; players on it spawn on SpawnLocations of its TeamColor)
        n = std::make_unique<SceneNode>(cls, NodeKind::Model);
        Attribute c; c.name = "RobloxClass"; c.type = Attribute::String; c.s = "Team";
        Attribute col; col.name = "TeamColor"; col.type = Attribute::Color3; col.v = glm::vec3(1.0f);
        Attribute aa; aa.name = "AutoAssignable"; aa.type = Attribute::Bool; aa.b = true;
        n->attributes = {c, col, aa};
    } else if (cls == "Actor") {   // Parallel Luau's Actor: a Model whose scripts get messages (LuauLibs.cpp)
        n = std::make_unique<SceneNode>(cls, NodeKind::Model);
        Attribute a;
        a.name = "RobloxClass"; a.type = Attribute::String; a.s = "Actor";
        n->attributes.push_back(a);
    } else if (cls == "WorldModel") {   // (a Model in a ViewportFrame; ours are all the same)
        n = std::make_unique<SceneNode>(cls, NodeKind::Model);
        Attribute a;
        a.name = "RobloxClass"; a.type = Attribute::String; a.s = "WorldModel";
        n->attributes.push_back(a);
    } else if (cls == "CylinderMesh" || cls == "BlockMesh" || cls == "SpecialMesh") {
        // Roblox mesh tweaks. We keep them as stand-ins with their settings as attributes;
        // a CylinderMesh turns the part it's put in into a cylinder.
        n = std::make_unique<SceneNode>(cls, NodeKind::Model);
        Attribute c; c.name = "RobloxClass"; c.type = Attribute::String; c.s = cls;
        Attribute sc; sc.name = "Scale"; sc.type = Attribute::Vector3; sc.v = glm::vec3(1.0f);
        Attribute of; of.name = "Offset"; of.type = Attribute::Vector3; of.v = glm::vec3(0.0f);
        n->attributes = {c, sc, of};
        if (cls == "SpecialMesh") {
            Attribute mt; mt.name = "MeshType"; mt.type = Attribute::String; mt.s = "Head";
            Attribute id; id.name = "MeshId"; id.type = Attribute::String;
            Attribute tx; tx.name = "TextureId"; tx.type = Attribute::String;
            n->attributes.push_back(mt); n->attributes.push_back(id); n->attributes.push_back(tx);
        }
    } else if (cls == "Camera") {   // for a ViewportFrame's CurrentCamera
        n = std::make_unique<SceneNode>(cls, NodeKind::Camera);
    } else if (cls == "Script" || cls == "LocalScript" || cls == "ModuleScript") {
        n = std::make_unique<SceneNode>(cls, NodeKind::Script);
        n->isLocal = cls == "LocalScript";
        n->isModule = cls == "ModuleScript";
    } else if (cls == "RemoteEvent" || cls == "RemoteFunction") {
        n = std::make_unique<SceneNode>(cls, NodeKind::Remote);
        n->remoteFunction = cls == "RemoteFunction";
    } else if (cls == "ProximityPrompt") {
        n = std::make_unique<SceneNode>(cls, NodeKind::Prompt);
    } else if (cls == "Highlight") {
        n = std::make_unique<SceneNode>(cls, NodeKind::Highlight);
    } else if (cls == "IKControl") {   // a limb reaches for / the head looks at a Target (scene/IkControls.h)
        n = std::make_unique<SceneNode>(cls, NodeKind::IKControl);
        n->visible = false;
        IkControls::noteMade();
    } else if (cls == "ClickDetector" || cls == "DragDetector") {   // (a DragDetector is a ClickDetector you can drag)
        n = std::make_unique<SceneNode>(cls, NodeKind::ClickDetector);
        n->click.drag = cls == "DragDetector";
    } else if (cls == "Trail" || cls == "Beam") {
        n = std::make_unique<SceneNode>(cls, cls == "Trail" ? NodeKind::Trail : NodeKind::Beam);
    } else if (std::find(std::begin(kPostEffectClassNames), std::end(kPostEffectClassNames), cls) != std::end(kPostEffectClassNames)) {
        n = std::make_unique<SceneNode>(cls, NodeKind::PostEffect);
        for (int i = 0; i < kPostEffectCount; ++i) if (cls == kPostEffectClassNames[i]) n->post = postEffectDefaults((PostEffectType)i);
    } else if (cls == "Sky") {
        n = std::make_unique<SceneNode>(cls, NodeKind::Sky);
    } else if (cls == "MaterialVariant") {
        n = std::make_unique<SceneNode>(cls, NodeKind::MaterialVariant);
    } else if (cls == "SurfaceAppearance") {   // pictures on its parent part's mesh, by the mesh's UVs
        n = std::make_unique<SceneNode>(cls, NodeKind::SurfaceAppearance);
    } else if (std::find(std::begin(kParticleClassNames), std::end(kParticleClassNames), cls) != std::end(kParticleClassNames)) {
        n = std::make_unique<SceneNode>(cls, NodeKind::Particles);
        for (int i = 0; i < kParticleTypeCount; ++i) if (cls == kParticleClassNames[i]) n->particle = particleDefaults((ParticleType)i);
    } else if (cls == "Attachment" || cls == "Bone") {
        n = std::make_unique<SceneNode>(cls, NodeKind::Attachment);
        n->bone = cls == "Bone";
    } else if (cls == "Weld" || cls == "ManualWeld" || cls == "Snap" || cls == "Glue" || cls == "ManualGlue" ||
               cls == "Motor" || cls == "Motor6D") {
        // Roblox's older joints: Part1 sits at Part0.CFrame * C0 * C1:Inverse() (see LegacyJoints).
        n = std::make_unique<SceneNode>(cls, NodeKind::Constraint);
        n->constraintType = ConstraintType::Weld;
        n->legacyJoint = cls == "Motor6D" ? 2 : cls == "Motor" ? 3 : 1;
        n->visible = false;
    } else if (auto ct = std::find(std::begin(kConstraintClassNames), std::end(kConstraintClassNames), cls);
               ct != std::end(kConstraintClassNames)) {
        n = std::make_unique<SceneNode>(cls, NodeKind::Constraint);
        n->constraintType = (ConstraintType)(ct - std::begin(kConstraintClassNames));
        n->color = n->constraintType == ConstraintType::Rope ? glm::vec3(0.45f, 0.32f, 0.2f) : glm::vec3(0.6f);
        if (n->constraintType == ConstraintType::TorsionSpring) { n->stiffness = 100.0f; n->damping = 0.01f; }   // (Roblox's)
        if ((int)n->constraintType >= (int)ConstraintType::Rigid) n->visible = false;
    } else if (cls == "FluidSystem") {
        n = std::make_unique<SceneNode>(cls, NodeKind::FluidSystem);
        n->color = {0.12f, 0.56f, 1.0f};
    } else if (cls == "FluidVolume") {
        // A block of water: swim in it, float things on it. Its waves, clarity and
        // current live in attributes (so Studio shows them and they're saved).
        n = std::make_unique<SceneNode>("FluidVolume");
        n->primitiveType = PrimitiveType::Cube;
        n->mesh = MeshLibrary::get(PrimitiveType::Cube);
        n->anchored = true;
        n->canCollide = false;
        n->castShadow = false;
        n->material = Material::Glass;
        n->color = {0.13f, 0.45f, 0.62f};
        n->transparency = 0.45f;
        n->transform.scale = {10.0f, 5.0f, 10.0f};
        n->transform.position = {0.0f, 2.5f, 0.0f};
        n->tags = {"Water", "FluidVolume"};
        setAttr(n.get(), "Clarity", Attribute::Number, 0.8);
        setAttr(n.get(), "WaveScale", Attribute::Number, 1.0);
        setAttr(n.get(), "Flow", Attribute::Vector3, 0.0, glm::vec3(0.0f));
        setAttr(n.get(), "Drag", Attribute::Number, 1.0);
    } else if (cls == "FluidEmitter") {
        n = std::make_unique<SceneNode>(cls, NodeKind::FluidEmitter);
        n->transform.scale = {1.0f, 1.0f, 1.0f};
    } else if (cls == "Sound") {
        n = std::make_unique<SceneNode>(cls, NodeKind::Sound);
    } else if (cls == "SoundGroup") {
        n = std::make_unique<SceneNode>(cls, NodeKind::SoundGroup);
        n->volume = 0.5f;   // (Roblox's starting Volume for a group)
    } else if (std::find(std::begin(SoundFx::kClassNames), std::end(SoundFx::kClassNames), cls) != std::end(SoundFx::kClassNames)) {
        n = std::make_unique<SceneNode>(cls, NodeKind::SoundEffect);
        bool found = false;
        n->soundFx = soundFxDefaults(SoundFx::typeFromClass(cls.c_str(), found));
    } else if (cls == "ForceField") {
        n = std::make_unique<SceneNode>(cls, NodeKind::ForceField);
    } else if (cls == "Tool") {
        n = std::make_unique<SceneNode>(cls, NodeKind::Tool);
    } else if (cls == "Animation") {
        n = std::make_unique<SceneNode>(cls, NodeKind::Animation);
        n->source = Anim::emptyClipText();
    } else if (std::find(std::begin(kGuiClassNames), std::end(kGuiClassNames), cls) != std::end(kGuiClassNames)) {
        n = std::make_unique<SceneNode>(cls, NodeKind::Gui);
        for (int i = 0; i < kGuiTypeCount; ++i) if (cls == kGuiClassNames[i]) n->gui.type = (GuiType)i;
        Guis::setDefaults(*n);
    } else if (std::find(std::begin(kMoverClassNames), std::end(kMoverClassNames), cls) != std::end(kMoverClassNames)) {
        n = std::make_unique<SceneNode>(cls, NodeKind::Mover);
        for (int i = 0; i < kMoverTypeCount; ++i) if (cls == kMoverClassNames[i]) n->mover = moverDefaults((MoverType)i);
    } else if (cls == "Decal") {
        n = std::make_unique<SceneNode>(cls, NodeKind::Decal);
        n->color = {1.0f, 1.0f, 1.0f};
    } else if (cls == "IntValue" || cls == "NumberValue" || cls == "StringValue" || cls == "BoolValue" ||
               cls == "Vector3Value" || cls == "Color3Value") {
        n = std::make_unique<SceneNode>("Value", NodeKind::Value);
        n->intValue = cls == "IntValue";
        n->value.type = cls == "StringValue" ? Attribute::String : cls == "BoolValue" ? Attribute::Bool
                      : cls == "Vector3Value" ? Attribute::Vector3 : cls == "Color3Value" ? Attribute::Color3 : Attribute::Number;
    } else if (cls == "PointLight" || cls == "SpotLight" || cls == "SurfaceLight") {
        n = std::make_unique<SceneNode>(cls, NodeKind::Light);
        n->lightType = cls == "SpotLight" ? LightType::Spot : cls == "SurfaceLight" ? LightType::Surface : LightType::Point;
        n->color = {1.0f, 1.0f, 1.0f};
        if (n->lightType == LightType::Surface) {   // (Roblox's defaults)
            n->face = Face::Front;
            n->spotAngle = 90.0f;
            n->range = 16.0f;
        }
    } else if (parseShape(cls, shape) || cls == "SpawnLocation" || cls == "WedgePart" || cls == "TrussPart" ||
               cls == "Seat" || cls == "VehicleSeat") {
        if (cls == "SpawnLocation" || cls == "WedgePart" || cls == "TrussPart" || cls == "Seat" || cls == "VehicleSeat") shape = PrimitiveType::Cube;
        n = std::make_unique<SceneNode>(cls == "Block" || cls == "Cube" ? "Part" : cls);
        n->primitiveType = shape;
        n->mesh     = MeshLibrary::get(shape);
        n->anchored = false;                    // new parts fall, like in Roblox
        n->color    = {0.64f, 0.64f, 0.66f};
        n->transform.position = {0.0f, 0.5f, 0.0f};
        if (cls == "SpawnLocation") n->tags.push_back("SpawnLocation");   // (still one when renamed)
        if (cls == "Seat" || cls == "VehicleSeat") { n->tags.push_back(cls); n->transform.scale = {2.0f, 0.5f, 2.0f}; }
    } else if (const StandIns::Class* sc = StandIns::find(cls)) {
        n = makeStandIn(*sc);
    } else {
        return luaL_error(L, "Instance.new: unknown class '%s' (try \"Part\", \"Ball\", "
                             "\"Cylinder\", \"Model\", \"Folder\" or \"PointLight\")", cls.c_str());
    }
    SceneNode* raw = E(L)->adopt(std::move(n));
    if (!lua_isnoneornil(L, 2)) {
        std::string err;
        SceneNode* p = LuaApi::checkNode(L, 2);
        if (p->id == Scene::kTerrainId && standIn(raw)) p = E(L)->scene()->lightingFolder(true);   // (Clouds, see inst_set)
        if (!E(L)->setParent(raw, p, err)) return luaL_error(L, "%s", err.c_str());
        meshReshape(raw, LuaApi::checkNode(L, 2));
        applyStandIn(L, raw, standIn(raw));
    }
    LuaApi::pushInstance(L, raw->id);
    return 1;
}

// ===========================================================================
// Signals & connections
// ===========================================================================

int sig_connect_impl(lua_State* L, bool once) {
    auto* s = static_cast<SignalRef*>(luaL_checkudata(L, 1, kSig));
    luaL_checktype(L, 2, LUA_TFUNCTION);
    lua_pushvalue(L, 2);
    int fnRef = luaL_ref(L, LUA_REGISTRYINDEX);
    int idx = E(L)->connect(s->kind, s->id, fnRef, once);
    auto* c = static_cast<ConnRef*>(lua_newuserdatauv(L, sizeof(ConnRef), 0));
    c->index = idx;
    luaL_setmetatable(L, kConn);
    return 1;
}
int sig_connect(lua_State* L) { return sig_connect_impl(L, false); }
int sig_once   (lua_State* L) { return sig_connect_impl(L, true); }

int sig_wait(lua_State* L) {
    auto* s = static_cast<SignalRef*>(luaL_checkudata(L, 1, kSig));
    if (!lua_isyieldable(L)) return luaL_error(L, ":Wait() can't be used here");
    E(L)->connectWaiter(s->kind, s->id, L);
    lua_settop(L, 0);
    return lua_yield(L, 0);
}

int sig_index(lua_State* L) {
    const char* k = luaL_checkstring(L, 2);
    if (is(k, "Connect") || is(k, "connect")) { lua_pushcfunction(L, sig_connect); return 1; }
    if (is(k, "ConnectParallel"))             { lua_pushcfunction(L, sig_connect); return 1; }   // (Parallel Luau: runs like Connect here)
    if (is(k, "Once"))                        { lua_pushcfunction(L, sig_once);    return 1; }
    if (is(k, "Wait"))                        { lua_pushcfunction(L, sig_wait);    return 1; }
    return luaL_error(L, "'%s' is not a valid member of an event (try :Connect)", k);
}

int conn_disconnect(lua_State* L) {
    auto* c = static_cast<ConnRef*>(luaL_checkudata(L, 1, kConn));
    E(L)->disconnect(c->index);
    return 0;
}
int conn_index(lua_State* L) {
    auto* c = static_cast<ConnRef*>(luaL_checkudata(L, 1, kConn));
    const char* k = luaL_checkstring(L, 2);
    if (is(k, "Disconnect") || is(k, "disconnect")) { lua_pushcfunction(L, conn_disconnect); return 1; }
    if (is(k, "Connected")) { lua_pushboolean(L, E(L)->connected(c->index)); return 1; }
    return luaL_error(L, "'%s' is not a valid member of a connection", k);
}


// ===========================================================================
// Animations: Animator (humanoid.Animator / humanoid:LoadAnimation) and
// AnimationTrack (what LoadAnimation gives: :Play(), :Stop(), .Stopped...)
// ===========================================================================

struct TrackRef    { int id; };
struct AnimatorRef { uint64_t rig; };

Anim::Animator& animator(lua_State* L) { return E(L)->scene()->animator(); }

void pushTrack(lua_State* L, int id) {
    auto* t = static_cast<TrackRef*>(lua_newuserdatauv(L, sizeof(TrackRef), 0));
    t->id = id;
    luaL_setmetatable(L, kTrack);
}

void pushAnimator(lua_State* L, uint64_t rig) {
    auto* a = static_cast<AnimatorRef*>(lua_newuserdatauv(L, sizeof(AnimatorRef), 0));
    a->rig = rig;
    luaL_setmetatable(L, kAnimr);
}

// Load `animation` (the object at idx) onto a rig and push the track.
int loadOnto(lua_State* L, uint64_t rig, int idx) {
    SceneNode* a = LuaApi::checkNode(L, idx);
    if (!a->isAnimation()) return luaL_error(L, "LoadAnimation needs an Animation object (got %s \"%s\")",
                                             className(L, a), a->name.c_str());
    SceneNode* r = E(L)->scene()->findById(rig);
    if (!r) return luaL_error(L, "LoadAnimation: this character or model isn't in the game");
    // AnimationId set: the published animation (fetched once per game), not its own keyframes.
    if (const Attribute* idAttr = a->findAttribute("AnimationId"); idAttr && idAttr->type == Attribute::String && !idAttr->s.empty()) {
        const std::string published = Anim::publishedId(idAttr->s);
        if (!published.empty()) {
            pushTrack(L, E(L)->publishedAnimationTrack(published, rig, a->id, a->name));
            return 1;
        }
        Log::warn("LoadAnimation: AnimationId \"" + idAttr->s + "\" isn't a Guts&Bolts animation ID (like gb:1234), so " +
                  a->name + " plays its own keyframes");
    }
    pushTrack(L, animator(L).load(rig, *a));
    return 1;
}

int pushPlaying(lua_State* L, uint64_t rig) {
    lua_newtable(L);
    int i = 1;
    for (int id : animator(L).playingOn(rig)) { pushTrack(L, id); lua_rawseti(L, -2, i++); }
    return 1;
}

int animr_load(lua_State* L) {
    auto* a = static_cast<AnimatorRef*>(luaL_checkudata(L, 1, kAnimr));
    return loadOnto(L, a->rig, 2);
}
int animr_playing(lua_State* L) {
    auto* a = static_cast<AnimatorRef*>(luaL_checkudata(L, 1, kAnimr));
    return pushPlaying(L, a->rig);
}
int animr_isA(lua_State* L) {
    const char* c = luaL_checkstring(L, 2);
    lua_pushboolean(L, is(c, "Animator") || is(c, "Instance"));
    return 1;
}
int animr_index(lua_State* L) {
    auto* a = static_cast<AnimatorRef*>(luaL_checkudata(L, 1, kAnimr));
    const char* k = luaL_checkstring(L, 2);
    if (is(k, "LoadAnimation"))             { lua_pushcfunction(L, animr_load); return 1; }
    if (is(k, "GetPlayingAnimationTracks")) { lua_pushcfunction(L, animr_playing); return 1; }
    if (is(k, "IsA"))                       { lua_pushcfunction(L, animr_isA); return 1; }
    if (is(k, "Name") || is(k, "ClassName")) { lua_pushstring(L, "Animator"); return 1; }
    if (is(k, "Parent")) {
        if (E(L)->scene()->humanoidOf(a->rig)) LuaApi::pushHumanoid(L, a->rig);
        else LuaApi::pushInstance(L, a->rig);
        return 1;
    }
    return luaL_error(L, "'%s' is not a valid member of Animator", k);
}

Anim::Animator::Track& track(lua_State* L) {
    auto* t = static_cast<TrackRef*>(luaL_checkudata(L, 1, kTrack));
    Anim::Animator::Track* tr = animator(L).track(t->id);
    if (!tr) luaL_error(L, "This AnimationTrack no longer exists (the game restarted)");
    return *tr;
}
int trackId(lua_State* L) { return static_cast<TrackRef*>(luaL_checkudata(L, 1, kTrack))->id; }

// track:Play(fadeTime = 0.1, weight = 1, speed = 1)
int track_play(lua_State* L) {
    track(L);
    animator(L).play(trackId(L), (float)luaL_optnumber(L, 2, 0.1), (float)luaL_optnumber(L, 3, 1.0),
                     (float)luaL_optnumber(L, 4, 1.0));
    return 0;
}
int track_stop(lua_State* L) {
    track(L);
    animator(L).stop(trackId(L), (float)luaL_optnumber(L, 2, 0.1));
    return 0;
}
int track_adjustSpeed(lua_State* L) {
    track(L);
    animator(L).adjustSpeed(trackId(L), (float)luaL_optnumber(L, 2, 1.0));
    return 0;
}
int track_adjustWeight(lua_State* L) {
    track(L);
    animator(L).adjustWeight(trackId(L), (float)luaL_optnumber(L, 2, 1.0), (float)luaL_optnumber(L, 3, 0.1));
    return 0;
}
int track_timeOfKeyframe(lua_State* L) {
    Anim::Animator::Track& t = track(L);
    std::string name = luaL_checkstring(L, 2);
    for (const Anim::Keyframe& k : t.clip.keys)
        if (k.name == name) { lua_pushnumber(L, k.time); return 1; }
    return luaL_error(L, "GetTimeOfKeyframe: no keyframe called \"%s\"", name.c_str());
}
int track_markerSignal(lua_State* L) {   // (all named keyframes; the name is passed to the callback)
    LuaApi::pushSignal(L, SignalKind::KeyframeReached, (uint64_t)trackId(L));
    return 1;
}

bool parsePriority(const char* s, Anim::Priority& out) {
    for (int i = 0; i < 4; ++i) if (is(s, Anim::kPriorityNames[i])) { out = (Anim::Priority)i; return true; }
    return false;
}

int track_index(lua_State* L) {
    Anim::Animator::Track& t = track(L);
    uint64_t id = (uint64_t)trackId(L);
    const char* k = luaL_checkstring(L, 2);
    if (is(k, "Play"))              { lua_pushcfunction(L, track_play); return 1; }
    if (is(k, "Stop"))              { lua_pushcfunction(L, track_stop); return 1; }
    if (is(k, "AdjustSpeed"))       { lua_pushcfunction(L, track_adjustSpeed); return 1; }
    if (is(k, "AdjustWeight"))      { lua_pushcfunction(L, track_adjustWeight); return 1; }
    if (is(k, "GetTimeOfKeyframe")) { lua_pushcfunction(L, track_timeOfKeyframe); return 1; }
    if (is(k, "GetMarkerReachedSignal")) { lua_pushcfunction(L, track_markerSignal); return 1; }
    if (is(k, "IsPlaying"))    { lua_pushboolean(L, t.playing && t.target > 0.0f); return 1; }
    if (is(k, "Length"))       { lua_pushnumber(L, t.clip.length()); return 1; }
    if (is(k, "Looped"))       { lua_pushboolean(L, t.looped); return 1; }
    if (is(k, "Speed"))        { lua_pushnumber(L, t.speed); return 1; }
    if (is(k, "TimePosition")) { lua_pushnumber(L, t.time); return 1; }
    if (is(k, "WeightCurrent")) { lua_pushnumber(L, t.weight); return 1; }
    if (is(k, "WeightTarget")) { lua_pushnumber(L, t.target); return 1; }
    if (is(k, "Priority"))     { lua_pushstring(L, Anim::kPriorityNames[(int)t.priority]); return 1; }
    if (is(k, "Name"))         { lua_pushstring(L, t.name.c_str()); return 1; }
    if (is(k, "ClassName"))    { lua_pushstring(L, "AnimationTrack"); return 1; }
    if (is(k, "Animation"))    { LuaApi::pushInstance(L, E(L)->resolve(t.animation) ? t.animation : 0); return 1; }
    if (is(k, "Stopped"))      { LuaApi::pushSignal(L, SignalKind::AnimStopped, id); return 1; }
    if (is(k, "Ended"))        { LuaApi::pushSignal(L, SignalKind::AnimEnded, id); return 1; }
    if (is(k, "DidLoop"))      { LuaApi::pushSignal(L, SignalKind::AnimDidLoop, id); return 1; }
    if (is(k, "KeyframeReached")) { LuaApi::pushSignal(L, SignalKind::KeyframeReached, id); return 1; }
    return luaL_error(L, "'%s' is not a valid member of AnimationTrack", k);
}

int track_newindex(lua_State* L) {
    Anim::Animator::Track& t = track(L);
    const char* k = luaL_checkstring(L, 2);
    if (is(k, "Looped"))            t.looped = lua_toboolean(L, 3);
    else if (is(k, "TimePosition")) t.time = std::clamp((float)luaL_checknumber(L, 3), 0.0f, t.clip.length());
    else if (is(k, "Priority")) {
        if (!parsePriority(luaL_checkstring(L, 3), t.priority))
            return luaL_error(L, "Priority must be Core, Idle, Movement or Action");
    }
    else return luaL_error(L, "'%s' can't be set on AnimationTrack", k);
    return 0;
}

int track_eq(lua_State* L) {
    auto* a = static_cast<TrackRef*>(luaL_testudata(L, 1, kTrack));
    auto* b = static_cast<TrackRef*>(luaL_testudata(L, 2, kTrack));
    lua_pushboolean(L, a && b && a->id == b->id);
    return 1;
}

// model:LoadAnimation(anim) — any rig (a Model of parts), not just characters.
int m_LoadAnimation(lua_State* L) {
    SceneNode* n = LuaApi::checkNode(L, 1);
    // An Animator / AnimationController (StandIns.h) plays on the rig it's in.
    while (n && n->kind == NodeKind::Model && n->parent && standIn(n)) n = n->parent;
    if (n->kind != NodeKind::Model) return luaL_error(L, "LoadAnimation works on a Model (a rig) or a Humanoid");
    return loadOnto(L, n->id, 2);
}

// ===========================================================================
// Humanoid (the character's health / speed)
// ===========================================================================

struct HumRef { uint64_t rootId; };

uint64_t humRoot(lua_State* L) {
    return static_cast<HumRef*>(luaL_checkudata(L, 1, kHum))->rootId;
}

Humanoid& hum(lua_State* L) {
    Humanoid* h = E(L)->scene()->humanoidOf(humRoot(L));
    if (!h) luaL_error(L, "This character has left the game");
    return *h;
}

void touched(lua_State* L) { E(L)->scene()->markHumanoidEdited(humRoot(L), E(L)->time()); }

int hum_takeDamage(lua_State* L) {
    Scene& scene = *E(L)->scene();
    const uint64_t rootId = humRoot(L);
    Humanoid& h = hum(L);
    if (SceneNode* r = scene.findById(rootId); r && r->hasForceField()) return 0;
    const float damage = (float)luaL_checknumber(L, 2);

    // Optional context: humanoid:TakeDamage(amount, raycastResult, projectileVelocity).
    // One-argument calls remain fully compatible.
    SceneNode* hitPart = nullptr;
    glm::vec3 hitPoint(0.0f), hitNormal(0, 1, 0), projectileVelocity(0.0f);
    bool positional = false;
    if (lua_istable(L, 3)) {
        lua_getfield(L, 3, "Instance");
        const uint64_t partId = LuaApi::toInstanceId(L, -1);
        lua_pop(L, 1);
        lua_getfield(L, 3, "Position");
        if (glm::vec3* v = LuaApi::toVector3(L, -1)) hitPoint = *v;
        else { lua_pop(L, 1); return luaL_error(L, "TakeDamage hit result needs a Vector3 Position"); }
        lua_pop(L, 1);
        lua_getfield(L, 3, "Normal");
        if (glm::vec3* v = LuaApi::toVector3(L, -1)) hitNormal = *v;
        else { lua_pop(L, 1); return luaL_error(L, "TakeDamage hit result needs a Vector3 Normal"); }
        lua_pop(L, 1);
        if (lua_gettop(L) >= 4)
            if (glm::vec3* v = LuaApi::toVector3(L, 4)) projectileVelocity = *v;
        SceneNode* character = scene.findById(rootId);
        hitPart = scene.findById(partId);
        positional = damage > 0.0f && character && hitPart && hitPart->isPart() && character->isAncestorOf(hitPart);
    }

    if (positional) {
        const float speed = glm::length(projectileVelocity);
        const glm::vec3 impulse = speed > 1e-4f
            ? glm::normalize(projectileVelocity) * std::min(1.5f, speed * 0.01f)
            : glm::vec3(0.0f);
        if (Player* player = scene.player(); player && player->rootId() == rootId) {
            player->hurtAt(hitPart, hitPoint, hitNormal, projectileVelocity, damage, 0.0f, impulse);
        } else {
            Player::deformPartAtImpact(hitPart, hitPoint, hitNormal, projectileVelocity, &scene);
            if (scene.npcs().find(rootId)) {
                scene.npcs().recordImpact(rootId, hitPart->id, hitPoint, hitNormal, projectileVelocity);
            } else if (scene.goreEnabled()) {
                // The wound (and, for a bullet, the hole out the other side).
                Gore::hit(scene, hitPart, hitPoint, hitNormal, projectileVelocity, damage);
            }
            h.health = glm::clamp(h.health - damage, 0.0f, h.maxHealth);
        }
        // Through the neck, the inside of a thigh or an arm: an open artery (Artery.h).
        // The host decides it here; the spurts and the bleeding out follow from the Humanoid.
        Artery::onHit(scene, h, scene.findById(rootId), *hitPart, hitPoint, projectileVelocity);
    } else {
        h.health = glm::clamp(h.health - damage, 0.0f, h.maxHealth);
    }
    touched(L);
    return 0;
}

// humanoid:CutArtery(part [, seconds]): open an artery in that body part (a part of this
// character, or its name), bleeding to death in `seconds` (10) unless it's stopped.
int hum_cutArtery(lua_State* L) {
    Scene& scene = *E(L)->scene();
    Humanoid& h = hum(L);
    SceneNode* character = scene.findById(humRoot(L));
    if (!character) return 0;
    SceneNode* part = nullptr;
    if (lua_type(L, 2) == LUA_TSTRING) part = character->findChild(lua_tostring(L, 2), true);
    else if (!lua_isnoneornil(L, 2)) part = LuaApi::checkNode(L, 2);
    else part = character->findChild("Head", true);
    if (!part || !part->isPart() || !character->isAncestorOf(part))
        return luaL_error(L, "CutArtery needs a body part of this character (or its name)");
    const float seconds = (float)luaL_optnumber(L, 3, Artery::kDefaultBleedOut);
    if (h.health <= 0.0f) return 0;
    // Where: the artery in that part (the inside of a limb, the bottom of the head...).
    glm::vec3 local(0.0f, 0.0f, 0.5f);
    const std::string& n = part->name;
    const bool left = n.rfind("Left", 0) == 0, right = n.rfind("Right", 0) == 0;
    if (n == "Head") local = {0.0f, -0.3f, 0.45f};
    else if (n == "Torso" || n == "UpperTorso") local = {0.1f, 0.42f, 0.5f};
    else if (left || right) local = {left ? 0.3f : -0.3f, n.find("Leg") != std::string::npos ? 0.25f : 0.1f, 0.5f};
    Artery::cut(h, *part, glm::vec3(part->worldMatrix() * glm::vec4(local, 1.0f)), seconds);
    touched(L);
    return 0;
}

// humanoid:StopBleeding(): a tourniquet / a medkit. The artery closes (health already lost stays lost).
int hum_stopBleeding(lua_State* L) {
    hum(L).artery.clear();
    touched(L);
    return 0;
}

int hum_breakJoints(lua_State* L) {
    E(L)->scene()->killCharacter(humRoot(L), 1.0f, glm::vec3(0, 4, 0));
    return 0;
}

// humanoid:EquipTool(tool) / humanoid:UnequipTools(): yours, or (hosting) someone who joined.
Player* toolPlayer(lua_State* L) {
    Player* p = E(L)->scene()->player();
    return p && p->rootId() == humRoot(L) ? p : nullptr;
}
void joinerEquip(lua_State* L, uint64_t toolId) {
    Scene& scene = *E(L)->scene();
    RemoteCharacter* rc = scene.findRemote(humRoot(L));
    SceneNode* r = rc && rc->alive ? scene.findById(rc->rootId) : nullptr;
    if (!r) return;
    SceneNode* bag = Player::backpackOf(scene, r);
    if (SceneNode* t = toolId ? scene.findById(toolId) : nullptr; t && t->isTool() && bag && t->parent != bag) {
        auto owned = scene.detach(t);   // (one lying about: into their backpack first, like Roblox)
        if (!owned) return;
        owned->transform = Transform{};
        bag->addChild(std::move(owned));
    }
    ScriptEngine* e = E(L);
    Player::equipOn(scene, r, toolId, [e](uint64_t id, bool on) { e->fireTool(on ? SignalKind::Equipped : SignalKind::Unequipped, id); });
}
int hum_equipTool(lua_State* L) {
    SceneNode* tool = LuaApi::checkNode(L, 2);
    if (!tool->isTool()) return 0;
    if (Player* p = toolPlayer(L)) p->equip(tool->id);
    else joinerEquip(L, tool->id);
    return 0;
}
int hum_unequipTools(lua_State* L) {
    if (Player* p = toolPlayer(L)) p->equip(0);
    else joinerEquip(L, 0);
    return 0;
}

int hum_loadAnimation(lua_State* L) { return loadOnto(L, humRoot(L), 2); }
int hum_playing(lua_State* L) { return pushPlaying(L, humRoot(L)); }
// humanoid:WaitForChild("Animator") / FindFirstChildOfClass("Animator"), like Roblox code does.
int hum_findChild(lua_State* L) {
    const char* n = luaL_checkstring(L, 2);
    const size_t len = std::strlen(n);
    if (is(n, "Animator")) pushAnimator(L, humRoot(L));
    else if (len > 5 && is(n + len - 5, "Scale")) {   // the size values: BodyHeightScale, HeadScale...
        if (!extraGet(L, n)) lua_pushnil(L);
    }
    else lua_pushnil(L);
    return 1;
}

// --- HumanoidDescription: outfits from scripts (scene/Outfits.cpp does the dressing) ---
//   local d = humanoid:GetAppliedDescription()
//   d.Shirt = 123  d.TorsoColor = Color3.new(1, 0, 0)  d.HatAccessory = "456"
//   humanoid:ApplyDescription(d)
// Ids are the Asset IDs on the website (a number, or "gb:<id>"); 0 / "" takes it off.
struct DescField { const char* lua; const char* look; const char* accessory; };
constexpr DescField kDescIds[] = {
    {"Shirt", "shirtImage", nullptr}, {"Pants", "pantsImage", nullptr}, {"GraphicTShirt", "tshirtImage", nullptr},
    {"Face", "faceImage", nullptr},
    {"HatAccessory", nullptr, "hat"}, {"HairAccessory", nullptr, "hair"}, {"FaceAccessory", nullptr, "faceacc"},
    {"NeckAccessory", nullptr, "neck"}, {"ShouldersAccessory", nullptr, "shoulder"}, {"WaistAccessory", nullptr, "waist"},
};
// Its body parts (the Library's single parts), sizes and animations, by their name in a look.
constexpr std::pair<const char*, const char*> kDescParts[] = {
    {"Head", "Head"}, {"Torso", "Torso"}, {"LeftArm", "Left Arm"},
    {"RightArm", "Right Arm"}, {"LeftLeg", "Left Leg"}, {"RightLeg", "Right Leg"},
};
constexpr std::pair<const char*, float BodyScale::*> kDescScales[] = {
    {"HeightScale", &BodyScale::height}, {"WidthScale", &BodyScale::width}, {"DepthScale", &BodyScale::depth},
    {"HeadScale", &BodyScale::head}, {"BodyTypeScale", &BodyScale::bodyType}, {"ProportionScale", &BodyScale::proportion},
};
constexpr std::pair<const char*, const char*> kDescAnims[] = {
    {"IdleAnimation", "idle"}, {"WalkAnimation", "walk"}, {"RunAnimation", "run"}, {"JumpAnimation", "jump"},
    {"FallAnimation", "fall"}, {"ClimbAnimation", "climb"}, {"SwimAnimation", "swim"},
};
constexpr std::pair<const char*, const char*> kDescColors[] = {
    {"HeadColor", "head"}, {"TorsoColor", "torso"}, {"LeftArmColor", "leftArm"},
    {"RightArmColor", "rightArm"}, {"LeftLegColor", "leftLeg"}, {"RightLegColor", "rightLeg"},
};

// A description's id field -> "gb:<id>" ("" = nothing). Roblox's accessory fields are
// lists ("12,34"): the first one is worn.
std::string descId(lua_State* L, int idx) {
    std::string s;
    if (lua_type(L, idx) == LUA_TNUMBER) {
        const double n = lua_tonumber(L, idx);
        if (n >= 1.0 && n < 1e15) s = std::to_string((long long)n);
    } else if (lua_type(L, idx) == LUA_TSTRING) {
        s = lua_tostring(L, idx);
        if (s.rfind("gb:", 0) == 0) s = s.substr(3);
        if (size_t c = s.find(','); c != std::string::npos) s = s.substr(0, c);
        s.erase(std::remove_if(s.begin(), s.end(), [](char ch) { return std::isspace((unsigned char)ch); }), s.end());
        if (s == "0") s.clear();
    }
    if (s.empty() || s.size() > 60) return {};
    for (char ch : s) if (!std::isalnum((unsigned char)ch) && ch != '-' && ch != '_') return {};
    return "gb:" + s;
}
// "gb:123" -> 123 (a number when it is one, like Roblox's ids), "" -> 0.
void pushDescId(lua_State* L, const std::string& src) {
    const std::string id = src.rfind("gb:", 0) == 0 ? src.substr(3) : src;
    if (id.empty()) { lua_pushinteger(L, 0); return; }
    const bool digits = id.size() < 16 && std::all_of(id.begin(), id.end(), [](char c) { return std::isdigit((unsigned char)c); });
    if (digits) lua_pushinteger(L, (lua_Integer)std::stoll(id));
    else lua_pushstring(L, id.c_str());
}

SceneNode* humRig(lua_State* L) {
    SceneNode* r = E(L)->scene()->findById(humRoot(L));
    if (!r) luaL_error(L, "This character has left the game");
    return r;
}

void pushDescription(lua_State* L, nlohmann::json look) {
    if (!look.is_object()) look = nlohmann::json::object();
    if (!look["accessories"].is_object()) look["accessories"] = nlohmann::json::object();
    if (!look["bodyParts"].is_object()) look["bodyParts"] = nlohmann::json::object();
    if (!look["animations"].is_object()) look["animations"] = nlohmann::json::object();
    lua_getglobal(L, "Instance");
    lua_getfield(L, -1, "new");
    lua_pushstring(L, "HumanoidDescription");
    lua_call(L, 1, 1);
    const int d = lua_gettop(L);
    for (const auto& [field, key] : kDescColors) {
        const nlohmann::json c = look.value(key, nlohmann::json());
        if (!c.is_array() || c.size() != 3 || !c[0].is_number() || !c[1].is_number() || !c[2].is_number()) continue;
        LuaApi::pushColor3(L, {c[0].get<float>(), c[1].get<float>(), c[2].get<float>()});
        lua_setfield(L, d, field);
    }
    for (const DescField& f : kDescIds) {
        const nlohmann::json& v = f.look ? look.value(f.look, nlohmann::json("")) : look["accessories"].value(f.accessory, nlohmann::json(""));
        pushDescId(L, v.is_string() ? v.get<std::string>() : std::string());
        lua_setfield(L, d, f.lua);
    }
    auto id = [&](const nlohmann::json& from, const char* key, const char* field) {
        const nlohmann::json v = from.value(key, nlohmann::json(""));
        pushDescId(L, v.is_string() ? v.get<std::string>() : std::string());
        lua_setfield(L, d, field);
    };
    for (const auto& [field, key] : kDescParts) id(look["bodyParts"], key, field);
    for (const auto& [field, key] : kDescAnims) id(look["animations"], key, field);
    const BodyScale scale = BodyScale::fromJson(look.value("scale", nlohmann::json()));
    for (const auto& [field, member] : kDescScales) { lua_pushnumber(L, std::round(scale.*member * 1000.0) / 1000.0); lua_setfield(L, d, field); }
    // What a description has no field for (a whole body bundle, the built-in hats) comes along.
    lua_pushstring(L, look.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace).c_str());
    lua_setfield(L, d, "__look");
}

int hum_getAppliedDescription(lua_State* L) {
    pushDescription(L, Player::lookOf(*E(L)->scene(), humRig(L)));
    return 1;
}

int hum_applyDescription(lua_State* L) {
    luaL_checktype(L, 2, LUA_TTABLE);
    lua_getfield(L, 2, "ClassName");
    const bool isDesc = lua_isstring(L, -1) && is(lua_tostring(L, -1), "HumanoidDescription");
    lua_pop(L, 1);
    if (!isDesc) return luaL_error(L, "ApplyDescription needs a HumanoidDescription (Instance.new(\"HumanoidDescription\"))");
    Scene& scene = *E(L)->scene();
    SceneNode* r = humRig(L);
    nlohmann::json look = Player::lookOf(scene, r);   // (what a description doesn't hold stays: a bundle's body...)
    const nlohmann::json scaleNow = look.value("scale", nlohmann::json());
    lua_getfield(L, 2, "__look");
    if (lua_isstring(L, -1)) {   // (one that came from a character: theirs)
        const nlohmann::json from = nlohmann::json::parse(lua_tostring(L, -1), nullptr, false);
        if (from.is_object()) look = from;
    }
    lua_pop(L, 1);
    for (const char* k : {"accessories", "bodyParts", "animations"})
        if (!look[k].is_object()) look[k] = nlohmann::json::object();
    for (const auto& [field, key] : kDescColors) {
        lua_getfield(L, 2, field);
        if (const glm::vec3* c = LuaApi::toColor3(L, -1)) look[key] = {c->x, c->y, c->z};
        lua_pop(L, 1);
    }
    for (const DescField& f : kDescIds) {
        lua_getfield(L, 2, f.lua);
        const std::string id = descId(L, -1);
        lua_pop(L, 1);
        if (f.look) look[f.look] = id;
        else if (id.empty()) look["accessories"].erase(f.accessory);
        else look["accessories"][f.accessory] = id;
    }
    auto pick = [&](const char* field, nlohmann::json& in, const char* key) {
        lua_getfield(L, 2, field);
        const std::string id = descId(L, -1);
        lua_pop(L, 1);
        if (id.empty()) in.erase(key);
        else in[key] = id;
    };
    for (const auto& [field, key] : kDescParts) pick(field, look["bodyParts"], key);
    for (const auto& [field, key] : kDescAnims) pick(field, look["animations"], key);
    BodyScale scale;
    for (const auto& [field, member] : kDescScales) {
        lua_getfield(L, 2, field);
        if (lua_isnumber(L, -1)) scale.*member = (float)lua_tonumber(L, -1);
        lua_pop(L, 1);
    }
    look["scale"] = hum(L).automaticScaling ? scale.clamped().toJson() : scaleNow;
    if (look["accessories"].contains("hat") || look["accessories"].contains("hair")) look["hat"] = 0;   // (instead of the built-in hat)
    Player::dressRig(scene, r, look);
    return 0;
}

// Humanoid.BodyHeightScale.Value and friends, one number of a character's size (AvatarScript.cpp):
// __gb_bodyScale(humanoid, "HeightScale" [, new]) -> the number now
int l_bodyScale(lua_State* L) {
    SceneNode* r = humRig(L);
    const std::string which = luaL_checkstring(L, 2);
    for (const auto& [field, member] : kDescScales) {
        if (which != field) continue;
        BodyScale s = BodyScale::of(r);
        if (lua_isnumber(L, 3)) {
            s.*member = (float)lua_tonumber(L, 3);
            nlohmann::json look = Player::lookOf(*E(L)->scene(), r);
            look["scale"] = s.clamped().toJson();
            Player::dressRig(*E(L)->scene(), r, look);
            s = s.clamped();
        }
        lua_pushnumber(L, std::round(s.*member * 1000.0) / 1000.0);
        return 1;
    }
    return luaL_error(L, "'%s' isn't one of the body's sizes", which.c_str());
}

// __gb_avatarOf(userId): what somebody wears on the website -> nil (still asking), false and
// why not, or a HumanoidDescription and which body they picked ("B6" / "B15").
int l_avatarOf(lua_State* L) {
    ScriptEngine* e = E(L);
    const long long id = (long long)luaL_checknumber(L, 1);
    if (lua_toboolean(L, 2)) e->lookUpAvatar(id);
    const auto* a = e->avatarLook(id);
    if (!a || !a->ready) { lua_pushnil(L); return 1; }
    if (a->look.is_null()) { lua_pushboolean(L, false); lua_pushstring(L, a->error.c_str()); return 2; }
    pushDescription(L, a->look);
    lua_pushstring(L, a->look.value("bodyType", std::string()) == "B15" ? "B15" : "B6");
    return 2;
}

// Players:CreateHumanoidModelFromDescription's body: __gb_newRig("B6" / "B15") -> a character
// nobody plays, in the workspace.
int l_newRig(lua_State* L) {
    ScriptEngine* e = E(L);
    const bool b15 = std::strcmp(luaL_checkstring(L, 1), "B15") == 0;
    SceneNode* rig = b15 ? StarterCharacter::buildB15(*e->scene(), "Character", glm::vec3(0.0f))
                         : Player::buildRig(*e->scene(), "Character", glm::vec3(0.0f));
    LuaApi::pushInstance(L, rig->id);
    return 1;
}

int hum_isA(lua_State* L) {
    const char* c = luaL_checkstring(L, 2);
    lua_pushboolean(L, is(c, "Humanoid") || is(c, "Instance"));
    return 1;
}
// So loops over model:GetChildren() / GetDescendants() don't trip over the Humanoid.
int hum_getChildren(lua_State* L) {
    lua_newtable(L);
    return 1;
}
// humanoid:GetAttribute / SetAttribute / GetAttributes: kept per character in a Lua table, so
// loops over GetDescendants() that read attributes don't stop at the Humanoid.
void humAttrTable(lua_State* L, bool create) {
    lua_getfield(L, LUA_REGISTRYINDEX, "GB.humAttr");
    if (lua_isnil(L, -1)) {
        lua_pop(L, 1);
        lua_newtable(L);
        lua_pushvalue(L, -1);
        lua_setfield(L, LUA_REGISTRYINDEX, "GB.humAttr");
    }
    lua_geti(L, -1, (lua_Integer)humRoot(L));
    if (lua_isnil(L, -1) && create) {
        lua_pop(L, 1);
        lua_newtable(L);
        lua_pushvalue(L, -1);
        lua_seti(L, -3, (lua_Integer)humRoot(L));
    }
    lua_remove(L, -2);   // (leaves this humanoid's table, or nil)
}
int hum_getAttribute(lua_State* L) {
    const char* name = luaL_checkstring(L, 2);
    humAttrTable(L, false);
    if (lua_isnil(L, -1)) return 1;
    lua_getfield(L, -1, name);
    return 1;
}
int hum_setAttribute(lua_State* L) {
    const char* name = luaL_checkstring(L, 2);
    lua_settop(L, 3);
    humAttrTable(L, true);
    lua_pushvalue(L, 3);
    lua_setfield(L, -2, name);
    return 0;
}
int hum_getAttributes(lua_State* L) {
    lua_newtable(L);
    humAttrTable(L, false);
    if (lua_isnil(L, -1)) { lua_pop(L, 1); return 1; }
    lua_pushnil(L);
    while (lua_next(L, -2)) { lua_pushvalue(L, -2); lua_insert(L, -2); lua_settable(L, -5); }
    lua_pop(L, 1);
    return 1;
}

int hum_getFullName(lua_State* L) {
    SceneNode* r = E(L)->scene()->findById(humRoot(L));
    std::string s = "Humanoid";
    for (const SceneNode* n = r; n && n->parent; n = n->parent) s = n->name + "." + s;
    lua_pushstring(L, s.c_str());
    return 1;
}
int hum_destroy(lua_State* L) {
    // (The character keeps walking: its Humanoid is part of it. To get rid of the character,
    // Destroy its model; to stop it, set WalkSpeed = 0.)
    (void)humRoot(L);
    lua_getglobal(L, "warn");
    if (lua_isfunction(L, -1)) {
        lua_pushstring(L, "Humanoid:Destroy() does nothing in Guts and Bolts: Destroy the character model, or set WalkSpeed = 0.");
        lua_pcall(L, 1, 0, 0);
    } else lua_pop(L, 1);
    return 0;
}

// humanoid:GetState() -> "Climbing", "Swimming", "Freefall", "Running", "Dead" (Enum.HumanoidStateType names)
int hum_getState(lua_State* L) {
    Player* p = E(L)->scene()->player();
    const bool mine = p && p->rootId() == humRoot(L);
    const char* st = "Running";
    if (hum(L).health <= 0.0f) st = "Dead";
    else if (mine) st = p->stateName();
    else if (mine && p->climbing()) st = "Climbing";
    else if (mine && p->swimming()) st = "Swimming";
    else if (mine && !p->grounded()) st = "Freefall";
    else if (Npc* n = E(L)->scene()->npcs().find(humRoot(L))) {
        if (!n->heldState.empty()) st = n->heldState.c_str();
        else if (n->humanoid.platformStand) st = "PlatformStanding";
        else if (n->joints.limp) st = "Physics";   // (a script switched its Motor6Ds off)
        else if (!n->grounded) st = "Freefall";
    }
    lua_pushstring(L, st);
    return 1;
}

// humanoid:ChangeState(Enum.HumanoidStateType.FallingDown): "FallingDown" knocks the player's character
// over for a couple of seconds; "Ragdoll" / "Physics" make it a limp ragdoll until "GettingUp"
// (or "Running") stands it back up, like PlatformStand (NPCs too); "Dead" kills it.
int hum_changeState(lua_State* L) {
    const char* st = luaL_checkstring(L, 2);
    Player* p = E(L)->scene()->player();
    const bool mine = p && p->rootId() == humRoot(L);
    if (!hum(L).stateOn(st)) return 0;   // switched off with SetStateEnabled
    if (is(st, "Dead")) { hum(L).health = 0.0f; return 0; }
    if (!mine) {   // an NPC: held down as a ragdoll, and let go
        Npc* n = E(L)->scene()->npcs().find(humRoot(L));
        if (!n) return 0;
        if (is(st, "Ragdoll") || is(st, "Physics")) n->heldState = is(st, "Ragdoll") ? "Ragdoll" : "Physics";
        else if (is(st, "GettingUp") || is(st, "Running")) { n->heldState.clear(); hum(L).platformStand = false; }
        else if (is(st, "PlatformStanding")) hum(L).platformStand = true;
        return 0;
    }
    if (is(st, "FallingDown")) p->trip(2.0f);
    else if (is(st, "Ragdoll") || is(st, "Physics")) p->setHeldState(is(st, "Ragdoll") ? "Ragdoll" : "Physics");
    else if (is(st, "GettingUp") || is(st, "Running")) { p->trip(0.0f); p->setHeldState(""); hum(L).platformStand = false; }
    else if (is(st, "PlatformStanding")) hum(L).platformStand = true;
    return 0;
}
// humanoid:PlayEmote("dance") -> true if it plays: the built-in emotes (dance, dance2, dance3,
// laugh, cheer, wave, point) and the ones the player equipped from the catalog, by name.
// Only on the player's own computer (a LocalScript, or playing solo); everyone sees it.
int hum_playEmote(lua_State* L) {
    Player* p = E(L)->scene()->player();
    const bool mine = p && p->rootId() == humRoot(L);
    lua_pushboolean(L, mine && p->playEmote(luaL_checkstring(L, 2)));
    return 1;
}

// StarterGui:SetCoreGuiEnabled(Enum.CoreGuiType.EmotesMenu, false) turns the emote menu
// (B, and its button on phones) off for this player; GetCoreGuiEnabled reads it back.
SceneNode* checkStarterGui(lua_State* L, const char* method) {
    SceneNode* n = LuaApi::checkNode(L, 1);
    if (n->name != "StarterGui") luaL_error(L, "%s is a StarterGui method: game:GetService(\"StarterGui\"):%s(...)", method, method);
    return n;
}
int m_SetCoreGuiEnabled(lua_State* L) {
    checkStarterGui(L, "SetCoreGuiEnabled");
    const std::string type = luaL_checkstring(L, 2);
    if (!CoreGuiState::known(type))
        return luaL_error(L, "'%s' is not a CoreGuiType (EmotesMenu, PlayerList, Health, Backpack, Chat, SelfView, Captures or All)", type.c_str());
    luaL_checkany(L, 3);
    E(L)->scene()->coreGui().set(type, lua_toboolean(L, 3));
    return 0;
}
// StarterGui:SetCore("PlayerListStyle", { Title = "Cops & Robbers", BackgroundColor = Color3,
// BackgroundTransparency = 0.5, TitleColor = Color3, TextColor = Color3, ShowTeams = true,
// Visible = true }): how the player list (leaderboard) looks on this computer. Leave out
// what shouldn't change. GetCore("PlayerListStyle") gives the whole table back.
void setPlayerListStyle(lua_State* L, int idx, PlayerListStyle& st) {
    luaL_checktype(L, idx, LUA_TTABLE);
    PlayerListStyle out = st;
    lua_pushnil(L);
    while (lua_next(L, idx)) {
        const char* k = lua_type(L, -2) == LUA_TSTRING ? lua_tostring(L, -2) : nullptr;
        auto color = [&](glm::vec3& c) {
            const glm::vec3* v = LuaApi::toColor3(L, -1);
            if (!v) luaL_error(L, "PlayerListStyle.%s must be a Color3", k);
            c = *v;
        };
        if (!k) luaL_error(L, "PlayerListStyle: use names like Title = \"...\"");
        else if (!std::strcmp(k, "Title")) out.title = std::string(luaL_checkstring(L, -1)).substr(0, 60);
        else if (!std::strcmp(k, "BackgroundColor") || !std::strcmp(k, "BackgroundColor3")) color(out.background);
        else if (!std::strcmp(k, "BackgroundTransparency")) out.transparency = std::clamp((float)luaL_checknumber(L, -1), 0.0f, 1.0f);
        else if (!std::strcmp(k, "TitleColor") || !std::strcmp(k, "TitleColor3")) color(out.titleColor);
        else if (!std::strcmp(k, "TextColor") || !std::strcmp(k, "TextColor3")) color(out.textColor);
        else if (!std::strcmp(k, "ShowTeams")) out.teams = lua_toboolean(L, -1);
        else if (!std::strcmp(k, "Visible")) out.show = lua_toboolean(L, -1);
        else if (!std::strcmp(k, "Position")) {   // (same as CoreUiStyle.PlayerListPosition)
            const std::string v = luaL_checkstring(L, -1);
            if (!CoreTheme::knownListPosition(v)) luaL_error(L, "PlayerListStyle.Position can't be '%s' (TopRight, TopLeft, BottomRight or BottomLeft)", v.c_str());
            E(L)->scene()->world().coreUi.playerListPosition = v;
        }
        else luaL_error(L, "PlayerListStyle has no '%s' (Title, BackgroundColor, BackgroundTransparency, TitleColor, TextColor, ShowTeams, Visible, Position)", k);
        lua_pop(L, 1);
    }
    st = out;
}
void pushPlayerListStyle(lua_State* L, const PlayerListStyle& st) {
    lua_newtable(L);
    lua_pushstring(L, st.title.c_str()); lua_setfield(L, -2, "Title");
    LuaApi::pushColor3(L, st.background); lua_setfield(L, -2, "BackgroundColor");
    lua_pushnumber(L, st.transparency); lua_setfield(L, -2, "BackgroundTransparency");
    LuaApi::pushColor3(L, st.titleColor); lua_setfield(L, -2, "TitleColor");
    LuaApi::pushColor3(L, st.textColor); lua_setfield(L, -2, "TextColor");
    lua_pushboolean(L, st.teams); lua_setfield(L, -2, "ShowTeams");
    lua_pushboolean(L, st.show); lua_setfield(L, -2, "Visible");
}
// StarterGui:SetCore("CoreUiStyle", { Theme = "Neon", AccentColor = Color3, PanelTransparency = 0.2,
// PlayerListPosition = "TopLeft", HotbarSize = 1.2, DeathText = "Wasted", ... }): how the engine's own
// game UI looks on this computer (health bar, player list, hotbar, chat, messages, death screen).
// Leave out what shouldn't change; ResetColors = true puts the colours, sizes and switches back to
// the theme's. Every name is in CoreTheme::fields(). SetCore("CoreUiTheme", "Glass") just picks a
// theme. GetCore gives them all back (the theme's own values where the game didn't pick one).
void setCoreUiStyle(lua_State* L, int idx, CoreUiStyle& st) {
    luaL_checktype(L, idx, LUA_TTABLE);
    CoreUiStyle out = st;
    lua_pushnil(L);
    while (lua_next(L, idx)) {
        const char* k = lua_type(L, -2) == LUA_TSTRING ? lua_tostring(L, -2) : nullptr;
        if (!k) luaL_error(L, "CoreUiStyle: use names like Theme = \"Neon\"");
        if (!std::strcmp(k, "ResetColors") || !std::strcmp(k, "ResetLook")) {
            if (lua_toboolean(L, -1)) CoreTheme::resetLook(out);
            lua_pop(L, 1);
            continue;
        }
        const CoreTheme::Field* f = CoreTheme::field(k);
        if (!f) {
            std::string names;
            for (const CoreTheme::Field& x : CoreTheme::fields()) names += std::string(names.empty() ? "" : ", ") + x.lua;
            luaL_error(L, "CoreUiStyle has no '%s' (%s, ResetColors)", k, names.c_str());
        }
        using F = CoreTheme::Field;
        switch (f->kind) {
        case F::Color: {
            if (lua_isnil(L, -1) || (lua_type(L, -1) == LUA_TBOOLEAN && !lua_toboolean(L, -1))) { (out.*f->color).reset(); break; }   // (false = the theme's)
            const glm::vec3* v = LuaApi::toColor3(L, -1);
            if (!v) luaL_error(L, "CoreUiStyle.%s must be a Color3 (or false for the theme's)", f->lua);
            out.*f->color = *v;
            break;
        }
        case F::Number: out.*f->number = std::clamp((float)luaL_checknumber(L, -1), f->lo, f->hi); break;
        case F::Integer: out.*f->integer = std::clamp((int)luaL_checkinteger(L, -1), (int)f->lo, (int)f->hi); break;
        case F::Tri: out.*f->integer = lua_toboolean(L, -1) ? 1 : 0; break;
        case F::Toggle: out.*f->toggle = lua_toboolean(L, -1); break;
        case F::Choice: {
            const std::string v = luaL_checkstring(L, -1);
            std::string list;
            bool ok = false;
            for (int i = 0; i < f->choiceCount; ++i) {
                if (v == f->choices[i]) ok = true;
                list += std::string(i ? (i + 1 == f->choiceCount ? " or " : ", ") : "") + f->choices[i];
            }
            if (!ok) luaL_error(L, "CoreUiStyle.%s can't be '%s' (use %s)", f->lua, v.c_str(), list.c_str());
            out.*f->word = v;
            break;
        }
        case F::Text: out.*f->word = std::string(luaL_checkstring(L, -1)).substr(0, 80); break;
        }
        lua_pop(L, 1);
    }
    st = out;
}
void pushCoreUiStyle(lua_State* L, const CoreUiStyle& st) {
    const CoreTheme::Look look = CoreTheme::resolve(st, 0.0f, 0.0f);   // (the colours actually used)
    lua_newtable(L);
    for (const CoreTheme::Field& f : CoreTheme::fields()) {
        using F = CoreTheme::Field;
        switch (f.kind) {
        case F::Color: LuaApi::pushColor3(L, st.*f.color ? *(st.*f.color) : f.lookColor(look)); break;
        case F::Number: lua_pushnumber(L, f.themeDefault && st.*f.number < 0.0f && f.lookNumber ? f.lookNumber(look) : st.*f.number); break;
        case F::Integer: lua_pushinteger(L, st.*f.integer); break;
        case F::Tri: lua_pushboolean(L, st.*f.integer >= 0 ? st.*f.integer != 0 : f.lookTri(look)); break;
        case F::Toggle: lua_pushboolean(L, st.*f.toggle); break;
        case F::Choice: case F::Text: lua_pushstring(L, (st.*f.word).c_str()); break;
        }
        lua_setfield(L, -2, f.lua);
    }
}
// StarterGui:SetCore("Spectate", true) puts this player in spectate mode (watching the other
// players; false lets them play again). SetCore("SpectateWhenDead", false) stops the automatic
// spectating while waiting to respawn. GetCore reads them back.
int m_SetCore(lua_State* L) {
    checkStarterGui(L, "SetCore");
    const std::string what = luaL_checkstring(L, 2);
    luaL_checkany(L, 3);
    CoreGuiState& g = E(L)->scene()->coreGui();
    if (what == "Spectate") g.spectate = lua_toboolean(L, 3);
    else if (what == "SpectateWhenDead") g.spectateWhenDead = lua_toboolean(L, 3);
    else if (what == "PlayerListStyle") setPlayerListStyle(L, 3, E(L)->scene()->world().playerList);
    else if (what == "CoreUiStyle") setCoreUiStyle(L, 3, E(L)->scene()->world().coreUi);
    else if (what == "CoreUiTheme") {
        const std::string theme = luaL_checkstring(L, 3);
        if (!CoreTheme::known(theme)) return luaL_error(L, "SetCore CoreUiTheme: '%s' isn't a theme (Modern, Classic, Glass, Neon, Light or Arcade)", theme.c_str());
        E(L)->scene()->world().coreUi.theme = theme;
    }
    else if (what == "ChatMakeSystemMessage") {
        // { Text = "...", Color = Color3 }: a grey line in this player's own chat (old Roblox chat).
        // (The colour isn't used: system lines all look the same here.)
        std::string text;
        if (lua_istable(L, 3)) { lua_getfield(L, 3, "Text"); if (lua_isstring(L, -1)) text = lua_tostring(L, -1); lua_pop(L, 1); }
        else if (lua_isstring(L, 3)) text = lua_tostring(L, 3);
        std::string err;
        if (!E(L)->queueSystemChat(text, err, true)) return luaL_error(L, "SetCore ChatMakeSystemMessage: %s", err.c_str());
    }
    else return luaL_error(L, "SetCore: '%s' isn't something you can set (try \"Spectate\", \"SpectateWhenDead\", \"PlayerListStyle\", \"CoreUiStyle\", \"CoreUiTheme\" or \"ChatMakeSystemMessage\")", what.c_str());
    return 0;
}
int m_GetCore(lua_State* L) {
    checkStarterGui(L, "GetCore");
    const std::string what = luaL_checkstring(L, 2);
    const CoreGuiState& g = E(L)->scene()->coreGui();
    if (what == "Spectate") lua_pushboolean(L, g.spectate);
    else if (what == "SpectateWhenDead") lua_pushboolean(L, g.spectateWhenDead);
    else if (what == "PlayerListStyle") pushPlayerListStyle(L, E(L)->scene()->world().playerList);
    else if (what == "CoreUiStyle") pushCoreUiStyle(L, E(L)->scene()->world().coreUi);
    else if (what == "CoreUiTheme") lua_pushstring(L, E(L)->scene()->world().coreUi.theme.c_str());
    else return luaL_error(L, "GetCore: '%s' isn't something you can read", what.c_str());
    return 1;
}
int m_GetCoreGuiEnabled(lua_State* L) {
    checkStarterGui(L, "GetCoreGuiEnabled");
    const std::string type = luaL_checkstring(L, 2);
    if (!CoreGuiState::known(type)) return luaL_error(L, "'%s' is not a CoreGuiType", type.c_str());
    lua_pushboolean(L, E(L)->scene()->coreGui().enabled(type));
    return 1;
}

// NPCs: humanoid:MoveTo(point [, part]) walks there (MoveToFinished fires when it
// gets there, or gives up after 8 seconds); humanoid:Move(direction) keeps walking that way.
Npc* npcOf(lua_State* L) { return E(L)->scene()->npcs().find(*E(L)->scene(), humRoot(L)); }
int hum_moveTo(lua_State* L) {
    glm::vec3 p = LuaApi::checkVector3(L, 2);
    if (lua_gettop(L) >= 3 && !lua_isnil(L, 3)) p = worldPosition(LuaApi::checkNode(L, 3));   // follow a part
    if (Npc* n = npcOf(L)) {
        n->target = p; n->hasTarget = true; n->targetTime = 0.0f; n->moveDir = glm::vec3(0.0f);
        n->route.state = Npc::Route::Idle;   // a plain MoveTo takes over from PathfindTo
    }
    return 0;
}
// humanoid:PathfindStart(target [, params]): start walking a navmesh route (PathfindTo waits for it).
int hum_pathfindStart(lua_State* L) {
    Npc* n = npcOf(L);
    if (!n) { lua_pushboolean(L, false); return 1; }
    glm::vec3 goal(0.0f);
    uint64_t follow = 0;
    if (glm::vec3* v = LuaApi::toVector3(L, 2)) goal = *v;
    else follow = LuaApi::checkNode(L, 2)->id;
    NpcSystem::startRoute(*n, goal, follow, LuaApi::checkAgent(L, 3));
    lua_pushboolean(L, true);
    return 1;
}
int hum_stopPathfinding(lua_State* L) {
    if (Npc* n = npcOf(L)) { n->route.state = Npc::Route::Idle; n->route.waypoints.clear(); }
    return 0;
}
int hum_move(lua_State* L) {
    glm::vec3 d = LuaApi::checkVector3(L, 2);
    if (Npc* n = npcOf(L)) { n->moveDir = d; n->hasTarget = false; n->route.state = Npc::Route::Idle; }
    else if (Player* p = E(L)->scene()->player(); p && p->rootId() == humRoot(L)) p->scriptMove(d);   // this computer's player
    return 0;
}

std::string enumName(lua_State* L, int idx);   // (with the Camera code below)
// The state names SetStateEnabled takes: Enum.HumanoidStateType.Jumping -> "Jumping".
int hum_setStateEnabled(lua_State* L) {
    const std::string st = enumName(L, 2);
    Humanoid& h = hum(L);
    auto it = std::find(h.statesOff.begin(), h.statesOff.end(), st);
    if (lua_toboolean(L, 3)) { if (it != h.statesOff.end()) h.statesOff.erase(it); }
    else if (it == h.statesOff.end()) h.statesOff.push_back(st);
    touched(L);
    return 0;
}
int hum_getStateEnabled(lua_State* L) {
    lua_pushboolean(L, hum(L).stateOn(enumName(L, 2)));
    return 1;
}

int hum_index(lua_State* L) {
    const char* k = luaL_checkstring(L, 2);
    Humanoid& h = hum(L);
    // Name tags and health bars over the head (Hud::drawNameTags).
    if (is(k, "DisplayDistanceType")) { lua_pushstring(L, h.displayDistanceType.c_str()); return 1; }
    if (is(k, "NameDisplayDistance")) { lua_pushnumber(L, h.nameDisplayDistance); return 1; }
    if (is(k, "HealthDisplayDistance")) { lua_pushnumber(L, h.healthDisplayDistance); return 1; }
    if (is(k, "HealthDisplayType")) { lua_pushstring(L, h.healthDisplayType.c_str()); return 1; }
    if (is(k, "DisplayName")) {
        if (!h.displayName.empty()) lua_pushstring(L, h.displayName.c_str());
        else { SceneNode* r = E(L)->scene()->findById(humRoot(L)); lua_pushstring(L, r ? r->name.c_str() : ""); }
        return 1;
    }
    if (is(k, "SetStateEnabled")) { lua_pushcfunction(L, hum_setStateEnabled); return 1; }
    if (is(k, "GetStateEnabled")) { lua_pushcfunction(L, hum_getStateEnabled); return 1; }
    if (is(k, "Health"))     { lua_pushnumber(L, h.health);     return 1; }
    if (is(k, "MaxHealth"))  { lua_pushnumber(L, h.maxHealth);  return 1; }
    if (is(k, "RigType")) {   // B6 (Torso, Right Arm...) or B15 (UpperTorso, RightUpperArm...): Avatar Settings
        const SceneNode* rig = E(L)->resolve(humRoot(L));
        const char* type = rig && rig->findChild("UpperTorso") ? "B15" : "B6";
        lua_getglobal(L, "Enum");
        if (lua_istable(L, -1) || lua_isuserdata(L, -1)) {
            lua_getfield(L, -1, "HumanoidRigType");
            if (!lua_isnil(L, -1)) { lua_getfield(L, -1, type); return 1; }
        }
        lua_pushstring(L, type);
        return 1;
    }
    if (is(k, "WalkSpeed"))  { lua_pushnumber(L, h.walkSpeed);  return 1; }
    if (is(k, "JumpPower"))  { lua_pushnumber(L, h.jumpPower);  return 1; }
    if (is(k, "AutoBlink")) {   // (Guts&Bolts: the face blinks on its own; kept on the character as an attribute)
        const SceneNode* rig = E(L)->resolve(humRoot(L));
        const Attribute* a = rig ? rig->findAttribute("AutoBlink") : nullptr;
        lua_pushboolean(L, !(a && a->type == Attribute::Bool && !a->b));
        return 1;
    }
    if (is(k, "JumpHeight")) { lua_pushnumber(L, h.jumpHeight); return 1; }
    if (is(k, "HipHeight"))  { lua_pushnumber(L, h.hipHeight);  return 1; }
    if (is(k, "MaxSlopeAngle")) { lua_pushnumber(L, h.maxSlopeAngle); return 1; }
    if (is(k, "Sit") || is(k, "SeatPart")) {   // sitting on a Seat (our own character)
        Player* p = E(L)->scene()->player();
        const bool mine = p && p->rootId() == humRoot(L);
        if (is(k, "Sit")) lua_pushboolean(L, mine && p->sitting());
        else if (mine && p->seatId()) LuaApi::pushInstance(L, p->seatId());
        else lua_pushnil(L);
        return 1;
    }
    if (is(k, "UseJumpPower")) { lua_pushboolean(L, h.useJumpPower); return 1; }
    if (is(k, "AutoRotate")) { lua_pushboolean(L, h.autoRotate); return 1; }
    if (is(k, "EvaluateStateMachine")) { lua_pushboolean(L, h.evaluateStateMachine); return 1; }
    if (is(k, "BreakJointsOnDeath")) { lua_pushboolean(L, h.breakJointsOnDeath); return 1; }
    if (is(k, "RequiresNeck")) { lua_pushboolean(L, h.requiresNeck); return 1; }
    if (is(k, "AutomaticScalingEnabled")) { lua_pushboolean(L, h.automaticScaling); return 1; }
    if (is(k, "AutoJumpEnabled")) { lua_pushboolean(L, h.autoJump || E(L)->scene()->world().avatar.autoJump); return 1; }
    if (is(k, "CameraOffset")) { LuaApi::pushVector3(L, h.cameraOffset); return 1; }
    if (is(k, "PlatformStand")) { lua_pushboolean(L, h.platformStand); return 1; }
    if (is(k, "ChangeState")) { lua_pushcfunction(L, hum_changeState); return 1; }
    if (is(k, "PlayEmote"))  { lua_pushcfunction(L, hum_playEmote); return 1; }
    if (is(k, "Name") || is(k, "ClassName")) { lua_pushstring(L, "Humanoid"); return 1; }
    if (is(k, "Parent"))     { LuaApi::pushInstance(L, humRoot(L)); return 1; }
    if (is(k, "Died"))       { LuaApi::pushSignal(L, SignalKind::Died, humRoot(L)); return 1; }
    if (is(k, "HealthChanged")) { LuaApi::pushSignal(L, SignalKind::HealthChanged, humRoot(L)); return 1; }
    if (is(k, "TakeDamage")) { lua_pushcfunction(L, hum_takeDamage); return 1; }
    if (is(k, "BreakJoints")) { lua_pushcfunction(L, hum_breakJoints); return 1; }
    // Arterial bleeding (Artery.h).
    if (is(k, "CutArtery"))   { lua_pushcfunction(L, hum_cutArtery); return 1; }
    if (is(k, "StopBleeding")) { lua_pushcfunction(L, hum_stopBleeding); return 1; }
    if (is(k, "BleedingOut")) { lua_pushboolean(L, hum(L).artery.on && hum(L).health > 0.0f); return 1; }
    if (is(k, "Artery")) {   // which one is open ("Neck", "Left Thigh"...), or nil
        const ArteryWound& w = hum(L).artery;
        if (w.on) lua_pushstring(L, w.name.c_str()); else lua_pushnil(L);
        return 1;
    }
    if (is(k, "BleedOutTime")) {   // seconds left before it bleeds to death (0 = not bleeding)
        const ArteryWound& w = hum(L).artery;
        lua_pushnumber(L, w.on && hum(L).health > 0.0f ? std::max(0.0f, w.bleedOut - w.time) : 0.0f);
        return 1;
    }
    if (is(k, "EquipTool"))   { lua_pushcfunction(L, hum_equipTool); return 1; }
    if (is(k, "UnequipTools")) { lua_pushcfunction(L, hum_unequipTools); return 1; }
    if (is(k, "IsA"))        { lua_pushcfunction(L, hum_isA); return 1; }
    if (is(k, "GetChildren") || is(k, "GetDescendants")) { lua_pushcfunction(L, hum_getChildren); return 1; }
    if (is(k, "GetFullName")) { lua_pushcfunction(L, hum_getFullName); return 1; }
    if (is(k, "GetAttribute")) { lua_pushcfunction(L, hum_getAttribute); return 1; }
    if (is(k, "SetAttribute")) { lua_pushcfunction(L, hum_setAttribute); return 1; }
    if (is(k, "GetAttributes")) { lua_pushcfunction(L, hum_getAttributes); return 1; }
    if (is(k, "Destroy"))    { lua_pushcfunction(L, hum_destroy); return 1; }
    if (is(k, "LoadAnimation")) { lua_pushcfunction(L, hum_loadAnimation); return 1; }
    if (is(k, "ApplyDescription")) { lua_pushcfunction(L, hum_applyDescription); return 1; }
    if (is(k, "GetAppliedDescription")) { lua_pushcfunction(L, hum_getAppliedDescription); return 1; }
    if (is(k, "GetState"))   { lua_pushcfunction(L, hum_getState); return 1; }
    if (is(k, "MoveTo"))     { lua_pushcfunction(L, hum_moveTo); return 1; }
    if (is(k, "PathfindTo")) { lua_getglobal(L, "__gb_pathfindTo"); return 1; }
    if (is(k, "PathfindStart")) { lua_pushcfunction(L, hum_pathfindStart); return 1; }
    if (is(k, "StopPathfinding")) { lua_pushcfunction(L, hum_stopPathfinding); return 1; }
    if (is(k, "PathfindStatus")) {   // "Idle", "Walking", "Arrived" or "Failed"
        Npc* n = npcOf(L);
        static const char* names[] = {"Idle", "Walking", "Arrived", "Failed"};
        lua_pushstring(L, n ? names[n->route.state] : "Idle");
        return 1;
    }
    if (is(k, "Move"))       { lua_pushcfunction(L, hum_move); return 1; }
    if (is(k, "MoveToFinished")) { LuaApi::pushSignal(L, SignalKind::MoveToFinished, humRoot(L)); return 1; }
    if (is(k, "Jump") || is(k, "MoveDirection")) {   // (our own player's: what their controls ask for)
        Player* p = E(L)->scene()->player();
        const bool mine = p && p->rootId() == humRoot(L);
        Npc* n = mine ? nullptr : npcOf(L);
        if (is(k, "Jump")) lua_pushboolean(L, mine ? p->jumpInput() : n && n->jump);
        else {
            glm::vec3 d = mine ? p->moveInput() : n ? n->moveDir : glm::vec3(0.0f);
            if (mine && glm::length(d) > 1.0f) d = glm::normalize(d);   // (keys / touch stick / controller: at most 1 long)
            LuaApi::pushVector3(L, d);
        }
        return 1;
    }
    if (is(k, "WalkToPoint")) { Npc* n = npcOf(L); LuaApi::pushVector3(L, n && n->hasTarget ? n->target : glm::vec3(0.0f)); return 1; }
    if (is(k, "RootPart")) {
        SceneNode* r = E(L)->scene()->findById(humRoot(L));
        SceneNode* hrp = r ? r->findChild("HumanoidRootPart") : nullptr;
        LuaApi::pushInstance(L, hrp ? hrp->id : 0);
        return 1;
    }
    if (is(k, "GetPlayingAnimationTracks")) { lua_pushcfunction(L, hum_playing); return 1; }
    if (is(k, "Animator"))   { pushAnimator(L, humRoot(L)); return 1; }
    // Realism: how much puff is left (workspace.Stamina), and how hurt a limb is (Injuries).
    if (is(k, "Stamina")) {
        Player* p = E(L)->scene()->player();
        lua_pushnumber(L, p && p->rootId() == humRoot(L) ? p->stamina().value : 1.0f);
        return 1;
    }
    if (is(k, "GetInjury")) {
        lua_pushcfunction(L, [](lua_State* L) -> int {
            const Realism::Limb limb = Realism::limbOf(luaL_checkstring(L, 2));
            Player* p = E(L)->scene()->player();
            lua_pushnumber(L, p && p->rootId() == humRoot(L) && limb != Realism::None ? p->injuries().hurt[limb] : 0.0f);
            return 1;
        });
        return 1;
    }
    if (is(k, "FindFirstChild") || is(k, "FindFirstChildOfClass") || is(k, "WaitForChild"))
        { lua_pushcfunction(L, hum_findChild); return 1; }
    if (extraGet(L, k)) return 1;
    return luaL_error(L, "'%s' is not a valid member of Humanoid", k);
}

int hum_newindex(lua_State* L) {
    const char* k = luaL_checkstring(L, 2);
    Humanoid& h = hum(L);
    if (is(k, "DisplayDistanceType")) {
        const std::string v = enumName(L, 3);
        if (v != "Viewer" && v != "Subject" && v != "None")
            return luaL_error(L, "DisplayDistanceType is Enum.HumanoidDisplayDistanceType.Viewer, Subject or None");
        h.displayDistanceType = v;
    }
    else if (is(k, "NameDisplayDistance")) h.nameDisplayDistance = std::max(0.0f, (float)luaL_checknumber(L, 3));
    else if (is(k, "HealthDisplayDistance")) h.healthDisplayDistance = std::max(0.0f, (float)luaL_checknumber(L, 3));
    else if (is(k, "HealthDisplayType")) {
        const std::string v = enumName(L, 3);
        if (v != "DisplayWhenDamaged" && v != "AlwaysOn" && v != "AlwaysOff")
            return luaL_error(L, "HealthDisplayType is Enum.HumanoidHealthDisplayType.DisplayWhenDamaged, AlwaysOn or AlwaysOff");
        h.healthDisplayType = v;
    }
    else if (is(k, "DisplayName")) h.displayName = std::string(luaL_checkstring(L, 3)).substr(0, 100);
    else if (is(k, "Health"))     h.health = glm::clamp((float)luaL_checknumber(L, 3), 0.0f, h.maxHealth);
    else if (is(k, "Stamina")) {
        if (Player* p = E(L)->scene()->player(); p && p->rootId() == humRoot(L))
            p->stamina().value = std::clamp((float)luaL_checknumber(L, 3), 0.0f, 1.0f);
    }
    else if (is(k, "MaxHealth")) { h.maxHealth = std::max(1.0f, (float)luaL_checknumber(L, 3));
                                   h.health = std::min(h.health, h.maxHealth); }
    else if (is(k, "WalkSpeed"))  h.walkSpeed = std::max(0.0f, (float)luaL_checknumber(L, 3));
    else if (is(k, "AutoBlink")) {
        if (SceneNode* rig = E(L)->scene()->findById(humRoot(L))) {
            setAttr(rig, "AutoBlink", Attribute::Bool, 0.0);
            for (Attribute& a : rig->attributes) if (a.name == "AutoBlink") a.b = lua_toboolean(L, 3);
        }
    }
    else if (is(k, "JumpPower"))  { h.jumpPower = std::max(0.0f, (float)luaL_checknumber(L, 3)); h.useJumpPower = true; }
    else if (is(k, "JumpHeight")) { h.jumpHeight = std::max(0.0f, (float)luaL_checknumber(L, 3)); h.useJumpPower = false; }
    else if (is(k, "UseJumpPower")) h.useJumpPower = lua_toboolean(L, 3);
    else if (is(k, "HipHeight"))  h.hipHeight = std::clamp((float)luaL_checknumber(L, 3), 0.0f, 10.0f);
    else if (is(k, "MaxSlopeAngle")) h.maxSlopeAngle = std::clamp((float)luaL_checknumber(L, 3), 0.0f, 89.0f);
    else if (is(k, "Sit")) {   // true: sit down right here (no seat needed); false: get up
        Player* p = E(L)->scene()->player();
        if (p && p->rootId() == humRoot(L)) {
            if (lua_toboolean(L, 3)) p->sitDown();
            else p->standUp();
        }
    }
    else if (is(k, "AutoRotate")) h.autoRotate = lua_toboolean(L, 3);
    else if (is(k, "EvaluateStateMachine")) h.evaluateStateMachine = lua_toboolean(L, 3);
    else if (is(k, "BreakJointsOnDeath")) h.breakJointsOnDeath = lua_toboolean(L, 3);
    else if (is(k, "RequiresNeck")) h.requiresNeck = lua_toboolean(L, 3);
    else if (is(k, "AutomaticScalingEnabled")) h.automaticScaling = lua_toboolean(L, 3);
    else if (is(k, "AutoJumpEnabled")) h.autoJump = lua_toboolean(L, 3);
    else if (is(k, "CameraOffset")) h.cameraOffset = glm::clamp(LuaApi::checkVector3(L, 3), glm::vec3(-1000.0f), glm::vec3(1000.0f));
    else if (is(k, "PlatformStand")) h.platformStand = lua_toboolean(L, 3);
    else if (is(k, "Jump")) {
        if (Npc* n = npcOf(L)) n->jump = lua_toboolean(L, 3);
        else if (Player* p = E(L)->scene()->player(); p && p->rootId() == humRoot(L) && lua_toboolean(L, 3)) p->scriptJump();
        return 0;
    }
    else if (extraSet(L, k)) return 0;
    else return luaL_error(L, "'%s' can't be set on Humanoid", k);
    touched(L);
    return 0;
}

int hum_eq(lua_State* L) {
    auto* a = static_cast<HumRef*>(luaL_testudata(L, 1, kHum));
    auto* b = static_cast<HumRef*>(luaL_testudata(L, 2, kHum));
    lua_pushboolean(L, a && b && a->rootId == b->rootId);
    return 1;
}

// ===========================================================================
// Camera (workspace.CurrentCamera)
// ===========================================================================
//
// One per computer, like Roblox's: the play camera (game/PlayCamera.cpp) follows
// what scripts set here, and writes back where it really is every frame.

ScriptCamera& cam(lua_State* L) { return E(L)->scene()->camera(); }

// Enum.CameraType.Scriptable -> "Scriptable" (also takes "Enum.CameraType.Scriptable").
std::string enumName(lua_State* L, int idx) {
    std::string s = luaL_checkstring(L, idx);
    const size_t dot = s.rfind('.');
    return dot == std::string::npos ? s : s.substr(dot + 1);
}

// The camera's view and lens, for turning points into screen pixels and back.
struct Lens {
    glm::mat4 world;   // camera -> world (no scale)
    glm::vec2 size;    // pixels
    float     tanHalf, aspect, orthoHalf;
};
Lens lensOf(const ScriptCamera& c) {
    Lens l;
    l.world = c.cframe;
    for (int i = 0; i < 3; ++i) {
        glm::vec3 a(l.world[i]);
        l.world[i] = glm::vec4(glm::length(a) > 1e-6f ? glm::normalize(a) : glm::vec3(i == 0, i == 1, i == 2), 0.0f);
    }
    l.size = glm::max(c.viewport, glm::vec2(1.0f));
    l.tanHalf = std::tan(glm::radians(c.fov) * 0.5f);
    l.aspect = l.size.x / l.size.y;
    l.orthoHalf = c.orthoHeight * 0.5f;
    return l;
}

// camera:WorldToViewportPoint(pos) -> Vector3(x, y pixels, depth), onScreen
int cam_worldToViewport(lua_State* L) {
    const Lens l = lensOf(cam(L));
    const glm::vec3 p = glm::vec3(glm::inverse(l.world) * glm::vec4(LuaApi::checkVector3(L, 2), 1.0f));
    const float depth = -p.z;
    glm::vec2 ndc;
    if (l.orthoHalf > 0.0f) ndc = glm::vec2(p.x / (l.orthoHalf * l.aspect), p.y / l.orthoHalf);
    else {
        const float d = std::abs(depth) > 1e-6f ? std::abs(depth) : 1e-6f;   // (behind: mirrored, like Roblox)
        ndc = glm::vec2(p.x / (d * l.tanHalf * l.aspect), p.y / (d * l.tanHalf));
    }
    const glm::vec2 px((ndc.x * 0.5f + 0.5f) * l.size.x, (0.5f - ndc.y * 0.5f) * l.size.y);
    LuaApi::pushVector3(L, glm::vec3(px, depth));
    lua_pushboolean(L, depth > 0.0f && px.x >= 0.0f && px.y >= 0.0f && px.x <= l.size.x && px.y <= l.size.y);
    return 2;
}

// camera:ViewportPointToRay(x, y [, depth]) -> a unit Ray from the camera through that pixel
int cam_viewportToRay(lua_State* L) {
    const Lens l = lensOf(cam(L));
    const float x = (float)luaL_checknumber(L, 2), y = (float)luaL_checknumber(L, 3);
    const float depth = (float)luaL_optnumber(L, 4, 0.0);
    const glm::vec2 ndc(x / l.size.x * 2.0f - 1.0f, 1.0f - y / l.size.y * 2.0f);
    glm::vec3 origin, dir;
    if (l.orthoHalf > 0.0f) {
        origin = glm::vec3(ndc.x * l.orthoHalf * l.aspect, ndc.y * l.orthoHalf, 0.0f);
        dir = glm::vec3(0, 0, -1);
    } else {
        origin = glm::vec3(0.0f);
        dir = glm::normalize(glm::vec3(ndc.x * l.tanHalf * l.aspect, ndc.y * l.tanHalf, -1.0f));
    }
    origin = glm::vec3(l.world * glm::vec4(origin, 1.0f));
    dir = glm::vec3(l.world * glm::vec4(dir, 0.0f));
    origin += dir * depth;
    lua_getglobal(L, "Ray");
    lua_getfield(L, -1, "new");
    LuaApi::pushVector3(L, origin);
    LuaApi::pushVector3(L, dir);
    lua_call(L, 2, 1);
    return 1;
}

// Lighting and the Camera hold things like any object (screen effects, the Sky): the
// child-finding methods and `.ChildName` work on them through the object that holds
// their children (methods get Lighting / the Camera as self; checkNode turns that into it).
bool proxyIndex(lua_State* L, SceneNode* holder, const char* k) {
    static const char* const kAllowed[] = {"FindFirstChild", "FindFirstChildOfClass", "FindFirstChildWhichIsA", "WaitForChild",
                                           "GetChildren", "GetDescendants", "ClearAllChildren", "IsDescendantOf",
                                           "GetAttribute", "GetAttributes", "SetAttribute"};
    for (const char* m : kAllowed) {
        if (!is(k, m)) continue;
        lua_getfield(L, LUA_REGISTRYINDEX, "GB.InstanceMethods");
        if (lua_getfield(L, -1, k) != LUA_TNIL) { lua_remove(L, -2); return true; }
        lua_pop(L, 2);
        return false;
    }
    if (holder)
        if (SceneNode* c = holder->findChild(k)) { LuaApi::pushInstance(L, c->id); return true; }
    return false;
}

int cam_isA(lua_State* L) {
    const char* c = luaL_checkstring(L, 2);
    lua_pushboolean(L, is(c, "Camera") || is(c, "Instance"));
    return 1;
}

int cam_index(lua_State* L) {
    const char* k = luaL_checkstring(L, 2);
    const ScriptCamera& c = cam(L);
    if (is(k, "CFrame"))      { LuaApi::pushCFrame(L, c.cframe); return 1; }
    if (is(k, "Focus"))       { LuaApi::pushCFrame(L, glm::translate(glm::mat4(1.0f), c.focus)); return 1; }
    if (is(k, "FieldOfView")) { lua_pushnumber(L, c.fov); return 1; }
    if (is(k, "CameraType"))  { lua_pushstring(L, c.typeName.c_str()); return 1; }
    if (is(k, "CameraSubject")) {
        if (c.subject) {
            if (c.subjectIsHumanoid) LuaApi::pushHumanoid(L, c.subject);
            else LuaApi::pushInstance(L, c.subject);
        } else if (Player* p = E(L)->scene()->player(); p && !E(L)->noLocalPlayer() && p->rootId()) {
            LuaApi::pushHumanoid(L, p->rootId());   // your own character's Humanoid
        } else {
            lua_pushnil(L);
        }
        return 1;
    }
    if (is(k, "ViewportSize")) { LuaApi::pushVector2(L, c.viewport); return 1; }
    if (is(k, "NearPlaneZ"))   { lua_pushnumber(L, -0.1); return 1; }
    if (is(k, "Name") || is(k, "ClassName")) { lua_pushstring(L, "Camera"); return 1; }
    if (is(k, "Parent")) { LuaApi::pushInstance(L, E(L)->scene()->root()->id); return 1; }
    if (is(k, "IsA")) { lua_pushcfunction(L, cam_isA); return 1; }
    if (is(k, "WorldToViewportPoint") || is(k, "WorldToScreenPoint")) { lua_pushcfunction(L, cam_worldToViewport); return 1; }
    if (is(k, "ViewportPointToRay") || is(k, "ScreenPointToRay")) { lua_pushcfunction(L, cam_viewportToRay); return 1; }
    // Screen effects put in the camera: camera:GetChildren(), camera.Blur...
    if (proxyIndex(L, E(L)->scene()->cameraNode(), k)) return 1;
    if (extraGet(L, k)) return 1;
    return luaL_error(L, "'%s' is not a valid member of Camera", k);
}

int cam_newindex(lua_State* L) {
    const char* k = luaL_checkstring(L, 2);
    ScriptCamera& c = cam(L);
    if (is(k, "CFrame")) {
        c.cframe = LuaApi::checkCFrame(L, 3);
        c.cframeSet = true;   // (the play camera takes it on its next frame)
        if (c.type == CameraType::Fixed) c.fixedAt = glm::vec3(c.cframe[3]);
        return 0;
    }
    if (is(k, "Focus")) {
        if (glm::vec3* v = LuaApi::toVector3(L, 3)) c.focus = *v;
        else c.focus = glm::vec3(LuaApi::checkCFrame(L, 3)[3]);
        return 0;
    }
    if (is(k, "FieldOfView")) { c.fov = std::clamp((float)luaL_checknumber(L, 3), 1.0f, 120.0f); return 0; }
    if (is(k, "CameraType")) {
        const std::string t = enumName(L, 3);
        CameraType type;
        if (t == "Scriptable") type = CameraType::Scriptable;
        else if (t == "Fixed") type = CameraType::Fixed;
        else if (t == "Follow") type = CameraType::Follow;
        else if (t == "Custom" || t == "Track" || t == "Watch" || t == "Attach" || t == "Orbital") type = CameraType::Custom;
        else return luaL_error(L, "'%s' is not a CameraType (use Custom, Follow, Scriptable or Fixed)", t.c_str());
        if (type == CameraType::Fixed && c.type != CameraType::Fixed) c.fixedAt = glm::vec3(c.cframe[3]);   // stays right here
        c.type = type;
        c.typeName = t;
        return 0;
    }
    if (is(k, "CameraSubject")) {
        Player* p = E(L)->scene()->player();
        const uint64_t mine = p && !E(L)->noLocalPlayer() ? p->rootId() : 0;
        if (lua_isnil(L, 3)) { c.subject = 0; c.subjectIsHumanoid = true; return 0; }
        if (auto* h = static_cast<HumRef*>(luaL_testudata(L, 3, kHum))) {
            c.subject = h->rootId == mine ? 0 : h->rootId;
            c.subjectIsHumanoid = true;
            return 0;
        }
        SceneNode* n = LuaApi::checkNode(L, 3);
        if (hasHumanoid(L, n)) {   // a character model: follow its head, like its Humanoid
            c.subject = n->id == mine ? 0 : n->id;
            c.subjectIsHumanoid = true;
        } else {
            c.subject = n->id;
            c.subjectIsHumanoid = false;
        }
        return 0;
    }
    if (is(k, "Name") || is(k, "Parent")) return 0;   // (there's only ever the one camera)
    if (extraSet(L, k)) return 0;
    return luaL_error(L, "'%s' can't be set on Camera", k);
}

// ===========================================================================
// Lighting
// ===========================================================================

int light_isA(lua_State* L) {
    const char* c = luaL_checkstring(L, 2);
    lua_pushboolean(L, is(c, "Lighting") || is(c, "Instance"));
    return 1;
}

// Lighting:SpawnTornado(position, strength 0-5 = 2, seconds = 75)
int light_spawnTornado(lua_State* L) {
    const glm::vec3 at = LuaApi::checkVector3(L, 2);
    Storms::spawnTornado(*E(L)->scene(), at, (float)luaL_optnumber(L, 3, 2.0), (float)luaL_optnumber(L, 4, 75.0));
    return 0;
}
// Lighting:SpawnDownburst(position, strength 0-1 = 1, seconds = 22)
int light_spawnDownburst(lua_State* L) {
    const glm::vec3 at = LuaApi::checkVector3(L, 2);
    Storms::spawnDownburst(*E(L)->scene(), at, (float)luaL_optnumber(L, 3, 1.0), (float)luaL_optnumber(L, 4, 22.0));
    return 0;
}
int light_clearStorms(lua_State* L) {
    Storms::clear(*E(L)->scene());
    return 0;
}
// Lighting:GetWindAt(position): the wind there, tornadoes and downbursts included.
int light_getWindAt(lua_State* L) {
    LuaApi::pushVector3(L, Storms::windAt(*E(L)->scene(), LuaApi::checkVector3(L, 2)));
    return 1;
}

int light_index(lua_State* L) {
    const char* k = luaL_checkstring(L, 2);
    Environment& e = E(L)->scene()->environment();
    if (is(k, "ClockTime"))     { lua_pushnumber(L, E(L)->clockTime()); return 1; }
    if (is(k, "Brightness"))    { lua_pushnumber(L, e.sunIntensity);    return 1; }
    if (is(k, "GlobalShadows")) { lua_pushboolean(L, e.shadows);        return 1; }
    if (is(k, "FogEnabled"))    { lua_pushboolean(L, e.fogEnabled);     return 1; }
    if (is(k, "FogDensity"))    { lua_pushnumber(L, e.fogDensity);      return 1; }
    if (is(k, "FogColor"))      { LuaApi::pushColor3(L, e.fogColor);    return 1; }
    if (is(k, "FogHeight"))     { lua_pushnumber(L, e.fogHeight);       return 1; }
    if (is(k, "FogFalloff"))    { lua_pushnumber(L, e.fogFalloff);      return 1; }
    if (is(k, "FogWisps"))      { lua_pushnumber(L, e.fogWisps);        return 1; }
    if (is(k, "Ambient"))       { LuaApi::pushColor3(L, e.ambientColor); return 1; }
    if (is(k, "SunColor"))      { LuaApi::pushColor3(L, e.sunColor);    return 1; }
    if (is(k, "Weather"))       { lua_pushstring(L, kWeatherNames[std::clamp(e.weather, 0, kWeatherCount - 1)]); return 1; }
    if (is(k, "WeatherIntensity")) { lua_pushnumber(L, e.weatherAmount); return 1; }
    if (is(k, "CloudType"))     { lua_pushstring(L, kCloudTypeNames[std::clamp(e.cloudType, 0, kCloudTypeCount - 1)]); return 1; }
    if (is(k, "SevereWeather")) { lua_pushboolean(L, e.severeWeather);  return 1; }
    if (is(k, "StormCenter"))   { LuaApi::pushVector3(L, e.stormCenter); return 1; }
    if (is(k, "TornadoStrength"))   { lua_pushnumber(L, e.tornado);     return 1; }
    if (is(k, "TornadoPosition"))   { LuaApi::pushVector3(L, e.tornadoPos); return 1; }
    if (is(k, "DownburstStrength")) { lua_pushnumber(L, e.downburst);   return 1; }
    if (is(k, "DownburstPosition")) { LuaApi::pushVector3(L, e.downburstPos); return 1; }
    if (is(k, "SpawnTornado"))   { lua_pushcfunction(L, light_spawnTornado);   return 1; }
    if (is(k, "SpawnDownburst")) { lua_pushcfunction(L, light_spawnDownburst); return 1; }
    if (is(k, "ClearStorms"))    { lua_pushcfunction(L, light_clearStorms);    return 1; }
    if (is(k, "GetWindAt"))      { lua_pushcfunction(L, light_getWindAt);      return 1; }
    if (is(k, "BounceLight"))   { lua_pushnumber(L, e.bounceLight);     return 1; }
    if (is(k, "LightRays"))     { lua_pushnumber(L, e.lightRays);       return 1; }
    if (is(k, "AutoExposure"))  { lua_pushboolean(L, e.autoExposure);   return 1; }
    if (is(k, "MotionBlur"))    { lua_pushnumber(L, e.motionBlur);      return 1; }
    if (is(k, "PhysicalSky"))   { lua_pushboolean(L, e.physicalSky);    return 1; }
    if (is(k, "ToneMapper"))    { lua_pushstring(L, kToneMapperNames[std::clamp(e.toneMapper, 0, kToneMapperCount - 1)]); return 1; }
    if (is(k, "Name") || is(k, "ClassName")) { lua_pushstring(L, "Lighting"); return 1; }
    if (is(k, "Parent")) { lua_pushnil(L); return 1; }
    if (is(k, "IsA")) { lua_pushcfunction(L, light_isA); return 1; }
    // Its screen effects and Sky: Lighting:GetChildren(), Lighting.Sky...
    if (proxyIndex(L, E(L)->scene()->lightingFolder(true), k)) return 1;
    if (extraGet(L, k)) return 1;
    return luaL_error(L, "'%s' is not a valid member of Lighting", k);
}

int light_newindex(lua_State* L) {
    const char* k = luaL_checkstring(L, 2);
    Environment& e = E(L)->scene()->environment();
    if (is(k, "ClockTime"))     { E(L)->clockTime() = (float)luaL_checknumber(L, 3); E(L)->applyClockTime(); return 0; }
    if (is(k, "Brightness"))    { e.sunIntensity = (float)luaL_checknumber(L, 3); return 0; }
    if (is(k, "GlobalShadows")) { e.shadows = lua_toboolean(L, 3);    return 0; }
    if (is(k, "FogEnabled"))    { e.fogEnabled = lua_toboolean(L, 3); return 0; }
    if (is(k, "FogDensity"))    { e.fogDensity = (float)luaL_checknumber(L, 3); return 0; }
    if (is(k, "FogColor"))      { e.fogColor = LuaApi::checkColor3(L, 3);     return 0; }
    if (is(k, "FogHeight"))     { e.fogHeight = std::clamp((float)luaL_checknumber(L, 3), -10000.0f, 10000.0f); return 0; }
    if (is(k, "FogFalloff"))    { e.fogFalloff = std::clamp((float)luaL_checknumber(L, 3), 0.0f, 1.0f); return 0; }
    if (is(k, "FogWisps"))      { e.fogWisps = std::clamp((float)luaL_checknumber(L, 3), 0.0f, 1.0f); return 0; }
    if (is(k, "Ambient"))       { e.ambientColor = LuaApi::checkColor3(L, 3); return 0; }
    if (is(k, "SunColor"))      { e.sunColor = LuaApi::checkColor3(L, 3);     return 0; }
    if (is(k, "Weather")) {   // "Rain", Enum-style tables print as their name too
        const char* w = luaL_tolstring(L, 3, nullptr);
        std::string name = w ? w : "";
        lua_pop(L, 1);
        if (const size_t dot = name.rfind('.'); dot != std::string::npos) name = name.substr(dot + 1);   // Enum.Weather.Rain
        for (int i = 0; i < kWeatherCount; ++i) {
            const std::string want = kWeatherNames[i];
            if (name.size() == want.size() &&
                std::equal(name.begin(), name.end(), want.begin(), [](char a, char b) { return std::tolower((unsigned char)a) == std::tolower((unsigned char)b); })) {
                e.weather = i;
                return 0;
            }
        }
        return luaL_error(L, "'%s' isn't a kind of weather (use \"Clear\", \"Rain\", \"Snow\", \"Storm\", \"Supercell\", \"Fog\", \"Blizzard\" or \"Sandstorm\")", name.c_str());
    }
    if (is(k, "CloudType")) {
        const char* w = luaL_tolstring(L, 3, nullptr);
        std::string name = w ? w : "";
        lua_pop(L, 1);
        if (const size_t dot = name.rfind('.'); dot != std::string::npos) name = name.substr(dot + 1);
        for (int i = 0; i < kCloudTypeCount; ++i) {
            const std::string want = kCloudTypeNames[i];
            if (name.size() == want.size() &&
                std::equal(name.begin(), name.end(), want.begin(), [](char a, char b) { return std::tolower((unsigned char)a) == std::tolower((unsigned char)b); })) {
                e.cloudType = i;
                return 0;
            }
        }
        return luaL_error(L, "'%s' isn't a kind of cloud (use \"Auto\", \"Cumulus\", \"Stratus\", \"Cumulonimbus\" or \"Supercell\")", name.c_str());
    }
    if (is(k, "SevereWeather")) { e.severeWeather = lua_toboolean(L, 3); return 0; }
    if (is(k, "StormCenter"))   { e.stormCenter = LuaApi::checkVector3(L, 3); e.stormCenter.y = 0.0f; return 0; }
    if (is(k, "WeatherIntensity")) { e.weatherAmount = std::clamp((float)luaL_checknumber(L, 3), 0.0f, 1.0f); return 0; }
    if (is(k, "BounceLight"))   { e.bounceLight = std::clamp((float)luaL_checknumber(L, 3), 0.0f, 2.0f); return 0; }
    if (is(k, "LightRays"))     { e.lightRays = std::clamp((float)luaL_checknumber(L, 3), 0.0f, 1.0f); return 0; }
    if (is(k, "AutoExposure"))  { e.autoExposure = lua_toboolean(L, 3); return 0; }
    if (is(k, "MotionBlur"))    { e.motionBlur = std::clamp((float)luaL_checknumber(L, 3), 0.0f, 1.0f); return 0; }
    if (is(k, "PhysicalSky"))   { e.physicalSky = lua_toboolean(L, 3); return 0; }
    if (is(k, "ToneMapper")) {   // "AgX", "ACES" or "Neutral" (Enum.ToneMapper.AgX works too)
        const char* w = luaL_tolstring(L, 3, nullptr);
        std::string name = w ? w : "";
        lua_pop(L, 1);
        if (const size_t dot = name.rfind('.'); dot != std::string::npos) name = name.substr(dot + 1);
        for (int i = 0; i < kToneMapperCount; ++i) {
            const std::string want = kToneMapperNames[i];
            if (name.size() == want.size() &&
                std::equal(name.begin(), name.end(), want.begin(), [](char a, char b) { return std::tolower((unsigned char)a) == std::tolower((unsigned char)b); })) {
                e.toneMapper = i;
                return 0;
            }
        }
        return luaL_error(L, "'%s' isn't a tone mapper (use \"AgX\", \"ACES\" or \"Neutral\")", name.c_str());
    }
    if (extraSet(L, k)) return 0;
    return luaL_error(L, "'%s' can't be set on Lighting", k);
}

void makeMeta(lua_State* L, const char* name, const luaL_Reg* fns) {
    luaL_newmetatable(L, name);
    luaL_setfuncs(L, fns, 0);
    lua_pushstring(L, name);
    lua_setfield(L, -2, "__name");
    lua_pop(L, 1);
}

// A value as a short line of text, for Script History.
std::string historyText(lua_State* L, int idx) {
    if (lua_type(L, idx) == LUA_TTABLE) return "table";
    size_t len = 0;
    const char* t = luaL_tolstring(L, idx, &len);
    std::string raw(t, len), out;
    lua_pop(L, 1);
    // Numbers short: 0.30000001192093 -> 0.3 (but not the digits inside a name, like Part2).
    for (size_t i = 0; i < raw.size();) {
        const char c = raw[i];
        const bool start = std::isdigit((unsigned char)c) || (c == '-' && i + 1 < raw.size() && std::isdigit((unsigned char)raw[i + 1]));
        const bool inWord = i > 0 && (std::isalnum((unsigned char)raw[i - 1]) || raw[i - 1] == '_' || raw[i - 1] == '.');
        if (!start || inWord) { out += c; ++i; continue; }
        char* end = nullptr;
        const double v = std::strtod(raw.c_str() + i, &end);
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%.5g", v);
        out += buf;
        i = (size_t)(end - raw.c_str());
    }
    if (out.size() > 80) out = out.substr(0, 77) + "...";
    return out;
}

// obj.Property = value. While Script History records, it writes down the change too.
int inst_newindex(lua_State* L) {
    if (!E(L)->historyOn()) return inst_set(L);
    auto* ref = static_cast<InstRef*>(luaL_checkudata(L, 1, kInst));
    ScriptHistory::Entry e;
    e.what = luaL_checkstring(L, 2);
    lua_pushcfunction(L, inst_index);   // the value before (if it can be read)
    lua_pushvalue(L, 1);
    lua_pushvalue(L, 2);
    if (lua_pcall(L, 2, 1, 0) == LUA_OK) e.before = historyText(L, -1);
    lua_pop(L, 1);
    int r = inst_set(L);                // (an error here skips the entry: nothing changed)
    e.kind = ScriptHistory::Entry::Set;
    e.time = E(L)->time();
    e.object = ref->id;
    if (SceneNode* n = E(L)->resolve(ref->id)) e.objectName = n->fullName();
    e.script = E(L)->currentScript();
    if (SceneNode* s = e.script ? E(L)->resolve(e.script) : nullptr) e.scriptName = s->fullName();
    lua_Debug ar;
    if (lua_getstack(L, 1, &ar) && lua_getinfo(L, "l", &ar)) e.line = ar.currentline;
    e.after = historyText(L, 3);
    ScriptHistory::add(std::move(e));
    return r;
}

} // namespace

namespace LuaApi {

void pushInstance(lua_State* L, uint64_t id) {
    if (!id) { lua_pushnil(L); return; }
    // Reuse the same Lua object for the same Instance so it works as a table key.
    lua_getfield(L, LUA_REGISTRYINDEX, "GB.InstanceCache");
    if (lua_rawgeti(L, -1, (lua_Integer)id) == LUA_TUSERDATA) {
        lua_remove(L, -2);
        return;
    }
    lua_pop(L, 1);
    auto* ref = static_cast<InstRef*>(lua_newuserdatauv(L, sizeof(InstRef), 0));
    ref->id = id;
    luaL_setmetatable(L, kInst);
    lua_pushvalue(L, -1);
    lua_rawseti(L, -3, (lua_Integer)id);
    lua_remove(L, -2);
}

SceneNode* checkNode(lua_State* L, int idx) {
    // Lighting and the Camera stand for what holds their children (effect.Parent = Lighting).
    if (luaL_testudata(L, idx, kLight)) return engine(L)->scene()->lightingFolder(true);
    if (luaL_testudata(L, idx, kCam)) return engine(L)->scene()->cameraNode();
    // A Humanoid stands for its character (`ik.Parent = humanoid`, like Roblox's things in a Humanoid).
    if (auto* h = static_cast<HumRef*>(luaL_testudata(L, idx, kHum))) {
        SceneNode* n = engine(L)->resolve(h->rootId);
        if (!n) luaL_error(L, "This character has left the game");
        return n;
    }
    // A player (a Lua table) stands for its object: `folder.Parent = player`.
    if (lua_type(L, idx) == LUA_TTABLE) {
        idx = lua_absindex(L, idx);
        lua_pushstring(L, "__node");
        lua_rawget(L, idx);
        auto* r = static_cast<InstRef*>(luaL_testudata(L, -1, kInst));
        uint64_t id = r ? r->id : 0;
        lua_pop(L, 1);
        if (!id) luaL_argerror(L, idx, "expected an object");
        SceneNode* n = engine(L)->resolve(id);
        if (!n) luaL_error(L, "This object has been destroyed");
        return n;
    }
    auto* ref = static_cast<InstRef*>(luaL_checkudata(L, idx, kInst));
    SceneNode* n = engine(L)->resolve(ref->id);
    if (!n) luaL_error(L, "This object has been destroyed");
    return n;
}

uint64_t toInstanceId(lua_State* L, int idx) {
    auto* ref = static_cast<InstRef*>(luaL_testudata(L, idx, kInst));
    return ref ? ref->id : 0;
}

void pushSignal(lua_State* L, SignalKind kind, uint64_t id) {
    auto* s = static_cast<SignalRef*>(lua_newuserdatauv(L, sizeof(SignalRef), 0));
    s->kind = kind;
    s->id   = id;
    luaL_setmetatable(L, kSig);
}

void pushValue(lua_State* L, const SceneNode& n) {
    const Attribute& v = n.value;
    switch (v.type) {
        case Attribute::Bool:    lua_pushboolean(L, v.b); break;
        case Attribute::String:  lua_pushstring(L, v.s.c_str()); break;
        case Attribute::Vector3: pushVector3(L, v.v); break;
        case Attribute::Color3:  pushColor3(L, v.v); break;
        default:
            if (n.intValue) lua_pushinteger(L, (lua_Integer)v.n);
            else lua_pushnumber(L, v.n);
    }
}

void pushHumanoid(lua_State* L, uint64_t rootId) {
    auto* h = static_cast<HumRef*>(lua_newuserdatauv(L, sizeof(HumRef), 0));
    h->rootId = rootId;
    luaL_setmetatable(L, kHum);
}

void pushLighting(lua_State* L) {
    // The same object every time, so `effect.Parent == Lighting` holds.
    if (lua_getfield(L, LUA_REGISTRYINDEX, "GB.Lighting") == LUA_TUSERDATA) return;
    lua_pop(L, 1);
    lua_newuserdatauv(L, 1, 0);
    luaL_setmetatable(L, kLight);
    lua_pushvalue(L, -1);
    lua_setfield(L, LUA_REGISTRYINDEX, "GB.Lighting");
}

void pushCamera(lua_State* L) {
    // The same object every time, so `workspace.CurrentCamera == camera` holds.
    if (lua_getfield(L, LUA_REGISTRYINDEX, "GB.Camera") == LUA_TUSERDATA) return;
    lua_pop(L, 1);
    lua_newuserdatauv(L, 1, 0);
    luaL_setmetatable(L, kCam);
    lua_pushvalue(L, -1);
    lua_setfield(L, LUA_REGISTRYINDEX, "GB.Camera");
}

void registerInstance(lua_State* L) {
    lua_register(L, "__gb_newRig", l_newRig);         // (AvatarScript.cpp takes these three)
    lua_register(L, "__gb_avatarOf", l_avatarOf);
    lua_register(L, "__gb_bodyScale", l_bodyScale);
    static const luaL_Reg instMeta[] = {
        {"__index", inst_index}, {"__newindex", inst_newindex}, {"__eq", inst_eq},
        {"__tostring", inst_tostring}, {nullptr, nullptr}};
    static const luaL_Reg sigMeta[]   = {{"__index", sig_index},   {nullptr, nullptr}};
    static const luaL_Reg connMeta[]  = {{"__index", conn_index},  {nullptr, nullptr}};
    static const luaL_Reg humMeta[]   = {{"__index", hum_index}, {"__newindex", hum_newindex}, {"__eq", hum_eq}, {nullptr, nullptr}};
    static const luaL_Reg lightMeta[] = {{"__index", light_index}, {"__newindex", light_newindex}, {nullptr, nullptr}};
    static const luaL_Reg camMeta[]   = {{"__index", cam_index}, {"__newindex", cam_newindex}, {nullptr, nullptr}};
    static const luaL_Reg trackMeta[] = {{"__index", track_index}, {"__newindex", track_newindex}, {"__eq", track_eq}, {nullptr, nullptr}};
    static const luaL_Reg animrMeta[] = {{"__index", animr_index}, {nullptr, nullptr}};
    makeMeta(L, kInst, instMeta);
    makeMeta(L, kSig, sigMeta);
    makeMeta(L, kConn, connMeta);
    makeMeta(L, kHum, humMeta);
    makeMeta(L, kLight, lightMeta);
    makeMeta(L, kCam, camMeta);
    makeMeta(L, kTrack, trackMeta);
    makeMeta(L, kAnimr, animrMeta);

    luaL_newlib(L, kMethods);
    lua_setfield(L, LUA_REGISTRYINDEX, "GB.InstanceMethods");
    luaL_newlib(L, kTerrainMethods);
    lua_setfield(L, LUA_REGISTRYINDEX, "GB.TerrainMethods");

    // Weak-valued cache: id -> Instance userdata.
    lua_newtable(L);
    lua_newtable(L);
    lua_pushstring(L, "v");
    lua_setfield(L, -2, "__mode");
    lua_setmetatable(L, -2);
    lua_setfield(L, LUA_REGISTRYINDEX, "GB.InstanceCache");

    lua_newtable(L);
    lua_pushcfunction(L, inst_new);
    lua_setfield(L, -2, "new");
    lua_setglobal(L, "Instance");
}

} // namespace LuaApi
