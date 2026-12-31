// Files a game uses that are only on this computer. An AI agent with the person's files at hand
// (Codex, Claude Code...) can write "C:/Users/me/Downloads/jump.wav" into a game: it plays on that
// computer and nowhere else. Publish uploads those files first (pictures as decals, sounds as
// audio) and puts their "gb:<id>" in their place; the upload_asset AI tool does the same on
// request. Files that came with Guts&Bolts (games/shipped-files.txt) are on everyone's computer
// and stay as they are. See src/online/LocalAssets.h.
#include "Editor.h"
#include "../core/Log.h"
#include "../core/Paths.h"
#include "../online/LocalAssets.h"
#include "../online/OnlineClient.h"
#include "../online/Protocol.h"
#include "../scene/Scene.h"
#include "../scene/SceneNode.h"
#include "../scene/Serializer.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <set>

using json = nlohmann::json;
namespace fs = std::filesystem;

namespace {

const std::set<std::string>& shippedFiles() {
    static std::set<std::string> files;
    static bool loaded = false;
    if (!loaded) {
        loaded = true;
        std::ifstream f(Paths::gamesFolder() / "shipped-files.txt", std::ios::binary);
        const std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        files = LocalAssets::parseShipped(text);
    }
    return files;
}

// Where a reference is on this computer: a full path as it is ("file:///C:/a.png" -> "C:/a.png",
// "~/a.png" -> the home folder), a relative one in the games folder.
fs::path diskPath(const std::string& ref) {
    if (!LocalAssets::isAbsoluteLocal(ref)) return Paths::gamesFolder() / ref;
    std::string p = ref;
    std::string head = p.substr(0, 8);
    for (char& c : head) c = (char)std::tolower((unsigned char)c);
    if (head.rfind("file:///", 0) == 0) {
        p = p.substr(8);
        if (!(p.size() > 1 && p[1] == ':')) p = "/" + p;   // file:///home/... (not file:///C:/...)
    } else if (head.rfind("file:", 0) == 0) {
        p = p.substr(5);
    }
    if (p.size() > 1 && p[0] == '~' && (p[1] == '/' || p[1] == '\\')) {
        const char* home = std::getenv("HOME");
        if (!home) home = std::getenv("USERPROFILE");
        if (home) p = std::string(home) + p.substr(1);
    }
    return fs::path(p);
}

bool isFile(const fs::path& p) {
    std::error_code ec;
    return fs::is_regular_file(p, ec);
}

std::string why(const LocalAssets::Ref& r, bool absolute, bool exists) {
    if (r.folder)
        return "A folder on this computer that a script adds file names to. Upload the files in it (upload_asset with "
               "folder gives a gb:<id> for each) and use those in the script instead.";
    if (!exists)
        return absolute ? "It isn't on this computer (any more), so it can't be uploaded. Upload the file again, or take it out."
                        : "It isn't in the games folder, so nobody sees or hears it. Upload it, or take it out.";
    switch (LocalAssets::kindOf(r.value)) {
        case LocalAssets::Kind::Picture: return "Guts&Bolts takes .png and .jpg pictures: save it as one of those, then upload it.";
        case LocalAssets::Kind::Sound: return "Guts&Bolts takes .mp3, .wav, .ogg and .flac sounds: save it as one of those, then upload it.";
        case LocalAssets::Kind::Mesh: return "Meshes go inside the game: import it (Studio's Import, or the AI tools' import), not as a file path.";
        case LocalAssets::Kind::Video: return "Videos can't be uploaded for games yet.";
        default: return "Guts&Bolts can't upload this kind of file.";
    }
}

} // namespace

