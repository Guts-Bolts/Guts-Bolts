// Studio jobs an AI kept saying "Guts and Bolts doesn't have this" about, although Studio
// itself could do them (things Roblox Studio's AI tools have too):
//   search_scripts      find text in every script at once (with line numbers)
//   replace_in_scripts  find and replace across every script (shows what would change first)
//   duplicate_object    copy an object, or make a row of copies (Ctrl+D)
//   move_object         move / turn an object or a whole model, or put it in another parent
//   group_objects       group objects into a Model or Folder (Ctrl+G), or ungroup one
//   attributes_and_tags read and change an object's attributes and tags (CollectionService)
//   lighting_effects    screen effects and the sky in Lighting (bloom, colour correction, sun
//                       rays, blur, depth of field, Sky, Atmosphere, Clouds) and ready-made looks
//   library             search the Guts&Bolts Library and add free models, decals and sounds
//   upload_asset        upload pictures and sounds from this computer (never leave a file path in a game)
// The tool descriptions are in AiTools.cpp; Editor::runAiTool sends these here.
#include "Editor.h"
#include "FyxaLibrary.h"
#include "../online/LocalAssets.h"
#include "../online/OnlineClient.h"
#include "../scene/Scene.h"
#include "../scene/SceneNode.h"
#include "../core/Log.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <string>
#include <vector>

using nlohmann::json;

