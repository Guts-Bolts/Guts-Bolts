#pragma once

#include <cstddef>
#include <map>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

// Fyxa's word search, used for its guides (skills) and the Guts&Bolts docs it reads.
// No AI and nothing online: it finds pages that share words with the question, but it
// is smarter than plain word matching:
//  - word families: "saving", "saved" and "saves" all count as "save" (stem());
//  - code names are split too: "RemoteEvent" also counts as "remote" and "event";
//  - extra words (synonyms.txt): asking about "money" also finds "leaderstats" and "coins";
//  - rare words count more than common ones, and long pages don't win just by being long
//    (the BM25 formula search engines use).
// tools/fyxa_search.py does exactly the same, so the offline benchmark measures this.
namespace FyxaSearch {

// The words of a text as the search sees them: lower case, word families joined,
// little words ("the", "how", "and"...) left out.
std::vector<std::string> words(const std::string& text);
// One word's family name: "jumping" -> "jump", "coins" -> "coin", "saved" -> "sav".
std::string stem(std::string word);

// Extra words: "money, cash: leaderstats coins" lines (see assets/fyxa/knowledge/synonyms.txt).
class Synonyms {
public:
    void load(const std::string& text);
    const std::vector<std::string>* find(const std::string& stemmed) const;
    bool empty() const { return m_map.empty(); }
private:
    std::unordered_map<std::string, std::vector<std::string>> m_map;
};

class Index {
public:
    // title: a few words that name the page (its file name); they count extra.
    void add(const std::string& text, const std::string& title, double boost = 1.0);
    // Best pages first: {page number, score}. Only pages that share at least one word.
    std::vector<std::pair<std::size_t, double>> rank(const std::string& query, std::size_t limit,
                                                     const Synonyms* synonyms = nullptr) const;
    std::size_t size() const { return m_docs.size(); }
private:
    struct Doc { std::unordered_map<std::string, int> tf; double length = 1; double boost = 1; };
    std::vector<Doc> m_docs;
    std::unordered_map<std::string, int> m_df;
    double m_totalLength = 0;
};

} // namespace FyxaSearch
