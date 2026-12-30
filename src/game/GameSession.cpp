#include "Videos.h"
#include "GameSession.h"
#include "../scene/Water.h"
#include "../scene/Liquid.h"
#include "../scene/SoftTissue.h"
#include "../scene/Artery.h"
#include "../scene/Cloth.h"
#include "../scene/Shatter.h"
#include "../scene/SoftBody.h"
#include "../scene/Impacts.h"
#include "../scene/LipSync.h"
#include "../core/Voice.h"
#include "../core/FrameProfile.h"
#include "../scene/LegacyJoints.h"
#include "../scene/IkControls.h"
#include "../core/Pad.h"
#include "../core/KeyBinds.h"
#include "../scene/Serializer.h"
#include "../scripting/LuaApi.h"   // SignalKind (tool events)
#include "../scene/Scene.h"
#include "../scene/StarterCharacter.h"
#include "../scene/Player.h"
#include "ClickDetectors.h"
#include "../core/Audio.h"
#include "../scene/SoundMix.h"

#include <imgui.h>
#include <glm/glm.hpp>
#include <algorithm>
#include <cmath>
#include <fstream>
#include <nlohmann/json.hpp>
#include <vector>

void GameSession::setInputTracePath(const std::string& path) {
    if (m_inputTrace.is_open()) m_inputTrace.close();
    if (path.empty()) return;
    m_inputTrace.open(path, std::ios::out | std::ios::trunc);
    if (m_inputTrace) {
        m_inputTrace << nlohmann::json{
            {"type", "header"},
            {"format", "gutsandbolts-player-input-trace"},
            {"format_version", 1},
            {"sample_interval_seconds", 0.05}
        }.dump() << '\n';
        m_inputTrace.flush();
    }
}

void GameSession::setRole(Role r) {
    m_role = r;
    m_scripts.setNetworked(r != Role::Solo);
    // Multiplayer blood: the host decides where it all goes; joined players are shown it.
    m_scene->particles().setRole(r == Role::Host ? ParticleSystem::Role::Host
                               : r == Role::Client ? ParticleSystem::Role::Replica : ParticleSystem::Role::Solo);
}

GameSession::GameSession(Scene* scene) : m_scene(scene), m_scripts(scene) {
    m_scripts.setPhysics(&m_physics);
    if (ScriptEngine::testHooks)   // (tests: what the mouse would do)
        m_scripts.testInput = [this](const std::string& what, uint64_t part) {
            const bool on = reachableDetector(part) != nullptr;
            if (what == "hover") return hoverPart(part);
            if (what == "click") click(part);
            else if (what == "right") rightClick(part);
            else if (what == "pad") return clickDetector(part);
            else return false;
            return on;
        };
}

void GameSession::start() {
    m_physics.reset();
    m_scene->storms() = Storms::State{};   // (a playtest starts with the sky the Lighting says, nothing left over)
    Disasters::reset(*m_scene);
    m_scene->particles().clear();
    m_scene->blasts().clear();
    SoftTissue::clear();   // (dents, cloth and broken pieces only live while playing)
    Cloth::clearAll();
    SoftBody::clearAll();
    Shatter::clear();
    LipSync::clear();
    m_scene->vehicles().clear();
    LegacyJoints::reset();   // (WeldConstraints on characters: measured again)
    m_scene->camera() = ScriptCamera{};   // workspace.CurrentCamera starts fresh: Custom, following you
    if (m_scene->world().startCamera == CameraType::Follow) {   // (or Follow, if the game picked it in Studio)
        m_scene->camera().type = CameraType::Follow;
        m_scene->camera().typeName = "Follow";
    }
    m_scene->coreGui() = CoreGuiState{};  // the emote menu and the rest are back on
    if (Player* p = m_scene->player()) {
        // The body this game asks for (B15, or its own StarterCharacter): Studio's Avatar Settings.
        StarterCharacter::useFor(*m_scene, *p);
        AvatarRules::enter(*m_scene, *p);   // what this game lets players wear, their sizes, animations
        // Player.CharacterRemoving: just before coming back to life (CharacterAdded is below).
        p->onRespawning = [this, p]() { if (m_scripts.running()) m_scripts.fireCharacter(false, p->rootId()); };
        p->beginPlay();
        p->consumeRespawned();   // (arriving isn't a respawn: the scripts hear CharacterAdded once they've started)
    }
    m_running = true;
    m_traceStartTime = m_time;
    m_traceNextAt = m_time;
    m_traceSamples = 0;
    // Sounds marked "Autoplay" (e.g. background music) start with the game.
    m_scene->forEach([this](SceneNode* n) {
        if (!n->isSound() || !n->autoplay) return;
        glm::vec3 at = n->parent ? glm::vec3(n->parent->worldMatrix()[3]) : glm::vec3(0.0f);
        bool in3d = n->parent && n->parent->isPart();
        if (n->name != "Sound") Audio::caption(n->name + (n->looped ? " (playing)" : ""), in3d ? &at : nullptr);   // (captions)
        n->audioHandle = Audio::play(n->soundId, SoundMix::volume(*m_scene, n), n->pitch, n->looped, in3d ? &at : nullptr);
        SoundMix::apply(*m_scene, n, n->audioHandle);   // its effects and SoundGroup
    });
    // Animations played by scripts pose the character from how it was built
    // (not mid-step), and leave the walking arms and legs to the walk cycle.
    Anim::Animator& an = m_scene->animator();
    an.clear();
    an.restFor = [this](uint64_t rig) -> const Anim::RestPose* {
        Player* p = m_scene->player();
        if (p && p->rootId() == rig && !p->restPose().empty()) return &p->restPose();
        Npc* n = m_scene->npcs().find(rig);
        return n && !n->rest.empty() ? &n->rest : nullptr;
    };
    an.drivenElsewhere = [this](uint64_t rig, const SceneNode* part) {
        Player* p = m_scene->player();
        if (p && p->rootId() == rig) return p->drivesPart(part);
        return m_scene->npcs().find(rig) && Player::isLimb(part);
    };
    m_scene->water().begin(*m_scene);   // (everyone runs the waves; the host runs floating)
    // Character-shaped models become NPCs (before the scripts, so they can steer them).
    if (m_role != Role::Client) m_scene->npcs().begin(*m_scene);
    if (m_role != Role::Client) setupTools();   // before the scripts, so tools' scripts start with the rest
    // Who runs which scripts: a joined player runs the LocalScripts (the host runs the
    // Scripts for everyone); a game server machine runs only Scripts; otherwise both.
    using Mode = ScriptEngine::RunMode;
    m_scripts.setRunMode(m_role == Role::Client ? Mode::Client : m_scripts.noLocalPlayer() ? Mode::Server : Mode::All);
    if (m_role == Role::Client)
        if (Player* p = m_scene->player())   // (our copies of our tools: their LocalScripts hear this)
            p->onToolEquip = [this](uint64_t tool, bool equipped) {
                if (m_scripts.running()) m_scripts.fireTool(equipped ? SignalKind::Equipped : SignalKind::Unequipped, tool);
            };
    m_scripts.start();
}