json Editor::localFilesReport() {
    const json scene = json::parse(Serializer::saveScene(*m_scene), nullptr, false);
    json upload = json::array(), blockers = json::array(), warnings = json::array();
    int shipped = 0, before = 0;
    if (!scene.is_discarded()) {
        for (const LocalAssets::Ref& r : LocalAssets::find(scene)) {
            json one = {{"file", r.value}, {"name", LocalAssets::fileName(r.value)}, {"where", r.where}};
            if (r.inScript) { one["in_script"] = true; one["line"] = r.line; }
            if (m_uploadedFiles.count(r.value)) { ++before; continue; }   // (swapped in when it's published)
            const bool absolute = LocalAssets::isAbsoluteLocal(r.value);
            if (!absolute && LocalAssets::isShipped(shippedFiles(), r.value)) { ++shipped; continue; }
            const bool exists = !r.folder && isFile(diskPath(r.value));
            if (exists && LocalAssets::uploadable(r.value)) {
                one["kind"] = LocalAssets::uploadKind(r.value);
                upload.push_back(one);
                continue;
            }
            one["why"] = why(r, absolute, exists);
            // A full path is only on this computer: it has to go. A relative one is in the games folder
            // (or was): it shows for nobody else, but older games (imported Roblox meshes...) keep working.
            (absolute ? blockers : warnings).push_back(one);
        }
    }
    return {{"upload", upload}, {"blockers", blockers}, {"warnings", warnings}, {"shipped", shipped},
            {"uploaded_before", before}, {"ok", blockers.empty()}};
}

std::string Editor::localFilesMessage(const json& report) {
    const json& b = report.contains("blockers") ? report["blockers"] : json::array();
    if (b.empty()) return {};
    std::string s = std::to_string(b.size()) + (b.size() == 1 ? " file this game uses is" : " files this game uses are") +
                    " only on this computer and can't be uploaded as " + (b.size() == 1 ? "it is" : "they are") +
                    ", so other players wouldn't see or hear " + (b.size() == 1 ? "it" : "them") + ":";
    for (size_t i = 0; i < b.size() && i < 4; ++i) {
        const json& one = b[i];
        s += "\n- \"" + one.value("name", std::string()) + "\" (" + one.value("where", std::string());
        if (one.value("in_script", false)) s += ", line " + std::to_string(one.value("line", 0));
        s += "): " + one.value("why", std::string());
    }
    if (b.size() > 4) s += "\n- and " + std::to_string(b.size() - 4) + " more.";
    return s;
}

int Editor::applyFileSwaps(const std::map<std::string, std::string>& to) {
    if (to.empty()) return 0;
    int changed = 0;
    auto one = [&](std::string& field) {
        auto it = to.find(field);
        if (it == to.end()) return;
        field = it->second;
        ++changed;
    };
    m_scene->forEach([&](SceneNode* n) {
        for (std::string* f : {&n->texture, &n->soundId, &n->tshirt, &n->gui.image, &n->gui.video, &n->gui.hoverImage,
                               &n->gui.pressedImage, &n->click.cursor, &n->effect.texture, &n->particle.texture,
                               &n->sky.bk, &n->sky.dn, &n->sky.ft, &n->sky.lf, &n->sky.rt, &n->sky.up, &n->sky.sun,
                               &n->sky.moon, &n->variant.colorMap, &n->variant.normalMap, &n->variant.roughnessMap,
                               &n->variant.metalnessMap, &n->variant.ormMap})
            one(*f);
        if (!n->source.empty()) {
            int k = 0;
            std::string swapped = LocalAssets::swapInScript(n->source, to, &k);
            if (k) { n->source = std::move(swapped); changed += k; }
        }
    });
    return changed;
}

std::string Editor::withUploadedFiles(const std::string& gameJson) const {
    if (m_uploadedFiles.empty()) return gameJson;
    json j = json::parse(gameJson, nullptr, false);
    if (j.is_discarded()) return gameJson;
    if (!LocalAssets::swap(j, m_uploadedFiles)) return gameJson;
    return j.dump();
}

