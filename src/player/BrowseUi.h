#pragma once
// The old catalog look, shared by the Player's Catalog and Library (the website has the
// same in app.js, browsePage): a search bar with a category box on top, "Browse by
// Category" down the left with filters under it, then the tiles, with a "Sort by" box and
// "Showing 1 - 42 of N results" above them.

#include "SiteUi.h"
#include "../game/Bolts.h"
#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cctype>
#include <cfloat>
#include <string>
#include <vector>

namespace Browse {

constexpr int kPerPage = 42;

struct Cat {
    const char* key;
    const char* label;
    std::vector<std::pair<const char*, const char*>> kids;   // a group's own categories (shown under it)
    bool lineBefore = false;                                  // a line above it (like the old catalog's)
};

struct State {
    std::string cat, query, typed, creatorName;
    int sort = 0;      // kSorts
    int price = 0;     // kPrices
    int creator = 0;   // 0 everyone, 1 Guts&Bolts staff, 2 one person (creatorName)
    int page = 0;
};

inline const char* const kSorts[]  = {"Relevance", "Most Popular", "Recently Updated", "Price (Low to High)", "Price (High to Low)"};
inline const char* const kPrices[] = {"Any Price", "Free", "1 - 100", "101 - 1,000", "Over 1,000"};

inline std::string lower(std::string s) {
    for (char& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}

// Does this thing get through the Price and Creators filters?
inline bool passes(const nlohmann::json& a, const State& s) {
    const long long p = a.value("price", 0LL);
    static const long long lo[] = {0, 0, 1, 101, 1001}, hi[] = {-1, 0, 100, 1000, -1};
    if (s.price > 0 && (p < lo[s.price] || (hi[s.price] >= 0 && p > hi[s.price]))) return false;
    if (s.creator == 1 && !a.value("creatorStaff", false)) return false;
    if (s.creator == 2 && !s.creatorName.empty() && lower(a.value("creatorName", std::string())) != lower(s.creatorName)) return false;
    return true;
}

inline void sortList(std::vector<const nlohmann::json*>& list, int sort) {
    auto num = [](const nlohmann::json* a, const char* k) { return a->value(k, 0LL); };
    auto updated = [&](const nlohmann::json* a) { long long u = num(a, "updated"); return u ? u : num(a, "created"); };
    if (sort == 1) std::stable_sort(list.begin(), list.end(), [&](auto x, auto y) { return num(x, "sales") + num(x, "plays") > num(y, "sales") + num(y, "plays"); });
    if (sort == 2) std::stable_sort(list.begin(), list.end(), [&](auto x, auto y) { return updated(x) > updated(y); });
    if (sort == 3) std::stable_sort(list.begin(), list.end(), [&](auto x, auto y) { return num(x, "price") < num(y, "price"); });
    if (sort == 4) std::stable_sort(list.begin(), list.end(), [&](auto x, auto y) { return num(x, "price") > num(y, "price"); });
}

// Is there room for the categories down the side (or do they go on top, on phones)?
inline bool sideBySide() { return ImGui::GetContentRegionAvail().x >= 560; }

// The search row's look (the site's .bsearch): one height, small round corners.
inline void pushSearchLook() {
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, Brand::kRadiusSm);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(12, 9));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
}
inline void popSearchLook() { ImGui::PopStyleVar(3); }

