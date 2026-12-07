#include "FyxaBuiltinDocs.h"

#include "FyxaDocsData.h"

#include <cstring>

namespace FyxaBuiltinDocs {

bool read(const std::string& path, std::string& out) {
    for (const GbFyxaDoc* doc = kFyxaDocs; doc->path; ++doc) {
        if (path != doc->path) continue;
        out.assign(reinterpret_cast<const char*>(doc->data), doc->size);
        return true;
    }
    return false;
}

FyxaSkills::BuiltIn skills() {
    static const char kFolder[] = "assets/fyxa/skills/";
    FyxaSkills::BuiltIn list;
    for (const GbFyxaDoc* doc = kFyxaDocs; doc->path; ++doc) {
        std::string path = doc->path;
        if (path.rfind(kFolder, 0) != 0 || path.size() < sizeof(kFolder) + 3 ||
            path.compare(path.size() - 3, 3, ".md") != 0) continue;
        std::string name = path.substr(sizeof(kFolder) - 1, path.size() - (sizeof(kFolder) - 1) - 3);
        if (name.find('/') != std::string::npos) continue;
        list.push_back({name, std::string(reinterpret_cast<const char*>(doc->data), doc->size)});
    }
    return list;
}

std::size_t count() {
    std::size_t n = 0;
    for (const GbFyxaDoc* doc = kFyxaDocs; doc->path; ++doc) ++n;
    return n;
}

} // namespace FyxaBuiltinDocs
