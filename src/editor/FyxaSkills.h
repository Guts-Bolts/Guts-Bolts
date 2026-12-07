#pragma once

#include <filesystem>
#include <string>
#include <utility>
#include <vector>
#include <nlohmann/json.hpp>

// Fyxa's how-to guides ("skills"): short Markdown pages like "obby" or "saving-data".
// Three places, first one wins for a name: the user's own folder, the guides baked into
// Studio (builtIn, from FyxaBuiltinDocs), then the bundled folder next to the program.
class FyxaSkills {
public:
    using BuiltIn = std::vector<std::pair<std::string, std::string>>;   // {name, Markdown}
    FyxaSkills(std::filesystem::path bundledDir, std::filesystem::path userDir, BuiltIn builtIn = {});

    nlohmann::json list() const;
    bool load(const std::string& name, std::string& content, std::string& error) const;
    // The guide that clearly fits a request ("make an obby" -> "obby"), or "" if none does.
    // Used to hand Fyxa the right guide before it starts, so it doesn't have to go looking.
    std::string match(const std::string& request) const;

private:
    std::filesystem::path m_bundledDir;
    std::filesystem::path m_userDir;
    BuiltIn m_builtIn;
};