// The title, and the search bar with its category box. True when searched.
inline bool top(const char* title, State& s, const std::vector<Cat>& cats) {
    Brand::heading(title, 1.9f);
    const float full = ImGui::GetContentRegionAvail().x;
    const float boxW = std::min(150.0f, full * 0.35f), btnW = 78;
    float inputW = std::min(330.0f, full - boxW - btnW - 16);
    if (full > 700) ImGui::SameLine(ImGui::GetContentRegionMax().x - (inputW + boxW + btnW + 16));
    ImGui::PushID(title);
    pushSearchLook();
    ImGui::SetNextItemWidth(inputW);
    std::string hint = std::string("Search the ") + title;
    for (size_t i = 11; i < hint.size(); ++i) hint[i] = (char)std::tolower((unsigned char)hint[i]);
    bool go = ImGui::InputTextWithHint("##q", hint.c_str(), &s.typed, ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::SameLine(0, 8);
    std::string label;
    for (const Cat& c : cats) {
        if (s.cat == c.key) label = c.label;
        for (auto& k : c.kids) if (s.cat == k.first) label = k.second;
    }
    ImGui::SetNextItemWidth(boxW);
    if (ImGui::BeginCombo("##cat", label.c_str())) {
        auto pick = [&](const char* key, const char* l) { if (ImGui::Selectable(l, s.cat == key)) s.cat = key; };
        for (const Cat& c : cats) {
            pick(c.key, c.label);
            for (auto& k : c.kids) pick(k.first, k.second);
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine(0, 8);
    if (ImGui::Button("Search", ImVec2(btnW, 0))) go = true;
    popSearchLook();
    ImGui::PopID();
    if (go) { s.query = s.typed; s.page = 0; }
    return go;
}

// The "Browse by Category" box and the filters. width: the column's width.
// A line as wide as the side column (ImGui's Separator would cross the whole page).
inline void line(float width) {
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::GetWindowDrawList()->AddLine(ImVec2(p.x, p.y + 3), ImVec2(p.x + width, p.y + 3), ImGui::GetColorU32(Brand::kLine));
    ImGui::Dummy(ImVec2(width, 7));
}

// Like the site's .bcats: a white box with round corners, a small "BROWSE BY" over a bold
// "Category", and soft rows; the open category is tinted with red text.
inline void side(State& s, const std::vector<Cat>& cats, bool priceFilter, float width) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float pad = 6;
    dl->ChannelsSplit(2);
    dl->ChannelsSetCurrent(1);   // (the rows first, then the box behind them once its height is known)
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
    ImGui::Dummy(ImVec2(width, pad + 8));
    ImGui::SetCursorScreenPos(ImVec2(p.x + pad + 10, ImGui::GetCursorScreenPos().y));
    ImGui::PushStyleColor(ImGuiCol_Text, Brand::kMuted);
    ImGui::SetWindowFontScale(0.78f);
    ImGui::TextUnformatted("BROWSE BY");
    ImGui::SetWindowFontScale(1.0f);
    ImGui::PopStyleColor();
    ImGui::SetCursorScreenPos(ImVec2(p.x + pad + 10, ImGui::GetCursorScreenPos().y + 1));
    Brand::heading("Category", 1.15f);
    ImGui::Dummy(ImVec2(width, 8));
    const float rowW = width - pad * 2;
    auto row = [&](const char* key, const char* label, bool group, float indent) {
        ImGui::PushID(key);
        const bool on = s.cat == key;
        ImGui::SetCursorScreenPos(ImVec2(p.x + pad, ImGui::GetCursorScreenPos().y));
        const ImVec2 rp = ImGui::GetCursorScreenPos();
        if (ImGui::InvisibleButton("##row", ImVec2(rowW, 30))) { s.cat = key; s.page = 0; }
        const bool hover = ImGui::IsItemHovered();
        if (on || hover)
            dl->AddRectFilled(rp, ImVec2(rp.x + rowW, rp.y + 30), ImGui::GetColorU32(on ? Site::Classic::kSoft : Brand::kPanel2), 8.0f);
        const ImU32 col = ImGui::GetColorU32(on || hover ? Site::Classic::kLink : ImGui::GetStyleColorVec4(ImGuiCol_Text));
        if (on && Brand::headFont) ImGui::PushFont(Brand::headFont, 0.0f);
        dl->AddText(ImVec2(rp.x + 10 + indent, rp.y + (30 - ImGui::GetFontSize()) * 0.5f), col, label);
        if (on && Brand::headFont) ImGui::PopFont();
        if (group) {   // the little arrow of a group, like the site's
            const float ax = rp.x + rowW - 14, ay = rp.y + 15;
            dl->AddTriangleFilled(ImVec2(ax, ay - 4), ImVec2(ax, ay + 4), ImVec2(ax + 6, ay), ImGui::GetColorU32(Brand::kMuted));
        }
        ImGui::PopID();
    };
    for (const Cat& c : cats) {
        if (c.lineBefore) {
            ImGui::Dummy(ImVec2(width, 6));
            const ImVec2 lp = ImGui::GetCursorScreenPos();
            dl->AddLine(ImVec2(p.x + pad + 4, lp.y), ImVec2(p.x + width - pad - 4, lp.y), ImGui::GetColorU32(Brand::kLine));
            ImGui::Dummy(ImVec2(width, 6));
        }
        row(c.key, c.label, !c.kids.empty(), 0);
        bool open = s.cat == c.key;
        for (auto& k : c.kids) open = open || s.cat == k.first;
        if (open) for (auto& k : c.kids) row(k.first, k.second, false, 12);
    }
    ImGui::Dummy(ImVec2(width, pad));
    ImGui::PopStyleVar();
    const float bottom = ImGui::GetCursorScreenPos().y;
    dl->ChannelsSetCurrent(0);
    dl->AddRectFilled(ImVec2(p.x, p.y + 2), ImVec2(p.x + width, bottom + 2), IM_COL32(16, 24, 40, 10), Brand::kRadiusMd);   // soft shadow
    dl->AddRectFilled(p, ImVec2(p.x + width, bottom), ImGui::GetColorU32(Brand::kPanel), Brand::kRadiusMd);
    dl->AddRect(p, ImVec2(p.x + width, bottom), ImGui::GetColorU32(Brand::kLine), Brand::kRadiusMd);
    dl->ChannelsMerge();

    ImGui::Dummy(ImVec2(0, 14));
    Brand::heading("Filters", 1.25f);
    ImGui::Spacing();
    auto label = [](const char* t) {
        if (Brand::headFont) ImGui::PushFont(Brand::headFont, 0.0f);
        ImGui::TextUnformatted(t);
        if (Brand::headFont) ImGui::PopFont();
    };
    if (priceFilter) {
        label("Price");
        for (int i = 0; i < 5; ++i) if (ImGui::RadioButton(kPrices[i], s.price == i)) { s.price = i; s.page = 0; }
        line(width);
    }
    label("Creators");
    if (ImGui::RadioButton("All Creators", s.creator == 0)) { s.creator = 0; s.page = 0; }
    if (ImGui::RadioButton("Guts&Bolts", s.creator == 1)) { s.creator = 1; s.page = 0; }
    pushSearchLook();
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(10, 6));
    ImGui::SetNextItemWidth(width - 50);
    bool go = ImGui::InputTextWithHint("##creator", "Name", &s.creatorName, ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::SameLine(0, 6);
    if (ImGui::Button("Go##creator", ImVec2(44, 0)) || go) { s.creator = s.creatorName.empty() ? 0 : 2; s.page = 0; }
    ImGui::PopStyleVar();
    popSearchLook();
    line(width);
}

// "Models / Showing 1 - 42 of 50 results" on the left, "Sort by" on the right, and a thin
// line under them (the site's .bhead).
inline void head(const char* heading, int total, State& s) {
    const float avail = ImGui::GetContentRegionAvail().x;   // (SameLine below counts from the group's left edge)
    const ImVec2 start = ImGui::GetCursorScreenPos();
    ImGui::BeginGroup();
    Brand::heading(heading, 1.25f);
    s.page = std::clamp(s.page, 0, std::max(0, (total - 1) / kPerPage));
    const int from = s.page * kPerPage, to = std::min(total, from + kPerPage);
    if (total) ImGui::TextDisabled("Showing %d - %d of %d result%s", from + 1, to, total, total == 1 ? "" : "s");
    else ImGui::TextDisabled("No results");
    ImGui::EndGroup();
    const float textH = ImGui::GetItemRectSize().y;
    const float comboW = 170, sortW = comboW + ImGui::CalcTextSize("Sort by").x + 8;
    const float textW = ImGui::GetItemRectSize().x;
    pushSearchLook();
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(12, 7));
    const float frameH = ImGui::GetFrameHeight();
    if (avail - sortW > textW + 8) {
        ImGui::SameLine(avail - sortW);
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + std::max(0.0f, (textH - frameH) * 0.5f));
    }
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("Sort by");
    ImGui::SameLine(0, 8);
    ImGui::SetNextItemWidth(comboW);
    if (ImGui::BeginCombo("##sort", kSorts[s.sort])) {
        for (int i = 0; i < 5; ++i) if (ImGui::Selectable(kSorts[i], s.sort == i)) { s.sort = i; s.page = 0; }
        ImGui::EndCombo();
    }
    ImGui::PopStyleVar();
    popSearchLook();
    const float y = std::max(ImGui::GetCursorScreenPos().y, start.y + textH) + 6;
    ImGui::GetWindowDrawList()->AddLine(ImVec2(start.x, y), ImVec2(start.x + avail, y), ImGui::GetColorU32(Brand::kLine));
    ImGui::SetCursorScreenPos(ImVec2(start.x, y + 14));
}

