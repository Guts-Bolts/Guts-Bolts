#pragma once

#include <filesystem>
#include <functional>
#include <string>
#include <nlohmann/json.hpp>

#include "FyxaSearch.h"

// Small dependency-free, source-allowlisted retrieval index for Fyxa.
// The manifest must label its corpus reference_only and first_party_repository.
// Files are read from `builtIn` first (the copies baked into Studio, FyxaBuiltinDocs),
// then from disk under the repository root (handy while working on the docs).
class FyxaKnowledge {
public:
    // Reads one file by its repository path ("docs/engine/X.md"); false if it doesn't have it.
    using Reader = std::function<bool(const std::string& path, std::string& out)>;
    static constexpr const char* kManifestPath = "assets/fyxa/knowledge/sources.json";
    static constexpr const char* kSynonymsPath = "assets/fyxa/knowledge/synonyms.txt";

    explicit FyxaKnowledge(std::filesystem::path repositoryRoot,
                          std::filesystem::path manifestPath,
                          Reader builtIn = {});
    nlohmann::json search(const std::string& query, std::size_t limit,
                         std::string& error) const;
    // How many pieces of text are searchable (after the first search). For tests.
    std::size_t indexedChunks() const { return m_chunks.size(); }
private:
    struct Chunk { std::string sourceId, path, text; std::size_t number = 0; };
    bool read(const std::filesystem::path& diskPath, const std::string& builtInPath, std::string& out) const;
    void build() const;
    std::filesystem::path m_root;
    std::filesystem::path m_manifest;
    Reader m_builtIn;
    mutable std::vector<Chunk> m_chunks;
    mutable FyxaSearch::Index m_index;
    mutable FyxaSearch::Synonyms m_synonyms;
    mutable bool m_indexReady = false;
    mutable std::string m_indexError;
};