// ---------------------------------------------------------------------------
// Tools
// ---------------------------------------------------------------------------

void GameSession::setupTools() {
    m_starterPack.clear();
    m_noPickupUntil.clear();
    m_toolDown = false;
    Player* p = m_runOnly ? nullptr : m_scene->player();
    // StarterPack tools are templates: everyone gets a copy each time they spawn.
    std::vector<SceneNode*> starters;
    m_scene->forEach([&](SceneNode* n) {
        const bool inStarterPack = n->parent && n->parent->name == "StarterPack" && m_scene->isServiceFolder(n->parent);
        if (n->isTool() && (n->starterTool || inStarterPack) && !m_scene->isCharacterPart(n)) starters.push_back(n);
    });
    for (SceneNode* t : starters)
        if (auto owned = m_scene->detach(t)) m_starterPack.push_back(std::move(owned));
    if (!p) return;
    p->onToolEquip = [this](uint64_t tool, bool equipped) {
        if (m_scripts.running()) m_scripts.fireTool(equipped ? SignalKind::Equipped : SignalKind::Unequipped, tool);
    };
    giveStarterTools();
    p->consumeRespawned();
}

void GameSession::giveStarterTools() {
    Player* p = m_scene->player();
    if (!p) return;
    for (const auto* pack : {&m_starterPack, &m_gear})
        for (const auto& tpl : *pack) {
            SceneNode* copy = m_scene->insert(Serializer::clone(*tpl));
            if (!p->give(copy)) { m_scene->removeNode(copy); continue; }
            m_scripts.runScriptsIn(copy);   // (does nothing before the scripts have started)
        }
}

void GameSession::addGear(std::unique_ptr<SceneNode> tool) {
    if (!m_running || m_role == Role::Client || !tool || !tool->isTool()) return;
    tool->starterTool = false;
    m_gear.push_back(std::move(tool));
    Player* p = m_scene->player();
    if (!p) return;
    SceneNode* copy = m_scene->insert(Serializer::clone(*m_gear.back()));
    if (!p->give(copy)) { m_scene->removeNode(copy); return; }
    m_scripts.runScriptsIn(copy);
}

void GameSession::pickUpTools(const std::vector<TouchEvent>& touches) {
    Player* p = m_scene->player();
    SceneNode* me = p ? p->root() : nullptr;
    if (!me || p->isDead()) return;
    for (const TouchEvent& t : touches) {
        SceneNode* part = m_scene->findById(t.partId);
        SceneNode* other = m_scene->findById(t.otherId);
        if (!part || !other || part->name != "Handle" || !part->parent || !part->parent->isTool()) continue;
        if (other != me && other->parent != me) continue;             // only your own character picks things up
        SceneNode* tool = part->parent;
        if (m_scene->isCharacterPart(tool)) continue;                  // someone's already got it
        if (auto it = m_noPickupUntil.find(tool->id); it != m_noPickupUntil.end() && m_time < it->second) continue;
        p->give(tool);
    }
}

void GameSession::reachCheckpoints(const std::vector<TouchEvent>& touches) {
    Player* p = m_scene->player();
    SceneNode* me = p ? p->root() : nullptr;
    if (!me || p->isDead()) return;
    for (const TouchEvent& t : touches) {
        SceneNode* part = m_scene->findById(t.partId);
        SceneNode* other = m_scene->findById(t.otherId);
        if (part && other && part->isSpawnLocation() && (other == me || other->parent == me))
            m_scripts.spawnTouched(me->id, part);   // (AllowTeamChangeOnTouch: onto its team)
        if (!part || !other || part->name != "Checkpoint" || p->checkpoint() == part->id) continue;
        if (other != me && other->parent != me) continue;
        p->setCheckpoint(part->id);
        glm::vec3 at(part->worldMatrix()[3]);
        Audio::play("coin", 0.5f, 1.4f, false, &at);
        if (m_scripts.gui().messageTime <= 0.0f) {   // don't talk over the game's own messages
            m_scripts.gui().message = "Checkpoint!";
            m_scripts.gui().messageTime = 1.5f;
        }
    }
}

void GameSession::selectToolSlot(int slot) {
    if (!m_running) return;
    Player* p = m_scene->player();
    if (!p || p->isDead()) return;
    if (m_role == Role::Client) {   // the host has the real tools: ask it (it sends back what we hold)
        auto list = p->tools();
        if (slot < 0 || slot >= (int)list.size()) return;
        SceneNode* t = list[(size_t)slot];
        if (onToolRequest) onToolRequest("equip", t == p->equippedTool() ? 0 : t->id, false);
        return;
    }
    p->toggleSlot(slot);
}

void GameSession::dropTool() {
    if (!m_running) return;
    Player* p = m_scene->player();
    if (!p) return;
    if (m_role == Role::Client) {
        if (SceneNode* t = p->equippedTool(); t && t->canBeDropped && onToolRequest) onToolRequest("drop", t->id, false);
        return;
    }
    if (SceneNode* t = p->drop()) m_noPickupUntil[t->id] = m_time + 2.0;
}

