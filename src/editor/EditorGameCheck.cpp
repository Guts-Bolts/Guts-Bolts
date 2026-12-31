// "Check my game" (HOME and TEST tabs, Test menu, Search): one click looks over the whole
// place and lists what would go wrong when people play it, in plain words, each with what
// to do about it and, where it's safe, a "Fix it" button.
//
// The object-by-object checks are diagnose_object's (AiToolsRun.cpp: broken scripts,
// parts that fall through the floor, a loose floor, constraints missing an end...); the
// whole-game ones are here (gameWideFindings: nowhere to spawn, nothing to stand on,
// teams without a spawn, a LocalScript where it never runs, odd gravity, fog so thick
// nobody can see, the default title). The validate_scene AI tool returns the same list,
// so Fyxa and connected apps see exactly what the person sees.
#include "Editor.h"
#include "GameCheck.h"
#include "panels/ScriptEditorPanel.h"
#include "panels/ViewportPanel.h"
#include "../core/Log.h"
#include "../scene/Physics.h"
#include "../scene/Scene.h"
#include "../scene/SceneNode.h"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>
#include <set>

using json = nlohmann::json;

namespace {

std::string idOf(const SceneNode* n) { return "#" + std::to_string(n->id); }

json finding(const SceneNode* n, const char* severity, const char* code, const std::string& message, const std::string& fix) {
    return {{"object_id", n ? json(idOf(n)) : json(nullptr)}, {"name", n ? n->name : std::string("Your game")},
            {"severity", severity}, {"code", code}, {"message", message}, {"fix", fix}};
}

bool isTeam(const SceneNode* n, glm::vec3& color) {
    if (n->kind != NodeKind::Model) return false;
    bool team = false;
    color = glm::vec3(1.0f);
    for (const Attribute& a : n->attributes) {
        if (a.name == "RobloxClass" && a.type == Attribute::String && a.s == "Team") team = true;
        if (a.name == "TeamColor" && a.type == Attribute::Color3) color = a.v;
    }
    return team;
}

json vec(const glm::vec3& v) { return json::array({v.x, v.y, v.z}); }

// The checks speak to AI tools ("set_property Anchored true"); the window says it the way
// a person does it ("In Properties, set Anchored true").
std::string forPeople(std::string t) {
    static const std::pair<const char*, const char*> kSay[] = {
        {"read_script, then fix it with edit_script.", "Open the script and fix that line."},
        {"Write its code with edit_script.", "Open it and write its code."},
        {"Move it up with set_property Position.", "Move it up (Properties > Position)."},
        {"(insert_object ScreenGui first if there is none)", "(insert a ScreenGui first if there is none)"},
        {"with set_property", "in Properties"},
        {"set_property Parent to", "Drag it in the Explorer into"},
        {"set_property ", "In Properties, set "},
    };
    for (const auto& [from, to] : kSay)
        for (size_t at; (at = t.find(from)) != std::string::npos;) t.replace(at, std::strlen(from), to);
    return t;
}

} // namespace