void Editor::uploadOneFile(const std::string& file, const std::string& name, const std::string& description,
                           std::function<void(bool, const std::string&, bool)> done) {
    const std::string kind = LocalAssets::uploadKind(file);
    if (kind.empty()) { done(false, "Only .png / .jpg pictures and .mp3 / .wav / .ogg / .flac sounds can be uploaded.", false); return; }
    const fs::path path = diskPath(file);
    std::ifstream f(path, std::ios::binary);
    const std::string bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    if (!f.good() && !f.eof()) { done(false, "Couldn't read it.", false); return; }
    if (bytes.empty()) { done(false, "It's empty, or it couldn't be read.", false); return; }
    std::string title = name.empty() ? fs::path(LocalAssets::fileName(file)).stem().string() : name;
    if (title.empty()) title = kind == "audio" ? "Sound" : "Picture";
    json args = {{"kind", kind}, {"name", title.substr(0, 50)}, {"description", description.substr(0, 1000)},
                 {"access", "public"}, {"data", Online::base64Encode(bytes)}};
    if (kind == "audio") args["meta"] = {{"ext", LocalAssets::extension(file)}};
    Online::request("upload", args, [done](const json& r) {
        if (!r.value("ok", false) || !r.contains("asset") || !r["asset"].is_object()) {
            done(false, r.value("error", std::string("The upload didn't work.")), false);
            return;
        }
        const std::string id = r["asset"].value("id", std::string());
        if (id.empty()) { done(false, "The server didn't say what it saved it as.", false); return; }
        done(true, "gb:" + id, r["asset"].value("review", std::string()) == "pending");
    }, 120);
}

void Editor::uploadGameFiles(const std::string& gameName,
                             std::function<void(bool, const std::string&, const json&)> done) {
    json report = localFilesReport();
    if (!report["blockers"].empty()) { done(false, localFilesMessage(report), report); return; }
    if (report["upload"].empty()) { done(true, "", report); return; }
    struct State { json todo; size_t at = 0; json uploaded = json::array(); bool review = false; };
    auto st = std::make_shared<State>();
    st->todo = report["upload"];
    const std::string game = gameName.empty() ? std::string("a game") : "\"" + gameName + "\"";
    Log::system("Uploading " + std::to_string(st->todo.size()) + (st->todo.size() == 1 ? " file" : " files") +
                " this game uses from this computer, so everyone sees and hears " + (st->todo.size() == 1 ? "it" : "them") + "...");
    auto step = std::make_shared<std::function<void()>>();
    *step = [this, st, step, game, done, report]() {
        if (st->at >= st->todo.size()) {
            json r = report;
            r["uploaded"] = st->uploaded;
            if (st->review)
                Log::info("Some of them show for other players once staff check them (Verified creators skip this).");
            done(true, "", r);
            return;
        }
        const json one = st->todo[st->at];
        const std::string ref = one.value("file", std::string()), name = one.value("name", std::string());
        uploadOneFile(ref, "", "Used by " + game + ".", [this, st, step, ref, name, done, report](bool ok, const std::string& result, bool review) {
            if (!ok) {
                json r = report;
                r["uploaded"] = st->uploaded;
                done(false, "Couldn't upload \"" + name + "\": " + result + " (" + std::to_string(st->at) + " of " +
                            std::to_string(st->todo.size()) + " uploaded; the rest go up when you try again).", r);
                return;
            }
            m_uploadedFiles[ref] = result;
            applyFileSwaps({{ref, result}});
            st->uploaded.push_back({{"file", ref}, {"name", name}, {"asset", result}, {"review", review}});
            st->review = st->review || review;
            ++st->at;
            (*step)();
        });
    };
    (*step)();
}

bool Editor::localFileExists(const std::string& file) { return !file.empty() && isFile(diskPath(file)); }

std::vector<std::string> Editor::localFolderFiles(const std::string& folder, std::string& error) {
    std::vector<std::string> out;
    const fs::path dir = diskPath(folder);
    std::error_code ec;
    if (!fs::is_directory(dir, ec)) { error = "There's no folder \"" + LocalAssets::fileName(folder) + "\" on this computer."; return out; }
    // The names keep the folder exactly as it was written, so they match what scripts join together.
    std::string base = folder;
    if (!base.empty() && base.back() != '/' && base.back() != '\\')
        base += base.find('\\') != std::string::npos && base.find('/') == std::string::npos ? '\\' : '/';
    for (const auto& e : fs::directory_iterator(dir, ec)) {
        if (!e.is_regular_file(ec)) continue;
        const std::string name = e.path().filename().string();
        if (LocalAssets::uploadable(name)) out.push_back(base + name);
    }
    std::sort(out.begin(), out.end());
    if (out.empty()) error = "No .png / .jpg pictures or .mp3 / .wav / .ogg / .flac sounds in that folder.";
    return out;
}