// ---------------------------------------------------------------------------
// People who joined your game: their tools live on their character here, so the
// tools' scripts run here like everyone else's (tool.Parent is their character).
// ---------------------------------------------------------------------------

std::vector<SceneNode*> GameSession::joinerTools(uint64_t rig) {
    std::vector<SceneNode*> out;
    RemoteCharacter* rc = m_scene->findRemote(rig);
    SceneNode* r = m_scene->findById(rig);
    if (!rc || !r) return out;
    Player::syncSlotList(*m_scene, rc->toolSlots, r);
    for (uint64_t id : rc->toolSlots) if (SceneNode* t = m_scene->findById(id)) out.push_back(t);
    return out;
}

bool GameSession::giveTo(uint64_t rig, SceneNode* tool) {
    SceneNode* r = m_scene->findById(rig);
    if (!r || !tool || !tool->isTool()) return false;
    SceneNode* bag = Player::backpackOf(*m_scene, r);
    if (!bag || tool->parent == bag) return false;
    auto owned = m_scene->detach(tool);
    if (!owned) return false;
    owned->transform = Transform{};
    bag->addChild(std::move(owned));
    m_scene->markDirty();
    joinerTools(rig);
    return true;
}

void GameSession::joinerArrived(uint64_t rig) {
    if (!m_running || m_role == Role::Client) return;
    for (const auto& tpl : m_starterPack) {   // (not your gear: that's yours)
        SceneNode* copy = m_scene->insert(Serializer::clone(*tpl));
        if (!giveTo(rig, copy)) { m_scene->removeNode(copy); continue; }
        m_scripts.runScriptsIn(copy);
    }
}

void GameSession::joinerRespawned(uint64_t rig) {
    if (!m_running || m_role == Role::Client) return;
    m_scripts.fireCharacter(false, rig);   // Player.CharacterRemoving (then CharacterAdded, below)
    for (SceneNode* t : joinerTools(rig)) {
        m_scripts.stopScripts(t);
        m_scene->removeNode(t);
    }
    if (RemoteCharacter* rc = m_scene->findRemote(rig)) rc->toolSlots.clear();
    joinerArrived(rig);
    m_scripts.fireCharacter(true, rig);
}

void GameSession::joinerEquip(uint64_t rig, uint64_t toolId) {
    RemoteCharacter* rc = m_scene->findRemote(rig);
    SceneNode* r = m_scene->findById(rig);
    if (!m_running || m_role == Role::Client || !rc || !r || !rc->alive) return;
    Player::equipOn(*m_scene, r, toolId, [this](uint64_t id, bool on) {
        if (m_scripts.running()) m_scripts.fireTool(on ? SignalKind::Equipped : SignalKind::Unequipped, id);
    });
}

void GameSession::joinerDrop(uint64_t rig) {
    SceneNode* r = m_scene->findById(rig);
    SceneNode* held = Player::heldTool(r);
    if (!m_running || m_role == Role::Client || !held || !held->canBeDropped) return;
    const uint64_t id = held->id;
    if (SceneNode* t = Player::layDown(*m_scene, r)) m_noPickupUntil[t->id] = m_time + 2.0;
    if (m_scripts.running()) m_scripts.fireTool(SignalKind::Unequipped, id);
    joinerTools(rig);
}

void GameSession::joinerUse(uint64_t rig, bool down) {
    RemoteCharacter* rc = m_scene->findRemote(rig);
    SceneNode* t = Player::heldTool(m_scene->findById(rig));
    if (!m_running || m_role == Role::Client || !rc || !t || !m_scripts.running()) return;
    if (down && (!t->enabled || !rc->alive)) return;
    m_scripts.fireTool(down ? SignalKind::Activated : SignalKind::Deactivated, t->id);
}

void GameSession::joinerTouched(uint64_t rig, uint64_t partId) {
    RemoteCharacter* rc = m_scene->findRemote(rig);
    SceneNode* part = m_scene->findById(partId);
    if (!m_running || m_role == Role::Client || !rc || !rc->alive || !part) return;
    if (part->isSpawnLocation()) m_scripts.spawnTouched(rig, part);   // (AllowTeamChangeOnTouch)
    if (part->name != "Handle" || !part->parent || !part->parent->isTool()) return;
    SceneNode* tool = part->parent;
    if (m_scene->isCharacterPart(tool)) return;   // someone's already got it
    if (auto it = m_noPickupUntil.find(tool->id); it != m_noPickupUntil.end() && m_time < it->second) return;
    giveTo(rig, tool);
}

void GameSession::holdTools() {
    // Everyone else's held tool follows their hand (their arm moves with their pose).
    for (const RemoteCharacter& rc : m_scene->remotes())
        if (SceneNode* r = m_scene->findById(rc.rootId))
            if (SceneNode* t = Player::heldTool(r)) Player::placeInHand(r, t);
}

void GameSession::stop() {
    GameGui::setPrivateRoot(nullptr);   // (our PlayerGui goes with the scripts)
    Videos::stopAll();
    m_scripts.stop();
    m_scene->npcs().end();
    m_scene->water().end();
    m_scene->animator().clear();
    if (Player* p = m_scene->player()) { p->onToolEquip = nullptr; p->onRespawning = nullptr; }
    m_starterPack.clear();
    m_gear.clear();
    Audio::stopAll();
    m_acoustics.reset();
    m_fire.clear();
    if (m_tornadoSound) Audio::stop(m_tornadoSound);
    if (m_downburstSound) Audio::stop(m_downburstSound);
    if (m_quakeSound) Audio::stop(m_quakeSound);
    m_tornadoSound = m_downburstSound = m_quakeSound = 0;
    m_scene->storms() = Storms::State{};   // (no tornado left standing when the game stops)
    Disasters::reset(*m_scene);            // (nor a disaster; Studio spawners go off again next Play)
    m_tracks.clear();
    if (Player* p = m_scene->player()) p->endPlay();
    m_physics.reset();
    m_scene->particles().clear();
    m_scene->blasts().clear();
    SoftTissue::clear();   // (dents, cloth and broken pieces only live while playing)
    Cloth::clearAll();
    SoftBody::clearAll();
    Shatter::clear();
    LipSync::clear();
    m_scene->camera() = ScriptCamera{};
    if (m_inputTrace.is_open()) {
        m_inputTrace.flush();
        m_inputTrace.close();
    }
    m_running = false;
    m_hoverDetector = 0;
    m_drag = DragDetectors::Drag{};
}