namespace {

std::string idOf(const SceneNode* n) { return "#" + std::to_string(n->id); }

std::string lower(std::string s) {
    for (char& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}

bool readVec3(const json& v, glm::vec3& out) {
    if (!v.is_array() || v.size() != 3) return false;
    for (int i = 0; i < 3; ++i) { if (!v[i].is_number()) return false; out[i] = v[i].get<float>(); }
    return true;
}

std::string num(double d) {
    std::ostringstream o;
    o.precision(9);
    o << d;
    return o.str();
}
std::string v3(const glm::vec3& v) { return "Vector3.new(" + num(v.x) + ", " + num(v.y) + ", " + num(v.z) + ")"; }

// Lua text in quotes, safe for any name.
std::string quoted(const std::string& s) {
    std::string o = "\"";
    for (char c : s) {
        if (c == '"' || c == '\\') { o += '\\'; o += c; }
        else if (c == '\n') o += "\\n";
        else if ((unsigned char)c < 32) o += ' ';
        else o += c;
    }
    return o + "\"";
}

bool wordChar(char c) { return std::isalnum((unsigned char)c) || c == '_'; }

// Every place `find` is in `line` (case and whole-word rules), as start positions.
std::vector<size_t> hits(const std::string& line, const std::string& find, bool matchCase, bool wholeWord) {
    std::vector<size_t> out;
    if (find.empty()) return out;
    const std::string hay = matchCase ? line : lower(line), needle = matchCase ? find : lower(find);
    for (size_t at = hay.find(needle); at != std::string::npos; at = hay.find(needle, at + needle.size())) {
        if (wholeWord) {
            const bool before = at > 0 && wordChar(hay[at - 1]);
            const bool after = at + needle.size() < hay.size() && wordChar(hay[at + needle.size()]);
            if (before || after) continue;
        }
        out.push_back(at);
    }
    return out;
}

std::vector<std::string> linesOf(const std::string& s) {
    std::vector<std::string> out;
    std::string cur;
    for (char c : s) {
        if (c == '\n') { out.push_back(cur); cur.clear(); }
        else if (c != '\r') cur += c;
    }
    out.push_back(cur);
    return out;
}

std::string shortLine(std::string s) {
    size_t b = s.find_first_not_of(" \t");
    s = b == std::string::npos ? std::string() : s.substr(b);
    if (s.size() > 200) s = s.substr(0, 197) + "...";
    return s;
}

// The screen effects and sky objects that live in Lighting.
const std::vector<std::string>& effectClasses() {
    static const std::vector<std::string> v = {"BloomEffect", "BlurEffect", "ColorCorrectionEffect", "SunRaysEffect",
                                               "DepthOfFieldEffect", "Sky", "Atmosphere", "Clouds"};
    return v;
}

// Ready-made looks: which effects, with which settings ("none" takes every effect out).
const std::map<std::string, json>& looks() {
    static const std::map<std::string, json> m = {
        {"cinematic", {{"BloomEffect", {{"Intensity", 0.6}, {"Size", 24}, {"Threshold", 1.6}}},
                       {"ColorCorrectionEffect", {{"Contrast", 0.15}, {"Saturation", 0.1}, {"Brightness", 0.0}}},
                       {"SunRaysEffect", {{"Intensity", 0.08}, {"Spread", 0.8}}}}},
        {"dreamy", {{"BloomEffect", {{"Intensity", 1.2}, {"Size", 40}, {"Threshold", 0.9}}},
                    {"ColorCorrectionEffect", {{"Brightness", 0.05}, {"Saturation", -0.1}, {"TintColor", {1.0, 0.94, 1.0}}}},
                    {"DepthOfFieldEffect", {{"FarIntensity", 0.4}, {"FocusDistance", 30}, {"InFocusRadius", 40}, {"NearIntensity", 0.0}}}}},
        {"black_and_white", {{"ColorCorrectionEffect", {{"Saturation", -1.0}, {"Contrast", 0.2}}}}},
        {"warm", {{"ColorCorrectionEffect", {{"TintColor", {1.0, 0.93, 0.82}}, {"Saturation", 0.1}}},
                  {"SunRaysEffect", {{"Intensity", 0.1}, {"Spread", 1.0}}}}},
        {"cold", {{"ColorCorrectionEffect", {{"TintColor", {0.85, 0.93, 1.0}}, {"Saturation", -0.15}}}}},
        {"none", json::object()},
    };
    return m;
}

// A Library call waiting for the server (library search / insert).
struct LibraryWait {
    bool finished = false;
    AiToolResult result;
};

} // namespace

AiToolResult Editor::runStudioAiTool(const std::string& name, const json& args) {
    SceneNode* const root = m_scene->root();
    auto str = [&](const char* k) { return args.contains(k) && args[k].is_string() ? args[k].get<std::string>() : std::string(); };
    auto flag = [&](const char* k, bool d) { return args.contains(k) && args[k].is_boolean() ? args[k].get<bool>() : d; };
    auto done = [&](json d) {
        d["success"] = true;
        d["operation"] = name;
        AiToolResult r;
        r.text = d.dump(1);
        r.data = std::move(d);
        return r;
    };
    auto fail = [&](const char* code, const std::string& message, const std::string& suggestion, json extra = json::object()) {
        json d = {{"success", false}, {"operation", name},
                  {"error", {{"code", code}, {"message", message}, {"recoverable", true}, {"suggested_action", suggestion}}}};
        for (auto& [k, v] : extra.items()) d["error"][k] = v;
        AiToolResult r;
        r.text = d.dump(1);
        r.error = true;
        r.data = std::move(d);
        return r;
    };
    auto passOn = [&](AiToolResult r) {
        r.data["operation"] = name;
        r.text = r.data.dump(1);
        return r;
    };
    auto pathOf = [&](const SceneNode* n) {
        if (n == root) return std::string("Workspace");
        std::string p = n->name;
        const SceneNode* top = n;
        for (const SceneNode* a = n->parent; a && a != root; a = a->parent) { p = a->name + "." + p; top = a; }
        return m_scene->isServiceFolder(top) ? p : "Workspace." + p;
    };
    auto brief = [&](const SceneNode* n) { return json{{"object_id", idOf(n)}, {"name", n->name}, {"path", pathOf(n)}}; };
    // One object from the arguments (an id like "#42" or a path), or nullptr + an error.
    AiToolResult refErr;
    auto need = [&](const std::string& ref, const char* what, SceneNode*& out) {
        out = ref.empty() ? nullptr : aiFind(ref);
        if (out) return true;
        refErr = fail(ref.empty() ? "INVALID_INPUT" : "OBJECT_NOT_FOUND",
                      ref.empty() ? std::string("`") + what + "` is missing." : "There's no object \"" + ref + "\".",
                      "Use an object_id like \"#42\" from get_game_tree / find_objects, or a path like \"Workspace.House\".");
        return false;
    };
    // Run Lua like the Command Bar and keep what it printed (not shown in the Output).
    auto quietLua = [&](const std::string& code, std::vector<std::string>* printed = nullptr) {
        std::vector<Log::Entry> got;
        Log::setCapture(&got);
        runCommand(code);
        Log::setCapture(nullptr);
        std::vector<std::string> errors;
        for (size_t i = 0; i < got.size(); ++i) {
            if (i == 0 && got[i].text.rfind("> ", 0) == 0) continue;   // the echo of the command
            if (got[i].level == Log::Level::Error) errors.push_back(got[i].text);
            else if (printed) printed->push_back(got[i].text);
        }
        return errors;
    };
    auto allIds = [&]() {
        std::vector<uint64_t> ids;
        m_scene->forEach([&](SceneNode* n) { ids.push_back(n->id); });
        std::sort(ids.begin(), ids.end());
        return ids;
    };
    // The objects made since `before` (only the top ones: not the parts inside a copied model).
    auto madeSince = [&](const std::vector<uint64_t>& before) {
        std::vector<SceneNode*> made;
        m_scene->forEach([&](SceneNode* n) {
            if (n->internal || std::binary_search(before.begin(), before.end(), n->id)) return;
            if (n->parent && !std::binary_search(before.begin(), before.end(), n->parent->id) && n->parent != root) return;
            made.push_back(n);
        });
        return made;
    };
    auto byIdExpr = [](const SceneNode* n) { return "__gb_byId(" + std::to_string(n->id) + ")"; };
    const bool changes = name != "search_scripts" && !(name == "attributes_and_tags" && str("action") == "get") &&
                         !(name == "lighting_effects" && str("action") == "list") && !(name == "library" && str("action") == "search") &&
                         !(name == "upload_asset" && (str("action") == "check" ||
                                                      (str("action").empty() && str("path").empty() && str("folder").empty() && !args.contains("paths"))));
    if (changes && m_playing)
        return fail("PLAYTEST_RUNNING", "Stop the playtest first: changes made during a playtest are thrown away.",
                    "playtest stop, then try again.");

    // ------------------------------------------------------------ search_scripts / replace_in_scripts
    if (name == "search_scripts" || name == "replace_in_scripts") {
        const std::string find = str(name == "search_scripts" ? "text" : "find");
        if (find.empty())
            return fail("INVALID_INPUT", name == "search_scripts" ? "`text` is missing: what to look for." : "`find` is missing: the text to replace.",
                        "Give the words or code to look for, like \"WalkSpeed\" or \"local coins\".");
        const bool matchCase = flag("match_case", false), whole = flag("whole_word", false);
        SceneNode* under = nullptr;
        if (!str("under").empty() && !need(str("under"), "under", under)) return refErr;
        std::vector<SceneNode*> scripts;
        m_scene->forEach([&](SceneNode* n) {
            if (!n->isScript() || n->internal) return;
            if (under) {
                bool inside = false;
                for (const SceneNode* a = n; a; a = a->parent) if (a == under) { inside = true; break; }
                if (!inside) return;
            }
            scripts.push_back(n);
        });
        if (name == "search_scripts") {
            const int limit = std::clamp(args.value("limit", 50), 1, 200);
            json found = json::array();
            int total = 0;
            std::set<uint64_t> inScripts;
            for (SceneNode* s : scripts) {
                std::vector<std::string> lines = linesOf(s->source);
                for (size_t i = 0; i < lines.size(); ++i) {
                    const size_t count = hits(lines[i], find, matchCase, whole).size();
                    if (!count) continue;
                    total += (int)count;
                    inScripts.insert(s->id);
                    if ((int)found.size() < limit)
                        found.push_back({{"object_id", idOf(s)}, {"script", s->name}, {"path", pathOf(s)}, {"line", (int)i + 1},
                                         {"text", shortLine(lines[i])}});
                }
            }
            json d = {{"text", find}, {"matches", found}, {"total_matches", total}, {"scripts_with_matches", (int)inScripts.size()},
                      {"scripts_searched", (int)scripts.size()}};
            if (total > (int)found.size()) d["truncated"] = "Showing " + std::to_string(found.size()) + " of " + std::to_string(total) +
                                                             ": raise `limit` or search inside one place with `under`.";
            if (!total) d["note"] = "Not found in any script. Check the spelling, or try match_case false / whole_word false.";
            return done(d);
        }
        // replace_in_scripts
        if (!args.contains("replace") || !args["replace"].is_string())
            return fail("INVALID_INPUT", "`replace` is missing (use \"\" to delete the text).", "Give what goes in its place.");
        const std::string with = args["replace"].get<std::string>();
        const bool apply = flag("apply", false);
        json changed = json::array(), problems = json::array();
        int total = 0;
        for (SceneNode* s : scripts) {
            std::vector<std::string> lines = linesOf(s->source);
            int here = 0;
            json examples = json::array();
            for (std::string& line : lines) {
                std::vector<size_t> at = hits(line, find, matchCase, whole);
                if (at.empty()) continue;
                const std::string was = line;
                for (auto it = at.rbegin(); it != at.rend(); ++it) line.replace(*it, find.size(), with);
                here += (int)at.size();
                if (examples.size() < 3) examples.push_back({{"before", shortLine(was)}, {"after", shortLine(line)}});
            }
            if (!here) continue;
            total += here;
            json one = {{"object_id", idOf(s)}, {"path", pathOf(s)}, {"replacements", here}, {"examples", examples}};
            if (apply) {
                std::string src;
                for (size_t i = 0; i < lines.size(); ++i) src += (i ? "\n" : "") + lines[i];
                AiToolResult r = runAiTool("edit_script", {{"object", idOf(s)}, {"source", src}});
                if (r.error) problems.push_back({{"object_id", idOf(s)}, {"error", r.data.value("error", json())}});
                else if (r.data.contains("warnings")) one["warnings"] = r.data["warnings"];
            }
            changed.push_back(one);
        }
        json d = {{"find", find}, {"replace", with}, {"applied", apply}, {"total_replacements", total}, {"scripts", changed},
                  {"scripts_searched", (int)scripts.size()}};
        if (!apply && total) d["note"] = "Nothing changed yet: this is a preview. Call again with apply: true to make these changes (undo takes them back).";
        if (!total) d["note"] = "Not found in any script, so nothing to replace.";
        if (!problems.empty()) d["problems"] = problems;
        return done(d);
    }

    // ------------------------------------------------------------ duplicate_object
    if (name == "duplicate_object") {
        SceneNode* n;
        if (!need(str("object"), "object", n)) return refErr;
        if (n == root || m_scene->isServiceFolder(n) || m_scene->isProtected(n))
            return fail("PROTECTED", n->name + " can't be copied.", "Copy the objects inside it instead.");
        const int count = std::clamp(args.value("count", 1), 1, 100);
        glm::vec3 step(0.0f);
        const bool moved = args.contains("offset");
        if (moved && !readVec3(args["offset"], step))
            return fail("INVALID_INPUT", "`offset` must be [x, y, z] (studs from one copy to the next).", "Like [10, 0, 0] for a row along X.");
        SceneNode* parent = nullptr;
        if (!str("parent").empty() && !need(str("parent"), "parent", parent)) return refErr;
        std::string code = "local o = " + byIdExpr(n) + "\nlocal p = " + (parent ? byIdExpr(parent) : std::string("o.Parent")) +
                           "\nlocal base = nil\npcall(function() base = o:GetPivot() end)\n"
                           "for i = 1, " + std::to_string(count) + " do\n  local c = o:Clone()\n";
        if (!str("name").empty()) code += "  c.Name = " + quoted(str("name")) + "\n";
        code += "  c.Parent = p\n";
        if (moved) code += "  if base then pcall(function() c:PivotTo(base + " + v3(step) + " * i) end) end\n";
        code += "end";
        const std::vector<uint64_t> before = allIds();
        std::vector<std::string> errors = quietLua(code);
        std::vector<SceneNode*> made = madeSince(before);
        if (made.empty())
            return fail("COULD_NOT_COPY", "Couldn't copy " + n->name + (errors.empty() ? "." : ": " + errors.front()),
                        "Some things can't be copied (the player's character, services). Try its parent Model, or insert_object a new one.");
        json list = json::array();
        for (SceneNode* m : made) list.push_back(brief(m));
        json d = {{"original", brief(n)}, {"copies", list}, {"count", (int)made.size()}};
        if (!moved) d["note"] = "The copies sit exactly on top of the original. Give `offset` (like [6, 0, 0]) to spread them out, or move_object them.";
        if (!errors.empty()) d["warnings"] = errors;
        return done(d);
    }

    // ------------------------------------------------------------ move_object
    if (name == "move_object") {
        SceneNode* n;
        if (!need(str("object"), "object", n)) return refErr;
        if (n == root || m_scene->isServiceFolder(n) || m_scene->isProtected(n))
            return fail("PROTECTED", n->name + " can't be moved.", "Move the objects inside it instead.");
        glm::vec3 pos, by, rot, turn;
        const bool hasPos = args.contains("position"), hasBy = args.contains("move_by"), hasRot = args.contains("rotation"),
                   hasTurn = args.contains("rotate_by");
        if ((hasPos && !readVec3(args["position"], pos)) || (hasBy && !readVec3(args["move_by"], by)) ||
            (hasRot && !readVec3(args["rotation"], rot)) || (hasTurn && !readVec3(args["rotate_by"], turn)))
            return fail("INVALID_INPUT", "position, move_by, rotation and rotate_by are each [x, y, z].",
                        "Like position [0, 5, 0], move_by [0, 10, 0], rotation [0, 90, 0] (degrees).");
        SceneNode* parent = nullptr;
        if (!str("parent").empty() && !need(str("parent"), "parent", parent)) return refErr;
        if (!parent && !hasPos && !hasBy && !hasRot && !hasTurn)
            return fail("INVALID_INPUT", "Nothing to do: give parent, position, move_by, rotation or rotate_by.", "Like {object, move_by: [0, 5, 0]}.");
        if (parent)
            for (const SceneNode* a = parent; a; a = a->parent)
                if (a == n) return fail("INVALID_INPUT", "An object can't go inside itself.", "Pick another parent.");
        auto rad = [](const glm::vec3& d) { return "math.rad(" + num(d.x) + "), math.rad(" + num(d.y) + "), math.rad(" + num(d.z) + ")"; };
        std::string code = "local o = " + byIdExpr(n) + "\n";
        if (parent) code += "o.Parent = " + byIdExpr(parent) + "\n";
        if (hasPos || hasBy || hasRot || hasTurn) {
            code += "local cf = o:GetPivot()\n";
            if (hasPos) code += "cf = CFrame.new(" + v3(pos) + ") * (cf - cf.Position)\n";
            if (hasBy) code += "cf = cf + " + v3(by) + "\n";
            if (hasRot) code += "cf = CFrame.new(cf.Position) * CFrame.fromOrientation(" + rad(rot) + ")\n";
            if (hasTurn) code += "cf = cf * CFrame.fromOrientation(" + rad(turn) + ")\n";
            code += "o:PivotTo(cf)\n";
        }
        std::vector<std::string> errors = quietLua(code);
        n = aiFind(idOf(n));
        if (!n) return fail("OBJECT_NOT_FOUND", "The object disappeared.", "Check get_game_tree.");
        if (!errors.empty()) {
            const bool noPivot = errors.front().find("GetPivot") != std::string::npos || errors.front().find("PivotTo") != std::string::npos;
            return fail("COULD_NOT_MOVE", "Couldn't move " + n->name + ": " + errors.front(),
                        noPivot ? "Only parts and models have a position. A Folder or script can only change parent."
                                : "Check the values, or use set_property for one property.");
        }
        AiToolResult now = runAiTool("get_object", {{"object", idOf(n)}});
        json d = {{"object", brief(n)}};
        if (parent) d["parent"] = brief(parent);
        if (now.data.contains("properties")) {
            const json& p = now.data["properties"];
            for (const char* k : {"Position", "Orientation", "WorldPivot"}) if (p.contains(k)) d[k] = p[k];
        }
        return done(d);
    }

    // ------------------------------------------------------------ group_objects
    if (name == "group_objects") {
        const std::string action = str("action").empty() ? "group" : str("action");
        if (action == "ungroup") {
            SceneNode* g;
            if (!need(str("object"), "object", g)) return refErr;
            if (g == root || m_scene->isServiceFolder(g) || m_scene->isProtected(g))
                return fail("PROTECTED", g->name + " can't be ungrouped.", "Ungroup a Model or Folder you made.");
            if (g->kind != NodeKind::Model)
                return fail("NOT_A_GROUP", g->name + " isn't a Model or Folder.", "Give a Model or Folder (find_objects class Model).");
            json moved = json::array();
            for (auto& c : g->children) if (!c->internal) moved.push_back(brief(c.get()));
            const std::string code = "local g = " + byIdExpr(g) + "\nlocal p = g.Parent\nfor _, c in ipairs(g:GetChildren()) do c.Parent = p end\ng:Destroy()";
            const std::string gone = g->name;
            std::vector<std::string> errors = quietLua(code);
            if (!errors.empty()) return fail("COULD_NOT_UNGROUP", "Couldn't ungroup " + gone + ": " + errors.front(), "Try moving its children with move_object.");
            json now = json::array();
            for (const json& b : moved) if (SceneNode* c = aiFind(b["object_id"].get<std::string>())) now.push_back(brief(c));
            return done({{"ungrouped", gone}, {"objects", now}});
        }
        if (action != "group") return fail("INVALID_INPUT", "action is \"group\" or \"ungroup\".", "Leave it out to group.");
        if (!args.contains("objects") || !args["objects"].is_array() || args["objects"].empty())
            return fail("INVALID_INPUT", "`objects` is missing: the objects to put in the group.", "Like objects: [\"#12\", \"#13\"].");
        std::vector<SceneNode*> items;
        for (const json& j : args["objects"]) {
            SceneNode* o;
            if (!need(j.is_string() ? j.get<std::string>() : std::string(), "objects", o)) return refErr;
            if (o == root || m_scene->isServiceFolder(o) || m_scene->isProtected(o))
                return fail("PROTECTED", o->name + " can't go in a group.", "Leave it out of objects.");
            if (std::find(items.begin(), items.end(), o) == items.end()) items.push_back(o);
        }
        std::string as = str("as").empty() ? "Model" : str("as");
        if (as != "Model" && as != "Folder") return fail("INVALID_INPUT", "as is \"Model\" or \"Folder\".", "Model (default) moves as one; Folder just tidies.");
        SceneNode* parent = nullptr;
        if (!str("parent").empty() && !need(str("parent"), "parent", parent)) return refErr;
        const std::string gname = str("name").empty() ? as : str("name");
        std::string code = "local g = Instance.new(\"" + as + "\")\ng.Name = " + quoted(gname) + "\ng.Parent = " +
                           (parent ? byIdExpr(parent) : byIdExpr(items.front()) + ".Parent") + "\n";
        for (SceneNode* o : items) code += byIdExpr(o) + ".Parent = g\n";
        const std::vector<uint64_t> before = allIds();
        std::vector<std::string> errors = quietLua(code);
        SceneNode* g = nullptr;
        for (SceneNode* m : madeSince(before)) if (m->name == gname) g = m;
        if (!g) return fail("COULD_NOT_GROUP", "Couldn't make the group" + (errors.empty() ? std::string(".") : ": " + errors.front()),
                            "Check the objects can move (not the player's character, not services).");
        json inside = json::array();
        for (auto& c : g->children) if (!c->internal) inside.push_back(brief(c.get()));
        json d = {{"group", brief(g)}, {"class", as}, {"object_id", idOf(g)}, {"objects", inside}};
        if (!errors.empty()) d["warnings"] = errors;
        return done(d);
    }

    // ------------------------------------------------------------ attributes_and_tags
    if (name == "attributes_and_tags") {
        SceneNode* n;
        if (!need(str("object"), "object", n)) return refErr;
        const std::string action = str("action").empty() ? "get" : str("action");
        const std::string key = str("name");
        auto snapshot = [&]() {
            json attrs = json::object();
            for (const Attribute& a : n->attributes) {
                switch (a.type) {
                    case Attribute::Bool: attrs[a.name] = a.b; break;
                    case Attribute::String: attrs[a.name] = a.s; break;
                    case Attribute::Vector3: attrs[a.name] = {{"Vector3", {a.v.x, a.v.y, a.v.z}}}; break;
                    case Attribute::Color3: attrs[a.name] = {{"Color3", {a.v.x, a.v.y, a.v.z}}}; break;
                    default: attrs[a.name] = a.n; break;
                }
            }
            return json{{"object", brief(n)}, {"attributes", attrs}, {"tags", n->tags}};
        };
        if (action == "get") return done(snapshot());
        if (key.empty()) return fail("INVALID_INPUT", "`name` is missing: the attribute or tag name.", "Like name: \"Coins\" or name: \"Lava\".");
        if (action == "set") {
            if (!args.contains("value")) return fail("INVALID_INPUT", "`value` is missing.", "A number, true/false, text or [x, y, z].");
            const json& v = args["value"];
            Attribute a;
            a.name = key;
            glm::vec3 xyz;
            if (v.is_boolean()) { a.type = Attribute::Bool; a.b = v.get<bool>(); }
            else if (v.is_number()) { a.type = Attribute::Number; a.n = v.get<double>(); }
            else if (v.is_string()) { a.type = Attribute::String; a.s = v.get<std::string>(); }
            else if (readVec3(v, xyz)) {
                const bool color = str("type") == "Color3";
                a.type = color ? Attribute::Color3 : Attribute::Vector3;
                if (color && (xyz.x > 1 || xyz.y > 1 || xyz.z > 1)) xyz /= 255.0f;
                a.v = xyz;
            } else return fail("INVALID_INPUT", "value must be a number, true/false, text or [x, y, z].", "Add type: \"Color3\" for a colour.");
            bool replaced = false;
            for (Attribute& old : n->attributes) if (old.name == key) { old = a; replaced = true; }
            if (!replaced) n->attributes.push_back(a);
            json d = snapshot();
            d["note"] = "Scripts read it with obj:GetAttribute(\"" + key + "\").";
            return done(d);
        }
        if (action == "remove") {
            const size_t was = n->attributes.size();
            n->attributes.erase(std::remove_if(n->attributes.begin(), n->attributes.end(), [&](const Attribute& a) { return a.name == key; }),
                                n->attributes.end());
            if (was == n->attributes.size()) return fail("NOT_FOUND", n->name + " has no attribute \"" + key + "\".", "attributes_and_tags get lists them.");
            return done(snapshot());
        }
        if (action == "add_tag") {
            if (std::find(n->tags.begin(), n->tags.end(), key) == n->tags.end()) n->tags.push_back(key);
            json d = snapshot();
            d["note"] = "Scripts find every object with this tag: game:GetService(\"CollectionService\"):GetTagged(\"" + key + "\").";
            return done(d);
        }
        if (action == "remove_tag") {
            auto it = std::find(n->tags.begin(), n->tags.end(), key);
            if (it == n->tags.end()) return fail("NOT_FOUND", n->name + " has no tag \"" + key + "\".", "attributes_and_tags get lists them.");
            n->tags.erase(it);
            return done(snapshot());
        }
        return fail("INVALID_INPUT", "action is get, set, remove, add_tag or remove_tag.", "Leave it out to read them.");
    }

    // ------------------------------------------------------------ lighting_effects
    if (name == "lighting_effects") {
        const std::string action = str("action").empty() ? (str("look").empty() ? "list" : "look") : str("action");
        auto findEffect = [&](const std::string& cls) -> SceneNode* {
            SceneNode* lighting = m_scene->lightingFolder(false);
            if (!lighting) return nullptr;
            for (auto& c : lighting->children) {
                std::vector<std::string> out;
                quietLua("print(\"\\1GBCLS\" .. " + byIdExpr(c.get()) + ".ClassName)", &out);
                for (const std::string& l : out) if (l == "\1GBCLS" + cls) return c.get();
            }
            return nullptr;
        };
        auto listAll = [&]() {
            json list = json::array();
            SceneNode* lighting = m_scene->lightingFolder(false);
            if (lighting)
                for (auto& c : lighting->children) {
                    AiToolResult r = runAiTool("get_object", {{"object", idOf(c.get())}});
                    json one = brief(c.get());
                    one["class"] = r.data.value("class", std::string());
                    if (r.data.contains("properties")) one["properties"] = r.data["properties"];
                    if (r.data.contains("attributes")) one["settings"] = r.data["attributes"];
                    list.push_back(one);
                }
            return list;
        };
        auto canonical = [&](std::string cls) {
            const std::string want = lower(cls);
            for (const std::string& c : effectClasses())
                if (lower(c) == want || lower(c) == want + "effect") return c;
            return std::string();
        };
        // Add one effect (or reuse the one there) and set its properties with set_property.
        auto addEffect = [&](const std::string& cls, const json& props, json& warnings) -> SceneNode* {
            SceneNode* e = findEffect(cls);
            if (!e) {
                m_scene->lightingFolder(true);
                const std::vector<uint64_t> before = allIds();
                std::vector<std::string> errors = quietLua("local e = Instance.new(\"" + cls + "\")\ne.Parent = game:GetService(\"Lighting\")");
                for (SceneNode* m : madeSince(before)) e = m;
                for (const std::string& er : errors) warnings.push_back(er);
                if (!e) return nullptr;
            }
            if (props.is_object())
                for (auto& [k, v] : props.items()) {
                    AiToolResult r = runAiTool("set_property", {{"object", idOf(e)}, {"property", k}, {"value", v}});
                    if (r.error) warnings.push_back(cls + "." + k + ": " + r.data["error"].value("message", std::string("couldn't set it")));
                }
            return e;
        };
        if (action == "list") return done({{"effects", listAll()}, {"kinds", effectClasses()}, {"looks", json::array({"cinematic", "dreamy", "black_and_white", "warm", "cold", "none"})}});
        json warnings = json::array();
        if (action == "look") {
            const std::string look = str("look");
            auto it = looks().find(look);
            if (it == looks().end())
                return fail("INVALID_INPUT", "\"" + look + "\" isn't a look.", "Use cinematic, dreamy, black_and_white, warm, cold or none.");
            // A new look replaces the old screen effects (the sky stays).
            if (SceneNode* lighting = m_scene->lightingFolder(false)) {
                std::vector<SceneNode*> old;
                for (const std::string& cls : {"BloomEffect", "BlurEffect", "ColorCorrectionEffect", "SunRaysEffect", "DepthOfFieldEffect"})
                    if (SceneNode* e = findEffect(cls)) old.push_back(e);
                (void)lighting;
                for (SceneNode* e : old) m_scene->removeNode(e);
            }
            for (auto& [cls, props] : it->second.items()) addEffect(cls, props, warnings);
            json d = {{"look", look}, {"effects", listAll()}};
            if (!warnings.empty()) d["warnings"] = warnings;
            d["note"] = "Take a screenshot to see it. Change one setting with lighting_effects {action: \"set\", effect, properties}.";
            return done(d);
        }
        const std::string cls = canonical(str("effect"));
        if (cls.empty())
            return fail("INVALID_INPUT", "`effect` is missing or unknown.", "Use one of valid_choices.", {{"valid_choices", effectClasses()}});
        if (action == "add" || action == "set") {
            if (action == "set" && !findEffect(cls))
                return fail("NOT_FOUND", "There's no " + cls + " in Lighting yet.", "Use action \"add\" to make one.");
            SceneNode* e = addEffect(cls, args.contains("properties") ? args["properties"] : json::object(), warnings);
            if (!e) return fail("COULD_NOT_ADD", "Couldn't add a " + cls + ".", warnings.empty() ? "Try run_lua Instance.new." : warnings[0].get<std::string>());
            AiToolResult r = runAiTool("get_object", {{"object", idOf(e)}});
            json d = {{"effect", brief(e)}, {"object_id", idOf(e)}, {"class", cls}};
            if (r.data.contains("properties")) d["properties"] = r.data["properties"];
            if (r.data.contains("attributes")) d["settings"] = r.data["attributes"];
            if (!warnings.empty()) d["warnings"] = warnings;
            return done(d);
        }
        if (action == "remove") {
            SceneNode* e = findEffect(cls);
            if (!e) return fail("NOT_FOUND", "There's no " + cls + " in Lighting.", "lighting_effects list shows what's there.");
            json gone = brief(e);
            m_scene->deselect();
            m_scene->removeNode(e);
            return done({{"removed", gone}, {"effects", listAll()}});
        }
        return fail("INVALID_INPUT", "action is list, add, set, remove or look.", "Leave it out to list what's in Lighting.");
    }

    // ------------------------------------------------------------ library
    if (name == "library") {
        const std::string action = str("action").empty() ? (str("id").empty() ? "search" : "insert") : str("action");
        if (m_aiSource == "Fyxa")
            return fail("USE_FYXA_LIBRARY", "Fyxa has its own Library tools.", "Use fyxa_library_search and fyxa_library_insert.");
        if (!Online::online())
            return fail("NOT_SIGNED_IN", "Studio isn't signed in to Guts&Bolts, so the Library can't be reached.",
                        "Ask the person to sign in to Studio (top right), then try again.");
        auto wait = std::make_shared<LibraryWait>();
        auto finish = [wait](AiToolResult r) { wait->result = std::move(r); wait->finished = true; };
        AiToolResult pending;
        pending.data = {{"success", true}, {"operation", name}, {"status", "waiting for the Library"}};
        pending.text = pending.data.dump(1);
        pending.wait = [wait](AiToolResult& r, bool final) {
            if (!wait->finished && !final) return false;
            if (wait->finished) r = wait->result;
            else {
                r.error = true;
                r.data = {{"success", false}, {"operation", "library"},
                          {"error", {{"code", "TIMED_OUT"}, {"message", "The Library didn't answer in time."}, {"recoverable", true},
                                     {"suggested_action", "Try again in a moment."}}}};
                r.text = r.data.dump(1);
            }
            r.wait = nullptr;
            return true;
        };
        auto failResult = [](const std::string& code, const std::string& message, const std::string& suggestion) {
            AiToolResult r;
            r.error = true;
            r.data = {{"success", false}, {"operation", "library"},
                      {"error", {{"code", code}, {"message", message}, {"recoverable", true}, {"suggested_action", suggestion}}}};
            r.text = r.data.dump(1);
            return r;
        };
        auto okResult = [](json d) {
            d["success"] = true;
            d["operation"] = "library";
            AiToolResult r;
            r.text = d.dump(1);
            r.data = std::move(d);
            return r;
        };
        if (action == "search") {
            std::string why;
            const json listArgs = FyxaLibrary::listArgs(args, why);
            if (!why.empty()) return fail("INVALID_INPUT", why, "kind is model, decal or audio.");
            Online::request("list", listArgs, [finish, failResult, okResult](const json& r) {
                if (!r.value("ok", false)) { finish(failResult("LIBRARY_ERROR", r.value("error", std::string("The Library didn't answer.")), "Try again.")); return; }
                const json found = FyxaLibrary::summarize(r.value("assets", json::array()), Online::me().value("id", std::string()), 20);
                json d = {{"results", found}};
                d["note"] = found.empty() ? "Nothing found. Try fewer or simpler words."
                                          : "Add one with library {action: \"insert\", id}. Only free ones (price_bolts 0) and the person's own can be added by AI; "
                                            "anything with a price the person buys themselves in Studio's Toolbox.";
                finish(okResult(d));
            });
            return pending;
        }
        if (action != "insert") return fail("INVALID_INPUT", "action is \"search\" or \"insert\".", "Search first, then insert by id.");
        const std::string id = str("id");
        if (id.empty()) return fail("INVALID_INPUT", "`id` is missing (from library search).", "library {action: \"search\", query} first.");
        SceneNode* parent = nullptr;
        if (!str("parent").empty() && !need(str("parent"), "parent", parent)) return refErr;
        const std::string source = m_aiSource.empty() ? std::string("AI") : m_aiSource;
        const uint64_t parentId = parent ? parent->id : 0;
        Online::request("asset.info", {{"id", id}}, [this, finish, failResult, okResult, source, parentId](const json& r) {
            if (!r.value("ok", false)) { finish(failResult("NOT_FOUND", r.value("error", std::string("That Library item wasn't found.")), "Search again.")); return; }
            const json asset = r.value("asset", json::object());
            std::string why;
            const auto next = FyxaLibrary::decide(asset, r.value("owned", false), Online::me().value("id", std::string()), why);
            if (next == FyxaLibrary::Next::Refuse) { finish(failResult("NOT_ALLOWED", why, "Pick another item.")); return; }
            if (next == FyxaLibrary::Next::AskToBuy) {
                finish(failResult("COSTS_BOLTS", "\"" + asset.value("name", std::string("That item")) + "\" costs Bolts. AI tools never buy things.",
                                  "Pick a free one, or tell the person they can buy it themselves in Studio's Toolbox (Library tab)."));
                return;
            }
            // Decals and sounds go on the selected part: select the parent asked for.
            SceneNode* p = parentId ? m_scene->findById(parentId) : nullptr;
            if (p) m_scene->select(p);
            else if (asset.value("kind", std::string()) != "model") m_scene->deselect();
            const std::string kind = asset.value("kind", std::string());
            if (kind == "decal" && !(p && p->isPart())) {
                finish(failResult("NEEDS_A_PART", "A decal goes on a part.", "Give parent: the part (an object_id) it goes on."));
                return;
            }
            const std::vector<uint64_t> before = [&] {
                std::vector<uint64_t> ids;
                m_scene->forEach([&](SceneNode* n) { ids.push_back(n->id); });
                std::sort(ids.begin(), ids.end());
                return ids;
            }();
            insertLibraryAssetFrom(source, asset, [this, finish, failResult, okResult, asset, before, parentId](bool ok, const std::string& message) {
                if (!ok) { finish(failResult("COULD_NOT_INSERT", message, "Try another item.")); return; }
                json made = json::array();
                SceneNode* p = parentId ? m_scene->findById(parentId) : nullptr;
                std::vector<SceneNode*> top;
                m_scene->forEach([&](SceneNode* n) {
                    if (n->internal || std::binary_search(before.begin(), before.end(), n->id)) return;
                    if (n->parent && !std::binary_search(before.begin(), before.end(), n->parent->id)) return;
                    top.push_back(n);
                });
                // A model asked to go somewhere else than the Workspace: move it there.
                if (p && asset.value("kind", std::string()) == "model")
                    for (SceneNode* n : top) if (n->parent != p) m_scene->reparent(n, p);
                for (SceneNode* n : top) made.push_back({{"object_id", "#" + std::to_string(n->id)}, {"name", n->name}});
                json d = {{"inserted", asset.value("name", std::string())}, {"kind", asset.value("kind", std::string())},
                          {"id", asset.value("id", std::string())}, {"creator", asset.value("creatorName", std::string())},
                          {"objects", made}, {"message", message}};
                if (!made.empty()) d["object_id"] = made[0]["object_id"];
                d["note"] = "Library models are other people's work: look inside (get_game_tree) before playtesting, "
                            "and check its scripts with read_script.";
                finish(okResult(d));
            });
        });
        return pending;
    }
    // ------------------------------------------------------------ upload_asset
    // Pictures and sounds on this computer, uploaded to Guts&Bolts so every player gets them
    // (EditorLocalFiles.cpp). An AI agent must never leave "C:/Users/..." paths in a game.
    if (name == "upload_asset") {
        const bool given = !str("path").empty() || !str("folder").empty() || args.contains("paths");
        const std::string action = str("action").empty() ? (given ? "upload" : "check") : str("action");
        if (action != "check" && action != "game" && action != "upload")
            return fail("INVALID_INPUT", "action is check, game or upload.", "check lists the files only on this computer; game uploads them all; "
                        "upload sends the path / paths / folder you give.", {{"valid_choices", json::array({"check", "game", "upload"})}});
        if (action == "check") {
            json d = localFilesReport();
            const size_t up = d["upload"].size(), stop = d["blockers"].size();
            d["note"] = up + stop == 0 ? "Every picture and sound in this game is uploaded (gb:<id>), built in, or came with Guts&Bolts."
                      : stop ? "Publishing is blocked until the blockers are fixed: " + localFilesMessage(d)
                             : "Publish uploads these by itself, or call upload_asset {action: \"game\"} to upload them now.";
            return done(d);
        }
        // Fyxa never reads the person's own files; agents they run on their computer (with its files) do.
        if (m_aiSource == "Fyxa")
            return fail("NOT_ALLOWED", "Fyxa doesn't upload files from this computer.",
                        "Ask the person to upload the picture or sound on the Create page, then use its gb:<id>.");
        if (!Online::configured() || !Online::online())
            return fail("NOT_SIGNED_IN", "Studio isn't signed in to Guts&Bolts, so it can't upload files.",
                        "Ask the person to sign in to Studio (top right), then try again.");
        if (Online::isGuest()) return fail("NOT_SIGNED_IN", "Guests can't upload files.", "Ask the person to sign up or sign in first.");
        if (m_onlineBusy) return fail("BUSY", "Another upload or publish is still going.", "Wait a moment, then try again.");
        auto wait = std::make_shared<LibraryWait>();
        auto finish = [wait](AiToolResult r) { wait->result = std::move(r); wait->finished = true; };
        AiToolResult pending;
        pending.data = {{"success", true}, {"operation", name}, {"status", "uploading"}};
        pending.text = pending.data.dump(1);
        pending.wait = [wait](AiToolResult& r, bool final) {
            if (!wait->finished && !final) return false;
            if (wait->finished) r = wait->result;
            else {
                r.error = true;
                r.data = {{"success", false}, {"operation", "upload_asset"},
                          {"error", {{"code", "TIMED_OUT"}, {"message", "The uploads are still going."}, {"recoverable", true},
                                     {"suggested_action", "Wait, then upload_asset {action: \"check\"} shows what's left."}}}};
                r.text = r.data.dump(1);
            }
            r.wait = nullptr;
            return true;
        };
        auto result = [](bool ok, json d, const std::string& code = "", const std::string& message = "", const std::string& next = "") {
            AiToolResult r;
            d["success"] = ok;
            d["operation"] = "upload_asset";
            if (!ok) d["error"] = {{"code", code}, {"message", message}, {"recoverable", true}, {"suggested_action", next}};
            r.error = !ok;
            r.text = d.dump(1);
            r.data = std::move(d);
            return r;
        };
        if (action == "game") {
            m_onlineBusy = true;
            uploadGameFiles(m_scene->info().title, [this, finish, result](bool ok, const std::string& message, const json& report) {
                m_onlineBusy = false;
                json d = {{"uploaded", report.value("uploaded", json::array())}, {"warnings", report.value("warnings", json::array())},
                          {"blockers", report.value("blockers", json::array())}};
                if (!ok) { finish(result(false, d, report["blockers"].empty() ? "UPLOAD_FAILED" : "CANT_UPLOAD", message,
                                         "Fix what it says (or upload those files with upload_asset {path / folder}), then try again.")); return; }
                d["note"] = d["uploaded"].empty() ? "Nothing to upload: every file is uploaded already or came with Guts&Bolts."
                                                  : "Uploaded, and the game uses their gb:<id>s now (undo takes it back; the uploads stay).";
                finish(result(true, d));
            });
            return pending;
        }
        // upload: the files given.
        std::vector<std::string> files;
        std::string folder = str("folder");
        if (!str("path").empty()) files.push_back(str("path"));
        if (args.contains("paths")) {
            if (!args["paths"].is_array()) return fail("INVALID_INPUT", "`paths` must be a list of file paths.", "Like [\"C:/art/a.png\", \"C:/art/b.wav\"].");
            for (const auto& p : args["paths"]) if (p.is_string() && !p.get<std::string>().empty()) files.push_back(p.get<std::string>());
        }
        if (!folder.empty()) {
            std::string why;
            std::vector<std::string> inside = localFolderFiles(folder, why);
            if (inside.empty()) return fail("NOT_FOUND", why, "Give the folder's full path.");
            files.insert(files.end(), inside.begin(), inside.end());
        }
        if (files.empty()) return fail("INVALID_INPUT", "Give `path`, `paths` or `folder`.", "Or action \"game\" to upload every local file the game uses.");
        if (files.size() > 60)
            return fail("TOO_MANY", std::to_string(files.size()) + " files is too many at once (60 at most).", "Upload them in parts with `paths`.");
        for (const std::string& f : files) {
            if (LocalAssets::uploadKind(f).empty())
                return fail("CANT_UPLOAD", "\"" + LocalAssets::fileName(f) + "\" can't be uploaded: only .png / .jpg pictures and "
                            ".mp3 / .wav / .ogg / .flac sounds.", "Save it as one of those first.");
            if (!localFileExists(f))
                return fail("NOT_FOUND", "\"" + LocalAssets::fileName(f) + "\" isn't on this computer.", "Give the file's full path.");
        }
        const bool replace = args.value("replace_in_game", true) && !m_playing;
        const std::string title = str("name");
        struct Up { std::vector<std::string> files; size_t at = 0; json uploaded = json::array(); std::map<std::string, std::string> swaps; };
        auto st = std::make_shared<Up>();
        st->files = std::move(files);
        const std::string game = m_scene->info().title.empty() ? std::string("a game") : "\"" + m_scene->info().title + "\"";
        m_onlineBusy = true;
        auto step = std::make_shared<std::function<void()>>();
        *step = [this, st, step, finish, result, replace, title, game, folder]() {
            if (st->at >= st->files.size()) {
                m_onlineBusy = false;
                int replaced = 0;
                if (replace) {
                    for (const auto& [from, to] : st->swaps) m_uploadedFiles[from] = to;
                    replaced = applyFileSwaps(st->swaps);
                }
                json d = {{"uploaded", st->uploaded}, {"replaced_in_game", replaced}};
                if (!folder.empty()) {
                    // Scripts that join a folder and a file name ("DIR .. file") can't be swapped one by one:
                    // here's a table to use instead.
                    std::string lua = "local ASSETS = {\n";
                    for (const auto& u : st->uploaded)
                        lua += "    [\"" + u.value("name", std::string()) + "\"] = \"" + u.value("asset", std::string()) + "\",\n";
                    lua += "}\n";
                    d["lua_table"] = lua;
                }
                json left = localFilesReport()["blockers"];
                if (!left.empty()) {
                    d["still_blocked"] = left;
                    d["note"] = "Uploaded. The game still uses files only on this computer: " + localFilesMessage({{"blockers", left}}) +
                                (folder.empty() ? "" : " Where a script joins the folder and a file name, put lua_table in the script and use "
                                                       "ASSETS[name] instead of the folder path.");
                } else {
                    d["note"] = "Uploaded. Use each \"asset\" (gb:<id>) wherever the game needs the file: Sounds.Play(\"gb:12\"), "
                                "part.Texture = \"gb:12\", SurfaceAppearance.ColorMap = \"gb:12\"... Never a path on this computer.";
                }
                finish(result(true, d));
                return;
            }
            const std::string file = st->files[st->at];
            const std::string nm = LocalAssets::fileName(file);
            const std::string shown = !title.empty() && st->files.size() == 1 ? title : std::string();
            uploadOneFile(file, shown, "Used by " + game + ".", [this, st, step, finish, result, file, nm](bool ok, const std::string& r, bool review) {
                if (!ok) {
                    m_onlineBusy = false;
                    json d = {{"uploaded", st->uploaded}, {"not_uploaded", json::array()}};
                    for (size_t i = st->at; i < st->files.size(); ++i) d["not_uploaded"].push_back(st->files[i]);
                    finish(result(false, d, "UPLOAD_FAILED", "Couldn't upload \"" + nm + "\": " + r,
                                  "The ones in `uploaded` worked. Try the rest again later (uploads have an hourly limit)."));
                    return;
                }
                st->uploaded.push_back({{"file", file}, {"name", nm}, {"asset", r}, {"review", review}});
                st->swaps[file] = r;
                ++st->at;
                (*step)();
            });
        };
        (*step)();
        return pending;
    }
    return passOn(fail("UNKNOWN_TOOL", "No such tool here.", "Check the tool list."));
}