// A tile's price, like the site's .bprice: bold and green, or a bold "Free".
inline void price(long long bolts) {
    if (Brand::headFont) ImGui::PushFont(Brand::headFont, 0.0f);
    if (bolts > 0) Bolts::amount(bolts, 0.0f, Brand::kGreen);
    else ImGui::TextUnformatted("Free");
    if (Brand::headFont) ImGui::PopFont();
}

// One tile (the site's .bcard .pic): round corners, a soft shadow, lifted a little when
// pointed at. Returns the picture's square, already lifted, for the item to be drawn in.
inline void tileBack(ImDrawList* dl, ImVec2& p, float size, bool hover) {
    if (hover) p.y -= 4;
    const ImVec2 q(p.x + size, p.y + size);
    dl->AddRectFilled(ImVec2(p.x, p.y + (hover ? 6 : 2)), ImVec2(q.x, q.y + (hover ? 8 : 3)), IM_COL32(16, 24, 40, hover ? 28 : 16), Brand::kRadiusMd);
    dl->AddRectFilled(p, q, ImGui::GetColorU32(Brand::kPanel), Brand::kRadiusMd);
}

// A tag in the picture's top left (LIMITED, TIMED, OFF SALE): a pill, like the site's.
inline void tag(ImDrawList* dl, ImVec2 p, const char* text, ImU32 col) {
    const float fs = ImGui::GetFontSize() * 0.78f;
    ImFont* f = Brand::headFont ? Brand::headFont : ImGui::GetFont();
    const ImVec2 ts = f->CalcTextSizeA(fs, FLT_MAX, 0.0f, text);
    const ImVec2 a(p.x + 8, p.y + 8), b(a.x + ts.x + 16, a.y + ts.y + 6);
    dl->AddRectFilled(a, b, col, 999.0f);
    dl->AddText(f, fs, ImVec2(a.x + 8, a.y + 3), IM_COL32(255, 255, 255, 255), text);
}

