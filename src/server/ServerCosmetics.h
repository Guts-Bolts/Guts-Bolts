// Profile rewards from the Assembly Line (ServerCosmetics.cpp; worker/cosmetics.js has the same list
// and rules). Shared with ServerAssemblyLine.cpp, which gives them out.
#pragma once
#include <nlohmann/json.hpp>
#include <string>
#include <vector>

namespace Cosmetics {
struct Info { const char* id; const char* kind; const char* name; };
// The one with this id, or nullptr.
const Info* find(const std::string& id);
// {id, kind, name}, or null.
nlohmann::json toJson(const std::string& id);
// Every one, in the fixed order: [{id, kind, name}].
nlohmann::json all();
// What a lane's station gives in every run ('' for none), turning over each month.
std::string builtin(const std::string& run, const std::string& lane, long long n);
// The earned emojis' ids, in order (reactions only people who earned them can add).
const std::vector<std::string>& emojiIds();
} // namespace Cosmetics