void GameSession::updateOwnership() {
    m_owned.clear();
    // A joined player stopped moving a part: it's ours to simulate again (woken up, so it
    // doesn't hang in the air if they let go of it there).
    for (auto it = m_joinerOwned.begin(); it != m_joinerOwned.end();) {
        if (m_time - it->second < kOwnLapse) { ++it; continue; }
        if (SceneNode* n = m_scene->findById(it->first)) n->sleepTime = 0.0f;
        it = m_joinerOwned.erase(it);
    }
    if (m_role != Role::Client) return;
    Player* p = m_runOnly ? nullptr : m_scene->player();
    if (!p || p->isDead() || !p->seatId()) return;
    SceneNode* seat = m_scene->findById(p->seatId());
    if (!seat || !Vehicles::isVehicleSeat(seat) || m_scene->vehicles().driver(seat->id) != p->rootId()) return;
    for (SceneNode* n : Vehicles::movingParts(seat)) m_owned.insert(n->id);
}

void GameSession::update(float dt, float cameraYaw, bool acceptInput, float swimLook) {
    GameGui::setPrivateRoot(m_running ? m_scripts.localPlayerGui() : nullptr);   // our player.PlayerGui is on our screen
    if (!m_running) return;
    dt = std::min(dt, 1.0f / 30.0f);   // big hitches would let things tunnel

    const bool client = m_role == Role::Client;
    m_time += dt;

    // 1. Scripts: wake up waits, keyboard events (bound actions first), Heartbeat.
    { FrameProfile::Scope prof("game: scripts"); m_scripts.update(dt); }   // (a joined player's LocalScripts)
    if (m_scripts.takeTestClick()) click(0);   // (tests: a pretend click in the game view)

    // 2. Physics for loose (unanchored) parts (the host does this for everyone),
    // after the VehicleSeats have spun their wheels.
    // Network ownership: a joined player driving a car moves that car here, on their
    // own computer (no waiting for the host); the host leaves it alone meanwhile.
    updateOwnership();
    const bool ownCar = client && !m_owned.empty();
    { FrameProfile::Scope prof("game: vehicles"); m_scene->vehicles().update(*m_scene, dt, !client || ownCar); }
    m_physics.gather(*m_scene);
    if (!client || ownCar) {
        FrameProfile::Scope prof("game: part physics");
        if (ownCar) m_physics.mayMove = [this](const SceneNode* n) { return m_owned.count(n->id) > 0; };
        else if (!m_joinerOwned.empty()) m_physics.mayMove = [this](const SceneNode* n) { return !joinerMoving(n->id); };
        else m_physics.mayMove = nullptr;
        std::vector<uint64_t> fallen;
        m_physics.stepParts(*m_scene, dt, fallen);
        m_physics.mayMove = nullptr;
        if (!client)   // (a joined player's computer never deletes things; the host does)
            for (uint64_t id : fallen)
                if (SceneNode* n = m_scene->findById(id)) m_scene->removeNode(n);
        // Knocks and crashes: the sound of what hit what (every computer plays its own).
        Impacts::play(*m_scene, m_physics.knocks, m_physics.smashes);
        m_tracks.update(*m_scene, dt);   // tyre tracks and skid marks (Tracks.h)
        // Breakable things hit hard enough break into pieces (the host does it; the
        // pieces are ordinary parts everyone gets).
        if (!client && !m_physics.smashes.empty()) {
            for (const Physics::Smash& x : m_physics.smashes)
                if (SceneNode* n = m_scene->findById(x.id))
                    Shatter::breakPart(*m_scene, n, x.at, std::clamp(x.speed / std::max(1.0f, Shatter::breakSpeed(*n)) * 0.5f, 0.2f, 1.5f));
            m_physics.smashes.clear();
            fallen.push_back(0);   // (re-gather below: the pieces are new bodies)
        }
        if (!fallen.empty() && !client) m_physics.gather(*m_scene);
    }

    // 3. The character, driven by WASD / Space relative to the camera.
    if (Player* p = m_runOnly ? nullptr : m_scene->player()) {
        glm::vec3 move(0.0f);
        bool jump = false, dive = false;
        // A key a script's bound action sank (ContextActionService) isn't the game's.
        auto down = [this](ImGuiKey k) { return ImGui::IsKeyDown(k) && !m_scripts.inputSunk(k); };
        auto pressed = [this](ImGuiKey k) { return ImGui::IsKeyPressed(k, false) && !m_scripts.inputSunk(k); };
        if (acceptInput && !ImGui::GetIO().WantTextInput) {
            float yaw = glm::radians(cameraYaw);
            glm::vec3 fwd   = glm::normalize(glm::vec3(-std::cos(yaw), 0.0f, -std::sin(yaw)));
            glm::vec3 right = glm::vec3(-fwd.z, 0.0f, fwd.x);
            if (down(KeyBinds::key(KeyBinds::Forward)) || down(ImGuiKey_UpArrow))  move += fwd;
            if (down(KeyBinds::key(KeyBinds::Back)) || down(ImGuiKey_DownArrow))   move -= fwd;
            if (down(KeyBinds::key(KeyBinds::Right)) || down(ImGuiKey_RightArrow)) move += right;
            if (down(KeyBinds::key(KeyBinds::Left)) || down(ImGuiKey_LeftArrow))   move -= right;
            jump = down(KeyBinds::key(KeyBinds::Jump));   // (Settings > Change keys can move these)
            dive = down(KeyBinds::key(KeyBinds::Dive)) || down(ImGuiKey_LeftCtrl);
            // Touch thumbstick: partly pushed = walk slower.
            move += right * m_touchMove.x + fwd * m_touchMove.y;
            jump = jump || m_touchJump;
            // A controller: left stick walks (partly pushed = slower), A jumps, LT dives.
            if (Pad::connected()) {
                const glm::vec2 ls = Pad::leftStick();
                move += right * ls.x + fwd * ls.y;
                jump = jump || down(ImGuiKey_GamepadFaceDown);
                dive = dive || (Pad::leftTrigger() > 0.5f && !m_scripts.inputSunk(ImGuiKey_GamepadL2));
            }
        }
        // Sitting in a VehicleSeat: the same keys drive it (W/S = Throttle, A/D = Steer).
        // (Not listening to keys, e.g. typing in chat: the keys lapse and it slows down.)
        SceneNode* seat = p->seatId() ? m_scene->findById(p->seatId()) : nullptr;
        if (seat && Vehicles::isVehicleSeat(seat) && acceptInput && !ImGui::GetIO().WantTextInput) {
            float throttle = (down(KeyBinds::key(KeyBinds::Forward)) || down(ImGuiKey_UpArrow) ? 1.0f : 0.0f) - (down(KeyBinds::key(KeyBinds::Back)) || down(ImGuiKey_DownArrow) ? 1.0f : 0.0f);
            float steer = (down(KeyBinds::key(KeyBinds::Right)) || down(ImGuiKey_RightArrow) ? 1.0f : 0.0f) - (down(KeyBinds::key(KeyBinds::Left)) || down(ImGuiKey_LeftArrow) ? 1.0f : 0.0f);
            throttle += m_touchMove.y;
            steer += m_touchMove.x;
            if (Pad::connected()) { throttle += Pad::leftStick().y; steer += Pad::leftStick().x; }
            m_scene->vehicles().drive(seat->id, p->rootId(), throttle, steer);
        }
        // Tools: 1-9 and 0 pick the ten hotbar slots; extras live in the backpack. Backspace drops the held one.
        // (Not when the game turned the Backpack off: SetCoreGuiEnabled(Backpack, false), like Roblox.)
        if (acceptInput && !ImGui::GetIO().WantTextInput && m_scene->coreGui().enabled("Backpack")) {
            for (int i = 0; i < 9; ++i)
                if (pressed((ImGuiKey)(ImGuiKey_1 + i))) selectToolSlot(i);
            if (pressed(ImGuiKey_0)) selectToolSlot(9);
            if (pressed(ImGuiKey_Backspace)) dropTool();
            // A controller: RB / LB pick the next / last tool, B puts it away, RT uses it.
            if (Pad::connected() && !p->isDead()) {
                const auto tools = p->tools();
                int held = -1;
                for (size_t i = 0; i < tools.size(); ++i) if (tools[i] == p->equippedTool()) held = (int)i;
                const int n = (int)tools.size();
                if (n && pressed(ImGuiKey_GamepadR1)) selectToolSlot(held < 0 ? 0 : (held + 1) % n);
                if (n && pressed(ImGuiKey_GamepadL1)) selectToolSlot(held < 0 ? n - 1 : (held + n - 1) % n);
                if (held >= 0 && pressed(ImGuiKey_GamepadFaceRight)) selectToolSlot(held);
                const bool trigger = Pad::rightTrigger() > 0.5f && !m_scripts.inputSunk(ImGuiKey_GamepadR2);
                if (trigger && !m_padTrigger) useTool();
                m_padTrigger = trigger;
            }
        }
        if (m_toolDown && !ImGui::IsMouseDown(ImGuiMouseButton_Left) && !m_padTrigger) {
            m_toolDown = false;
            if (SceneNode* t = p->equippedTool()) {
                if (client && onToolRequest) onToolRequest("use", t->id, false);
                m_scripts.fireTool(SignalKind::Deactivated, t->id);
            }
        }
        // Keep a compact, sampled trace of the effective character controls for Studio's
        // session bundle. This is diagnostic data, not a deterministic replay recording.
        if (m_inputTrace.is_open() && m_time >= m_traceNextAt && m_traceSamples < 50000) {
            const SceneNode* held = p->equippedTool();
            const nlohmann::json sample = {
                {"type", "input"},
                {"sample", m_traceSamples},
                {"elapsed_seconds", std::max(0.0, m_time - m_traceStartTime)},
                {"dt", dt},
                {"camera_yaw", cameraYaw},
                {"accept_input", acceptInput && !ImGui::GetIO().WantTextInput},
                {"move", {move.x, move.y, move.z}},
                {"jump", jump},
                {"dive", dive},
                {"swim_look", acceptInput ? swimLook : 0.0f},
                {"touch_move", {m_touchMove.x, m_touchMove.y}},
                {"touch_jump", m_touchJump},
                {"equipped_tool", held ? held->id : uint64_t(0)},
                {"tool_down", m_toolDown},
                {"controller_connected", Pad::connected()}
            };
            m_inputTrace << sample.dump() << '\n';
            ++m_traceSamples;
            m_traceNextAt = m_time + 0.05;
            if (m_traceSamples % 20 == 0) m_inputTrace.flush();
        } else if (m_inputTrace.is_open() && m_traceSamples >= 50000) {
            m_inputTrace << nlohmann::json{{"type", "truncated"}, {"reason", "sample_limit"}, {"limit", 50000}}.dump() << '\n';
            m_inputTrace.flush();
            m_inputTrace.close();
        }
        p->setSwimInput(acceptInput ? swimLook : 0.0f, dive);
        { FrameProfile::Scope prof("game: character"); p->update(dt, move, jump, m_physics); }
        if (p->isDead()) m_scene->animator().stopRig(p->rootId(), false, *m_scene);   // the body falls apart instead
        if (p->consumeDied()) m_scripts.fireDied(p->rootId());
        if (p->consumeRespawned()) {
            if (!client) {
                // Like Roblox: you come back with just the StarterPack tools.
                for (SceneNode* t : p->tools()) m_scripts.stopScripts(t);
                p->clearTools();
                giveStarterTools();
            }
            m_scripts.fireCharacter(true, p->rootId());   // Player.CharacterAdded
        }
    }

    // NPCs walk where their scripts sent them (the host moves them for everyone).
    if (!client) {
        NpcSystem& npcs = m_scene->npcs();
        { FrameProfile::Scope prof("game: NPCs walking"); npcs.update(dt, *m_scene, m_physics); }
        for (uint64_t id : npcs.died) {
            m_scene->animator().stopRig(id, false, *m_scene);
            m_scripts.fireDied(id);
        }
        for (auto [id, reached] : npcs.finished) m_scripts.fireMoveToFinished(id, reached);
        npcs.died.clear();
        npcs.finished.clear();
    }

    holdTools();

    // Waves, ripples and splashes.
    { FrameProfile::Scope prof("game: water"); m_scene->water().update(dt, *m_scene); }

    // Animations (after the character has walked, so they win where they pose).
    {
        FrameProfile::Scope prof("game: animations and joints");
        m_scene->animator().update(dt, *m_scene);
        // Weld / Motor6D: parts follow the part they're joined to (and scripts posing limbs).
        LegacyJoints::update(*m_scene, dt);
        // IKControls: limbs reach for things and heads look at them, on top of the animation.
        IkControls::apply(*m_scene, dt);
    }
    if (!client) m_scripts.fireAnimationEvents();
    else m_scene->animator().events.clear();
    {   // VideoFrames play on every computer (their events go to the scripts here)
        FrameProfile::Scope prof("game: videos");
        Videos::update(*m_scene, dt, [this](uint64_t id, Videos::Event e) {
            static const SignalKind kinds[] = {SignalKind::VideoLoaded, SignalKind::VideoPlayed, SignalKind::VideoPaused,
                                               SignalKind::VideoEnded, SignalKind::VideoDidLoop};
            if (m_scripts.running()) m_scripts.fireGui(kinds[(int)e], id);
        });
    }

    // Sounds inside moving parts follow them.
    {
        FrameProfile::Scope prof("game: sounds");
        m_scene->forEachOfKind(NodeKind::Sound, [](SceneNode* n) {
            if (n->isSound() && n->audioHandle && n->parent && n->parent->isPart())
                Audio::setPosition(n->audioHandle, glm::vec3(n->parent->worldMatrix()[3]));
        });
        // SoundGroup volumes and sound effects (scripts may have changed them).
        SoundMix::update(*m_scene);
        // Walls muffle, rooms echo, fast things bend in pitch (Acoustics.h).
        m_acoustics.update(*m_scene, dt, Audio::listenerPosition());
        // Fires crackle, and (workspace.FireSpread) spread to wood and cloth (FireSpread.h).
        m_fire.update(*m_scene, dt, !client, Audio::listenerPosition());
        // Supercells, tornadoes and downbursts: the host decides, everyone follows (Storms.h).
        if (!client) Storms::simulate(*m_scene, dt);
        Storms::follow(*m_scene, dt);
        // Natural disasters games start (Disasters.h): the host decides who's hit, everyone sees them.
        Disasters::update(*m_scene, dt, !client);
        // Their roar: louder the stronger it is, coming from where it is.
        auto roar = [&](int& handle, float amount, const glm::vec3& at, float pitch) {
            if (amount <= 0.02f) {
                if (handle) { Audio::stop(handle); handle = 0; }
                return;
            }
            const float volume = std::clamp(amount, 0.0f, 1.0f);
            if (!handle || !Audio::isPlaying(handle)) handle = Audio::play("storm_wind", volume, pitch, true, &at);
            else { Audio::setVolume(handle, volume); Audio::setPosition(handle, at); }
        };
        const Storms::State& storm = m_scene->storms();
        {   // (the nearest tornado: the weather's, or one a script started)
            float amount = storm.tornado / 3.0f + (storm.tornado > 0.0f ? 0.25f : 0.0f);
            glm::vec3 at = storm.tornadoPos;
            float best = storm.tornado > 0.0f ? glm::length(storm.tornadoPos - Audio::listenerPosition()) : 1e9f;
            for (const Disasters::Disaster& d : m_scene->disasters().list) {
                if (d.kind != Disasters::Kind::Tornado || d.fade <= 0.0f) continue;
                const float dist = glm::length(d.pos - Audio::listenerPosition());
                if (dist < best) { best = dist; at = d.pos; amount = (std::max(0.5f, d.strength) / 3.0f + 0.25f) * d.fade; }
            }
            roar(m_tornadoSound, amount, at + glm::vec3(0.0f, 12.0f, 0.0f), 0.62f);
        }
        const float quakeHere = storm.quake + Disasters::quakeAt(*m_scene, Audio::listenerPosition());
        if (quakeHere > 0.02f) {
            const glm::vec3 ears = Audio::listenerPosition();
            const float volume = std::clamp(0.25f + quakeHere * 1.2f, 0.0f, 1.0f);
            if (!m_quakeSound || !Audio::isPlaying(m_quakeSound)) m_quakeSound = Audio::play("quake_rumble", volume, 0.9f, true, &ears);
            else { Audio::setVolume(m_quakeSound, volume); Audio::setPosition(m_quakeSound, ears); }
        } else if (m_quakeSound) { Audio::stop(m_quakeSound); m_quakeSound = 0; }
        roar(m_downburstSound, storm.downburst * 0.8f, storm.downburstPos + glm::vec3(0.0f, 8.0f, 0.0f), 0.85f);
    }

    // Blood, oil, sparks, smoke...
    const WorldSettings& ws = m_scene->world();
    m_scene->particles().setBlood(ws.bloodColor, ws.bloodAmount, ws.bloodStay);
    // Liquid blood: part of every spurt also runs as real (thick) liquid.
    if (ws.liquidBlood) {
        Scene* scene = m_scene;
        m_scene->particles().setLiquidSink([scene](GoreKind kind, const glm::vec3& p, const glm::vec3& v) {
            Liquid& liquid = scene->water().liquid();
            const int fluid = liquid.goreFluid(kind == GoreKind::Oil);
            if (fluid > 0) liquid.spray(p, v, fluid);
        });
    } else {
        m_scene->particles().setLiquidSink(nullptr);
    }
    // Blood that gets into a pool hangs there as a cloud.
    {
        Scene* scene = m_scene;
        m_scene->particles().setWaterSink([scene](const glm::vec3& p, const glm::vec3& color, float amount) {
            WaterSystem& water = scene->water();
            if (!water.dye(p, color, amount, 0.9f + amount)) return false;
            water.drop(p, 8.0f);   // (a tiny ring where it went in)
            return true;
        });
    }
    // Open arteries: heartbeats spurt, health drains (the host decides; see Artery.h).
    if (!client) Artery::update(*m_scene, dt);
    { FrameProfile::Scope prof("game: particles"); m_scene->particles().update(dt, m_scene->world().fluidGravity(), m_physics); }
    m_scene->particles().follow(*m_scene);   // blood stains move with the bodies they're on
    SoftTissue::update(*m_scene, dt);         // dents spring back out
    SoftBody::update(*m_scene, dt, m_physics.knocks, !client);   // Soft parts squash, wobble and tear (SoftBody.h)
    Shatter::update(*m_scene, dt);            // broken pieces fade away after a while
    // Mouths move with what characters say (sounds in them, voice chat, or MouthOpen).
    if (!Mesh::headless) LipSync::update(*m_scene, dt, [](const std::string& name) { return Voice::level(name); });
    // ParticleEmitters, Fire, Smoke, Sparkles: every screen makes its own (a game server
    // with no screen doesn't bother).
    if (!Mesh::headless) { FrameProfile::Scope prof("game: particle emitters"); m_scene->particles().runEmitters(*m_scene, dt); }
    m_scene->blasts().update(dt, *m_scene, m_physics);   // explosions (the host pushes things; everyone sees them)

    // 4. Touched events (after everything has moved).
    std::vector<TouchEvent> touches, ended;
    { FrameProfile::Scope prof("game: touches"); m_physics.collectTouches(*m_scene, touches, &ended); }
    // CanTouch off on either part: no Touched / TouchEnded (like Roblox), and no picking up
    // tools or reaching checkpoints with it either.
    auto untouchable = [this](const TouchEvent& t) {
        const SceneNode* a = m_scene->findById(t.partId);
        const SceneNode* b = m_scene->findById(t.otherId);
        return (a && !a->canTouch) || (b && !b->canTouch);
    };
    touches.erase(std::remove_if(touches.begin(), touches.end(), untouchable), touches.end());
    ended.erase(std::remove_if(ended.begin(), ended.end(), untouchable), ended.end());
    if (client) {
        // Only our own character's touches matter here: the host's scripts hear about
        // them, and so do our LocalScripts.
        Player* p = m_scene->player();
        for (const TouchEvent& t : touches) {
            SceneNode* limb = m_scene->findById(t.otherId);
            if (!p || !limb || !limb->parent || limb->parent->id != p->rootId()) continue;
            if (onTouch) onTouch(t.partId, limb->name);
            if (m_scripts.running()) m_scripts.fireTouched(t.partId, t.otherId);
        }
        for (const TouchEvent& t : ended) {
            SceneNode* limb = m_scene->findById(t.otherId);
            if (!p || !limb || !limb->parent || limb->parent->id != p->rootId()) continue;
            if (onTouchEnded) onTouchEnded(t.partId, limb->name);
            if (m_scripts.running()) m_scripts.fireTouchEnded(t.partId, t.otherId);
        }
        return;
    }
    for (const TouchEvent& t : touches) {
        if (!m_scripts.running()) break;
        m_scripts.fireTouched(t.partId, t.otherId);
    }
    for (const TouchEvent& t : ended) {
        if (!m_scripts.running()) break;
        if (m_scene->findById(t.partId) && m_scene->findById(t.otherId)) m_scripts.fireTouchEnded(t.partId, t.otherId);
    }
    pickUpTools(touches);
    reachCheckpoints(touches);
}