namespace GameCheck {

json fillIn(const json& args, const std::string& made) {
    if (args.is_string()) return args.get<std::string>() == "$1" ? json(made) : args;
    if (args.is_object()) {
        json out = json::object();
        for (auto it = args.begin(); it != args.end(); ++it) out[it.key()] = fillIn(it.value(), made);
        return out;
    }
    if (args.is_array()) {
        json out = json::array();
        for (const json& v : args) out.push_back(fillIn(v, made));
        return out;
    }
    return args;
}

json autoFix(const std::string& code, const std::string& id, const json& extra) {
    auto set = [&](const std::string& object, const char* prop, json value) {
        return json{{"tool", "set_property"}, {"args", {{"object", object}, {"property", prop}, {"value", std::move(value)}}}};
    };
    auto one = [](const char* label, json steps) { return json{{"label", label}, {"steps", std::move(steps)}}; };
    if (code == "FALLS_THROUGH" && !id.empty())
        return one("Turn CanCollide on", json::array({set(id, "CanCollide", true)}));
    if ((code == "LOOSE_FLOOR" || code == "SPAWN_LOOSE") && !id.empty())
        return one("Anchor it", json::array({set(id, "Anchored", true)}));
    if (code == "DISABLED" && !id.empty())
        return one("Switch the script on", json::array({set(id, "Enabled", true)}));
    if (code == "SPAWN_HIDDEN" && !id.empty())
        return one("Make it Visible", json::array({set(id, "Visible", true)}));
    if (code == "NO_SPAWN") {
        const json at = extra.is_array() ? extra : json::array({0.0, 0.6, 0.0});
        return one("Add a SpawnLocation", json::array({
            {{"tool", "insert_object"}, {"args", {{"kind", "SpawnLocation"}, {"name", "SpawnLocation"}}}},
            set("$1", "Position", at), set("$1", "Anchored", true)}));
    }
    if (code == "NOTHING_TO_STAND_ON")
        return one("Add a Baseplate", json::array({
            {{"tool", "insert_object"}, {"args", {{"kind", "Part"}, {"name", "Baseplate"}}}},
            set("$1", "Size", json::array({512, 1, 512})), set("$1", "Position", json::array({0, -0.5, 0})),
            set("$1", "Anchored", true), set("$1", "Material", "Grass"),
            set("$1", "Color", json::array({0.3, 0.55, 0.25}))}));
    if (code == "TOO_FOGGY")
        return one("Thin the fog", json::array({set("Lighting", "FogDensity", 0.01)}));
    if (code == "ODD_GRAVITY")
        return one("Put gravity back to normal", json::array({set("Workspace", "Gravity", 60)}));
    return nullptr;
}

const char* groupOf(const std::string& c) {
    if (c == "NO_SPAWN" || c == "SPAWN_LOOSE" || c == "SPAWN_HIDDEN" || c == "TEAM_NO_SPAWN" || c == "NOTHING_TO_STAND_ON")
        return "Spawning";
    if (c == "SYNTAX_ERROR" || c == "DISABLED" || c == "EMPTY_SCRIPT" || c == "MODULE" || c == "SCRIPT_MISTAKE" ||
        c == "LOCAL_SCRIPT_WONT_RUN" || c == "OUTPUT_ERRORS")
        return "Scripts";
    if (c == "FALLS_THROUGH" || c == "LOOSE_FLOOR" || c == "ANCHORED" || c == "BELOW_WORLD" || c == "MISSING_ATTACHMENT" ||
        c == "ODD_GRAVITY" || c == "BAD_SIZE")
        return "Physics";
    if (c == "DEFAULT_TITLE" || c == "TOO_FOGGY" || c == "TOO_DARK") return "Settings";
    return "Objects";
}

} // namespace GameCheck

