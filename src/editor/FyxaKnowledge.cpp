#include "FyxaKnowledge.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <iterator>
#include <set>
#include <sstream>
#include <mutex>
#include <unordered_map>
#include <vector>
#include <utility>

namespace {
using json = nlohmann::json;
std::mutex g_knowledgeMutex;
constexpr std::size_t kMaxManifestBytes = 128 * 1024;
constexpr std::size_t kMaxSourceBytes = 512 * 1024;
constexpr std::size_t kMaxChunksPerSource = 512;
constexpr std::size_t kChunkChars = 1200;
constexpr std::size_t kMaxChunksPerPath = 2;   // at most two pieces of one file in the results

bool safeRelative(const std::filesystem::path& path) {
    if (path.empty() || path.is_absolute() || path.has_root_name() || path.has_root_directory()) return false;
    for (const auto& part : path) if (part == "..") return false;
    return true;
}

bool containedWithin(const std::filesystem::path& root, const std::filesystem::path& candidate) {
    std::error_code ec;
    const auto canonicalRoot = std::filesystem::weakly_canonical(root, ec);
    if (ec) return false;
    const auto canonicalCandidate = std::filesystem::weakly_canonical(candidate, ec);
    if (ec) return false;
    auto rootIt = canonicalRoot.begin();
    auto candidateIt = canonicalCandidate.begin();
    for (; rootIt != canonicalRoot.end(); ++rootIt, ++candidateIt) {
        if (candidateIt == canonicalCandidate.end() || *rootIt != *candidateIt) return false;
    }
    return true;
}

bool readBounded(const std::filesystem::path& path, std::string& out) {
    std::error_code ec;
    auto st = std::filesystem::symlink_status(path, ec);
    if (ec || !std::filesystem::is_regular_file(st) || std::filesystem::is_symlink(st)) return false;
    const auto size = std::filesystem::file_size(path, ec);
    if (ec || size == 0 || size > kMaxSourceBytes) return false;
    std::ifstream input(path, std::ios::binary);
    if (!input) return false;
    out.assign(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
    return out.size() == size && out.size() <= kMaxSourceBytes;
}

std::vector<std::string> splitChunks(const std::string& content) {
    std::vector<std::string> chunks;
    std::string current;
    std::istringstream in(content);
    std::string line;
    while (std::getline(in, line)) {
        if (line.size() > kChunkChars) {
            if (!current.empty()) { chunks.push_back(std::move(current)); current.clear(); }
            for (std::size_t offset = 0; offset < line.size() && chunks.size() < kMaxChunksPerSource; offset += kChunkChars)
                chunks.push_back(line.substr(offset, kChunkChars));
            if (chunks.size() >= kMaxChunksPerSource) break;
            continue;
        }
        if (!current.empty() && current.size() + line.size() + 1 > kChunkChars) {
            chunks.push_back(std::move(current));
            current.clear();
        }
        if (!current.empty()) current.push_back('\n');
        current += line;
        if (chunks.size() >= kMaxChunksPerSource) break;
    }
    if (!current.empty() && chunks.size() < kMaxChunksPerSource) chunks.push_back(std::move(current));
    return chunks;
}
}

FyxaKnowledge::FyxaKnowledge(std::filesystem::path repositoryRoot, std::filesystem::path manifestPath, Reader builtIn)
    : m_root(std::move(repositoryRoot)), m_manifest(std::move(manifestPath)), m_builtIn(std::move(builtIn)) {}

bool FyxaKnowledge::read(const std::filesystem::path& diskPath, const std::string& builtInPath, std::string& out) const {
    if (m_builtIn && m_builtIn(builtInPath, out) && !out.empty() && out.size() <= kMaxSourceBytes) return true;
    out.clear();
    return readBounded(diskPath, out);
}

void FyxaKnowledge::build() const {
    m_indexReady = true;
    std::string manifestText;
    if (!read(m_manifest, kManifestPath, manifestText)) {
        m_indexError = "Knowledge source manifest is unavailable or exceeds its size limit.";
        return;
    }
    if (manifestText.size() > kMaxManifestBytes) { m_indexError = "Knowledge source manifest exceeds its size limit."; return; }
    const json manifest = json::parse(manifestText, nullptr, false);
    if (manifest.is_discarded() || !manifest.is_object() || !manifest.contains("schema_version") ||
        !manifest["schema_version"].is_number_integer() || manifest["schema_version"] != 1 ||
        !manifest.contains("purpose") || !manifest["purpose"].is_string() || manifest["purpose"] != "reference_only" ||
        !manifest.contains("sources") || !manifest["sources"].is_array()) {
        m_indexError = "Knowledge manifest is invalid; retrieval is disabled.";
        return;
    }
    std::string synonyms;
    if (read(m_manifest.parent_path() / "synonyms.txt", kSynonymsPath, synonyms)) m_synonyms.load(synonyms);
    std::set<std::string> sourceIds, sourcePaths;
    for (const auto& source : manifest["sources"]) {
        if (!source.is_object() || !source.contains("authority") || !source["authority"].is_string() ||
            source["authority"] != "first_party_repository" || !source.contains("index_policy") ||
            !source["index_policy"].is_string() || source["index_policy"] != "reference_only") continue;
        const std::string id = source.contains("source_id") && source["source_id"].is_string()
            ? source["source_id"].get<std::string>() : std::string();
        const std::string pathText = source.contains("path") && source["path"].is_string()
            ? source["path"].get<std::string>() : std::string();
        const std::filesystem::path relative(pathText);
        if (id.empty() || pathText.empty() || !safeRelative(relative) || !containedWithin(m_root, m_root / relative) ||
            !sourceIds.insert(id).second || !sourcePaths.insert(pathText).second) continue;
        std::string content;
        if (!read(m_root / relative, relative.generic_string(), content)) continue;
        const auto sourceChunks = splitChunks(content);
        for (std::size_t i = 0; i < sourceChunks.size(); ++i) {
            m_index.add(sourceChunks[i], pathText);
            m_chunks.push_back({id, pathText, sourceChunks[i], i});
        }
    }
}

json FyxaKnowledge::search(const std::string& query, std::size_t limit, std::string& error) const {
    error.clear();
    if (query.size() < 2 || query.size() > 512) { error = "Query must contain 2 to 512 characters."; return json::array(); }
    if (limit == 0 || limit > 12) { error = "Result limit must be between 1 and 12."; return json::array(); }
    if (FyxaSearch::words(query).empty()) { error = "Query contains no searchable terms."; return json::array(); }

    std::lock_guard lock(g_knowledgeMutex);
    if (!m_indexReady) build();
    if (!m_indexError.empty()) { error = m_indexError; return json::array(); }
    json result = json::array();
    std::unordered_map<std::string, std::size_t> perPath;
    for (const auto& [number, score] : m_index.rank(query, m_chunks.size(), &m_synonyms)) {
        const Chunk& chunk = m_chunks[number];
        if (perPath[chunk.path]++ >= kMaxChunksPerPath) continue;
        std::string snippet = chunk.text;
        if (snippet.size() > 640) snippet.resize(640);
        result.push_back({{"source_id", chunk.sourceId}, {"path", chunk.path}, {"chunk", chunk.number},
                          {"score", std::round(score * 100) / 100}, {"snippet", snippet}});
        if (result.size() >= limit) break;
    }
    return result;
}