// The Official badge (made by Guts&Bolts staff) in the picture's bottom right, like the site's.
inline void officialBadge(ImDrawList* dl, ImVec2 p, float size) {
    const float w = 22, h = 24, x = p.x + size - 8 - w, y = p.y + size - 8 - h;
    const ImVec2 pts[5] = {{x, y}, {x + w, y}, {x + w, y + h * 0.52f}, {x + w * 0.5f, y + h}, {x, y + h * 0.52f}};
    dl->AddConvexPolyFilled(pts, 5, IM_COL32(245, 172, 38, 255));
    dl->AddPolyline(pts, 5, IM_COL32(255, 255, 255, 255), ImDrawFlags_Closed, 2.0f);
    dl->AddCircleFilled(ImVec2(x + w * 0.35f, y + h * 0.3f), 2.6f, IM_COL32(255, 255, 255, 255));
    dl->AddTriangleFilled(ImVec2(x + w * 0.68f, y + h * 0.15f), ImVec2(x + w * 0.85f, y + h * 0.42f), ImVec2(x + w * 0.5f, y + h * 0.42f), IM_COL32(255, 255, 255, 255));
    dl->AddRectFilled(ImVec2(x + w * 0.42f, y + h * 0.5f), ImVec2(x + w * 0.64f, y + h * 0.7f), IM_COL32(255, 255, 255, 255));
}