// The checks about the game as a whole (not one object): validate_scene puts them first.
json Editor::gameWideFindings() {
    json out = json::array();
    Scene& scene = *m_scene;
    SceneNode* root = scene.root();
    const WorldSettings& world = scene.world();

    std::vector<SceneNode*> spawns;
    std::vector<std::pair<SceneNode*, glm::vec3>> teams;
    bool ground = !scene.terrain().empty();
    bool lights = false;
    scene.forEach([&](SceneNode* n) {
        if (n->internal || scene.isCharacterPart(n) || scene.isCharacterRoot(n->id)) return;
        if (n->isSpawnLocation()) spawns.push_back(n);
        if (n->isPart() && n->anchored && n->canCollide) ground = true;
        if (n->isLight() && n->enabled) lights = true;
        glm::vec3 c;
        if (isTeam(n, c)) teams.push_back({n, c});
        // A LocalScript in ServerScriptService or ServerStorage never runs (ScriptEngine::wantsScript).
        if (n->isScript() && n->isLocal && n->enabled)
            for (const SceneNode* p = n->parent; p; p = p->parent)
                if (scene.isServiceFolder(p) && (p->name == "ServerScriptService" || p->name == "ServerStorage")) {
                    out.push_back(finding(n, "warning", "LOCAL_SCRIPT_WONT_RUN",
                        "This LocalScript is in " + p->name + ", where LocalScripts never run.",
                        "Move it to StarterPlayer > StarterPlayerScripts (or StarterGui, StarterPack), or make it a Script "
                        "if it should run on the server."));
                    break;
                }
    });

    // Where players start.
    if (!ground)
        out.push_back(finding(nullptr, "error", "NOTHING_TO_STAND_ON",
            "There's nothing to stand on: no anchored part with CanCollide on, and no terrain. Players fall forever.",
            "Add a floor (a big anchored part) or make some terrain."));
    std::vector<SceneNode*> usable;
    for (SceneNode* s : spawns) if (s->visible) usable.push_back(s);
    if (spawns.empty()) {
        // A spot for the new SpawnLocation: on top of whatever is in the middle of the map.
        glm::vec3 at(0.0f, 0.6f, 0.0f);
        float h;
        if (scene.terrain().heightAt(0.0f, 0.0f, h)) at.y = h + 0.6f;
        scene.forEach([&](SceneNode* n) {
            if (n->internal || !n->isPart() || !n->anchored || !n->canCollide || scene.isCharacterPart(n)) return;
            AABB b = Physics::worldBounds(n);
            if (b.min.x <= 0.0f && b.max.x >= 0.0f && b.min.z <= 0.0f && b.max.z >= 0.0f && b.max.y + 0.2f > at.y &&
                b.max.y < 500.0f)
                at.y = b.max.y + 0.2f;
        });
        json f = finding(nullptr, "warning", "NO_SPAWN",
            "There's no SpawnLocation, so players appear wherever the character stands in Studio.",
            "Add a SpawnLocation where players should start.");
        f["auto_fix"] = GameCheck::autoFix("NO_SPAWN", "", vec(at));
        out.push_back(f);
    } else if (usable.empty()) {
        for (SceneNode* s : spawns)
            out.push_back(finding(s, "error", "SPAWN_HIDDEN",
                "This SpawnLocation isn't Visible, and hidden ones are skipped. No spawn is left, so players appear "
                "wherever the character stands in Studio.", "Make it Visible again."));
    }
    for (SceneNode* s : usable)
        if (!s->anchored)
            out.push_back(finding(s, "warning", "SPAWN_LOOSE", "This SpawnLocation isn't anchored: it falls (or gets pushed "
                "away) as soon as the game starts.", "Anchor it."));
    for (const auto& [team, color] : teams) {
        bool has = false;
        for (SceneNode* s : usable)
            if (!s->spawnNeutral && glm::length(s->teamColor - color) < 0.02f) { has = true; break; }
        bool neutral = false;
        for (SceneNode* s : usable) if (s->spawnNeutral) { neutral = true; break; }
        if (!has && !neutral)
            out.push_back(finding(team, "warning", "TEAM_NO_SPAWN",
                "The team " + team->name + " has no SpawnLocation of its colour and there's no neutral one, so its "
                "players start on another team's spawn.",
                "Add a SpawnLocation, untick Neutral and set its TeamColor to this team's colour."));
    }

    // Settings.
    if (world.gravity <= 0.0f || world.gravity > 400.0f)
        out.push_back(finding(root, "warning", "ODD_GRAVITY",
            world.gravity <= 0.0f ? "Gravity is " + std::to_string((int)world.gravity) + ": nothing falls and jumps never come down."
                                  : "Gravity is " + std::to_string((int)world.gravity) + ": far stronger than normal (60), "
                                    "so players can hardly jump.",
            "Set Workspace Gravity back to 60, unless that's the idea."));
    const Environment& env = scene.environment();
    if (env.fogEnabled && env.fogFalloff <= 0.0f && env.fogDensity >= 0.1f)
        out.push_back(finding(nullptr, "warning", "TOO_FOGGY",
            "The fog is so thick that players can only see about " + std::to_string((int)(3.0f / env.fogDensity)) + " studs.",
            "Lower Lighting FogDensity (0.01 is normal)."));
    const bool night = env.clockTime < 6.0f || env.clockTime > 19.0f;
    if (night && !lights && env.ambientIntensity < 0.15f)
        out.push_back(finding(nullptr, "info", "TOO_DARK",
            "It's night, the ambient light is low and there are no lights: the game may be too dark to see.",
            "Add some lights, or set Lighting ClockTime to the daytime."));
    if (scene.info().title == GameInfo{}.title)
        out.push_back(finding(nullptr, "info", "DEFAULT_TITLE",
            "Your game is still called \"" + scene.info().title + "\".",
            "Give it its own name in Game Settings before you publish."));
    // Files only on this computer (EditorLocalFiles.cpp): nobody else sees or hears them.
    const json files = localFilesReport();
    for (const auto& b : files["blockers"])
        out.push_back(finding(nullptr, "error", "LOCAL_FILE",
            "\"" + b.value("name", std::string()) + "\" (" + b.value("where", std::string()) + ") is only on this computer: other "
            "players won't see or hear it, and the game can't be published until it's fixed.",
            b.value("why", std::string())));
    if (const size_t up = files["upload"].size())
        out.push_back(finding(nullptr, "warning", "LOCAL_FILE_UPLOAD",
            std::to_string(up) + (up == 1 ? " picture or sound the game uses is" : " pictures and sounds the game uses are") +
            " only on this computer (like \"" + files["upload"][0].value("name", std::string()) + "\").",
            "Publish uploads them first, or upload_asset {action: \"game\"} uploads them now."));
    return out;
}