void GameSession::guiEvents(const std::vector<GameGui::Event>& events) {
    if (!m_running) return;
    for (const GameGui::Event& e : events) {
        if (m_role == Role::Client) {   // the host's scripts hear about clicks and typing (and our LocalScripts, below)
            if (e.kind == GameGui::EventKind::Click && onGuiClick) onGuiClick(e.id);
            if (e.kind == GameGui::EventKind::FocusLost && onGuiText)
                if (SceneNode* box = m_scripts.resolve(e.id)) onGuiText(e.id, box->gui.text, e.enter);
            if (onPrompt) {
                if (e.kind == GameGui::EventKind::PromptTriggered)    onPrompt(e.id, "t");
                if (e.kind == GameGui::EventKind::PromptTriggerEnded) onPrompt(e.id, "te");
                if (e.kind == GameGui::EventKind::PromptHoldBegan)    onPrompt(e.id, "hb");
                if (e.kind == GameGui::EventKind::PromptHoldEnded)    onPrompt(e.id, "he");
            }
        }
        switch (e.kind) {
            case GameGui::EventKind::Click:       m_scripts.fireGui(SignalKind::GuiClick, e.id); break;
            case GameGui::EventKind::Down:        m_scripts.fireGui(SignalKind::GuiDown, e.id); break;
            case GameGui::EventKind::Up:          m_scripts.fireGui(SignalKind::GuiUp, e.id); break;
            case GameGui::EventKind::Enter:       m_scripts.fireGui(SignalKind::GuiEnter, e.id); break;
            case GameGui::EventKind::Leave:       m_scripts.fireGui(SignalKind::GuiLeave, e.id); break;
            case GameGui::EventKind::Focused:     m_scripts.fireGui(SignalKind::GuiFocused, e.id); break;
            case GameGui::EventKind::FocusLost:   m_scripts.fireFocusLost(e.id, e.enter); break;
            case GameGui::EventKind::TextChanged: m_scripts.firePropertyChanged(e.id, "Text"); break;
            case GameGui::EventKind::PromptShown:        m_scripts.firePrompt(SignalKind::PromptShown, e.id); break;
            case GameGui::EventKind::PromptHidden:       m_scripts.firePrompt(SignalKind::PromptHidden, e.id); break;
            case GameGui::EventKind::PromptHoldBegan:    m_scripts.firePrompt(SignalKind::PromptHoldBegan, e.id); break;
            case GameGui::EventKind::PromptHoldEnded:    m_scripts.firePrompt(SignalKind::PromptHoldEnded, e.id); break;
            case GameGui::EventKind::PromptTriggered:    m_scripts.firePrompt(SignalKind::PromptTriggered, e.id); break;
            case GameGui::EventKind::PromptTriggerEnded: m_scripts.firePrompt(SignalKind::PromptTriggerEnded, e.id); break;
        }
    }
}