// A tile's name in the heading font, two lines at most (cut with "..."), always two lines
// tall so the prices in a row line up. Red when the tile is pointed at.
inline void name(const std::string& text, float width, bool hover) {
    if (Brand::headFont) ImGui::PushFont(Brand::headFont, 0.0f);
    ImFont* f = ImGui::GetFont();
    const float fs = ImGui::GetFontSize(), lineH = ImGui::GetTextLineHeight();
    const ImU32 col = ImGui::GetColorU32(hover ? Site::Classic::kLink : ImGui::GetStyleColorVec4(ImGuiCol_Text));
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const char* b = text.c_str();
    const char* e = b + text.size();
    for (int lineNo = 0; lineNo < 2 && b < e; ++lineNo) {
        const char* cut = f->CalcWordWrapPosition(fs, b, e, width);
        if (cut == b) cut = b + 1;
        if (lineNo == 1 && cut < e) {   // the last line: shorten it until "..." fits
            std::string last(b, e);
            while (!last.empty() && f->CalcTextSizeA(fs, FLT_MAX, 0.0f, (last + "...").c_str()).x > width) last.pop_back();
            last += "...";
            dl->AddText(f, fs, ImVec2(p.x, p.y + lineH), col, last.c_str());
            break;
        }
        dl->AddText(f, fs, ImVec2(p.x, p.y + lineH * lineNo), col, b, cut);
        b = cut;
        while (b < e && *b == ' ') ++b;
    }
    ImGui::Dummy(ImVec2(width, lineH * 2));
    if (Brand::headFont) ImGui::PopFont();
}

// Previous / Next under the tiles.
inline void pager(int total, State& s) {
    if (total <= kPerPage) return;
    const int pages = (total + kPerPage - 1) / kPerPage;
    ImGui::Dummy(ImVec2(0, 10));
    pushSearchLook();
    ImGui::BeginDisabled(s.page == 0);
    if (ImGui::Button("< Previous")) --s.page;
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::AlignTextToFramePadding();
    ImGui::Text("Page %d of %d", s.page + 1, pages);
    ImGui::SameLine();
    ImGui::BeginDisabled(s.page + 1 >= pages);
    if (ImGui::Button("Next >")) ++s.page;
    ImGui::EndDisabled();
    popSearchLook();
}

// The little box when you point at a tile: who made it, when, how many sold.
inline void tip(const nlohmann::json& a, const std::string& updated, const char* soldWord = "Sales") {
    ImGui::BeginTooltip();
    ImGui::TextDisabled("Creator:"); ImGui::SameLine(); ImGui::TextColored(Site::Classic::kLink, "%s", a.value("creatorName", std::string("?")).c_str());
    ImGui::TextDisabled("Updated: %s", updated.c_str());
    ImGui::TextDisabled("%s: %lld", soldWord, a.value("sales", 0LL));
    ImGui::EndTooltip();
}

} // namespace Browse