// Runs the check and keeps the answer for the window.
void Editor::runGameCheck() {
    AiToolResult r = runAiTool("validate_scene", {{"include_info", true}, {"limit", 1000}});
    m_gameCheck = r.data;
    m_gameCheckAt = ImGui::GetTime();
}

// Runs a finding's one-click fix: its steps in order, then one undo step for all of it.
bool Editor::applyGameCheckFix(const json& fix, std::string& error) {
    if (!fix.is_object() || !fix.contains("steps")) return false;
    std::string made;
    for (const json& step : fix["steps"]) {
        AiToolResult r = runAiTool(step.value("tool", ""), GameCheck::fillIn(step.value("args", json::object()), made));
        if (r.error) {
            error = r.data.contains("error") ? r.data["error"].value("message", std::string("It didn't work."))
                                             : std::string("It didn't work.");
            trackChanges();
            return false;
        }
        if (made.empty() && r.data.contains("object_id") && r.data["object_id"].is_string() && step.value("tool", "") == "insert_object")
            made = r.data["object_id"].get<std::string>();
    }
    trackChanges();   // the whole fix is one undo step (Ctrl+Z)
    return true;
}

void Editor::renderCheckMyGame() {
    if (!m_showGameCheck) { m_gameCheckAt = -1.0; return; }
    ImGui::SetNextWindowSize(ImVec2(620, 600), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Check my game", &m_showGameCheck)) { ImGui::End(); return; }
    if (m_gameCheckAt < 0.0) runGameCheck();   // just opened: check straight away

    ImGui::TextWrapped("Looks over your whole game for things that would break when people play it. Nothing changes "
                       "unless you press Fix it (and Ctrl+Z undoes that).");
    ImGui::Spacing();
    ImGui::BeginDisabled(m_playing);
    if (ImGui::Button("Check again")) { runGameCheck(); m_gameCheckMsg.clear(); }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::Checkbox("Show tips too", &m_gameCheckTips);

    const json& r = m_gameCheck;
    if (!r.is_object() || !r.contains("findings")) { ImGui::End(); return; }
    const json& all = r["findings"];
    int easy = 0;
    for (const json& f : all) if (f.contains("auto_fix") && f.value("severity", "") != "info") ++easy;
    if (easy > 0) {
        ImGui::SameLine();
        ImGui::BeginDisabled(m_playing);
        const std::string label = "Fix the easy ones (" + std::to_string(easy) + ")";
        if (ImGui::Button(label.c_str())) {
            int fixed = 0;
            std::string err;
            for (const json& f : all)
                if (f.contains("auto_fix") && f.value("severity", "") != "info" && applyGameCheckFix(f["auto_fix"], err)) ++fixed;
            runGameCheck();
            m_gameCheckMsg = "Fixed " + std::to_string(fixed) + (fixed == 1 ? " thing." : " things.") + " Ctrl+Z undoes it.";
        }
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Runs every Fix it button below (not the tips). The rest need you to decide.");
        ImGui::EndDisabled();
    }
    if (m_playing) ImGui::TextDisabled("Stop the playtest to fix things.");
    if (!m_gameCheckMsg.empty()) ImGui::TextColored(ImVec4(0.35f, 0.85f, 0.45f, 1), "%s", m_gameCheckMsg.c_str());

    const int errors = r.value("error_count", 0), warnings = r.value("warning_count", 0);
    const int outErrors = r.value("recent_output_errors", 0);
    ImGui::Separator();
    if (errors == 0 && warnings == 0)
        ImGui::TextColored(ImVec4(0.35f, 0.85f, 0.45f, 1), "All good! Nothing here would stop people playing.");
    else
        ImGui::TextColored(errors ? ImVec4(1, 0.45f, 0.38f, 1) : ImVec4(0.95f, 0.75f, 0.3f, 1), "%d to fix, %d to look at.",
                           errors, warnings);
    ImGui::TextDisabled("%d objects and %d scripts checked.", r.value("object_count", 0), r.value("script_count", 0));
    if (outErrors > 0) {
        ImGui::TextColored(ImVec4(0.95f, 0.75f, 0.3f, 1), "The Output has %d recent error%s from your scripts.", outErrors,
                           outErrors == 1 ? "" : "s");
        ImGui::SameLine();
        if (ImGui::SmallButton("Open Output")) m_showPanel[kPanelOutput] = true;
    }

    ImGui::BeginChild("##gamecheck", ImVec2(0, 0), false);
    auto section = [&](const char* severity, const char* title, const ImVec4& color) -> bool {
        int n = 0;
        for (const json& f : all) if (f.value("severity", "") == severity) ++n;
        if (n == 0) return true;
        ImGui::Spacing();
        ImGui::PushStyleColor(ImGuiCol_Text, color);
        ImGui::SeparatorText((std::string(title) + " (" + std::to_string(n) + ")").c_str());
        ImGui::PopStyleColor();
        int row = 0;
        for (const json& f : all) {
            if (f.value("severity", "") != severity) continue;
            ImGui::PushID(severity);
            ImGui::PushID(row++);
            const std::string code = f.value("code", "");
            const std::string who = f.value("name", "");
            ImGui::TextColored(color, "%s", GameCheck::groupOf(code));
            ImGui::SameLine();
            ImGui::TextUnformatted(who.c_str());
            ImGui::Indent();
            ImGui::TextWrapped("%s", f.value("message", "").c_str());
            if (!f.value("fix", "").empty()) {
                ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
                ImGui::TextWrapped("What to do: %s", forPeople(f.value("fix", "")).c_str());
                ImGui::PopStyleColor();
            }
            SceneNode* n = nullptr;
            if (f["object_id"].is_string()) n = aiFind(f["object_id"].get<std::string>());
            if (n && n != m_scene->root()) {
                if (ImGui::SmallButton(n->isScript() ? "Open script" : "Show me")) {
                    m_scene->select(n);
                    if (n->isScript()) m_scriptEditor->open(n->id);
                    else m_viewport->focusSelected();
                }
                ImGui::SameLine();
            }
            if (code == "DEFAULT_TITLE") {
                if (ImGui::SmallButton("Game Settings")) m_openInfo = true;
                ImGui::SameLine();
            }
            if (f.contains("auto_fix")) {
                ImGui::BeginDisabled(m_playing);
                const std::string label = "Fix it: " + f["auto_fix"].value("label", std::string("fix"));
                if (ImGui::SmallButton(label.c_str())) {
                    std::string err;
                    const bool ok = applyGameCheckFix(f["auto_fix"], err);
                    m_gameCheckMsg = ok ? "Fixed. Ctrl+Z undoes it." : "Couldn't fix it: " + err;
                    if (!ok) Log::warn("Check my game: " + err);
                    ImGui::EndDisabled();
                    ImGui::Unindent();
                    ImGui::PopID();
                    ImGui::PopID();
                    runGameCheck();
                    return false;   // the list changed: draw it again next frame
                }
                ImGui::EndDisabled();
            }
            ImGui::NewLine();
            ImGui::Unindent();
            ImGui::PopID();
            ImGui::PopID();
        }
        return true;
    };
    if (section("error", "Must fix", ImVec4(1, 0.45f, 0.38f, 1)) &&
        section("warning", "Should fix", ImVec4(0.95f, 0.75f, 0.3f, 1)) && m_gameCheckTips)
        section("info", "Tips", ImVec4(0.55f, 0.75f, 0.95f, 1));
    ImGui::EndChild();
    ImGui::End();
}
