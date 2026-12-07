#include "FyxaSkills.h"
#include "FyxaSearch.h"

#include <cctype>
#include <fstream>
#include <map>
#include <sstream>
#include <iterator>
#include <utility>

namespace {
using json = nlohmann::json;
constexpr std::uintmax_t kMaxSkillBytes = 64 * 1024;

bool validName(const std::string& name) {
    if (name.empty() || name.size() > 64) return false;
    for (unsigned char ch : name)
        if (!((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '-')) return false;
    return true;
}

bool regularSkill(const std::filesystem::path& path, std::uintmax_t& size) {
    std::error_code ec;
    const auto status = std::filesystem::symlink_status(path, ec);
    if (ec || !std::filesystem::is_regular_file(status)) return false;
    size = std::filesystem::file_size(path, ec);
    return !ec && size <= kMaxSkillBytes;
}

std::string firstLine(const std::string& content) {
    std::istringstream input(content);
    std::string line;
    while (std::getline(input, line)) {
        const auto first = line.find_first_not_of(" \t\r");
        if (first == std::string::npos) continue;
        line.erase(0, first);
        if (!line.empty() && line[0] == '#') {
            const auto title = line.find_first_not_of("# ");
            line = title == std::string::npos ? std::string() : line.substr(title);
        }
        if (line.size() > 200) line.resize(200);
        return line;
    }
    return {};
}

bool readSkill(const std::filesystem::path& path, std::string& content, std::string& error) {
    std::uintmax_t size = 0;
    if (!regularSkill(path, size)) {
        error = "Skill file is missing, not a regular file, or exceeds the 64 KiB limit.";
        return false;
    }
    std::ifstream in(path, std::ios::binary);
    if (!in) { error = "Cannot open skill file."; return false; }
    content.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    if (content.size() != size || content.size() > kMaxSkillBytes) {
        content.clear();
        error = "Skill file could not be read completely or exceeds the 64 KiB limit.";
        return false;
    }
    return true;
}

void collect(const std::filesystem::path& dir, const char* source, std::map<std::string, json>& skills) {
    std::error_code ec;
    if (!std::filesystem::is_directory(dir, ec) || ec) return;
    for (std::filesystem::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        const auto& entry = *it;
        if (entry.path().extension() != ".md") continue;
        const std::string name = entry.path().stem().string();
        if (!validName(name)) continue;
        std::uintmax_t size = 0;
        if (!regularSkill(entry.path(), size)) continue;
        std::string content, error;
        if (!readSkill(entry.path(), content, error)) continue;
        skills.emplace(name, json{{"name", name}, {"description", firstLine(content)}, {"source", source}});
    }
}
} // namespace

FyxaSkills::FyxaSkills(std::filesystem::path bundledDir, std::filesystem::path userDir, BuiltIn builtIn)
    : m_bundledDir(std::move(bundledDir)), m_userDir(std::move(userDir)), m_builtIn(std::move(builtIn)) {
    std::error_code ec;
    std::filesystem::create_directories(m_userDir, ec);
}

nlohmann::json FyxaSkills::list() const {
    std::map<std::string, json> skills;
    // User skills are inserted first and therefore override bundled names.
    collect(m_userDir, "user", skills);
    for (const auto& [name, content] : m_builtIn)
        if (validName(name) && content.size() <= kMaxSkillBytes)
            skills.emplace(name, json{{"name", name}, {"description", firstLine(content)}, {"source", "bundled"}});
    collect(m_bundledDir, "bundled", skills);
    json result = json::array();
    for (const auto& [name, item] : skills) result.push_back(item);
    return result;
}

bool FyxaSkills::load(const std::string& name, std::string& content, std::string& error) const {
    content.clear();
    error.clear();
    if (!validName(name)) {
        error = "Skill name must contain only lowercase letters, digits, and hyphens.";
        return false;
    }
    const auto userPath = m_userDir / (name + ".md");
    std::error_code ec;
    const auto userStatus = std::filesystem::symlink_status(userPath, ec);
    if (!ec && std::filesystem::exists(userStatus))
        return readSkill(userPath, content, error);
    ec.clear();
    for (const auto& [builtInName, builtInContent] : m_builtIn) {
        if (builtInName != name) continue;
        if (builtInContent.size() > kMaxSkillBytes) { error = "Skill exceeds the 64 KiB limit."; return false; }
        content = builtInContent;
        return true;
    }
    return readSkill(m_bundledDir / (name + ".md"), content, error);
}

std::string FyxaSkills::match(const std::string& request) const {
    // Only questions with a few real words: "yes" or "continue" never pick a guide.
    if (FyxaSearch::words(request).size() < 2) return {};
    const json entries = list();
    std::vector<std::string> names;
    FyxaSearch::Index index;
    for (const auto& item : entries) {
        const std::string name = item.value("name", std::string());
        std::string content, error;
        if (!load(name, content, error)) continue;
        // The name and title count extra ("cars-and-vehicles", "# Cars and vehicles").
        index.add(content, name + " " + item.value("description", std::string()));
        names.push_back(name);
    }
    const auto ranked = index.rank(request, 2);
    if (ranked.empty()) return {};
    // A clear winner only: a good score, and well ahead of the next guide.
    constexpr double kMinScore = 4.0, kLead = 1.1;
    const double best = ranked[0].second;
    if (best < kMinScore) return {};
    if (ranked.size() > 1 && best < ranked[1].second * kLead) return {};
    return names[ranked[0].first];
}
