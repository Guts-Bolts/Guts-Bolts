#pragma once
// Studio's Undo History: a short note for each undo step, saying what it changed, and how
// many steps to undo or redo to get back to any of them. Just the bookkeeping, so it can be
// tested without a window.
#include <string>
#include <vector>

struct UndoNote {
    std::string label;          // "Added Part 3", "Deleted 2 things", "Changed Door"...
    double      time = 0.0;     // when (seconds, ImGui's clock)
};

namespace UndoNotes {

// What one change did, from how many things there were before and after it and what's
// picked now (the names of the picked things, the first few).
inline std::string describe(size_t before, size_t after, const std::vector<std::string>& picked) {
    auto names = [&]() {
        if (picked.empty()) return std::string();
        std::string s = picked[0];
        if (picked.size() == 2) s += " and " + picked[1];
        else if (picked.size() > 2) s += " and " + std::to_string(picked.size() - 1) + " more";
        return s;
    };
    if (after > before) {
        const size_t n = after - before;
        if (!picked.empty()) return "Added " + names();
        return n == 1 ? "Added 1 thing" : "Added " + std::to_string(n) + " things";
    }
    if (after < before) {
        const size_t n = before - after;
        return n == 1 ? "Deleted 1 thing" : "Deleted " + std::to_string(n) + " things";
    }
    if (!picked.empty()) return "Changed " + names();
    return "Changed the game";
}

// Undo History lists every step, oldest first: the `undone` ones that are done (in the
// undo list) and then the `redoable` ones (in the redo list). Going to row `row` (0 = the
// start, before any of them; k = just after the k-th change) takes this many steps:
// below 0 = that many undos, above 0 = that many redos.
inline int stepsTo(int row, int undone, int redoable) {
    if (row < 0) row = 0;
    if (row > undone + redoable) row = undone + redoable;
    return row - undone;
}

} // namespace UndoNotes
