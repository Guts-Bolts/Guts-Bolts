// Studio's AI testing a game like a player would (the tools AI apps asked for while
// building "Football Frenzy"):
//   playtest_input  press / hold keys (W for 2 seconds, E), click the game's buttons, list what's on screen
//   camera          where Studio's camera is; move it, or point it at something
//   screenshot      with the game's UI on it (as a player sees it), or from any angle
//   run_lua         on the server or the player's side, and waiting for prints from code that waits
//   save_game       File > Save / Save As
// Things that take time (a key held for 2 seconds, prints after task.wait, a picture of the
// next drawn frame) answer through AiToolResult::wait: MCP calls answer when it's done.
#include "Editor.h"
#include "panels/ViewportPanel.h"
#include "../game/GameSession.h"
#include "../game/GameGui.h"
#include "../scene/Scene.h"
#include "../scene/SceneNode.h"
#include "../scene/Player.h"
#include "../core/Log.h"
#include "../core/Paths.h"
#include <GL/glew.h>
#include <GLFW/glfw3.h>
#include <imgui.h>
#include <stb_image_write.h>   // (its code is in renderer/Textures.cpp)
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <string>
#include <vector>

using json = nlohmann::json;

namespace {

double nowSec() {
    using namespace std::chrono;
    return duration<double>(steady_clock::now().time_since_epoch()).count();
}

std::string lower(std::string s) {
    for (char& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}

// A key by its Roblox Enum.KeyCode name (W, Space, LeftShift, Return, One...) or a plain one ("shift", "1", "enter").
ImGuiKey keyNamed(std::string name) {
    if (name.rfind("Enum.KeyCode.", 0) == 0) name = name.substr(13);
    const std::string k = lower(name);
    if (k.size() == 1 && k[0] >= 'a' && k[0] <= 'z') return (ImGuiKey)(ImGuiKey_A + (k[0] - 'a'));
    if (k.size() == 1 && k[0] >= '0' && k[0] <= '9') return (ImGuiKey)(ImGuiKey_0 + (k[0] - '0'));
    static const char* const digits[] = {"zero", "one", "two", "three", "four", "five", "six", "seven", "eight", "nine"};
    for (int i = 0; i < 10; ++i) if (k == digits[i]) return (ImGuiKey)(ImGuiKey_0 + i);
    if (k.size() >= 2 && k[0] == 'f' && std::isdigit((unsigned char)k[1])) {
        const int n = std::atoi(k.c_str() + 1);
        if (n >= 1 && n <= 12) return (ImGuiKey)(ImGuiKey_F1 + n - 1);
    }
    struct Named { const char* n; ImGuiKey key; };
    static const Named named[] = {
        {"space", ImGuiKey_Space}, {"leftshift", ImGuiKey_LeftShift}, {"shift", ImGuiKey_LeftShift}, {"rightshift", ImGuiKey_RightShift},
        {"leftcontrol", ImGuiKey_LeftCtrl}, {"ctrl", ImGuiKey_LeftCtrl}, {"control", ImGuiKey_LeftCtrl}, {"rightcontrol", ImGuiKey_RightCtrl},
        {"leftalt", ImGuiKey_LeftAlt}, {"alt", ImGuiKey_LeftAlt}, {"rightalt", ImGuiKey_RightAlt},
        {"return", ImGuiKey_Enter}, {"enter", ImGuiKey_Enter}, {"tab", ImGuiKey_Tab}, {"escape", ImGuiKey_Escape}, {"esc", ImGuiKey_Escape},
        {"backspace", ImGuiKey_Backspace}, {"up", ImGuiKey_UpArrow}, {"down", ImGuiKey_DownArrow}, {"left", ImGuiKey_LeftArrow},
        {"right", ImGuiKey_RightArrow}, {"uparrow", ImGuiKey_UpArrow}, {"downarrow", ImGuiKey_DownArrow},
        {"leftarrow", ImGuiKey_LeftArrow}, {"rightarrow", ImGuiKey_RightArrow}, {"backquote", ImGuiKey_GraveAccent},
        {"minus", ImGuiKey_Minus}, {"equals", ImGuiKey_Equal}, {"leftbracket", ImGuiKey_LeftBracket},
        {"rightbracket", ImGuiKey_RightBracket}, {"semicolon", ImGuiKey_Semicolon}, {"comma", ImGuiKey_Comma},
        {"period", ImGuiKey_Period}, {"slash", ImGuiKey_Slash}, {"delete", ImGuiKey_Delete},
    };
    for (const Named& n : named) if (k == n.n) return n.key;
    return ImGuiKey_None;
}

// The modifier flag that goes with a key (ImGui wants both, or io.KeyShift stays false).
ImGuiKey modOf(ImGuiKey k) {
    if (k == ImGuiKey_LeftShift || k == ImGuiKey_RightShift) return ImGuiMod_Shift;
    if (k == ImGuiKey_LeftCtrl || k == ImGuiKey_RightCtrl) return ImGuiMod_Ctrl;
    if (k == ImGuiKey_LeftAlt || k == ImGuiKey_RightAlt) return ImGuiMod_Alt;
    return ImGuiKey_None;
}

// Output lines added since the Log had `start` lines in all (old ones get dropped: count() keeps going).
void linesSince(unsigned long long start, json& lines, json& errors) {
    const auto& e = Log::entries();
    const unsigned long long total = Log::count();
    const unsigned long long fresh = total > start ? total - start : 0;
    const size_t first = e.size() - (size_t)std::min<unsigned long long>(fresh, e.size());
    for (size_t i = first; i < e.size(); ++i) {
        const unsigned long long global = total - (e.size() - i);
        if (global == start && e[i].text.rfind("> ", 0) == 0) continue;   // the echo of the command
        if (e[i].level == Log::Level::Error) errors.push_back(e[i].text);
        else lines.push_back((e[i].level == Log::Level::Warn ? "warning: " : "") + e[i].text);
    }
}

// Does this code wait for something (so its prints come later)?
bool codeWaits(const std::string& code) {
    for (const char* w : {"wait(", "delay(", "spawn(", "task.", "Wait(", ":Connect(", "TweenService", "Heartbeat", "RenderStepped"})
        if (code.find(w) != std::string::npos) return true;
    return false;
}

json vec(const glm::vec3& v) {
    auto r = [](float f) { return std::round(f * 100.0f) / 100.0f; };
    return json::array({r(v.x), r(v.y), r(v.z)});
}

bool readVec(const json& j, glm::vec3& out) {
    if (!j.is_array() || j.size() != 3) return false;
    for (int i = 0; i < 3; ++i) { if (!j[i].is_number()) return false; out[i] = j[i].get<float>(); }
    return true;
}

std::string pngOf(const std::vector<unsigned char>& rgba, int w, int h) {
    std::string png;
    stbi_write_png_to_func([](void* ctx, void* data, int size) {
        static_cast<std::string*>(ctx)->append(static_cast<const char*>(data), (size_t)size);
    }, &png, w, h, 4, rgba.data(), w * 4);
    return png;
}

} // namespace

// ---------------------------------------------------------------- per frame

void Editor::aiInputBeforeImGui() {
    if (m_aiKeys.empty()) return;
    ImGuiIO& io = ImGui::GetIO();
    const double now = nowSec();
    for (auto it = m_aiKeys.begin(); it != m_aiKeys.end();) {
        const ImGuiKey k = (ImGuiKey)it->key, mod = modOf(k);
        const bool release = !m_playing || now >= it->until;
        if (!it->down && !release) {
            io.AddKeyEvent(k, true);
            if (mod != ImGuiKey_None) io.AddKeyEvent(mod, true);
            it->down = true;
        }
        // (A key is down for at least one frame, so a quick press still counts as pressed.)
        if (release && it->down) {
            io.AddKeyEvent(k, false);
            if (mod != ImGuiKey_None) io.AddKeyEvent(mod, false);
            it = m_aiKeys.erase(it);
            continue;
        }
        if (release && !it->down) { it = m_aiKeys.erase(it); continue; }
        ++it;
    }
}

void Editor::afterUi() {
    if (!m_aiGrabWanted || !m_viewport) return;
    m_aiGrabWanted = false;
    ImVec2 a, b;
    m_viewport->viewRect(a, b);
    int fw = 0, fh = 0;
    glfwGetFramebufferSize(m_window, &fw, &fh);
    const ImVec2 scale = ImGui::GetIO().DisplayFramebufferScale;
    const ImVec2 origin = ImGui::GetMainViewport()->Pos;
    int x0 = (int)std::floor((a.x - origin.x) * scale.x), y0 = (int)std::floor((a.y - origin.y) * scale.y);
    int x1 = (int)std::ceil((b.x - origin.x) * scale.x), y1 = (int)std::ceil((b.y - origin.y) * scale.y);
    x0 = std::clamp(x0, 0, fw); x1 = std::clamp(x1, 0, fw);
    y0 = std::clamp(y0, 0, fh); y1 = std::clamp(y1, 0, fh);
    const int w = x1 - x0, h = y1 - y0;
    if (w < 16 || h < 16) { m_aiGrab.clear(); m_aiGrabW = m_aiGrabH = -1; return; }   // (no 3D view on screen)
    std::vector<unsigned char> px((size_t)w * h * 4);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glReadBuffer(GL_BACK);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(x0, fh - y1, w, h, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
    // Rows bottom-up -> top-down, no see-through pixels, and at most 1280 wide (smaller to send).
    const float shrink = std::min(1.0f, std::min(1280.0f / w, 720.0f / h));
    const int ow = std::max(1, (int)(w * shrink)), oh = std::max(1, (int)(h * shrink));
    std::vector<unsigned char> img((size_t)ow * oh * 4);
    for (int y = 0; y < oh; ++y)
        for (int x = 0; x < ow; ++x) {
            const int sx = std::min(w - 1, (int)(x / shrink)), sy = std::min(h - 1, (int)(y / shrink));
            const unsigned char* s = &px[((size_t)(h - 1 - sy) * w + sx) * 4];
            unsigned char* d = &img[((size_t)y * ow + x) * 4];
            d[0] = s[0]; d[1] = s[1]; d[2] = s[2]; d[3] = 255;
        }
    m_aiGrab = pngOf(img, ow, oh);
    m_aiGrabW = ow;
    m_aiGrabH = oh;
}

// ---------------------------------------------------------------- the tools

AiToolResult Editor::runPlayAiTool(const std::string& name, const json& args) {
    auto str = [&](const char* k) { return args.contains(k) && args[k].is_string() ? args[k].get<std::string>() : std::string(); };
    auto done = [&](json d) {
        d["success"] = true;
        d["operation"] = name;
        AiToolResult r;
        r.text = d.dump(1);
        r.data = std::move(d);
        return r;
    };
    auto fail = [&](const char* code, const std::string& message, const std::string& suggestion) {
        json d = {{"success", false}, {"operation", name},
                  {"error", {{"code", code}, {"message", message}, {"recoverable", true}, {"suggested_action", suggestion}}}};
        AiToolResult r;
        r.text = d.dump(1);
        r.error = true;
        r.data = std::move(d);
        return r;
    };
    // An object by "#42", a path ("Workspace.Ball") or a name anywhere in the game.
    auto findNode = [&](const std::string& ref) -> SceneNode* {
        if (ref.empty()) return nullptr;
        if (ref[0] == '#') {
            try { return m_scene->findById(std::stoull(ref.substr(1))); } catch (...) { return nullptr; }
        }
        std::string r = ref;
        if (r.rfind("Workspace.", 0) == 0 || r.rfind("workspace.", 0) == 0) r = r.substr(10);
        SceneNode* n = m_scene->root();
        size_t from = 0;
        while (n && from <= r.size()) {
            const size_t dot = r.find('.', from);
            n = n->findChild(r.substr(from, dot == std::string::npos ? std::string::npos : dot - from));
            if (dot == std::string::npos) break;
            from = dot + 1;
        }
        return n ? n : m_scene->root()->findChild(ref, true);
    };

    // What a player sees now: the character, the keys held, and the game's buttons and labels.
    auto screenState = [this]() {
        json d;
        d["playing"] = m_playing;
        if (Player* p = m_scene->player(); m_playing && p && p->root()) {
            d["character"] = {{"position", vec(p->position())}, {"health", p->humanoid().health},
                              {"max_health", p->humanoid().maxHealth}};
        }
        json held = json::array();
        for (const AiKeyHold& k : m_aiKeys) held.push_back(ImGui::GetKeyName((ImGuiKey)k.key));
        d["keys_held"] = held;
        json ui = json::array();
        if (m_playing) {
            for (const GameGui::OnScreen& s : GameGui::shown(*m_scene)) {
                const SceneNode* n = s.node;
                const bool button = n->isGuiButton();
                const bool text = guiHasText(n->gui.type) && !n->gui.text.empty();
                if (!button && !text) continue;   // (plain frames and pictures: in the screenshot)
                json e = {{"object_id", "#" + std::to_string(n->id)}, {"name", n->name},
                          {"class", kGuiClassNames[(int)n->gui.type]}, {"button", button}};
                if (!n->gui.text.empty()) e["text"] = n->gui.text.size() > 120 ? n->gui.text.substr(0, 120) + "..." : n->gui.text;
                if (!s.surface) e["screen_rect"] = {(int)s.a.x, (int)s.a.y, (int)(s.b.x - s.a.x), (int)(s.b.y - s.a.y)};
                else e["on_part"] = true;
                ui.push_back(e);
                if (ui.size() >= 60) break;
            }
        }
        d["ui_on_screen"] = ui;
        return d;
    };

    // ------------------------------------------------------------ playtest_input
    if (name == "playtest_input") {
        const std::string action = str("action").empty() ? "status" : str("action");
        if (action == "status") return done(screenState());
        if (!m_playing) return fail("NOT_PLAYING", "Input only goes to a running playtest.", "playtest start first.");
        if (action == "release") {
            for (AiKeyHold& k : m_aiKeys) k.until = 0.0;   // (let go next frame)
            json d = screenState();
            d["note"] = "Every key is let go.";
            return done(d);
        }
        if (action == "press" || action == "hold") {
            std::vector<std::string> names;
            if (args.contains("keys") && args["keys"].is_array()) {
                for (const json& k : args["keys"]) if (k.is_string()) names.push_back(k.get<std::string>());
            } else if (!str("keys").empty()) {
                names.push_back(str("keys"));
            } else if (!str("key").empty()) {
                names.push_back(str("key"));
            }
            if (names.empty()) return fail("INVALID_INPUT", "Say which keys: keys [\"W\"] (or key \"E\").", "e.g. {action: hold, keys: [\"W\"], seconds: 2}");
            std::vector<ImGuiKey> keys;
            for (const std::string& n : names) {
                const ImGuiKey k = keyNamed(n);
                if (k == ImGuiKey_None)
                    return fail("UNKNOWN_KEY", "There's no key called \"" + n + "\".",
                                "Use Enum.KeyCode names: A-Z, Zero-Nine (or 0-9), Space, LeftShift, LeftControl, Return, Tab, "
                                "Escape, Backspace, Up/Down/Left/Right, F1-F12.");
                keys.push_back(k);
            }
            const double seconds = action == "press" ? 0.12 : std::clamp(args.value("seconds", 1.0), 0.05, 10.0);
            const double until = nowSec() + seconds;
            for (ImGuiKey k : keys) {
                bool had = false;
                for (AiKeyHold& h : m_aiKeys) if (h.key == (int)k) { h.until = std::max(h.until, until); had = true; }
                if (!had) m_aiKeys.push_back({(int)k, until, false});
            }
            const bool waitForIt = args.value("wait", true);
            json names_ = names;
            AiToolResult r = done({{"keys", names_}, {"seconds", seconds}});
            if (!waitForIt) {
                r.data["note"] = "Started: the keys are let go by themselves after the seconds. Check with playtest_input status.";
                r.text = r.data.dump(1);
                return r;
            }
            // Answer when they're let go (and a moment later, so scripts have reacted).
            const double settle = until + 0.25;
            r.wait = [this, names_, seconds, settle, screenState](AiToolResult& res, bool final) {
                if (!final && nowSec() < settle && m_playing) return false;
                json d = screenState();
                d["success"] = true;
                d["operation"] = "playtest_input";
                d["keys"] = names_;
                d["seconds"] = seconds;
                d["note"] = nowSec() >= settle ? "Pressed and let go. ui_on_screen and character show how the game looks now; "
                                                 "screenshot to see it."
                          : !m_playing ? "The playtest stopped before the keys were let go."
                          : "Still holding the keys (this caller can't wait): they're let go by themselves.";
                res.data = d;
                res.text = d.dump(1);
                return true;
            };
            return r;
        }
        if (action == "click") {
            // A part (its ClickDetector), or one of the game's buttons by id, name or the text on it.
            if (!str("part").empty()) {
                SceneNode* part = findNode(str("part"));
                if (!part || !part->isPart()) return fail("OBJECT_NOT_FOUND", "No part \"" + str("part") + "\".", "get_game_tree to find it.");
                m_session->click(part->id);
                json d = screenState();
                d["clicked_part"] = "#" + std::to_string(part->id);
                d["note"] = "Clicked the part (its ClickDetector's MouseClick fires, if it has one).";
                return done(d);
            }
            const std::string want = !str("button").empty() ? str("button") : str("text");
            if (want.empty()) return fail("INVALID_INPUT", "Say what to click: button (its object id, name or text) or part.",
                                          "playtest_input status lists the buttons on screen.");
            SceneNode* hit = nullptr;
            const std::vector<GameGui::OnScreen> shown = GameGui::shown(*m_scene);
            const std::string w = lower(want);
            auto pick = [&](auto&& match) {
                for (auto it = shown.rbegin(); it != shown.rend() && !hit; ++it)   // (the top one first)
                    if (it->node->isGuiButton() && match(it->node)) hit = it->node;
            };
            pick([&](SceneNode* n) { return "#" + std::to_string(n->id) == want; });
            if (!hit) pick([&](SceneNode* n) { return n->name == want; });
            if (!hit) pick([&](SceneNode* n) { return lower(n->gui.text) == w; });
            if (!hit) pick([&](SceneNode* n) { return !w.empty() && lower(n->gui.text).find(w) != std::string::npos; });
            if (!hit) {
                // A button that exists but isn't showing says more than "not found".
                if (want[0] == '#')
                    if (SceneNode* n = GameGui::find(*m_scene, std::strtoull(want.c_str() + 1, nullptr, 10)); n && n->isGui())
                        return fail("NOT_ON_SCREEN", "\"" + n->name + "\" isn't on the screen now (hidden, its ScreenGui is off, or it's "
                                    "in StarterGui and not copied to the player yet).", "playtest_input status lists what's showing.");
                json d = screenState();
                AiToolResult r = fail("BUTTON_NOT_FOUND", "No button on the screen matches \"" + want + "\".",
                                      "Pick one from ui_on_screen (object_id, name or its text).");
                r.data["ui_on_screen"] = d["ui_on_screen"];
                r.text = r.data.dump(1);
                return r;
            }
            const uint64_t id = hit->id;
            m_session->guiEvents({{GameGui::EventKind::Enter, id}, {GameGui::EventKind::Down, id},
                                  {GameGui::EventKind::Up, id}, {GameGui::EventKind::Click, id}, {GameGui::EventKind::Leave, id}});
            AiToolResult r = done({{"clicked", "#" + std::to_string(id)}, {"name", hit->name}, {"text", hit->gui.text}});
            // A few frames later, so what the click did is on screen.
            const double settle = nowSec() + 0.3;
            const json clicked = r.data;
            r.wait = [this, settle, clicked, screenState](AiToolResult& res, bool final) {
                if (!final && nowSec() < settle && m_playing) return false;
                json d = screenState();
                for (auto& [k, v] : clicked.items()) d[k] = v;
                d["note"] = "Clicked (MouseButton1Down, MouseButton1Up, MouseButton1Click and Activated fired). "
                            "ui_on_screen shows the screen after it.";
                res.data = d;
                res.text = d.dump(1);
                return true;
            };
            return r;
        }
        return fail("INVALID_INPUT", "action must be status, press, hold, click or release.", "");
    }

    // ------------------------------------------------------------ camera
    if (name == "camera") {
        Camera& cam = m_viewport->camera();
        auto state = [&]() {
            return json{{"position", vec(cam.position())}, {"looking_at", vec(cam.useCFrame ? cam.position() + cam.forward() * 10.0f : cam.pivot)},
                        {"forward", vec(cam.forward())}, {"field_of_view", cam.fov},
                        {"controlled_by", m_playing ? (cam.useCFrame ? "a game script (workspace.CurrentCamera)" : "the game (follows the character)")
                                                    : "Studio (the editing camera)"}};
        };
        const std::string action = str("action").empty() ? "get" : str("action");
        if (action == "get") return done(state());
        if (m_playing)
            return fail("PLAYTEST_RUNNING", "During a playtest the game owns the camera.",
                        "To see the game from somewhere else use screenshot with camera {position, look_at} (it doesn't move the "
                        "player's camera), or have a script set workspace.CurrentCamera (run_lua). Stop the playtest to move Studio's camera.");
        glm::vec3 target(0.0f), from(0.0f);
        if (action == "focus") {
            SceneNode* n = findNode(str("object"));
            if (!n) return fail("OBJECT_NOT_FOUND", "No object \"" + str("object") + "\".", "get_game_tree to find it.");
            m_viewport->frameOn(glm::vec3(n->worldMatrix()[3]));
            json d = state();
            d["note"] = "Glides to " + n->name + " (a moment's animation).";
            return done(d);
        }
        if (action != "set") return fail("INVALID_INPUT", "action must be get, set or focus.", "");
        const bool hasFrom = args.contains("position") && readVec(args["position"], from);
        const bool hasTo = args.contains("look_at") && readVec(args["look_at"], target);
        if (!hasFrom || !hasTo) return fail("INVALID_INPUT", "set needs position [x, y, z] and look_at [x, y, z] (units).", "");
        const glm::vec3 off = from - target;
        const float d = glm::length(off);
        if (d < 0.05f) return fail("INVALID_INPUT", "position and look_at are the same point.", "Move position back from look_at.");
        cam.clearScripted();
        cam.pivot = target;
        cam.distance = d;
        cam.pitch = glm::degrees(std::asin(std::clamp(off.y / d, -1.0f, 1.0f)));
        cam.yaw = glm::degrees(std::atan2(off.z, off.x));
        if (args.contains("field_of_view") && args["field_of_view"].is_number())
            cam.fov = std::clamp(args["field_of_view"].get<float>(), 10.0f, 120.0f);
        return done(state());
    }

    // ------------------------------------------------------------ screenshot
    if (name == "screenshot") {
        const bool hasCam = args.contains("camera") && args["camera"].is_object();
        const bool ui = args.value("ui", m_playing) && !hasCam;
        int w = std::clamp(args.value("width", 960), 160, 1920), h = std::clamp(args.value("height", 540), 90, 1080);
        if (hasCam) {
            // From any angle: the world only (UI is drawn for the player's own camera).
            const json& c = args["camera"];
            glm::vec3 from(0.0f), to(0.0f);
            const bool hasFrom = c.contains("position") && readVec(c["position"], from);
            bool hasTo = c.contains("look_at") && readVec(c["look_at"], to);
            std::string about;
            if (c.contains("object") && c["object"].is_string()) {
                SceneNode* n = findNode(c["object"].get<std::string>());
                if (!n) return fail("OBJECT_NOT_FOUND", "No object \"" + c["object"].get<std::string>() + "\".", "get_game_tree to find it.");
                to = glm::vec3(n->worldMatrix()[3]);
                hasTo = true;
                about = n->name;
                if (!hasFrom) {
                    // Around it: front, back, left, right, top or the default three-quarter view.
                    const std::string angle = c.value("angle", std::string("three_quarter"));
                    const float dist = std::clamp(c.value("distance", 12.0f), 1.0f, 2000.0f);
                    glm::vec3 dir = glm::normalize(glm::vec3(0.6f, 0.45f, 0.65f));
                    if (angle == "front") dir = glm::normalize(glm::vec3(0.0f, 0.2f, -1.0f));   // (forward is -Z)
                    else if (angle == "back") dir = glm::normalize(glm::vec3(0.0f, 0.2f, 1.0f));
                    else if (angle == "left") dir = glm::normalize(glm::vec3(-1.0f, 0.2f, 0.0f));
                    else if (angle == "right") dir = glm::normalize(glm::vec3(1.0f, 0.2f, 0.0f));
                    else if (angle == "top") dir = glm::normalize(glm::vec3(0.0f, 1.0f, 0.01f));
                    from = to + dir * dist;
                }
            } else if (!hasFrom || !hasTo) {
                return fail("INVALID_INPUT", "camera needs position + look_at ([x, y, z] units) or object (+ angle, distance).",
                            "e.g. camera {position: [0, 40, 60], look_at: [0, 0, 0]} or {object: \"Ball\", angle: \"top\", distance: 20}");
            }
            if (glm::length(from - to) < 0.05f) return fail("INVALID_INPUT", "position and look_at are the same point.", "");
            Camera cam;
            cam.useCFrame = true;
            const glm::vec3 up = std::fabs(glm::normalize(to - from).y) > 0.99f ? glm::vec3(0, 0, -1) : glm::vec3(0, 1, 0);
            cam.cframe = glm::inverse(glm::lookAt(from, to, up));
            if (c.contains("field_of_view") && c["field_of_view"].is_number()) cam.fov = std::clamp(c["field_of_view"].get<float>(), 10.0f, 120.0f);
            std::string png = m_viewport->snapshotPngFrom(cam, w, h);
            if (png.empty()) return fail("SCREENSHOT_FAILED", "Couldn't take the picture.", "Try again.");
            AiToolResult r = done({{"width", w}, {"height", h}, {"view", about.empty() ? "custom camera" : "looking at " + about},
                                   {"camera", {{"position", vec(from)}, {"look_at", vec(to)}}}, {"ui", false},
                                   {"note", "A camera of its own (the player's camera didn't move). The game's UI isn't in angled shots: "
                                            "leave camera out for what the player sees."}});
            r.png = std::move(png);
            return r;
        }
        auto plain = [&](const char* why) {
            std::string png = m_viewport->snapshotPng(w, h, true);
            if (png.empty()) return fail("SCREENSHOT_FAILED", "Couldn't take a picture of the 3D view.", "Make sure Studio's 3D view is open, then try again.");
            AiToolResult r = done({{"width", w}, {"height", h}, {"view", m_playing ? "game camera (playtest)" : "editor camera"}, {"ui", false}});
            if (why) r.data["note"] = why;
            r.text = r.data.dump(1);
            r.png = std::move(png);
            return r;
        };
        if (!ui) return plain(nullptr);
        // With the UI: the 3D view exactly as it's drawn on Studio's window, from the next frame.
        m_aiGrabWanted = true;
        m_aiGrab.clear();
        m_aiGrabW = m_aiGrabH = 0;
        AiToolResult r = done({{"ui", true}});
        const bool playing = m_playing;
        r.wait = [this, w, h, playing](AiToolResult& res, bool final) {
            if (m_aiGrabW == 0 && !final) return false;   // (not drawn yet)
            if (m_aiGrab.empty()) {
                // No grab: the world without the UI, from the same camera.
                const bool noView = m_aiGrabW < 0;
                m_aiGrabWanted = false;
                std::string png = m_viewport->snapshotPng(w, h, true);
                json d = {{"success", !png.empty()}, {"operation", "screenshot"}, {"width", w}, {"height", h},
                          {"view", playing ? "game camera (playtest)" : "editor camera"}, {"ui", false},
                          {"note", noView ? "The 3D view isn't showing in Studio's window, so this is the world without the UI."
                                          : "This caller can't wait a frame, so this is the world without the UI."}};
                res.error = png.empty();
                res.data = d;
                res.text = d.dump(1);
                res.png = std::move(png);
                return true;
            }
            json d = {{"success", true}, {"operation", "screenshot"}, {"width", m_aiGrabW}, {"height", m_aiGrabH},
                      {"view", playing ? "game camera (playtest), as the player sees it" : "Studio's 3D view"}, {"ui", true}};
            if (!playing) d["note"] = "Studio's 3D view as it is on screen (with the game's UI and Studio's selection outlines).";
            res.data = d;
            res.text = d.dump(1);
            res.png = std::move(m_aiGrab);
            m_aiGrab.clear();
            return true;
        };
        return r;
    }

    // ------------------------------------------------------------ run_lua
    if (name == "run_lua") {
        const std::string side = str("side").empty() ? "server" : lower(str("side"));
        if (side != "server" && side != "client")
            return fail("INVALID_INPUT", "side must be server (default) or client.", "");
        if (side == "client") {
            if (!m_playing) return fail("NOT_PLAYING", "Client code runs in a playtest (it needs the player: LocalPlayer, PlayerGui, the camera).",
                                        "playtest start, then run_lua with side client.");
            if (m_session->runOnly())
                return fail("NO_PLAYER", "This playtest is a Simulate run: there's no player, so no client side.", "playtest start (not simulate).");
        }
        const std::string code = str("code");
        if (code.empty()) return fail("INVALID_INPUT", "code is empty.", "");
        double waitFor = args.contains("wait") && args["wait"].is_number() ? args["wait"].get<double>() : -1.0;
        const bool autoWait = waitFor < 0.0;
        if (autoWait) waitFor = m_playing && codeWaits(code) ? 10.0 : 0.0;
        waitFor = std::clamp(waitFor, 0.0, 60.0);
        json warn = json::array();
        if (!m_playing && waitFor > 0.0)
            warn.push_back("Outside a playtest the code runs once and stops: waits (task.wait, events) never come back. "
                           "playtest start first to see prints from code that waits.");
        const unsigned long long start = Log::count();
        runCommand(code);
        const std::string ranIn = !m_playing ? "the editor (saved game)"
                                : side == "client" ? "the playtest, on the player's side (solo playtests run the server and your player in one "
                                                     "Lua world, so LocalPlayer, PlayerGui, UserInputService and workspace.CurrentCamera are yours)"
                                : "the running playtest (server side)";
        auto finish = [name, ranIn, warn, start](AiToolResult& res, bool timedOut, double waited, bool autoWaited) {
            json lines = json::array(), errors = json::array();
            linesSince(start, lines, errors);
            json d = {{"output", lines}, {"errors", errors}, {"ran_in", ranIn}};
            if (waited > 0.0) {
                d["waited_seconds"] = std::round(waited * 10.0) / 10.0;
                d["note"] = timedOut ? (autoWaited ? "Waited for prints until it went quiet or the time ran out; later prints are in get_output."
                                                   : "Waited the seconds asked; anything printed later is in get_output.")
                                     : "Waited until the prints stopped.";
            }
            if (!warn.empty()) d["warnings"] = warn;
            json out;
            if (!errors.empty()) {
                out = {{"success", false}, {"operation", name},
                       {"error", {{"code", "LUA_ERROR"}, {"message", errors.front()}, {"recoverable", true},
                                  {"suggested_action", "Fix the code and run it again (Lua 5.4 or Luau, Roblox-style API)."}}}};
                for (auto& [k, v] : d.items()) out[k] = v;
                res.error = true;
            } else {
                out = d;
                out["success"] = true;
                out["operation"] = name;
                res.error = false;
            }
            res.data = out;
            res.text = out.dump(1);
        };
        AiToolResult r;
        if (waitFor <= 0.0) { finish(r, false, 0.0, false); return r; }
        finish(r, false, 0.0, false);   // (what's there now, for callers that can't wait)
        const double began = nowSec();
        // Explicit wait: the whole time. Automatic: until nothing new for 1.5 s (or 10 s in all).
        r.wait = [this, finish, began, waitFor, autoWait, start, last = Log::count(), quietSince = began](AiToolResult& res, bool final) mutable {
            const double now = nowSec();
            const unsigned long long c = Log::count();
            if (c != last) { last = c; quietSince = now; }
            const bool stopped = !m_playing;
            const bool timeUp = now - began >= waitFor;
            const bool quiet = autoWait && now - quietSince >= 1.5 && c > start + 1;
            if (!final && !stopped && !timeUp && !quiet) return false;
            finish(res, timeUp || final, now - began, autoWait);
            return true;
        };
        return r;
    }

    // ------------------------------------------------------------ save_game
    if (name == "save_game") {
        const std::string action = str("action").empty() ? "save" : str("action");
        auto status = [&]() {
            return json{{"file", m_path}, {"saved", !m_path.empty()}, {"unsaved_changes", unsavedChanges()},
                        {"published_id", m_scene->info().publishedId}, {"games_folder", Paths::gamesFolder().string()}};
        };
        if (action == "status") return done(status());
        if (action != "save" && action != "save_as") return fail("INVALID_INPUT", "action must be save, save_as or status.", "");
        if (m_playing) return fail("PLAYTEST_RUNNING", "Saving during a playtest would save the playtest's changes.", "playtest stop, then save.");
        std::string path = m_path;
        if (action == "save_as" || path.empty()) {
            std::string fname = !str("path").empty() ? str("path") : str("name");
            if (fname.empty()) {
                if (action == "save") fname = m_scene->info().title;
                if (fname.empty())
                    return fail("NEEDS_NAME", "This game has never been saved: give it a name.", "save_game {action: save_as, name: \"Football Frenzy\"}");
            }
            std::filesystem::path p(fname);
            if (p.extension() != Paths::kExtension) p += Paths::kExtension;
            if (!p.has_parent_path() || p.is_relative()) {
                // A plain name: the games folder (where File > Open looks). No sneaking out of it.
                std::string clean;
                for (char c : p.filename().string()) clean += (c == '/' || c == '\\' || c == ':') ? '_' : c;
                p = Paths::gamesFolder() / clean;
            }
            std::error_code ec;
            if (std::filesystem::exists(p, ec) && p.string() != m_path && !args.value("overwrite", false))
                return fail("FILE_EXISTS", "There's already a game saved as " + p.string() + ".",
                            "Pick another name, or pass overwrite: true to replace it.");
            path = p.string();
        }
        std::error_code ec;
        std::filesystem::create_directories(std::filesystem::path(path).parent_path(), ec);
        const unsigned long long start = Log::count();
        saveFile(path, false);
        json lines = json::array(), errors = json::array();
        linesSince(start, lines, errors);
        if (!errors.empty() || m_path != path)
            return fail("SAVE_FAILED", errors.empty() ? "Couldn't save to " + path : errors.front().get<std::string>(),
                        "Check the folder exists and can be written to.");
        json d = status();
        d["note"] = m_scene->info().publishedId.empty()
                        ? "Saved on this computer. publish_game puts it online."
                        : "Saved on this computer. The published game online wasn't changed: publish_game updates it.";
        return done(d);
    }

    return fail("UNKNOWN_TOOL", "Unknown tool " + name + ".", "");
}
