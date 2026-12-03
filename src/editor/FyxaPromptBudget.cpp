#include "FyxaPromptBudget.h"

#include <algorithm>
#include <vector>

using nlohmann::json;

namespace FyxaPromptBudget {

std::size_t estimateTokens(const std::string& text) { return (text.size() + 3) / 4; }
std::size_t estimateTokens(const json& value) { return estimateTokens(value.dump()); }

namespace {

// Studio's tool descriptions (AiTools.cpp describe()) are paragraphs, each after a heading like
// "WHEN TO USE: ". The first paragraph has no heading: it says what the tool does. Kept paragraphs
// get their own size limit, so a long one can't push out the inputs.
struct Keep { const char* heading; std::size_t maxChars; };
const Keep kKeep[] = {{"DO NOT USE: ", 260}, {"INPUTS: ", 900}, {"EXAMPLES: ", 240}};
const std::size_t kPurposeChars = 320;
const char* const kAll[] = {"WHEN TO USE: ", "DO NOT USE: ", "INPUTS: ", "OUTPUT: ", "PRECONDITIONS: ",
                            "POSTCONDITIONS: ", "COMMON WORKFLOW: ", "EXAMPLES: ", "DOMAIN: "};

bool startsWith(const std::string& s, const char* prefix) { return s.rfind(prefix, 0) == 0; }

std::string cut(const std::string& s, std::size_t maxChars) {
    if (s.size() <= maxChars) return s;
    std::size_t end = maxChars > 3 ? maxChars - 3 : 0;
    while (end > 0 && (static_cast<unsigned char>(s[end]) & 0xC0) == 0x80) --end;   // don't split a UTF-8 letter
    return s.substr(0, end) + "...";
}

// The first example only ("EXAMPLES: a -> b. c -> d." keeps "a -> b.").
std::string firstExample(const std::string& paragraph) {
    const std::size_t arrow = paragraph.find("->");
    if (arrow == std::string::npos) return paragraph;
    const std::size_t next = paragraph.find(". \"", arrow);
    return next == std::string::npos ? paragraph : paragraph.substr(0, next + 1);
}

}

std::string compactDescription(const std::string& description, std::size_t maxChars) {
    std::vector<std::string> paragraphs;
    for (std::size_t start = 0; start <= description.size();) {
        const std::size_t end = description.find("\n\n", start);
        paragraphs.push_back(description.substr(start, end == std::string::npos ? std::string::npos : end - start));
        if (end == std::string::npos) break;
        start = end + 2;
    }
    const bool sectioned = std::any_of(paragraphs.begin(), paragraphs.end(), [](const std::string& p) {
        return std::any_of(std::begin(kAll), std::end(kAll), [&](const char* h) { return startsWith(p, h); });
    });
    if (!sectioned) return cut(description, maxChars);
    std::string out;
    for (std::size_t i = 0; i < paragraphs.size(); ++i) {
        const std::string& p = paragraphs[i];
        std::size_t limit = 0;
        if (i == 0 && std::none_of(std::begin(kAll), std::end(kAll), [&](const char* h) { return startsWith(p, h); }))
            limit = kPurposeChars;
        for (const Keep& k : kKeep) if (startsWith(p, k.heading)) limit = k.maxChars;
        if (!limit) continue;
        if (!out.empty()) out += "\n\n";
        out += cut(startsWith(p, "EXAMPLES: ") ? firstExample(p) : p, limit);
    }
    return cut(out, maxChars);
}

json compactOllamaTools(const json& tools, std::size_t maxChars) {
    json out = json::array();
    if (!tools.is_array()) return out;
    for (json tool : tools) {
        if (tool.is_object() && tool.contains("function") && tool["function"].is_object()) {
            json& fn = tool["function"];
            if (fn.contains("description") && fn["description"].is_string())
                fn["description"] = compactDescription(fn["description"].get<std::string>(), maxChars);
        }
        out.push_back(std::move(tool));
    }
    return out;
}

json compactHistory(const json& messages, std::size_t keepFull, std::size_t maxToolChars) {
    if (!messages.is_array()) return json::array();
    json out = messages;
    std::size_t toolsSeen = 0;
    bool pictureKept = false;
    for (std::size_t n = out.size(); n-- > 0;) {
        json& m = out[n];
        if (!m.is_object()) continue;
        if (m.contains("images")) {
            if (pictureKept) m.erase("images");
            else pictureKept = true;
        }
        if (m.value("role", std::string()) != "tool") continue;
        if (toolsSeen++ < keepFull) continue;
        if (!m.contains("content") || !m["content"].is_string()) continue;
        const std::string content = m["content"].get<std::string>();
        if (content.size() <= maxToolChars) continue;
        m["content"] = cut(content, maxToolChars) +
            "\n[Older result shortened to save space: " + std::to_string(content.size()) +
            " letters long. Call the tool again if you need all of it.]";
    }
    return out;
}

int ollamaContextFor(std::size_t promptTokens) {
    const std::size_t want = promptTokens + 4096;   // room for the answer
    std::size_t ctx = ((want + 4095) / 4096) * 4096;
    ctx = std::clamp<std::size_t>(ctx, 8192, 32768);
    return static_cast<int>(ctx);
}

}