// The ClickDetector this part belongs to, if our character is close enough to click it.
// Like Roblox, not while holding a tool (the click is the tool's).
SceneNode* GameSession::reachableDetector(uint64_t partId) {
    SceneNode* part = partId ? m_scene->findById(partId) : nullptr;
    SceneNode* d = ClickDetectors::find(*m_scene, part);
    if (!d || d->click.range <= 0.0f) return nullptr;
    if (Player* p = m_runOnly ? nullptr : m_scene->player()) {
        if (p->isDead() || !p->root() || p->equippedTool()) return nullptr;
        if (ClickDetectors::distanceToPart(part, p->position()) > d->click.range) return nullptr;
    }
    return d;
}

// Here (our LocalScripts; and the game's Scripts when they run here) and, when we've
// joined someone's game, the host (its Scripts).
void GameSession::fireDetector(SignalKind kind, const char* what, uint64_t detector) {
    if (m_role == Role::Client && onClickDetector) onClickDetector(detector, what);
    m_scripts.fireClickDetector(kind, detector);
}

bool GameSession::hoverPart(uint64_t partId, std::string* cursor) {
    SceneNode* d = m_running ? reachableDetector(partId) : nullptr;
    const uint64_t now = d ? d->id : 0;
    if (now != m_hoverDetector) {
        if (m_hoverDetector && m_scene->findById(m_hoverDetector))
            fireDetector(SignalKind::ClickHoverLeave, "hl", m_hoverDetector);
        m_hoverDetector = now;
        if (now) fireDetector(SignalKind::ClickHoverEnter, "he", now);
    }
    if (cursor) *cursor = d ? d->click.cursor : std::string();
    return d != nullptr;
}

