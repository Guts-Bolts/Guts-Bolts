#include "LocalAssets.h"

#include <algorithm>
#include <cctype>
#include <functional>

using nlohmann::json;

namespace LocalAssets {

namespace {

std::string lower(std::string s) {
    for (char& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}

bool startsWith(const std::string& s, const char* prefix) { return s.rfind(prefix, 0) == 0; }

// Words people read, never file references (a Part called "logo.png" is just a name).
bool textKey(const std::string& key) {
    static const char* keys[] = {"name", "title", "description", "author", "text", "placeholder", "toolTip",
                                 "action", "object", "tag", "tags", "label"};
    for (const char* k : keys) if (key == k) return true;
    return false;
}

std::string forwardSlashes(std::string s) {
    std::replace(s.begin(), s.end(), '\\', '/');
    while (startsWith(s, "./")) s.erase(0, 2);
    return s;
}

// Long bracket "[[", "[=[", ... at i: its level (number of '='), or -1.
int longBracket(const std::string& s, size_t i) {
    if (i >= s.size() || s[i] != '[') return -1;
    size_t j = i + 1;
    int level = 0;
    while (j < s.size() && s[j] == '=') { ++level; ++j; }
    return j < s.size() && s[j] == '[' ? level : -1;
}

// Where the long bracket that opened at `from` (contents start) with `level` closes: the index of its
// "]", or npos.
size_t longClose(const std::string& s, size_t from, int level) {
    const std::string close = "]" + std::string((size_t)level, '=') + "]";
    return s.find(close, from);
}

std::string escapeFor(const std::string& value, char quote) {
    if (quote == '[') return value;   // long strings take everything as it is
    std::string out;
    for (char c : value) {
        if (c == '\\' || c == quote) out += '\\';
        if (c == '\n') { out += "\\n"; continue; }
        out += c;
    }
    return out;
}

} // namespace

std::string extension(const std::string& path) {
    const std::string name = fileName(path);
    const size_t dot = name.rfind('.');
    if (dot == std::string::npos || dot + 1 >= name.size()) return {};
    return lower(name.substr(dot + 1));
}

std::string fileName(const std::string& path) {
    std::string p = path;
    while (!p.empty() && (p.back() == '/' || p.back() == '\\')) p.pop_back();
    const size_t slash = p.find_last_of("/\\");
    return slash == std::string::npos ? p : p.substr(slash + 1);
}

Kind kindOf(const std::string& path) {
    const std::string e = extension(path);
    if (e.empty() || e.size() > 5) return Kind::Other;
    static const char* pictures[] = {"png", "jpg", "jpeg", "tga", "bmp", "gif", "webp", "dds", "ktx", "tif", "tiff", "psd"};
    static const char* sounds[] = {"mp3", "wav", "ogg", "flac", "m4a", "aac", "wma", "opus"};
    static const char* meshes[] = {"obj", "fbx", "glb", "gltf", "stl", "ply", "dae", "mesh", "blend"};
    static const char* videos[] = {"mp4", "webm", "mov", "avi", "mkv"};
    for (const char* x : pictures) if (e == x) return Kind::Picture;
    for (const char* x : sounds) if (e == x) return Kind::Sound;
    for (const char* x : meshes) if (e == x) return Kind::Mesh;
    for (const char* x : videos) if (e == x) return Kind::Video;
    return Kind::Other;
}

std::string uploadKind(const std::string& path) {
    const std::string e = extension(path);
    if (e == "png" || e == "jpg" || e == "jpeg") return "decal";
    if (e == "mp3" || e == "wav" || e == "ogg" || e == "flac") return "audio";
    return {};
}

bool uploadable(const std::string& path) { return !uploadKind(path).empty(); }

bool isAbsoluteLocal(const std::string& s) {
    if (s.size() < 3 || s.size() > 1024 || s.find_first_of("\r\n") != std::string::npos) return false;
    if (std::isalpha((unsigned char)s[0]) && s[1] == ':' && (s[2] == '/' || s[2] == '\\')) return true;   // C:\ or C:/
    if (s[0] == '\\' && s[1] == '\\' && s[2] != '\\') return true;                                        // \\server\share
    if (startsWith(lower(s.substr(0, 5)), "file:")) return true;
    if (s[0] == '~' && (s[1] == '/' || s[1] == '\\')) return true;
    if (s[0] == '/') {
        static const char* roots[] = {"Users/", "home/", "tmp/", "private/", "var/", "mnt/", "Volumes/", "root/",
                                      "storage/", "sdcard/", "data/", "opt/", "media/", "Library/", "Applications/"};
        for (const char* r : roots) if (s.compare(1, std::char_traits<char>::length(r), r) == 0) return true;
    }
    return false;
}

bool isRemote(const std::string& s) {
    if (startsWith(s, "gb:") || startsWith(s, "builtin:")) return true;
    const std::string l = lower(s.substr(0, 16));
    if (startsWith(l, "file:")) return false;
    return s.find("://") != std::string::npos || startsWith(l, "data:");
}

bool isLocalRef(const std::string& s) {
    if (s.empty() || isRemote(s)) return false;
    if (isAbsoluteLocal(s)) return true;
    return s.size() <= 512 && s.find_first_of("\r\n") == std::string::npos && kindOf(s) != Kind::Other;
}

std::vector<LuaString> luaStrings(const std::string& src) {
    std::vector<LuaString> out;
    int line = 1;
    size_t i = 0;
    const size_t n = src.size();
    auto countLines = [&](size_t from, size_t to) {
        for (size_t k = from; k < to && k < n; ++k) if (src[k] == '\n') ++line;
    };
    while (i < n) {
        const char c = src[i];
        if (c == '\n') { ++line; ++i; continue; }
        if (c == '-' && i + 1 < n && src[i + 1] == '-') {   // a comment
            const int level = longBracket(src, i + 2);
            if (level >= 0) {
                const size_t open = i + 2 + (size_t)level + 2;
                const size_t close = longClose(src, open, level);
                const size_t to = close == std::string::npos ? n : close + (size_t)level + 2;
                countLines(i, to);
                i = to;
            } else {
                while (i < n && src[i] != '\n') ++i;
            }
            continue;
        }
        if (c == '[') {
            const int level = longBracket(src, i);
            if (level >= 0) {
                size_t open = i + (size_t)level + 2;
                const int startLine = line;
                const size_t close = longClose(src, open, level);
                const size_t end = close == std::string::npos ? n : close;
                LuaString s;
                s.quote = '[';
                s.line = startLine;
                // A newline right after the opening bracket isn't part of the string.
                size_t contents = open;
                if (contents < end && src[contents] == '\r') ++contents;
                if (contents < end && src[contents] == '\n') ++contents;
                s.start = contents;
                s.end = end;
                s.value = src.substr(contents, end - contents);
                out.push_back(std::move(s));
                const size_t to = close == std::string::npos ? n : close + (size_t)level + 2;
                countLines(i, to);
                i = to;
                continue;
            }
            ++i;
            continue;
        }
        if (c == '"' || c == '\'' || c == '`') {
            LuaString s;
            s.quote = c;
            s.line = line;
            s.start = i + 1;
            size_t j = i + 1;
            bool closed = false;
            while (j < n) {
                const char d = src[j];
                if (d == '\\' && j + 1 < n) {
                    s.escaped = true;
                    const char e = src[j + 1];
                    switch (e) {
                        case 'n': s.value += '\n'; break;
                        case 't': s.value += '\t'; break;
                        case 'r': s.value += '\r'; break;
                        case '\n': s.value += '\n'; ++line; break;
                        default: s.value += e; break;
                    }
                    j += 2;
                    continue;
                }
                if (d == c) { closed = true; break; }
                if (d == '\n') break;   // not finished on its line: not a string we can trust
                s.value += d;
                ++j;
            }
            s.end = j;
            if (closed) out.push_back(std::move(s));
            i = closed ? j + 1 : j;
            continue;
        }
        ++i;
    }
    return out;
}

std::vector<Ref> find(const json& scene) {
    std::vector<Ref> out;
    std::set<std::string> seen;
    auto add = [&](Ref r) {
        if (!seen.insert(r.value).second) return;
        out.push_back(std::move(r));
    };
    std::function<void(const json&, const std::string&, const std::string&)> walk =
        [&](const json& j, const std::string& where, const std::string& key) {
        if (j.is_object()) {
            std::string here = where;
            if (auto it = j.find("name"); it != j.end() && it->is_string() && !it->get<std::string>().empty())
                here = where.empty() ? it->get<std::string>() : where + "." + it->get<std::string>();
            for (auto it = j.begin(); it != j.end(); ++it) {
                if (it.key() == "source" && it->is_string()) {
                    for (const LuaString& s : luaStrings(it->get<std::string>())) {
                        if (isRemote(s.value)) continue;
                        const bool absolute = isAbsoluteLocal(s.value);
                        if (!absolute && !isLocalRef(s.value)) continue;
                        Ref r;
                        r.value = s.value;
                        r.where = here;
                        r.inScript = true;
                        r.line = s.line;
                        r.folder = absolute && kindOf(s.value) == Kind::Other;
                        add(std::move(r));
                    }
                    continue;
                }
                walk(*it, here, it.key());
            }
            return;
        }
        if (j.is_array()) {
            for (const auto& x : j) walk(x, where, key);
            return;
        }
        if (j.is_string() && !textKey(key)) {
            const std::string& v = j.get_ref<const std::string&>();
            if (!isLocalRef(v)) return;
            Ref r;
            r.value = v;
            r.where = where;
            r.folder = isAbsoluteLocal(v) && kindOf(v) == Kind::Other;
            add(std::move(r));
        }
    };
    walk(scene, "", "");
    return out;
}

std::string swapInScript(const std::string& source, const std::map<std::string, std::string>& to, int* changed) {
    if (to.empty()) return source;
    std::string out = source;
    const std::vector<LuaString> strings = luaStrings(source);
    int count = 0;
    for (auto it = strings.rbegin(); it != strings.rend(); ++it) {
        auto hit = to.find(it->value);
        if (hit == to.end()) continue;
        out.replace(it->start, it->end - it->start, escapeFor(hit->second, it->quote));
        ++count;
    }
    if (changed) *changed += count;
    return out;
}

int swap(json& j, const std::map<std::string, std::string>& to) {
    if (to.empty()) return 0;
    int count = 0;
    std::function<void(json&, const std::string&)> walk = [&](json& x, const std::string& key) {
        if (x.is_object()) {
            for (auto it = x.begin(); it != x.end(); ++it) {
                if (it.key() == "source" && it->is_string()) {
                    *it = swapInScript(it->get<std::string>(), to, &count);
                    continue;
                }
                walk(*it, it.key());
            }
        } else if (x.is_array()) {
            for (auto& y : x) walk(y, key);
        } else if (x.is_string() && !textKey(key)) {
            auto hit = to.find(x.get_ref<const std::string&>());
            if (hit != to.end()) { x = hit->second; ++count; }
        }
    };
    walk(j, "");
    return count;
}

std::set<std::string> parseShipped(const std::string& text) {
    std::set<std::string> out;
    size_t at = 0;
    while (at <= text.size()) {
        size_t nl = text.find('\n', at);
        if (nl == std::string::npos) nl = text.size();
        std::string line = text.substr(at, nl - at);
        at = nl + 1;
        while (!line.empty() && std::isspace((unsigned char)line.back())) line.pop_back();
        size_t first = 0;
        while (first < line.size() && std::isspace((unsigned char)line[first])) ++first;
        line = line.substr(first);
        if (line.empty() || line[0] == '#') continue;
        out.insert(forwardSlashes(line));
    }
    return out;
}

bool isShipped(const std::set<std::string>& shipped, const std::string& rel) {
    return !isAbsoluteLocal(rel) && shipped.count(forwardSlashes(rel)) > 0;
}

std::string publishProblem(const std::string& gameJson) {
    const json j = json::parse(gameJson, nullptr, false);
    if (j.is_discarded()) return {};
    std::string found;
    std::function<void(const json&, const std::string&)> walk = [&](const json& x, const std::string& key) {
        if (!found.empty()) return;
        if (x.is_object()) {
            for (auto it = x.begin(); it != x.end() && found.empty(); ++it) {
                if (it.key() == "source" && it->is_string()) {
                    for (const LuaString& s : luaStrings(it->get<std::string>()))
                        if (isAbsoluteLocal(s.value)) { found = s.value; break; }
                    continue;
                }
                walk(*it, it.key());
            }
        } else if (x.is_array()) {
            for (const auto& y : x) { walk(y, key); if (!found.empty()) break; }
        } else if (x.is_string() && !textKey(key) && isAbsoluteLocal(x.get_ref<const std::string&>())) {
            found = x.get<std::string>();
        }
    };
    walk(j, "");
    if (found.empty()) return {};
    std::string name = fileName(found);
    // "C:/Users/<someone>" would name the person: say "a file" instead.
    std::string parent = found;
    while (!parent.empty() && (parent.back() == '/' || parent.back() == '\\')) parent.pop_back();
    parent = parent.substr(0, parent.size() - std::min(parent.size(), name.size()));
    const std::string up = lower(fileName(parent));
    if (name.empty() || name.size() > 80 || up == "users" || up == "home" || up.empty()) name = "a file";
    return "This game uses \"" + name + "\", which is only on its maker's computer, so other players can't see or hear it. "
           "Publish it from Studio (it uploads files like this for you), or upload the file on the Create page and use its gb:<id>.";
}

} // namespace LocalAssets
