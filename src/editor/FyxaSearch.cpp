#include "FyxaSearch.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <set>
#include <sstream>

namespace FyxaSearch {
namespace {

const std::set<std::string>& stopWords() {
    static const std::set<std::string> stop = {
        "a","an","and","are","as","at","be","but","by","can","do","does","for","from","how","i","if",
        "in","is","it","its","me","my","of","on","or","our","please","should","so","that","the","then",
        "this","to","us","we","what","when","where","which","who","why","will","with","would","you","your"
    };
    return stop;
}

bool endsWith(const std::string& s, const char* tail) {
    const std::size_t n = std::char_traits<char>::length(tail);
    return s.size() >= n && s.compare(s.size() - n, n, tail) == 0;
}

bool isVowelOrSoft(char c) { return c == 'a' || c == 'e' || c == 'i' || c == 'o' || c == 'u' || c == 'l' || c == 's'; }

// "RemoteEvent" -> {"Remote", "Event"}, "GetPartsInPart" -> {"Get", "Parts", "In", "Part"},
// "HTTPService" -> {"HTTP", "Service"}, "Lua54" -> {"Lua", "54"}.
std::vector<std::string> camelParts(const std::string& token) {
    std::vector<std::string> parts;
    std::size_t i = 0;
    const std::size_t n = token.size();
    auto up = [&](std::size_t k) { return std::isupper((unsigned char)token[k]) != 0; };
    auto low = [&](std::size_t k) { return std::islower((unsigned char)token[k]) != 0; };
    auto digit = [&](std::size_t k) { return std::isdigit((unsigned char)token[k]) != 0; };
    while (i < n) {
        const std::size_t start = i;
        if (digit(i)) {
            while (i < n && digit(i)) ++i;
        } else if (up(i)) {
            std::size_t j = i;
            while (j < n && up(j)) ++j;
            if (j - i > 1) {
                // A run of capitals: keep all but the last if a lower-case word follows ("HTTPService").
                i = (j < n && low(j)) ? j - 1 : j;
            } else {
                i = j;
                while (i < n && low(i)) ++i;
            }
        } else {
            while (i < n && low(i)) ++i;
        }
        if (i == start) ++i;
        parts.push_back(token.substr(start, i - start));
    }
    return parts;
}

} // namespace

std::string stem(std::string w) {
    if (w.size() > 4 && endsWith(w, "ies")) { w.resize(w.size() - 3); w += 'y'; }
    else if (endsWith(w, "sses")) w.resize(w.size() - 2);
    else if (w.size() > 3 && w.back() == 's' && !endsWith(w, "ss") && !endsWith(w, "us") && !endsWith(w, "is"))
        w.pop_back();
    bool cut = false;
    if (w.size() > 5 && endsWith(w, "ing")) { w.resize(w.size() - 3); cut = true; }
    else if (w.size() > 4 && endsWith(w, "ed")) { w.resize(w.size() - 2); cut = true; }
    if (cut && w.size() > 2 && w[w.size() - 1] == w[w.size() - 2] && !isVowelOrSoft(w.back())) w.pop_back();
    if (w.size() > 3 && w.back() == 'e') w.pop_back();
    return w;
}

std::vector<std::string> words(const std::string& text) {
    std::vector<std::string> out;
    const auto& stop = stopWords();
    auto keep = [&](std::string w) {
        for (char& c : w) c = (char)std::tolower((unsigned char)c);
        if (w.size() > 1 && !stop.count(w)) out.push_back(stem(std::move(w)));
    };
    std::string token;
    auto flush = [&] {
        if (token.empty()) return;
        keep(token);
        const auto parts = camelParts(token);
        if (parts.size() > 1) for (const auto& p : parts) keep(p);
        token.clear();
    };
    for (unsigned char ch : text) {
        if (std::isalnum(ch)) token.push_back((char)ch);
        else flush();
    }
    flush();
    return out;
}

void Synonyms::load(const std::string& text) {
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line)) {
        const auto first = line.find_first_not_of(" \t\r");
        if (first == std::string::npos || line[first] == '#') continue;
        const auto colon = line.find(':');
        if (colon == std::string::npos) continue;
        const auto extra = words(line.substr(colon + 1));
        std::stringstream keys(line.substr(0, colon));
        std::string key;
        while (std::getline(keys, key, ',')) {
            const auto keyWords = words(key);
            if (keyWords.size() != 1) continue;
            auto& list = m_map[keyWords[0]];
            for (const auto& w : extra)
                if (w != keyWords[0] && std::find(list.begin(), list.end(), w) == list.end()) list.push_back(w);
        }
    }
}

const std::vector<std::string>* Synonyms::find(const std::string& stemmed) const {
    const auto it = m_map.find(stemmed);
    return it == m_map.end() ? nullptr : &it->second;
}

void Index::add(const std::string& text, const std::string& title, double boost) {
    Doc doc;
    const auto body = words(text);
    for (const auto& w : body) ++doc.tf[w];
    std::set<std::string> titleWords;
    for (const auto& w : words(title)) titleWords.insert(w);
    for (const auto& w : titleWords) doc.tf[w] += 3;
    doc.length = std::max<double>(1.0, (double)body.size());
    doc.boost = boost;
    for (const auto& [w, count] : doc.tf) { (void)count; ++m_df[w]; }
    m_totalLength += doc.length;
    m_docs.push_back(std::move(doc));
}

std::vector<std::pair<std::size_t, double>> Index::rank(const std::string& query, std::size_t limit,
                                                        const Synonyms* synonyms) const {
    std::vector<std::pair<std::size_t, double>> out;
    if (m_docs.empty() || limit == 0) return out;
    // The question's own words count fully, extra words (synonyms) a bit less.
    std::vector<std::string> base;
    for (const auto& w : words(query))
        if (std::find(base.begin(), base.end(), w) == base.end()) base.push_back(w);
    if (base.empty()) return out;
    std::vector<std::pair<std::string, double>> terms;
    for (const auto& w : base) terms.push_back({w, 1.0});
    if (synonyms) {
        for (const auto& w : base) {
            const auto* extra = synonyms->find(w);
            if (!extra) continue;
            for (const auto& e : *extra) {
                const bool have = std::any_of(terms.begin(), terms.end(), [&](const auto& t) { return t.first == e; });
                if (!have) terms.push_back({e, 0.4});
            }
        }
    }
    const double n = (double)m_docs.size();
    const double average = m_totalLength / n;
    constexpr double k1 = 1.2, b = 0.75;
    for (std::size_t i = 0; i < m_docs.size(); ++i) {
        const Doc& doc = m_docs[i];
        double score = 0;
        int matched = 0;
        for (const auto& [term, weight] : terms) {
            const auto found = doc.tf.find(term);
            if (found == doc.tf.end()) continue;
            const double df = (double)m_df.at(term);
            const double idf = std::log(1.0 + (n - df + 0.5) / (df + 0.5));
            const double f = (double)found->second;
            score += weight * idf * f * (k1 + 1) / (f + k1 * (1 - b + b * doc.length / average));
            if (weight == 1.0) ++matched;
        }
        if (score <= 0) continue;
        // Pages that answer more of the question's words beat pages that repeat one word a lot.
        score *= doc.boost * (0.5 + 0.5 * matched / (double)base.size());
        out.push_back({i, score});
    }
    std::stable_sort(out.begin(), out.end(), [](const auto& a, const auto& c) { return a.second > c.second; });
    if (out.size() > limit) out.resize(limit);
    return out;
}

} // namespace FyxaSearch
