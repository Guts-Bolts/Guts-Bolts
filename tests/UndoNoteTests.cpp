// Studio's Undo History (scene/UndoNote.h): the note for each step, and how many undos or
// redos it takes to get back to any step.
#include "scene/UndoNote.h"

#include <iostream>
#include <string>

namespace {
int failures = 0;
void check(bool ok, const std::string& what, const std::string& got = "") {
    std::cout << (ok ? "ok    " : "FAIL  ") << what;
    if (!ok && !got.empty()) std::cout << "   (got: " << got << ")";
    std::cout << "\n";
    if (!ok) ++failures;
}
} // namespace

int main() {
    using UndoNotes::describe;
    std::string s = describe(10, 11, {"Part 3"});
    check(s == "Added Part 3", "a new part that's picked", s);
    s = describe(10, 13, {});
    check(s == "Added 3 things", "things added with nothing picked", s);
    s = describe(10, 9, {});
    check(s == "Deleted 1 thing", "one thing deleted", s);
    s = describe(10, 6, {"Wall"});
    check(s == "Deleted 4 things", "several deleted", s);
    s = describe(10, 10, {"Door"});
    check(s == "Changed Door", "something changed", s);
    s = describe(10, 10, {"Door", "Wall"});
    check(s == "Changed Door and Wall", "two changed", s);
    s = describe(10, 10, {"Door", "Wall", "Roof", "Step"});
    check(s == "Changed Door and 3 more", "many changed", s);
    s = describe(10, 10, {});
    check(s == "Changed the game", "a change with nothing picked", s);

    using UndoNotes::stepsTo;
    check(stepsTo(5, 5, 0) == 0, "the step you're on: nothing to do");
    check(stepsTo(2, 5, 0) == -3, "an earlier step: undo 3 times");
    check(stepsTo(0, 5, 2) == -5, "Start: undo everything");
    check(stepsTo(7, 5, 2) == 2, "an undone step: redo up to it");
    check(stepsTo(99, 5, 2) == 2 && stepsTo(-4, 5, 2) == -5, "never further than there are steps");

    std::cout << (failures ? "FAILED: " + std::to_string(failures) : std::string("all passed")) << "\n";
    return failures ? 1 : 0;
}