void GameSession::mouseDown(int button) {
    // ContextActionService / UserInputService hear MouseButton2 / 3 (MouseButton1 comes with click()).
    if (m_running) m_scripts.mouseButton(button, true, LuaApi::mouseOnGame());
}

void GameSession::rightClick(uint64_t partId) {
    if (!m_running) return;
    if (SceneNode* d = reachableDetector(partId)) fireDetector(SignalKind::ClickRightClick, "r", d->id);
}

bool GameSession::clickDetector(uint64_t partId) {
    if (!m_running) return false;
    SceneNode* d = reachableDetector(partId);
    if (d) fireDetector(SignalKind::ClickMouseClick, "c", d->id);
    return d != nullptr;
}

bool GameSession::dragBegin(uint64_t partId, const glm::vec3& hit, const glm::vec3& camForward) {
    if (!m_running) return false;
    if (m_drag.active()) dragEnd();
    SceneNode* d = reachableDetector(partId);
    if (!d || !DragDetectors::begin(*m_scene, d, hit, camForward, m_drag)) return false;
    if (m_role == Role::Client && onDrag) onDrag(d->id, "s", hit, camForward);
    m_scripts.fireClickDetector(SignalKind::DragStart, d->id);
    return true;
}

void GameSession::dragMove(const glm::vec3& ro, const glm::vec3& rd) {
    if (!m_drag.active()) return;
    const uint64_t id = m_drag.detector;
    if (!DragDetectors::move(*m_scene, m_drag, ro, rd, 1.0f / 60.0f)) { dragEnd(); return; }
    // Walked away from it (or died): let go.
    SceneNode* d = m_scene->findById(id);
    Player* p = m_runOnly ? nullptr : m_scene->player();
    if (p && (p->isDead() || !p->root() || !d || ClickDetectors::distance(d, p->position()) > d->click.range * 2.0f + 10.0f)) {
        dragEnd();
        return;
    }
    if (m_role == Role::Client && onDrag && m_time - m_dragSent >= 0.05) { m_dragSent = m_time; onDrag(id, "m", ro, rd); }
    m_scripts.fireClickDetector(SignalKind::DragContinue, id);
}

