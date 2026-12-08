#pragma once
#include <filesystem>
#include <functional>
#include <string>
#include <nlohmann/json.hpp>

// User-approved project notes. Stored in the app data folder; when you are signed in they are
// also kept in your Guts&Bolts account (FyxaMemorySync), so they follow you to other computers.
class FyxaMemoryStore {
public:
    explicit FyxaMemoryStore(std::filesystem::path file);
    nlohmann::json list(const std::string& project, std::string& error) const;
    nlohmann::json search(const std::string& project, const std::string& query, std::string& error) const;
    nlohmann::json save(const std::string& project, const std::string& title,
                        const std::string& content, std::string& error);
    bool remove(const std::string& project, const std::string& id, std::string& error);
    // Every note (all projects) and the account deletes still to send. For FyxaMemorySync.
    nlohmann::json all(nlohmann::json& pendingDeletes, std::string& error) const;
    // Change the notes in one locked step (read, change, check, write). For FyxaMemorySync.
    bool edit(const std::function<void(nlohmann::json& entries, nlohmann::json& pendingDeletes)>& change, std::string& error);
private:
    std::filesystem::path m_file;
};