void GameSession::dragEnd() {
    if (!m_drag.active()) return;
    const uint64_t id = m_drag.detector;
    DragDetectors::end(*m_scene, m_drag, 1.0f / 60.0f);
    if (m_role == Role::Client && onDrag) onDrag(id, "e", glm::vec3(0.0f), glm::vec3(0.0f));
    if (m_scene->findById(id)) m_scripts.fireClickDetector(SignalKind::DragEnd, id);
}

void GameSession::click(uint64_t partId) {
    if (!m_running) return;
    // MouseButton1: bound actions (ContextActionService), then UserInputService.InputBegan.
    // An action that sinks it keeps the held tool from being used.
    const bool sunk = m_scripts.pointerDown(true, LuaApi::mouseOnGame());
    clickDetector(partId);
    if (m_role == Role::Client) {
        if (onClick && partId) onClick(partId);
        if (partId) m_scripts.fireClicked(partId);   // (our LocalScripts)
        // Holding a tool: swing here, and the host fires tool.Activated (and so do we, for its LocalScripts).
        if (!sunk) useTool();
        return;
    }
    m_scripts.fireClicked(partId);
    if (!sunk) useTool();   // holding a tool: clicking uses it (tool.Activated), like Roblox
}

void GameSession::useTool() {
    Player* p = m_runOnly ? nullptr : m_scene->player();
    SceneNode* t = p ? p->equippedTool() : nullptr;
    if (!m_running || !t || !t->enabled || p->isDead()) return;
    if (m_role == Role::Client && onToolRequest) onToolRequest("use", t->id, true);   // the host fires it for everyone
    m_scripts.fireTool(SignalKind::Activated, t->id);
    p->swingTool();
    m_toolDown = true;
}
